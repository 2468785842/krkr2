#!/usr/bin/env python3
"""Pixel-diff two screenshots captured by shot.py.

shot.py writes PNG with filter type 0 on every scanline, so a minimal decoder is
enough here -- no third-party imaging library needed.

    python tools/reference-exe/frida/imgdiff.py \
        --original out/orig_title.png --candidate out/krkr2_title.png \
        --out out/imgdiff_title.json [--diff-png out/imgdiff_title.png]

Exit code: 0 = identical, 1 = different, 2 = unusable input.
"""

from __future__ import annotations

import argparse
import json
import struct
import sys
import zlib
from pathlib import Path


def read_bmp(path: Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    if data[:2] != b"BM":
        raise ValueError("not a BMP")
    offset = struct.unpack_from("<I", data, 10)[0]
    width, height = struct.unpack_from("<ii", data, 18)
    bpp = struct.unpack_from("<H", data, 28)[0]
    compression = struct.unpack_from("<I", data, 30)[0]
    if compression != 0 or bpp not in (24, 32):
        raise ValueError(f"unsupported BMP (bpp={bpp}, compression={compression})")
    channels = bpp // 8
    stride = ((width * channels + 3) // 4) * 4
    flip = height > 0
    height = abs(height)
    out = bytearray(width * height * 3)
    for y in range(height):
        src_y = (height - 1 - y) if flip else y
        base = offset + src_y * stride
        dst = y * width * 3
        for x in range(width):
            s = base + x * channels
            d = dst + x * 3
            out[d] = data[s + 2]
            out[d + 1] = data[s + 1]
            out[d + 2] = data[s]
    return width, height, bytes(out)


def read_png(path: Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    pos = 8
    width = height = 0
    bit_depth = color_type = 0
    idat = bytearray()
    while pos < len(data):
        (length,) = struct.unpack(">I", data[pos : pos + 4])
        tag = data[pos + 4 : pos + 8]
        body = data[pos + 8 : pos + 8 + length]
        pos += 12 + length
        if tag == b"IHDR":
            width, height, bit_depth, color_type = struct.unpack(">IIBB", body[:10])
        elif tag == b"IDAT":
            idat += body
        elif tag == b"IEND":
            break
    if bit_depth != 8 or color_type not in (2, 6):
        raise ValueError(f"unsupported PNG (depth={bit_depth}, color={color_type})")
    channels = 3 if color_type == 2 else 4
    raw = zlib.decompress(bytes(idat))
    stride = width * channels
    out = bytearray(width * height * 3)
    prev = bytearray(stride)
    for y in range(height):
        base = y * (stride + 1)
        filt = raw[base]
        line = bytearray(raw[base + 1 : base + 1 + stride])
        if filt == 0:
            pass
        elif filt == 1:
            for i in range(channels, stride):
                line[i] = (line[i] + line[i - channels]) & 0xFF
        elif filt == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif filt == 3:
            for i in range(stride):
                left = line[i - channels] if i >= channels else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif filt == 4:
            for i in range(stride):
                a = line[i - channels] if i >= channels else 0
                b = prev[i]
                c = prev[i - channels] if i >= channels else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
        else:
            raise ValueError(f"bad filter {filt}")
        prev = line
        dst = y * width * 3
        for x in range(width):
            s = x * channels
            d = dst + x * 3
            out[d] = line[s]
            out[d + 1] = line[s + 1]
            out[d + 2] = line[s + 2]
    return width, height, bytes(out)


def write_png(path: Path, width: int, height: int, rgb: bytes) -> None:
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        raw += rgb[y * width * 3 : (y + 1) * width * 3]

    def chunk(tag: bytes, body: bytes) -> bytes:
        return (
            struct.pack(">I", len(body))
            + tag
            + body
            + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)
        )

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 6))
    png += chunk(b"IEND", b"")
    path.write_bytes(png)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--original", required=True)
    ap.add_argument("--candidate", required=True)
    ap.add_argument("--out", default=None, help="write the summary JSON here")
    ap.add_argument("--diff-png", default=None)
    ap.add_argument("--tolerance", type=int, default=0, help="per-channel tolerance")
    ap.add_argument("--resize", default=None, help="nearest-neighbour resize, e.g. 1280x720")
    args = ap.parse_args()

    def read_any(p: Path):
        return read_bmp(p) if p.suffix.lower() == ".bmp" else read_png(p)

    ow, oh, orgb = read_any(Path(args.original))
    cw, ch, crgb = read_any(Path(args.candidate))

    summary: dict = {"original": [ow, oh], "candidate": [cw, ch], "tolerance": args.tolerance}

    if args.resize:
        rw, rh = (int(v) for v in args.resize.lower().split("x"))

        def scale(w: int, h: int, rgb: bytes) -> bytes:
            """Box filter: average every source block that maps to one pixel."""
            out = bytearray(rw * rh * 3)
            for y in range(rh):
                y0 = y * h // rh
                y1 = max(y0 + 1, (y + 1) * h // rh)
                for x in range(rw):
                    x0 = x * w // rw
                    x1 = max(x0 + 1, (x + 1) * w // rw)
                    r = g = b = 0
                    n = (y1 - y0) * (x1 - x0)
                    for sy in range(y0, y1):
                        row = sy * w * 3
                        for sx in range(x0, x1):
                            s = row + sx * 3
                            r += rgb[s]
                            g += rgb[s + 1]
                            b += rgb[s + 2]
                    d = (y * rw + x) * 3
                    out[d] = r // n
                    out[d + 1] = g // n
                    out[d + 2] = b // n
            return bytes(out)

        if (ow, oh) != (rw, rh):
            orgb = scale(ow, oh, orgb)
            ow, oh = rw, rh
        if (cw, ch) != (rw, rh):
            crgb = scale(cw, ch, crgb)
            cw, ch = rw, rh
        summary["resized_to"] = [rw, rh]
    if (ow, oh) != (cw, ch):
        summary.update(identical=False, reason="size-mismatch")
        print(f"size mismatch: original={ow}x{oh} candidate={cw}x{ch}")
    else:
        total = ow * oh
        diff_pixels = 0
        max_delta = 0
        diff_rgb = bytearray(total * 3)
        for i in range(0, total * 3, 3):
            d = max(
                abs(orgb[i] - crgb[i]),
                abs(orgb[i + 1] - crgb[i + 1]),
                abs(orgb[i + 2] - crgb[i + 2]),
            )
            if d > max_delta:
                max_delta = d
            if d > args.tolerance:
                diff_pixels += 1
                diff_rgb[i] = 255
                diff_rgb[i + 1] = 0
                diff_rgb[i + 2] = 0
            else:
                g = orgb[i] // 3
                diff_rgb[i] = diff_rgb[i + 1] = diff_rgb[i + 2] = g
        ratio = diff_pixels / total if total else 0.0
        summary.update(
            identical=diff_pixels == 0,
            pixels=total,
            diff_pixels=diff_pixels,
            diff_ratio=round(ratio, 6),
            max_channel_delta=max_delta,
        )
        print(
            f"{ow}x{oh} diff_pixels={diff_pixels}/{total} ({ratio:.4%}) "
            f"max_delta={max_delta}"
        )
        if args.diff_png:
            out = Path(args.diff_png)
            out.parent.mkdir(parents=True, exist_ok=True)
            write_png(out, ow, oh, bytes(diff_rgb))
            print(f"diff image -> {out}")

    if args.out:
        Path(args.out).parent.mkdir(parents=True, exist_ok=True)
        Path(args.out).write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")
        print(f"summary -> {args.out}")
    return 0 if summary.get("identical") else 1


if __name__ == "__main__":
    raise SystemExit(main())
