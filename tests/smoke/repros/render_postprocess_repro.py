#!/usr/bin/env python3
"""Window-level checks for super resolution and overlay frame interpolation.

SR is verified only when the window content area is larger than the layer:
equal-size runs must stay pixel-identical to the default path, upscaled runs
must be deterministic and differ from the linear baseline.

FI uses a 1 fps, slightly varying clip so a capture around half a second lands
between two source frames. `blend` and `flow` must produce an intermediate
colour; a black/white clip verifies the scene-cut fallback keeps the current
frame instead of blending into grey.
"""
import argparse
import os
import signal
import struct
import subprocess
import sys
import time
from pathlib import Path

_HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(_HERE.parent / "core"))
sys.path.insert(0, str(_HERE))
import pixel_diff  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402
import raw_yv12_avi  # noqa: E402
import video_overlay_repro as video_repro  # noqa: E402

LAYER_W, LAYER_H = 384, 192
UPSCALE_W, UPSCALE_H = 768, 384
VIDEO = (96, 32, 192, 128)
FI_A = (80, 40, 40)
FI_B = (160, 40, 40)
CUT_A = (0, 0, 0)
CUT_B = (255, 255, 255)

SR_SCRIPT = """\
const W = {W};
const H = {H};
global.win = new Window();
win.caption = "KrKr2 render postprocess";
win.setSize(W, H);
win.visible = true;
global.root = new Layer(win, null);
root.setSize(W, H);
root.loadImages("checker.bmp");
root.type = ltOpaque;
root.visible = true;
"""

FI_SCRIPT = """\
const WIDTH = 384;
const HEIGHT = 192;
global.win = new Window();
win.caption = "KrKr2 video interpolation";
win.setSize(WIDTH, HEIGHT);
win.visible = true;
global.root = new Layer(win, null);
root.setSize(WIDTH, HEIGHT);
root.setImageSize(WIDTH, HEIGHT);
root.type = ltOpaque;
root.visible = true;
root.colorRect(0, 0, WIDTH, HEIGHT, 0x102030, 255);
global.movie = new VideoOverlay(win);
movie.setBounds(96, 32, 192, 128);
movie.open("fi.avi");
movie.visible = true;
movie.play();
"""


