#!/usr/bin/env python3
"""Compare two engines frame by frame through the headless control channel.

Built for the TJS2 versus Ciallang question: run the same command sequence
against both binaries, settle each step, and stop at the first frame whose
content hash differs. The report includes each side's layer geometry and
dialogue text so the first divergence points at a location, not just a frame.

    headless_diff.py --left out/macos/tjs2-current/bin/krkr2 \\
                     --right out/macos/ciallang/bin/krkr2 \\
                     --game out/game-smoke/run-01 --frames 300

Exits 0 when every compared frame matches, 1 on the first divergence, 2 when a
side fails to start.
"""

# Path bootstrap: imports from tests/smoke; this file lives in tools/trace.
import sys as _sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[2] / "tests" / "smoke"
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)
import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from krkr2_headless import HeadlessClient, HeadlessError  # noqa: E402
from private_copy import check_private_copy  # noqa: E402


def observed_snapshot(client):
    state = client.state(layers=True, text=True)
    layers = []
    for window in state.get("windows", []):
        stack = [(window.get("layers"), 0, 0)]
        while stack:
            node, ox, oy = stack.pop()
            if not node:
                continue
            left = ox + node.get("left", 0)
            top = oy + node.get("top", 0)
            layers.append({
                "name": node.get("name", ""),
                "x": left, "y": top,
                "w": node.get("width"), "h": node.get("height"),
                "visible": node.get("visible"),
                "opacity": node.get("opacity"),
            })
            for child in node.get("children", ()):
                stack.append((child, left, top))
    return {"frame": state.get("frame"), "text": state.get("text"),
            "layers": layers}


def describe_difference(left, right):
    lines = []
    left_text = left.get("text") or {}
    right_text = right.get("text") or {}
    for key in ("storage", "line", "text"):
        if left_text.get(key) != right_text.get(key):
            lines.append(f"  text[{key}]: left={left_text.get(key)!r} "
                         f"right={right_text.get(key)!r}")
    left_names = {(layer["name"], layer["x"], layer["y"], layer["w"],
                   layer["h"]) for layer in left["layers"]}
    right_names = {(layer["name"], layer["x"], layer["y"], layer["w"],
                    layer["h"]) for layer in right["layers"]}
    for missing in sorted(left_names - right_names)[:8]:
        lines.append(f"  only left: {missing}")
    for extra in sorted(right_names - left_names)[:8]:
        lines.append(f"  only right: {extra}")
    if not lines:
        same = [layer for layer in left["layers"]
                if (layer["name"], layer["x"], layer["y"]) in
                {(o["name"], o["x"], o["y"]) for o in right["layers"]}]
        for layer in same[:8]:
            peer = next(o for o in right["layers"]
                        if (o["name"], o["x"], o["y"]) ==
                        (layer["name"], layer["x"], layer["y"]))
            if peer != layer:
                lines.append(f"  layer {layer['name']!r}: left={layer} "
                             f"right={peer}")
    return lines or ["  geometry and text match; the difference is in pixels"]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--left", type=Path, required=True)
    parser.add_argument("--right", type=Path, required=True)
    parser.add_argument("--game", type=Path, required=True)
    parser.add_argument("--script", type=Path,
                        help="Recording JSON; defaults to one frame per step")
    parser.add_argument("--frames", type=int, default=120,
                        help="Steps when no script is given")
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--right-game", type=Path,
                        help="Separate game copy for the right engine")
    parser.add_argument("--left-arg", action="append", default=[],
                        help="Extra launch option for the left engine (repeatable)")
    parser.add_argument("--right-arg", action="append", default=[],
                        help="Extra launch option for the right engine (repeatable)")
    parser.add_argument("--left-seed", type=int,
                        help="Override the left seed (defaults to --seed)")
    parser.add_argument("--right-seed", type=int,
                        help="Override the right seed (defaults to --seed)")
    parser.add_argument("--allow-original-game", action="store_true",
                        help="允许对原始安装运行（会写入 savedata）")
    parser.add_argument("--no-stable", action="store_true",
                        help="Compare without settling each step")
    args = parser.parse_args()

    for side in (args.left, args.right):
        if not side.is_file():
            print(f"missing engine: {side}", file=sys.stderr)
            return 2
    for game in (args.game, args.right_game or args.game):
        problem = check_private_copy(game, args.allow_original_game)
        if problem:
            print(f"refused: {problem}")
            return 2

    if args.script:
        payload = json.loads(args.script.read_text(encoding="utf-8"))
        commands = [(step["method"], step.get("params") or {})
                    for step in payload["steps"]]
    else:
        commands = [("step", {"frames": 1})] * args.frames

    stable = not args.no_stable
    left_seed = args.seed if args.left_seed is None else args.left_seed
    right_seed = args.seed if args.right_seed is None else args.right_seed
    right_game = args.right_game or args.game
    try:
        left = HeadlessClient(args.left, args.game, seed=left_seed,
                              engine_args=args.left_arg)
    except OSError as error:
        print(f"cannot start left engine: {error}", file=sys.stderr)
        return 2
    try:
        right = HeadlessClient(args.right, right_game, seed=right_seed,
                               engine_args=args.right_arg)
    except OSError as error:
        left.close()
        print(f"cannot start right engine: {error}", file=sys.stderr)
        return 2

    code = 0
    try:
        left_window = left.state(layers=False)["windows"][0]
        right_window = right.state(layers=False)["windows"][0]
        if (left_window.get("width"), left_window.get("height")) != (
                right_window.get("width"), right_window.get("height")):
            print("window size differs before stepping: "
                  f"left={left_window.get('width')}x{left_window.get('height')} "
                  f"right={right_window.get('width')}x"
                  f"{right_window.get('height')}", file=sys.stderr)

        for index, (method, params) in enumerate(commands):
            try:
                left.call(method, **params)
                right.call(method, **params)
            except HeadlessError as error:
                print(f"step {index} ({method}) failed: {error}",
                      file=sys.stderr)
                code = 2
                break
            if stable:
                left.wait_stable()
                right.wait_stable()
            left_frame = left.frame()
            right_frame = right.frame()
            if left_frame["hash"] != right_frame["hash"]:
                print(f"DIVERGED at step {index} ({method} {params})")
                print(f"  left  hash={left_frame['hash']} "
                      f"serial={left_frame['serial']}")
                print(f"  right hash={right_frame['hash']} "
                      f"serial={right_frame['serial']}")
                for line in describe_difference(observed_snapshot(left),
                                                observed_snapshot(right)):
                    print(line)
                code = 1
                break
        else:
            print(f"identical across {len(commands)} steps "
                  f"(frame hash {left.frame()['hash']})")
    finally:
        left.quit()
        right.quit()
        left.close()
        right.close()
    return code


if __name__ == "__main__":
    sys.exit(main())
