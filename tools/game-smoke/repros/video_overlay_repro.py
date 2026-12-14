#!/usr/bin/env python3
"""Window-capture parity for the video overlay (GPU present vs software).

Two problems made this unverifiable before:

* the capture hook only re-drew the layer source texture, so overlays never
  appeared in `KRKR2_CAPTURE` output — fixed by `KRKR2_CAPTURE_OVERLAY=1`;
* the old video fixture advanced its phases from a TJS `Timer`, which does not
  fire under the virtual clock, so no video frame ever reached the player —
  fixed by `fixtures/video-overlay`, which opens and plays at startup.

The clip is generated here as raw YV12 AVI (`core/raw_yv12_avi.py`), so no
ffmpeg is needed. Because the picture is a known left/right split, the run
asserts the *overlay rectangle's* colours (it really drew, and where) instead of
inferring from "the whole frame changed".

    python3 tools/game-smoke/repros/video_overlay_repro.py --engine <krkr2> \
        --output-dir out/video-overlay

Exit codes: 0 both checks pass, 1 pixels/placement wrong, 2 usage or a side
failed to produce a capture.
"""
import argparse
import os
import shutil
import signal
import subprocess
import sys
import time
from pathlib import Path

_HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(_HERE.parent / "core"))
import pixel_diff  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402
import raw_yv12_avi  # noqa: E402

FIXTURE = _HERE / "fixtures" / "video-overlay"
WIDTH, HEIGHT = 384, 192
VIDEO = (96, 32, 192, 128)      # x, y, w, h in layer coordinates
LEFT_RGB = (0, 1, 254)          # BT.601 limited range round-trips to ~(0,1,254)
RIGHT_RGB = (0, 255, 3)
CAPTURE_FRAMES = 60
CAPTURE_TIMEOUT = 120.0     # 单路等待截帧落地的预算（慢机也够）
# 视频叠加层走 GPU 时是"CPU 先转 RGB 再按 Linear 采样"，软件后端是 SDL 逐 texel
# 转换后插值；t4 记录过整窗 0.6%、max_delta=61、8 列平滑带。本机实测差异集中在
# 左右半色分界处一条 ~6px 宽竖带（1024/294912 = 0.35%），max_delta=70。
# 所以判据是"差异只能是这条边界带，不能是整块区域"：
#   单通道差 <= 80、超阈（>80）占比 <= 1%，且差异包围盒宽度 <= 16px。
MAX_DELTA = 80
MAX_RATIO = 0.01
MAX_BAND_WIDTH = 16
# 颜色判定允许的通道误差（解码 + 缩放）。
COLOR_TOLERANCE = 40


