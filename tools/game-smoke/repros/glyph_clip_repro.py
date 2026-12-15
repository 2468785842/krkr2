"""左裁剪字形的列偏移回归：把"同一字形未裁剪"和"被左边界裁剪"画进同一帧再逐列比。

fixtures/text-clip/startup.tjs 在一张不透明图层上画两行同样的文本：
    参考行 y=REF_Y，不裁剪；
    裁剪行 y=CLIP_Y，先把图层裁剪成 x>=CLIP_LEFT 再画。
裁剪行可见的部分是"裁剪边界右侧"的那些列，与参考行同一绝对列位置，所以修复后
逐像素相等。历史上 InternalBlendText 取源行指针漏了 srect.left，左裁剪的字形会
整块错位（右裁剪不受影响），跨后端对拍也看不出来——两个后端读的是同一份字节。

断言：
  1. 参考行确实有墨迹，且墨迹跨越 CLIP_LEFT（否则这个用例没有真的裁剪）。
  2. 裁剪行的墨迹从 CLIP_LEFT 开始（裁剪生效）。
  3. x >= CLIP_LEFT 的所有行像素与参考行完全相等（逐列 0 差）。

用法：
    python3 tools/game-smoke/repros/glyph_clip_repro.py --engine <krkr2>
退出码：0 通过、1 有差异、2 用法或运行失败。
"""

import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

_HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(_HERE.parent / "core"))
import pixel_diff  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402


FIXTURE = _HERE / "fixtures" / "text-clip"
PEN_X = 52
REF_Y = 24
CLIP_Y = 144
CLIP_LEFT = 70
WINDOW_FRAMES = 30
ROW_SPAN = 60  # 两行各自向下检查的高度（48px 字形足够）


def ink_bbox(get, background, y0, y1, width):
    points = [(x, y) for y in range(y0, y1) for x in range(width)
              if get(x, y) != background]
    if not points:
        return None
    xs = [p[0] for p in points]
    ys = [p[1] for p in points]
    return min(xs), min(ys), max(xs), max(ys)


def check(image):
    width, height, step, pixels = pixel_diff.decode(image)

    def get(x, y):
        index = (y * width + x) * step
        return tuple(pixels[index:index + 3])

    background = get(0, 0)
    reference = ink_bbox(get, background, 0, CLIP_Y - 4, width)
    clipped = ink_bbox(get, background, CLIP_Y - 4, height, width)
    failures = []
    if reference is None:
        failures.append("参考行没有墨迹，字体或排版变了，用例失效")
    if clipped is None:
        failures.append("裁剪行没有墨迹，裁剪范围可能把字全裁掉了")
    if reference and reference[0] >= CLIP_LEFT:
        failures.append(
            f"参考行墨迹从 x={reference[0]} 开始，没有跨越 CLIP_LEFT={CLIP_LEFT}，"
            f"本用例没有真的裁剪")
    if clipped and clipped[0] != CLIP_LEFT:
        failures.append(
            f"裁剪行墨迹从 x={clipped[0]} 开始，与 CLIP_LEFT={CLIP_LEFT} 不符")
    if not failures:
        difference = 0
        first = None
        for x in range(CLIP_LEFT, width):
            for offset in range(ROW_SPAN):
                if get(x, CLIP_Y + offset) != get(x, REF_Y + offset):
                    difference += 1
                    if first is None:
                        first = (x, offset)
                    break
        if difference:
            failures.append(
                f"裁剪行与参考行有 {difference} 列不同（首个差异 {first}），"
                f"说明左裁剪丢了列偏移")
    return failures


def main(argv=None):
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--engine", required=True, help="krkr2 可执行文件")
    parser.add_argument("--output-dir", default=None,
                        help="落地目录（默认用临时目录）")
    parser.add_argument("--keep", action="store_true", help="保留落地目录与截帧")
    args = parser.parse_args(argv)

    engine = Path(args.engine)
    if not engine.is_file():
        print(f"错误：引擎不存在 {engine}", file=sys.stderr)
        return 2
    if not (FIXTURE / "startup.tjs").is_file():
        print(f"错误：夹具缺失 {FIXTURE}", file=sys.stderr)
        return 2

    temporary = None
    if args.output_dir:
        output = Path(args.output_dir)
        output.mkdir(parents=True, exist_ok=True)
    else:
        temporary = tempfile.TemporaryDirectory()
        output = Path(temporary.name)
    game = output / "game"
    shutil.copytree(FIXTURE, game, dirs_exist_ok=True)

    command = [str(engine), "--game", str(game), "--headless",
               f"--frames={WINDOW_FRAMES}"]
    try:
        result = subprocess.run(command, capture_output=True, text=True,
                                encoding="utf-8", errors="replace",
                                timeout=180)
    except (OSError, subprocess.TimeoutExpired) as error:
        print(f"错误：引擎没能跑完：{error}", file=sys.stderr)
        return 2
    image = game / "savedata" / "text-clip.bmp"
    if not image.is_file():
        tail = "\n".join((result.stdout + result.stderr).splitlines()[-8:])
        print(f"错误：夹具没有产出截图，引擎输出：\n{tail}", file=sys.stderr)
        return 2

    failures = check(image)
    if failures:
        for failure in failures:
            print(f"未通过：{failure}")
        print(f"截图：{image}")
        if temporary and not args.keep:
            temporary.cleanup()
        return 1
    print(f"通过：CLIP_LEFT={CLIP_LEFT} 右侧与参考行逐像素一致（0 差）")
    if temporary and not args.keep:
        temporary.cleanup()
    return 0


if __name__ == "__main__":
    sys.exit(main())
