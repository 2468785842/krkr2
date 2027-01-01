"""用两份同族字体验证切走再切回时，FreeType 能观察到同路径文件替换。"""

import argparse
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "core"))
from console_io import ensure_utf8_console  # noqa: E402
from krkr2_headless import HeadlessClient  # noqa: E402


def main():
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--regular", type=Path, required=True)
    parser.add_argument("--bold", type=Path, required=True)
    parser.add_argument("--family", required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    args = parser.parse_args()
    args.output_dir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output_dir) as tmp:
        game = Path(tmp).resolve()
        font = game / "probe.ttf"
        # 补齐到同一大小，显式设置时间，不依赖文件系统时间粒度或 sleep。
        size = max(args.regular.stat().st_size, args.bold.stat().st_size)

        def copy_font(source, target, timestamp):
            shutil.copyfile(source, target)
            with target.open("ab") as stream:
                stream.truncate(size)
            os.utime(target, (timestamp, timestamp))

        copy_font(args.regular, font, 1700000000)
        (game / "startup.tjs").write_text(
            'Plugins.link("addFont.dll");\n'
            'global.win = new Window();\n'
            'global.probeFont = new Font();\n'
            'probeFont.height = 60;\n', encoding="utf-8-sig")
        with HeadlessClient(args.engine, game, stderr_path=args.output_dir / "engine.log") as client:
            def register():
                if int(client.evaluate('System.addFont("probe.ttf")')) <= 0:
                    raise AssertionError("addFont failed")

            def width(family):
                # 前导逗号让光栅器直接解析字体，不依赖启动时枚举的字体列表。
                client.evaluate("probeFont.face = " + json.dumps("," + family))
                return int(client.evaluate('probeFont.getTextWidth("iiiiiiii")'))

            register()
            before = width(args.family)
            width("MissingProbeFont")
            copy_font(args.bold, font, 1700000010)
            reopened = width(args.family)
            width("MissingProbeFont")
            register()
            expected = width(args.family)
            print(f"before={before}, reopened={reopened}, registered={expected}")
            if before == expected:
                raise AssertionError("fixture must produce distinct glyph widths")
            if reopened != expected:
                raise AssertionError("reopening the font returned the old image")

            # 文件名、大小和修改时间都相同，原子替换也应读取新文件。
            width("MissingProbeFont")
            replacement = game / "replacement.ttf"
            copy_font(args.regular, replacement, 1700000010)
            replacement.replace(font)
            if width(args.family) != before:
                raise AssertionError("atomic replacement returned the old image")


if __name__ == "__main__":
    main()
