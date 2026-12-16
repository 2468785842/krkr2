#!/usr/bin/env python3
"""Compare two script backends at the same scenario checkpoints.

The point of this tool is that neither backend raises an error when it renders
or computes the wrong thing. The only reliable signal is a comparison: run the
same game copy on both backends, drive both to the same scenario position, and
then diff what they produced - screenshot pixels, the host layer tree, and the
script state the game exposes.

    headless_compare.py --left <krkr2> --left-arg=--script-backend=tjs2 \\
        --left-game out/game-smoke/run-tjs2 \\
        --right <krkr2> --right-arg=--script-backend=ciallang \\
        --right-game out/game-smoke/run-ciallang \\
        --at １.ks:24 --at １.ks:103 --out out/compare-01

Every checkpoint writes `compare-report.json`; screenshots and the pixel diff
mask go to the same directory. Exit code 0 means every checkpoint matched in
pixels, layers and data; 1 means at least one differed; 2 means a side could not
reach a checkpoint.
"""
import argparse
import json
import struct
import sys
import time
from pathlib import Path

_ROOT = Path(__file__).resolve().parents[2] / "tests" / "smoke"
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in sys.path:
        sys.path.insert(0, _p)

from krkr2_headless import HeadlessClient, HeadlessError  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402
from private_copy import check_private_copy  # noqa: E402

ADVANCE_POINT = (640, 600)
TITLE_BUTTONS = ("start",)
# Data both backends can read once the game is running. `kag.env` does not exist
# in every KAG variant, so the probes stay on objects the game really creates.
PROBES = (
    "kag.conductor.curStorage + \":\" + kag.conductor.curLine",
    "kag.conductor.status",
    "kag.fore.messages.count",
    "kag.fore.messages[0].visible",
)


def read_bmp(path):
    """Decode the 32-bit bottom-up BMP written by the headless screenshot."""
    data = Path(path).read_bytes()
    if data[:2] != b"BM":
        raise ValueError(f"not a BMP: {path}")
    offset = struct.unpack_from("<I", data, 10)[0]
    width, height = struct.unpack_from("<ii", data, 18)
    bit_count = struct.unpack_from("<H", data, 28)[0]
    if bit_count != 32:
        raise ValueError(f"expected 32-bit BMP, got {bit_count}: {path}")
    bottom_up = height > 0
    rows = abs(height)
    stride = width * 4
    pixels = bytearray(width * rows * 4)
    for row in range(rows):
        source = offset + row * stride
        target = (rows - 1 - row if bottom_up else row) * stride
        pixels[target:target + stride] = data[source:source + stride]
    return width, rows, pixels


def pixel_diff(left, right):
    left_width, left_height, left_pixels = read_bmp(left)
    right_width, right_height, right_pixels = read_bmp(right)
    if (left_width, left_height) != (right_width, right_height):
        return {"size_mismatch": True,
                "left": [left_width, left_height],
                "right": [right_width, right_height]}
    total = left_width * left_height
    differing = 0
    worst = 0
    channel_sum = 0
    min_x, min_y, max_x, max_y = left_width, left_height, -1, -1
    for index in range(total):
        base = index * 4
        delta = 0
        for channel in range(3):  # BGR; alpha is not presented
            difference = abs(left_pixels[base + channel] -
                             right_pixels[base + channel])
            channel_sum += difference
            delta = max(delta, difference)
        if delta:
            differing += 1
            worst = max(worst, delta)
            x, y = index % left_width, index // left_width
            min_x, min_y = min(min_x, x), min(min_y, y)
            max_x, max_y = max(max_x, x), max(max_y, y)
    box = None if max_x < 0 else [min_x, min_y, max_x, max_y]
    return {
        "size_mismatch": False,
        "width": left_width,
        "height": left_height,
        "mean_abs": round(channel_sum / (total * 3), 3),
        "max_abs": worst,
        "differing_pixels": differing,
        "differing_ratio": round(differing / total, 4),
        "bounding_box": box,
    }


