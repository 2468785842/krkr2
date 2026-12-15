"""彩色字形（numcolor > 256，RGBA 源）在 GPU 上的合成回归。

`fixtures/colored-glyph` 在 ltAlpha / ltAddAlpha / ltOpaque 三种 DrawFace 的图层上
各画一个 2x2 的 RGBA 字形，并把图层落盘。本脚本跑一次无头引擎，然后：

  1. 逐像素核对三种路径的输出（公式照抄 tvpgl 的 TVPAlphaBlend_d /
     TVPAlphaBlend_a / TVPAlphaBlend_HDA + alpha_blend_func）；
  2. 引擎日志里必须有 `AlphaBlend_d`、`AlphaBlend_a`、`AlphaBlend` 的
     `[gpu] 接管` 行，且不能出现 `refusing CPU composition`。

字形原点含字体 ascent（DrawGlyph 把 `AscentOfsY` 加进 OriginY），所以脚本在图层
里按"2x2 四格都与期望一致"搜索实际落点，不写死坐标。

用法：
    python3 tools/game-smoke/repros/colored_glyph_repro.py --engine <krkr2>
退出码：0 通过、1 有差异、2 用法或运行失败。
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

_HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(_HERE.parent / "core"))
import pixel_diff  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402


FIXTURE = _HERE / "fixtures" / "colored-glyph"
WINDOW_FRAMES = 30
LAYER_W = 16
LAYER_H = 24
DEST = 0xFF403020
GLYPH_PIXELS = (0xFF102030, 0x00FF00FF, 0xFF00C080, 0xFFE0D0C0)
LAYERS = ("alpha", "addalpha", "opaque")


def mul_color(color, fac):
    """tvpgl.h 的 TVPMulColor。"""
    return (((((color & 0x00FF00) * fac) & 0x00FF0000) +
             (((color & 0xFF00FF) * fac) & 0xFF00FF00)) >> 8) & 0xFFFFFFFF


def alpha_to_additive_alpha(src):
    return (mul_color(src, src >> 24) + (src & 0xFF000000)) & 0xFFFFFFFF


def sat_add_bytes(a, b):
    """tvpgl.h 的 TVPSaturatedAdd（按字节饱和加）。"""
    tmp = ((a & b) + (((a ^ b) >> 1) & 0x7F7F7F7F)) & 0x80808080
    tmp = ((tmp << 1) - (tmp >> 7)) & 0xFFFFFFFF
    return ((a + b - tmp) | tmp) & 0xFFFFFFFF


def add_alpha_blend_a(dest, src):
    """TVPAddAlphaBlend_a_a（TVPAlphaBlend_a 的逐像素体）。"""
    dopa = dest >> 24
    sopa = src >> 24
    dopa = dopa + sopa - (dopa * sopa >> 8)
    dopa -= dopa >> 8
    sopa ^= 0xFF
    src &= 0xFFFFFF
    low = ((((dest & 0x00FF00FF) * sopa >> 8) & 0x00FF00FF) +
           (((dest & 0x0000FF00) * sopa >> 8) & 0x0000FF00))
    return ((dopa << 24) + sat_add_bytes(low, src)) & 0xFFFFFFFF


def alpha_blend(dest, src, opa):
    """alpha_blend_func：逐通道 d + ((s-d)*a >> 8)，HDA 保留目标 alpha。"""
    a = (src >> 24) if opa == 255 else (((src >> 24) * opa) >> 8)
    out = dest & 0xFF000000
    for shift in (0, 8, 16):
        d = (dest >> shift) & 0xFF
        s = (src >> shift) & 0xFF
        channel = (d + (((s - d) * a) >> 8)) & 0xFF
        out |= channel << shift
    return out


def expected_pixel(face, dest, src):
    """按 DrawFace 计算软件参考值；opa 固定 255。"""
    if face == "alpha":
        # bmAlphaOnAlpha → TVPAlphaBlend_d（opa=255 走 _d 的早退分支）
        if (src & 0xFFFFFF) == src:
            return dest
        if src >= 0xFF000000:
            return src
        raise AssertionError("fixture 只用 alpha=0/255 的源像素")
    if face == "addalpha":
        return add_alpha_blend_a(dest, alpha_to_additive_alpha(src))
    return alpha_blend(dest, src, 255)


def rgb(pixel):
    # saveLayerImage 的 32bpp BMP 写的是 R,G,B,A（TVPReverseRGB 后）。
    return ((pixel >> 16) & 0xFF, (pixel >> 8) & 0xFF, pixel & 0xFF)


def check_image(image, face):
    width, height, step, pixels = pixel_diff.decode(image)
    if (width, height) != (LAYER_W, LAYER_H):
        return [f"{face}: BMP 尺寸 {width}x{height}，期望 {LAYER_W}x{LAYER_H}"]

    def get(x, y):
        index = (y * width + x) * step
        return tuple(pixels[index:index + 3])

    dest_rgb = rgb(DEST)
    wanted = [[rgb(expected_pixel(face, DEST, src)) for src in row]
              for row in (GLYPH_PIXELS[0:2], GLYPH_PIXELS[2:4])]
    matches = []
    for top in range(height - 1):
        for left in range(width - 1):
            if all(get(left + dx, top + dy) == wanted[dy][dx]
                   for dy in range(2) for dx in range(2)):
                matches.append((left, top))
    if len(matches) != 1:
        return [f"{face}: 找到 {len(matches)} 个匹配的 2x2 字形块（期望 1 个）"]
    left, top = matches[0]
    failures = []
    for y in range(height):
        for x in range(width):
            if left <= x < left + 2 and top <= y < top + 2:
                continue
            if get(x, y) != dest_rgb:
                failures.append(
                    f"{face}: 字形外像素 ({x},{y})={get(x, y)}，期望 {dest_rgb}")
    return failures


def main(argv=None):
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--engine", required=True, help="krkr2 可执行文件")
    parser.add_argument("--output-dir", default=None,
                        help="落地目录（默认用临时目录）")
    parser.add_argument("--keep", action="store_true",
                        help="保留落地目录与截帧")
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

    environment = dict(os.environ)
    environment["KRKR2_GPU_STATS"] = "1"
    command = [str(engine), "--game", str(game), "--headless",
               f"--frames={WINDOW_FRAMES}"]
    try:
        result = subprocess.run(command, capture_output=True, text=True,
                                encoding="utf-8", errors="replace",
                                timeout=180, env=environment)
    except (OSError, subprocess.TimeoutExpired) as error:
        print(f"错误：引擎没能跑完：{error}", file=sys.stderr)
        return 2
    lines = (result.stdout + "\n" + result.stderr).splitlines()
    failures = []
    for face in LAYERS:
        image = game / "savedata" / f"colored-glyph-{face}.bmp"
        if not image.is_file():
            tail = "\n".join(lines[-8:])
            print(f"错误：夹具没有产出 {image.name}，引擎输出：\n{tail}",
                  file=sys.stderr)
            return 2
        failures.extend(check_image(image, face))

    for method in ("AlphaBlend_d", "AlphaBlend_a", "AlphaBlend"):
        if not any(f"[gpu] 接管 {method}" in line for line in lines):
            failures.append(f"引擎日志缺少 {method} 的 [gpu] 接管 行")
    for line in lines:
        if "refusing CPU composition" in line:
            failures.append(f"引擎拒绝了 GPU 合成：{line.strip()}")

    if failures:
        for failure in failures:
            print(f"未通过：{failure}")
        if temporary and not args.keep:
            temporary.cleanup()
        return 1
    print("通过：彩色字形在三种 DrawFace 下的像素与 GPU 接管证据一致")
    if temporary and not args.keep:
        temporary.cleanup()
    return 0


if __name__ == "__main__":
    sys.exit(main())
