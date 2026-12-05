"""把无头宿主的 BMP 帧转成 PNG，只用标准库（3.9 也能跑）。

引擎的 software 帧是 32bpp BGRA 的 BITMAPINFOHEADER；`screenshot` 也接受
24bpp。没有 Pillow 的环境（本机默认 python3）用它来做 PNG，避免 agent 为了看图
退回截图桌面。
"""

import struct
import zlib
from pathlib import Path


def _read_bmp(raw):
    if raw[:2] != b"BM":
        raise ValueError("not a BMP")
    pixel_offset = struct.unpack_from("<I", raw, 10)[0]
    width, height = struct.unpack_from("<ii", raw, 18)
    bpp = struct.unpack_from("<H", raw, 28)[0]
    if bpp not in (24, 32):
        raise ValueError(f"unsupported BMP depth: {bpp}")
    top_down = height < 0
    rows = abs(height)
    stride = ((width * bpp + 31) // 32) * 4
    if width <= 0 or rows <= 0 or pixel_offset + stride * rows > len(raw):
        raise ValueError("truncated BMP")
    return raw, pixel_offset, width, rows, bpp, stride, top_down


def _png_chunk(kind, payload):
    return (struct.pack(">I", len(payload)) + kind + payload +
            struct.pack(">I", zlib.crc32(kind + payload) & 0xffffffff))


def bmp_to_png(source, destination):
    """写一张 RGBA8 PNG，返回 (width, height)。"""
    raw, offset, width, rows, bpp, stride, top_down = _read_bmp(
        Path(source).read_bytes())
    body = bytearray()
    step = bpp // 8
    line_bytes = width * step
    for index in range(rows):
        row = index if top_down else rows - 1 - index
        start = offset + row * stride
        line = raw[start:start + line_bytes]
        rgba = bytearray(width * 4)
        rgba[0::4] = line[2::step]
        rgba[1::4] = line[1::step]
        rgba[2::4] = line[0::step]
        if step == 4:
            rgba[3::4] = line[3::4]
        else:
            rgba[3::4] = b"\xff" * width
        body += b"\x00" + rgba
    header = struct.pack(">IIBBBBB", width, rows, 8, 6, 0, 0, 0)
    Path(destination).write_bytes(
        b"\x89PNG\r\n\x1a\n" + _png_chunk(b"IHDR", header) +
        _png_chunk(b"IDAT", zlib.compress(bytes(body), 6)) +
        _png_chunk(b"IEND", b""))
    return width, rows


def convert_all(directory, keep_bmp=True):
    """把目录下的 *.bmp 转成同名 .png，返回 PNG 路径列表。"""
    produced = []
    for bmp in sorted(Path(directory).glob("*.bmp")):
        png = bmp.with_suffix(".png")
        bmp_to_png(bmp, png)
        if not keep_bmp:
            bmp.unlink()
        produced.append(png)
    return produced