def layer_map(client):
    """name -> (absolute x, y, w, h, visible, type, opacity) for every layer."""
    result = {}
    root = client.state(layers=True)["windows"][0]["layers"]
    stack = [(root, 0, 0)]
    while stack:
        node, offset_x, offset_y = stack.pop()
        if not node:
            continue
        left = offset_x + node.get("left", 0)
        top = offset_y + node.get("top", 0)
        name = node.get("name") or ""
        if name:
            entry = (left, top, node.get("width"), node.get("height"),
                     bool(node.get("visible")), node.get("type"),
                     node.get("opacity"))
            result.setdefault(name, []).append(entry)
        for child in node.get("children", ()):
            stack.append((child, left, top))
    return result


def layer_diff(left, right):
    only_left = sorted(set(left) - set(right))
    only_right = sorted(set(right) - set(left))
    changed = []
    for name in sorted(set(left) & set(right)):
        if left[name] != right[name]:
            changed.append({"name": name, "left": left[name],
                            "right": right[name]})
    return {"only_left": only_left, "only_right": only_right,
            "changed": changed}


def position(client):
    text = client.state(layers=False, text=True).get("text") or {}
    storage, line = text.get("storage"), text.get("line")
    return None if storage is None else f"{storage}:{line}"


def visible_names(client):
    names = set()
    root = client.state(layers=True)["windows"][0]["layers"]
    stack = [root]
    while stack:
        node = stack.pop()
        if not node:
            continue
        if node.get("visible") and node.get("name"):
            names.add(node["name"])
        stack.extend(node.get("children", ()))
    return names


def reach(client, checkpoint, frames, chunk, stable):
    """Drive to `checkpoint` and stop on a settled frame at that position.

    Frames are stepped in chunks while the story is elsewhere; once the
    position matches, single frames are stepped until the frame hash has been
    unchanged for `stable` samples. A position that moves on before it settles
    means the checkpoint is not a click wait point, which the caller reports.
    """
    storage, _, line = checkpoint.rpartition(":")
    if not storage:
        storage, line = checkpoint, None
    frames_used = 0
    stuck = 0
    last = None
    while frames_used < frames:
        state = client.state(layers=False, text=True)
        if not state.get("live"):
            return False, position(client), frames_used
        current = position(client)
        if current == checkpoint:
            # Settle on a stable frame without letting the story run on. The
            # RPC `wait_stable` is much slower here because it steps up to 600
            # frames per call while the game keeps animating.
            history = []
            for _ in range(max(stable * 20, 60)):
                client.step(1)
                frames_used += 1
                if position(client) != checkpoint:
                    break
                history.append(client.state(layers=False)["frame"]["hash"])
                if len(history) >= stable and len(set(history[-stable:])) == 1:
                    return True, position(client), frames_used
            else:
                return True, position(client), frames_used
            continue
        client.step(chunk)
        frames_used += chunk
        current = position(client)
        stuck = stuck + 1 if current == last else 0
        last = current
        if args_verbose and frames_used % 300 == 0:
            print(f"    ... {current} frames={frames_used}", flush=True)
        names = visible_names(client)
        button = next((name for name in TITLE_BUTTONS if name in names), None)
        if button is not None:
            client.click_layer(button)
        elif current is not None and stuck >= 1:
            client.click(*ADVANCE_POINT)
    return False, position(client), frames_used


def probe(client):
    values = {}
    for expression in PROBES:
        try:
            values[expression] = client.evaluate(expression)
        except HeadlessError as error:
            values[expression] = f"<error: {error}>"
    return values


args_verbose = False


def capture(args, side, engine, game):
    """Drive one engine through every checkpoint and save its evidence."""
    extra = args.left_arg if side == "tjs2" else args.right_arg
    client = HeadlessClient(engine, game, seed=args.seed,
                            engine_args=[f"--loglevel={args.loglevel}", *extra])
    evidence = {}
    try:
        for index, checkpoint in enumerate(args.at):
            tag = f"{index:02d}-{checkpoint.replace(':', '-').replace('/', '_')}"
            entry = {"checkpoint": checkpoint}
            started = time.monotonic()
            ok, reached, frames_used = reach(client, checkpoint, args.frames,
                                             args.chunk, args.stable)
            entry.update({"reached": ok, "position": reached,
                          "frames": frames_used,
                          "seconds": round(time.monotonic() - started, 1)})
            if ok:
                shot = args.out / f"{tag}-{side}.bmp"
                client.screenshot(shot)
                entry["captured"] = reached
                entry["screenshot"] = shot.name
                entry["layers"] = {name: value
                                   for name, value in layer_map(client).items()}
                entry["data"] = probe(client)
            evidence[tag] = entry
            print(f"[{side}] {checkpoint}: reached={ok} position={reached} "
                  f"frames={frames_used}", flush=True)
    finally:
        try:
            client.quit()
        except HeadlessError:
            pass
        client.close()
    return evidence