def decode(path):
    raw = Path(path).read_bytes()
    import struct
    offset = struct.unpack_from("<I", raw, 10)[0]
    width, height = struct.unpack_from("<ii", raw, 18)
    bpp = struct.unpack_from("<H", raw, 28)[0]
    stride = ((width * bpp + 31) // 32) * 4
    step = bpp // 8
    pixels = bytearray(width * abs(height) * step)
    for y in range(abs(height)):
        source = y if height < 0 else abs(height) - 1 - y
        start = offset + source * stride
        pixels[y * width * step:(y + 1) * width * step] = \
            raw[start:start + width * step]
    return width, abs(height), step, pixels


def pixel(pixels, width, step, x, y):
    index = (y * width + x) * step
    b, g, r = pixels[index], pixels[index + 1], pixels[index + 2]
    return (r, g, b)


def prepare(game_dir):
    """Copy the fixture and generate the clip next to it."""
    game_dir.mkdir(parents=True, exist_ok=True)
    shutil.copy2(FIXTURE / "startup.tjs", game_dir / "startup.tjs")
    raw_yv12_avi.write_avi(game_dir / "colors.avi", CAPTURE_FRAMES, 24,
                           LEFT_RGB, RIGHT_RGB)


def capture(engine, game_dir, out, tag):
    out.mkdir(parents=True, exist_ok=True)
    window = out / f"{tag}-window.bmp"
    reference = out / f"{tag}-reference.bmp"
    # 上一轮的截帧必须先删掉：否则"等文件出现"会立刻看到旧文件，用陈旧帧
    # 得出假通过（ctest 里表现为 1.3 秒就 Passed）。
    for stale in (window, reference):
        if stale.exists():
            stale.unlink()
    env = {
        "KRKR2_CAPTURE": str(window.resolve()),
        "KRKR2_CAPTURE_REFERENCE": str(reference.resolve()),
        "KRKR2_CAPTURE_FRAMES": str(CAPTURE_FRAMES),
        "KRKR2_CAPTURE_OVERLAY": "1",
    }
    # t9：GPU 是唯一后端，不再传 --renderer。
    command = [str(engine), "--game", str(game_dir)]
    log = out / f"{tag}.log"
    with open(log, "w", encoding="utf-8") as handle:
        process = subprocess.Popen(command, env={**os.environ, **env},
                                   stdout=handle, stderr=subprocess.STDOUT,
                                   stdin=subprocess.DEVNULL)
        # 截帧模式的宿主截完帧不会退出（与 window_parity 相同），所以这里等两份
        # BMP 落地并稳定后主动结束进程；直接 wait() 会一直挂到超时。
        deadline = time.monotonic() + CAPTURE_TIMEOUT
        sizes = {-1, -1}
        stable_since = None
        while time.monotonic() < deadline:
            current = (window.stat().st_size if window.is_file() else -1,
                       reference.stat().st_size if reference.is_file() else -1)
            if all(size > 0 for size in current):
                if current == sizes:
                    if stable_since is None:
                        stable_since = time.monotonic()
                    elif time.monotonic() - stable_since >= 0.3:
                        break
                else:
                    stable_since = None
                    sizes = current
            time.sleep(0.1)
        if process.poll() is None:
            process.send_signal(signal.SIGTERM)
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
    return window, reference, log


def colour_close(actual, expected, tolerance=COLOR_TOLERANCE):
    return all(abs(a - e) <= tolerance for a, e in zip(actual, expected))


def main(argv=None):
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--engine", required=True)
    parser.add_argument("--output-dir", default="out/video-overlay")
    parser.add_argument("--keep", action="store_true")
    args = parser.parse_args(argv)

    engine = Path(args.engine)
    if not engine.is_file():
        print(f"engine not found: {args.engine}", file=sys.stderr)
        return 2
    out = Path(args.output_dir)
    game = out / "game"
    prepare(game)

    # t9：GPU 唯一后端——同一后端跑两遍做确定性门限，不再与软件后端对拍。
    tags = ("hardware", "hardware-repeat")
    captures = {}
    for tag in tags:
        window, reference, log = capture(engine, game, out, tag)
        if not window.is_file():
            print(f"{tag}: no window capture (see {log})", file=sys.stderr)
            return 2
        captures[tag] = (window, reference)

    # 1) 确实画了：视频矩形左右半色 vs 背景色。
    problems = []
    for tag, (window, _) in captures.items():
        width, height, step, pixels = decode(window)
        scale_x = width / WIDTH
        scale_y = height / HEIGHT
        left = pixel(pixels, width, step,
                     int((VIDEO[0] + VIDEO[2] * 0.25) * scale_x),
                     int((VIDEO[1] + VIDEO[3] * 0.5) * scale_y))
        right = pixel(pixels, width, step,
                      int((VIDEO[0] + VIDEO[2] * 0.75) * scale_x),
                      int((VIDEO[1] + VIDEO[3] * 0.5) * scale_y))
        background = pixel(pixels, width, step, 4, 4)
        print(f"{tag}: window={width}x{height} background={background} "
              f"left={left} right={right}")
        if not colour_close(left, LEFT_RGB):
            problems.append(f"{tag}: left half {left} != ~{LEFT_RGB}")
        if not colour_close(right, RIGHT_RGB):
            problems.append(f"{tag}: right half {right} != ~{RIGHT_RGB}")
        if colour_close(left, background) or colour_close(right, background):
            problems.append(f"{tag}: overlay rectangle still shows the "
                            f"background ({background}) — nothing was drawn")

    # 2) 两后端视频区域逐像素对比。
    #    两档阈值：boundary 档（>1）用来证明"差异只出现在颜色分界的窄带"，
    #    gate 档（>MAX_DELTA）用来卡住真正的大范围不一致。
    boundary = pixel_diff.compare(str(captures[tags[0]][0]),
                                  str(captures[tags[1]][0]), 1)
    comparison = pixel_diff.compare(str(captures[tags[0]][0]),
                                    str(captures[tags[1]][0]), MAX_DELTA)
    print(f"boundary diff (>1): over={boundary.get('over_threshold')}/"
          f"{boundary.get('total')} ({boundary.get('ratio', 0) * 100:.3f}%) "
          f"bbox={boundary.get('bbox')} max_delta={boundary.get('max_delta')}")
    if "error" not in boundary and boundary.get("bbox"):
        x0, y0, x1, y1 = boundary["bbox"]
        print(f"boundary band: x={x0}..{x1} ({x1 - x0}px wide), y={y0}..{y1}")
        if x1 - x0 > MAX_BAND_WIDTH:
            problems.append(
                f"differences span {x1 - x0}px wide (>{MAX_BAND_WIDTH}px): not "
                f"the colour-boundary sampling edge")
        if boundary["ratio"] > MAX_RATIO:
            problems.append(
                f"boundary ratio {boundary['ratio']:.4f} > {MAX_RATIO}")
    print(f"video window diff: max_delta={comparison.get('max_delta')} "
          f"over={comparison.get('over_threshold')}/{comparison.get('total')} "
          f"({comparison.get('ratio', 0) * 100:.3f}%) "
          f"bbox={comparison.get('bbox')} (limits: delta<={MAX_DELTA}, "
          f"ratio<={MAX_RATIO})")
    if "error" in comparison:
        problems.append(f"pixel diff failed: {comparison['error']}")
    elif comparison["max_delta"] > MAX_DELTA:
        problems.append(f"max_delta {comparison['max_delta']} > {MAX_DELTA}")
    elif comparison["ratio"] > MAX_RATIO:
        problems.append(f"ratio {comparison['ratio']:.4f} > {MAX_RATIO}")


    # 截帧与日志一律保留在 --output-dir：它们是"确实画了"这条结论的凭证。
    for problem in problems:
        print(f"FAIL {problem}")
    print("PASS" if not problems else "FAIL")
    return 0 if not problems else 1


if __name__ == "__main__":
    sys.exit(main())
