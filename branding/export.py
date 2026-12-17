"""从白底矢量母版更新各平台图标。"""

from io import BytesIO
from pathlib import Path

import resvg_py
from PIL import Image

SOURCE = Path(__file__).resolve().parent
ROOT = SOURCE.parent


def render(name):
    svg = (SOURCE / name).read_text(encoding="utf-8")
    png = resvg_py.svg_to_bytes(svg_string=svg, width=2048, height=1280 if name == "krkr.svg" else 2048)
    return Image.open(BytesIO(png)).convert("RGBA")


def main():
    art = render("kk.svg")
    small = render("kk-small.svg")

    render("krkr.svg").resize((896, 560), Image.Resampling.LANCZOS).save(SOURCE / "krkr.png")

    def icon(size):
        source = small if size <= 32 else art
        return source.resize((size, size), Image.Resampling.LANCZOS)

    def tile(size):
        canvas = Image.new("RGBA", (size, size), "white")
        mark = icon(round(size * 0.90))
        inset = (size - mark.width) // 2
        canvas.alpha_composite(mark, (inset, inset))
        return canvas

    platforms = ROOT / "platforms"
    sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
    icon(256).save(
        platforms / "windows/res/game.ico",
        sizes=[(n, n) for n in sizes],
        append_images=[icon(n) for n in sizes[:-1]],
    )
    tile(1024).save(
        platforms / "macos/krkr2.icns",
        append_images=[tile(n) for n in (16, 32, 64, 128, 256, 512)],
    )
    res = platforms / "android/app/src/main/res"
    for density, size in zip(("m", "h", "xh", "xxh", "xxxh"), (48, 72, 96, 144, 192)):
        tile(size).save(res / f"mipmap-{density}dpi/ic_launcher.png")
    icon(512).save(ROOT / "assets/krkr2.png")


if __name__ == "__main__":
    main()
