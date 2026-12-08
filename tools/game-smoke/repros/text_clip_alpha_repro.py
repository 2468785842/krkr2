"""alpha 图层（InternalBlendText 快速路径）左裁剪列偏移的合成帧取证。

t15 用"图层图像"直接验证了不透明图层的左裁剪列偏移，但 alpha 图层读不到墨迹
（saveLayerImage 会把透明区拍平成白色），而生产主路径恰恰是 alpha 消息层 +
硬件后端的快速路径（ltAlpha + opa>0 → 先转 additive alpha 再 AlphaBlend_a）。
同一个源指针缺陷也在那一行，所以这里改用**合成后的引擎帧**取证。

夹具 fixtures/text-clip-alpha：不透明底图上挂一个 ltAlpha 图层，同一 pen 画两行
同样的 48px 文本——参考行不裁剪，裁剪行先 setClip(CLIP_LEFT,…) 再画。

断言：
  1. 这条 alpha 图层的文字路径确实被引擎跑到、而且硬件侧真的接管了它：
     stderr 里要出现 `[gpu] 接管 ApplyColorMap_d/_a` 之类的文字算子接管行，
     或出现 `[text] fast-path glyphs=…`（InternalBlendText 快速分支的命中计数，
     随 KRKR2_GPU_STATS 输出；当前树里该分支不可达，见脚本末尾的说明）。
  2. 两行都有墨迹，且参考行墨迹跨越 CLIP_LEFT（否则这个用例没有真的裁剪）。
  3. 裁剪行墨迹从 CLIP_LEFT 开始。
  4. x >= CLIP_LEFT 的所有行像素与参考行完全相等。

用法：
    python3 tools/game-smoke/repros/text_clip_alpha_repro.py --engine <krkr2>
退出码：0 通过、1 有差异、2 用法或运行失败。
"""

import argparse
import os
import shutil
import sys
import tempfile
from pathlib import Path

_HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(_HERE.parent / "core"))
import pixel_diff  # noqa: E402
from krkr2_headless import HeadlessClient, HeadlessError  # noqa: E402

FIXTURE = _HERE / "fixtures" / "text-clip-alpha"
REF_Y = 24
CLIP_Y = 144
CLIP_LEFT = 70
STEP_FRAMES = 30
ROW_SPAN = 60  # 48px 字形 + 余量


def ink_bbox(get, background, y0, y1, width):
    points = [(x, y) for y in range(y0, y1) for x in range(width)
              if get(x, y) != background]
    if not points:
        return None
    xs = [p[0] for p in points]
    ys = [p[1] for p in points]
    return min(xs), min(ys), max(xs), max(ys)


TEXT_TAKEOVERS = ("ApplyColorMap_d", "ApplyColorMap_a", "ApplyColorMap",
                  "RemoveOpacity", "AlphaBlend_a")


def text_branch(stderr_lines):
    """说明这次跑的是哪一支：快速路径命中计数，或硬件侧接管了哪个文字算子。"""
    for line in stderr_lines:
        if "[text] fast-path" in line:
            return line.strip()
    # 方法名后面可能紧跟全角括号（t12 的接管行是
    # "[gpu] 接管 ApplyColorMap_d（8bit 覆盖率查表合成）"），所以按前缀匹配，
    # 不能用 split() 取第一个词。
    for line in stderr_lines:
        for name in TEXT_TAKEOVERS:
            if "[gpu] 接管 " + name in line:
                return line.strip()
    return None


def check(image, stderr_lines):
    width, height, step, pixels = pixel_diff.decode(image)

    def get(x, y):
        index = (y * width + x) * step
        return tuple(pixels[index:index + 3])

    background = get(0, 0)
    reference = ink_bbox(get, background, 0, CLIP_Y - 4, width)
    clipped = ink_bbox(get, background, CLIP_Y - 4, height, width)
    failures = []
    branch = text_branch(stderr_lines)
    if branch is None:
        failures.append(
            "stderr 既没有 [text] fast-path 行，也没有文字算子接管行："
            "无法证明这次真的跑了 alpha 图层的文字合成")
    if reference is None:
        failures.append("参考行没有墨迹：合成帧里看不到 alpha 图层的文字")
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
                f"说明 alpha 图层的文字合成丢了左裁剪列偏移")
    return failures


def run(engine, output, args):
    game = output / "game"
    shutil.copytree(FIXTURE, game, dirs_exist_ok=True)
    stderr_path = output / "engine.err"
    saved = os.environ.get("KRKR2_GPU_STATS")
    os.environ["KRKR2_GPU_STATS"] = "1"
    try:
        with HeadlessClient(str(engine), str(game), seed=0,
                            engine_args=["--headless",
                                         "--set=renderer=hardware"],
                            stderr_path=str(stderr_path)) as client:
            client.step(STEP_FRAMES)
            image = output / "composite.bmp"
            client.screenshot(str(image))
    finally:
        if saved is None:
            os.environ.pop("KRKR2_GPU_STATS", None)
        else:
            os.environ["KRKR2_GPU_STATS"] = saved
    lines = []
    try:
        lines = stderr_path.read_text(errors="replace").splitlines()
    except OSError:
        pass
    return image, lines


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--engine", required=True, help="krkr2 可执行文件")
    parser.add_argument("--output-dir", default=None, help="落地目录")
    parser.add_argument("--keep", action="store_true", help="保留落地目录")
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
    try:
        image, lines = run(engine, output, args)
    except HeadlessError as error:
        print(f"错误：引擎交互失败：{error}", file=sys.stderr)
        return 2
    except OSError as error:
        print(f"错误：引擎没能启动：{error}", file=sys.stderr)
        return 2

    branch = text_branch(lines)
    failures = check(image, lines)
    if failures:
        for failure in failures:
            print(f"未通过：{failure}")
        print(f"合成帧：{image}")
        if temporary and not args.keep:
            temporary.cleanup()
        return 1
    print(f"通过：alpha 图层文字路径命中（{branch}），"
          f"CLIP_LEFT={CLIP_LEFT} 右侧与参考行逐像素一致（0 差）")
    if temporary and not args.keep:
        temporary.cleanup()
    return 0


if __name__ == "__main__":
    sys.exit(main())
