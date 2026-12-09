"""iTVPBaseBitmap::FillColor 在不透明图层上的 opa 语义回归。

背景：opa<255 时 FillColor 走 ConstColorAlphaBlend（软件实现
const_alpha_fill_blend_functor：逐通道 (d*(255-opa) + c*opa) >> 8，目标 alpha 不变）。
历史实现漏了 SetParameterOpa，两个后端都读到未初始化的 opacity，结果是
"opa=160 与 opa=1 输出完全相同"，既错也不可复现。

fixtures/fillcolor-opa 把同一常量色按 opa=255/160/1 画到同一张不透明图层的三条竖带上，
本脚本跑两次引擎并断言：
  1. 同一次运行里，opa<255 的两条带与 opa=255 那条带（精确写色）都不同；
  2. 每条带的像素等于上面的整数公式（逐通道 <= 1 的容差给 GPU 侧的舍入）；
  3. 两次运行逐字节一致（可复现）。

用法：
    python3 tools/game-smoke/repros/fillcolor_opa_repro.py --engine <krkr2>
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


FIXTURE = _HERE / "fixtures" / "fillcolor-opa"
WIDTH = 240
HEIGHT = 80
BAND = 60
# 区域 0 是对照组（重铺背景色），后面三块依次是 OPAS 里的 opa。
INK = (0xFF, 0xFF, 0xFF)
OPAS = (255, 160, 1)
WINDOW_FRAMES = 30
TOLERANCE = 1


def expected(background, band_index):
    """软件公式：(d*(255-opa) + c*opa) >> 8；opa==255 走 FillColor，精确写色。"""
    opa = OPAS[band_index]
    if opa == 255:
        return INK
    return tuple((d * (255 - opa) + c * opa) >> 8
                 for d, c in zip(background, INK))


def read_bands(image):
    width, height, step, pixels = pixel_diff.decode(image)

    def pixel(x, y):
        index = (y * width + x) * step
        return tuple(pixels[index:index + step])

    control = pixel(BAND // 2, height // 2)
    bands = []
    for index in range(len(OPAS)):
        centre = (index + 1) * BAND + BAND // 2
        bands.append({
            "opa": OPAS[index],
            "top": pixel(centre, 1),
            "middle": pixel(centre, height // 2),
            "bottom": pixel(centre, height - 2),
        })
    return control, bands


def close(observed, wanted):
    return all(abs(o - w) <= TOLERANCE for o, w in zip(observed[:3], wanted))


def check(background, bands, run_label):
    failures = []
    for index, band in enumerate(bands):
        wanted = expected(background, index)
        for spot in ("top", "middle", "bottom"):
            if not close(band[spot], wanted):
                failures.append(
                    f"{run_label} opa={band['opa']} 的 {spot} 像素 {band[spot]} "
                    f"与期望 {wanted} 不符")
        if band["top"] != band["middle"] or band["middle"] != band["bottom"]:
            failures.append(
                f"{run_label} opa={band['opa']} 的三处采样不一致，填充不均")
    if bands[0]["middle"] == bands[1]["middle"]:
        failures.append(f"{run_label} opa=255 与 opa=160 输出相同，opa 没起作用")
    if bands[1]["middle"] == bands[2]["middle"]:
        failures.append(f"{run_label} opa=160 与 opa=1 输出相同，opa 没起作用")
    if bands[0]["middle"] == bands[2]["middle"]:
        failures.append(f"{run_label} opa=255 与 opa=1 输出相同，opa 没起作用")
    return failures


def run_once(engine, output, label, renderer):
    game = output / label
    shutil.copytree(FIXTURE, game, dirs_exist_ok=True)
    command = [str(engine), "--game", str(game), "--headless",
               f"--frames={WINDOW_FRAMES}"]
    if renderer:
        command.append(f"--set=renderer={renderer}")
    try:
        result = subprocess.run(command, capture_output=True, text=True,
                                timeout=180)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise RuntimeError(f"{label} 引擎没跑完：{error}") from error
    image = game / "savedata" / "fillcolor-opa.bmp"
    if not image.is_file():
        tail = "\n".join((result.stdout + result.stderr).splitlines()[-8:])
        raise RuntimeError(f"{label} 没有产出截图，引擎输出：\n{tail}")
    return image


def main(argv=None):
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--engine", required=True, help="krkr2 可执行文件")
    parser.add_argument("--renderer", default=None,
                        help="可选：software / hardware（默认用引擎默认值）")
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
        first = run_once(engine, output, "run1", args.renderer)
        second = run_once(engine, output, "run2", args.renderer)
    except RuntimeError as error:
        print(f"错误：{error}", file=sys.stderr)
        return 2

    failures = []
    background_first, bands_first = read_bands(first)
    background_second, bands_second = read_bands(second)
    failures += check(background_first, bands_first, "run1")
    failures += check(background_second, bands_second, "run2")
    if first.read_bytes() != second.read_bytes():
        failures.append("两次运行的同名图层图像不一致（结果不可复现）")

    if failures:
        for failure in failures:
            print(f"未通过：{failure}")
        print(f"截图：{first} / {second}")
        if temporary and not args.keep:
            temporary.cleanup()
        return 1
    print("通过：opa=255/160/1 三带取值符合整数公式，且两次运行逐字节一致")
    for band, want in zip(bands_first,
                          [expected(background_first, i) for i in range(len(OPAS))]):
        print(f"  opa={band['opa']:>3} 实测 {band['middle'][:3]} 期望 {want}")
    if temporary and not args.keep:
        temporary.cleanup()
    return 0


if __name__ == "__main__":
    sys.exit(main())
