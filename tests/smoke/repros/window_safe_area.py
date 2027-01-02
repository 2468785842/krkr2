#!/usr/bin/env python3
"""核对安全区场景切换画幅后的源帧尺寸、边框与点击反馈。设备 Insets 需另行验收。"""
import argparse
from pathlib import Path
import shutil
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "core"))
from console_io import ensure_utf8_console  # noqa: E402
from krkr2_headless import HeadlessClient  # noqa: E402
from pixel_diff import decode  # noqa: E402


def check_frame(client, folder, width, clicked):
    client.step(3)
    bmp = folder / "frame.bmp"
    client.screenshot(bmp, target="frame")
    w, h, stride, pixels = decode(bmp)
    if (w, h) != (width, 720):
        raise AssertionError(f"预期 {width}x720，实际源帧 {w}x{h}")

    def check(x, y, rgb):
        offset = (y * w + x) * stride
        actual = int.from_bytes(pixels[offset:offset + 3], "little")
        if actual != rgb:
            raise AssertionError(f"{w}x{h} ({x},{y}) 预期 {rgb:06x}，实际 {actual:06x}")

    for x in (0, w - 1):
        for y in (0, h - 1):
            check(x, y, 0xffffff)
    for x in (64, w - 64):
        for y in (64, h - 64):
            check(x, y, 0x30c791 if clicked else 0xf07146)
    check(w // 2, h // 2, 0x4079db)
    check(w - 160, 64, 0x182439)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, default=Path("out/window-safe-area"))
    args = parser.parse_args()
    args.output_dir.mkdir(parents=True, exist_ok=True)
    folder = Path(tempfile.mkdtemp(dir=args.output_dir.resolve()))
    shutil.copyfile(HERE / "fixtures/window-safe-area/startup.tjs", folder / "startup.tjs")
    with HeadlessClient(args.engine.resolve(), folder, seed=7,
                        stderr_path=folder / "engine.log") as client:
        for width in (1280, 960):
            check_frame(client, folder, width, False)
            for x in (64, width - 64):
                for y in (64, 656):
                    client.click(x, y)
                    client.step()
            check_frame(client, folder, width, True)
            client.click(width // 2, 360)
        check_frame(client, folder, 1280, False)


if __name__ == "__main__":
    ensure_utf8_console()
    main()