def main():
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--left", type=Path, required=True)
    parser.add_argument("--right", type=Path, required=True)
    parser.add_argument("--left-game", type=Path, required=True)
    parser.add_argument("--right-game", type=Path, required=True)
    parser.add_argument("--left-arg", action="append", default=[])
    parser.add_argument("--right-arg", action="append", default=[])
    parser.add_argument("--at", action="append", default=[],
                        help="checkpoint as STORAGE:LINE (repeatable)")
    parser.add_argument("--out", type=Path, default=Path("out/compare"))
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--frames", type=int, default=20000,
                        help="frame budget for reaching one checkpoint")
    parser.add_argument("--chunk", type=int, default=30)
    parser.add_argument("--allow-original-game", action="store_true",
                        help="允许对原始安装运行（会写入 savedata）")
    parser.add_argument("--stable", type=int, default=3,
                        help="identical frame hashes required at a checkpoint")
    parser.add_argument("--loglevel", default="warn")
    args = parser.parse_args()

    if not args.at:
        parser.error("at least one --at STORAGE:LINE is required")
    for game in (args.left_game, args.right_game):
        problem = check_private_copy(game, args.allow_original_game)
        if problem:
            print(f"refused: {problem}")
            return 2
    args.out.mkdir(parents=True, exist_ok=True)

    left = capture(args, "tjs2", args.left, args.left_game)
    right = capture(args, "ciallang", args.right, args.right_game)

    report = {"checkpoints": [], "matched": True}
    unreachable = False
    for tag, left_entry in left.items():
        right_entry = right.get(tag, {})
        entry = {"checkpoint": left_entry["checkpoint"], "tag": tag,
                 "left": left_entry, "right": right_entry}
        if not (left_entry.get("reached") and right_entry.get("reached")):
            entry["status"] = "unreachable"
            report["matched"] = False
            unreachable = True
            report["checkpoints"].append(entry)
            print(f"{entry['checkpoint']}: unreachable")
            continue
        left_shot = args.out / left_entry["screenshot"]
        right_shot = args.out / right_entry["screenshot"]
        entry["pixels"] = pixel_diff(left_shot, right_shot)
        entry["layer_diff"] = layer_diff(left_entry["layers"],
                                         right_entry["layers"])
        entry["data_match"] = left_entry["data"] == right_entry["data"]
        differing = (entry["pixels"]["size_mismatch"] or
                     entry["pixels"]["differing_pixels"] > 0)
        entry["status"] = "match" if not differing and entry["data_match"] \
            and not entry["layer_diff"]["only_left"] \
            and not entry["layer_diff"]["only_right"] \
            and not entry["layer_diff"]["changed"] else "differ"
        if entry["status"] != "match":
            report["matched"] = False
        report["checkpoints"].append(entry)
        pixels = entry["pixels"]
        print(f"{entry['checkpoint']}: {entry['status']} "
              f"pixels: mean={pixels.get('mean_abs')} "
              f"max={pixels.get('max_abs')} "
              f"diff={pixels.get('differing_pixels')} "
              f"({pixels.get('differing_ratio')}) "
              f"box={pixels.get('bounding_box')} "
              f"layers: +{len(entry['layer_diff']['only_right'])} "
              f"-{len(entry['layer_diff']['only_left'])} "
              f"~{len(entry['layer_diff']['changed'])} "
              f"data:{'match' if entry['data_match'] else 'differ'}")

    (args.out / "compare-report.json").write_text(
        json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"report: {args.out / 'compare-report.json'}")
    if not report["matched"]:
        return 2 if unreachable else 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