def prepare_sr_game(game_dir):
    game_dir.mkdir(parents=True, exist_ok=True)
    # Load the same test pattern in one upload instead of issuing 1,176
    # separate draw commands at startup on software Vulkan.
    with (game_dir / "checker.bmp").open("wb") as image:
        stride = (LAYER_W * 3 + 3) & ~3
        size = stride * LAYER_H
        image.write(struct.pack("<2sIHHI", b"BM", 54 + size, 0, 0, 54))
        image.write(struct.pack("<IiiHHIIiiII", 40, LAYER_W, LAYER_H,
                                1, 24, 0, size, 0, 0, 0, 0))
        colors = (0xE23A2A, 0x2450DC)
        for y in reversed(range(LAYER_H)):
            row = bytearray(stride)
            for x in range(LAYER_W):
                rgb = 0xFFFFFF if x % 16 == 0 else colors[(x // 8 + y // 8) % 2]
                row[3 * x:3 * x + 3] = rgb.to_bytes(3, "little")
            image.write(row)
    (game_dir / "startup.tjs").write_text(
        SR_SCRIPT.format(W=LAYER_W, H=LAYER_H), encoding="utf-8")


def prepare_fi_game(game_dir, colors_a, colors_b, fps=1):
    game_dir.mkdir(parents=True, exist_ok=True)
    (game_dir / "startup.tjs").write_text(FI_SCRIPT, encoding="utf-8")
    # Deliberately short: reaching demux EOF during shader compilation must
    # not hide the frames that are still waiting to be presented.
    pairs = [(colors_a, colors_a), (colors_b, colors_b)] * 4
    raw_yv12_avi.write_avi_pairs(game_dir / "fi.avi", pairs, fps=fps)


def capture(engine, game_dir, out, tag, args=(), env_extra=None):
    out.mkdir(parents=True, exist_ok=True)
    window = out / f"{tag}-window.bmp"
    if window.exists():
        window.unlink()
    env = {
        "KRKR2_CAPTURE": str(window.resolve()),
        "KRKR2_CAPTURE_FRAMES": "30",
        "KRKR2_CAPTURE_OVERLAY": "1",
    }
    if env_extra:
        env.update(env_extra)
    log = out / f"{tag}.log"
    command = [str(engine), "--game", str(game_dir), *args]
    failure = "capture timed out after 120s"
    with open(log, "w", encoding="utf-8") as handle:
        process = subprocess.Popen(
            command, env={**os.environ, **env}, stdout=handle,
            stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
        deadline = time.monotonic() + 120.0
        last_size = -1
        stable_since = None
        while time.monotonic() < deadline:
            size = window.stat().st_size if window.is_file() else -1
            if process.poll() is not None:
                if process.returncode == 0 and size > 0:
                    failure = None
                else:
                    failure = f"engine exited before capture (code {process.returncode})"
                break
            if size > 0:
                if size == last_size:
                    if stable_since is None:
                        stable_since = time.monotonic()
                    elif time.monotonic() - stable_since >= 0.3:
                        failure = None
                        break
                else:
                    stable_since = None
                    last_size = size
            time.sleep(0.1)
        if process.poll() is None:
            process.send_signal(signal.SIGTERM)
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
    if failure:
        tail = log.read_text(encoding="utf-8", errors="replace")[-4000:]
        raise RuntimeError(f"{tag}: {failure} (see {log})\n{tail}")
    return window, log


def load_pixels(path):
    width, height, step, pixels = video_repro.decode(path)
    return width, height, step, bytes(pixels)


def center_color(path):
    width, height, step, pixels = load_pixels(path)
    sx = width / LAYER_W
    sy = height / LAYER_H
    return video_repro.pixel(
        pixels, width, step,
        int((VIDEO[0] + VIDEO[2] * 0.5) * sx),
        int((VIDEO[1] + VIDEO[3] * 0.5) * sy))


def diff_summary(path_a, path_b):
    return pixel_diff.compare(str(path_a), str(path_b), 2)


def metrics_max(log, key, frame=None):
    import json
    best = 0
    for line in Path(log).read_text(encoding="utf-8", errors="replace").splitlines():
        if not line.startswith("[render-metrics] "):
            continue
        try:
            record = json.loads(line[len("[render-metrics] "):])
        except ValueError:
            continue
        if frame is not None and record.get("frame") != frame:
            continue
        best = max(best, int(record.get("present", {}).get(key, 0)))
    return best


def main(argv=None):
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--engine", required=True)
    parser.add_argument("--output-dir", default="out/render-postprocess")
    args = parser.parse_args(argv)
    engine = Path(args.engine)
    if not engine.is_file():
        print(f"engine not found: {args.engine}", file=sys.stderr)
        return 2
    out = Path(args.output_dir)
    out.mkdir(parents=True, exist_ok=True)
    problems = []

    sr_game = out / "sr-game"
    prepare_sr_game(sr_game)
    off_small, _ = capture(engine, sr_game, out, "sr-off-small")
    fsr_small, _ = capture(engine, sr_game, out, "sr-fsr-small",
                           ["--sr-mode=fsr1"])
    if load_pixels(off_small)[3] != load_pixels(fsr_small)[3]:
        problems.append("equal-size SR changed the captured pixels")

    up_env = {"KRKR2_CAPTURE_SIZE": f"{UPSCALE_W}x{UPSCALE_H}"}
    up_off, _ = capture(engine, sr_game, out, "sr-off-up", env_extra=up_env)
    up_fsr_a, sr_log = capture(
        engine, sr_game, out, "sr-fsr-up-a", ["--sr-mode=fsr1"],
        {**up_env, "KRKR2_RENDER_METRICS": "1"})
    up_fsr_b, _ = capture(engine, sr_game, out, "sr-fsr-up-b",
                          ["--sr-mode=fsr1"], up_env)
    up_lanczos, _ = capture(engine, sr_game, out, "sr-lanczos-up",
                            ["--sr-mode=lanczos"], up_env)

    width, height, _, _ = load_pixels(up_fsr_a)
    if (width, height) != (UPSCALE_W, UPSCALE_H):
        problems.append(f"upscaled capture is {width}x{height}, expected "
                        f"{UPSCALE_W}x{UPSCALE_H}")
    if load_pixels(up_fsr_a)[3] != load_pixels(up_fsr_b)[3]:
        problems.append("repeated FSR1 capture was not deterministic")
    fsr_diff = diff_summary(up_off, up_fsr_a)
    lanczos_diff = diff_summary(up_off, up_lanczos)
    if fsr_diff.get("over_threshold", 0) < 200:
        problems.append(f"FSR1 barely changed the upscaled capture: {fsr_diff}")
    if lanczos_diff.get("over_threshold", 0) < 200:
        problems.append(f"Lanczos barely changed the upscaled capture: "
                        f"{lanczos_diff}")
    if load_pixels(up_fsr_a)[3] == load_pixels(up_lanczos)[3]:
        problems.append("FSR1 and Lanczos produced identical output")
    if metrics_max(sr_log, "sr_passes") < 2:
        problems.append("render metrics did not record the SR passes")

    fi_game = out / "fi-game"
    prepare_fi_game(fi_game, FI_A, FI_B)
    fi_off, _ = capture(engine, fi_game, out, "fi-off")
    fi_blend, fi_log = capture(
        engine, fi_game, out, "fi-blend", ["--fi-mode=blend"],
        {"KRKR2_RENDER_METRICS": "1"})
    fi_flow, flow_log = capture(
        engine, fi_game, out, "fi-flow", ["--fi-mode=flow"],
        {"KRKR2_RENDER_METRICS": "1"})
    off_color = center_color(fi_off)
    blend_color = center_color(fi_blend)
    flow_color = center_color(fi_flow)
    print(f"fi colors: off={off_color} blend={blend_color} flow={flow_color}")
    if abs(off_color[0] - FI_A[0]) > 25:
        problems.append(f"off capture should show the first frame ~{FI_A}, "
                        f"got {off_color}")
    for name, color in (("blend", blend_color), ("flow", flow_color)):
        if not (FI_A[0] + 12 < color[0] < FI_B[0] - 12):
            problems.append(f"{name} did not produce an intermediate colour: "
                            f"{color}")
        # Both input frames share G/B. Sampling a motion field as the next
        # frame can still give a plausible red value while corrupting G/B.
        if any(abs(color[i] - FI_A[i]) > 5 for i in (1, 2)):
            problems.append(f"{name} changed constant colour channels: {color}")
    if metrics_max(fi_log, "fi_frames") == 0:
        problems.append("render metrics did not record interpolated frames")
    if metrics_max(flow_log, "fi_passes", frame=30) < 2:
        problems.append("the captured frame did not run both flow passes")

    cut_game = out / "fi-cut-game"
    prepare_fi_game(cut_game, CUT_A, CUT_B)
    fi_cut, _ = capture(engine, cut_game, out, "fi-cut-blend",
                        ["--fi-mode=blend"])
    cut_color = center_color(fi_cut)
    print(f"fi cut color: {cut_color}")
    if cut_color[0] > 50:
        problems.append(f"scene cut blended into grey: {cut_color}")

    # A two-second clip should be hidden after 200 virtual ticks (3.2 s).
    # Check it actually played first so a missing overlay cannot pass.
    drain_game = out / "fi-drain-game"
    prepare_fi_game(drain_game, FI_A, FI_B, fps=4)
    ended, end_log = capture(
        engine, drain_game, out, "fi-ended", ["--fi-mode=flow"],
        {"KRKR2_CAPTURE_FRAMES": "200", "KRKR2_RENDER_METRICS": "1"})
    if metrics_max(end_log, "fi_frames") == 0 or center_color(ended) != (16, 32, 48):
        problems.append("short overlay did not play and return to the background")

    for problem in problems:
        print(f"FAIL {problem}")
    print("PASS" if not problems else "FAIL")
    return 0 if not problems else 1


if __name__ == "__main__":
    sys.exit(main())
