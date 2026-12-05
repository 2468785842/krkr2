#!/usr/bin/env python3
"""Capture a window of the running game to PNG without third-party modules.

PrintWindow is tried first (works while the window is occluded); D3D-backed
windows sometimes come back black, in which case the window is raised and the
screen region is copied instead.

    python shot.py --pid 1234 --class TVPMainWindow --out out/shot.png
"""

from __future__ import annotations

import argparse
import ctypes
import struct
import sys
import time
import zlib
from ctypes import wintypes
from pathlib import Path

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)

WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [
        ("biSize", wintypes.DWORD),
        ("biWidth", wintypes.LONG),
        ("biHeight", wintypes.LONG),
        ("biPlanes", wintypes.WORD),
        ("biBitCount", wintypes.WORD),
        ("biCompression", wintypes.DWORD),
        ("biSizeImage", wintypes.DWORD),
        ("biXPelsPerMeter", wintypes.LONG),
        ("biYPelsPerMeter", wintypes.LONG),
        ("biClrUsed", wintypes.DWORD),
        ("biClrImportant", wintypes.DWORD),
    ]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", wintypes.DWORD * 3)]


def find_window(pid: int, cls: str | None) -> int | None:
    hits: list[int] = []

    def cb(hwnd, _lparam):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value != pid:
            return True
        if cls is not None:
            buf = ctypes.create_unicode_buffer(256)
            user32.GetClassNameW(hwnd, buf, 255)
            if buf.value != cls:
                return True
        else:
            n = user32.GetWindowTextLengthW(hwnd)
            if n == 0:
                return True
        hits.append(hwnd)
        return True

    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return hits[0] if hits else None


def grab(hwnd: int, from_screen: bool) -> tuple[int, int, bytes] | None:
    rect = wintypes.RECT()
    if not user32.GetWindowRect(hwnd, ctypes.byref(rect)):
        return None
    w = rect.right - rect.left
    h = rect.bottom - rect.top
    if w <= 0 or h <= 0:
        return None

    src_dc = user32.GetDC(None if from_screen else hwnd) if from_screen else user32.GetWindowDC(hwnd)
    mem_dc = gdi32.CreateCompatibleDC(src_dc)
    bmp = gdi32.CreateCompatibleBitmap(src_dc, w, h)
    gdi32.SelectObject(mem_dc, bmp)

    if from_screen:
        ok = gdi32.BitBlt(mem_dc, 0, 0, w, h, src_dc, rect.left, rect.top, 0x00CC0020)
    else:
        ok = user32.PrintWindow(hwnd, mem_dc, 2)

    if not ok:
        gdi32.DeleteObject(bmp)
        gdi32.DeleteDC(mem_dc)
        user32.ReleaseDC(None if from_screen else hwnd, src_dc)
        return None

    bi = BITMAPINFO()
    bi.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bi.bmiHeader.biWidth = w
    bi.bmiHeader.biHeight = -h  # top-down
    bi.bmiHeader.biPlanes = 1
    bi.bmiHeader.biBitCount = 32
    bi.bmiHeader.biCompression = 0

    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mem_dc, bmp, 0, h, buf, ctypes.byref(bi), 0)

    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mem_dc)
    user32.ReleaseDC(None if from_screen else hwnd, src_dc)
    return w, h, buf.raw


def looks_blank(pixels: bytes) -> bool:
    seen = set(pixels[: 3 * 4096])
    return len(seen) <= 2


def write_png(path: Path, w: int, h: int, bgra: bytes) -> None:
    rows = bytearray()
    stride = w * 4
    for y in range(h):
        row = bgra[y * stride : (y + 1) * stride]
        rows.append(0)  # filter: none
        for x in range(0, stride, 4):
            rows += bytes((row[x + 2], row[x + 1], row[x], 255))  # BGRA -> RGB

    def chunk(tag: bytes, data: bytes) -> bytes:
        return (
            struct.pack(">I", len(data))
            + tag
            + data
            + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        )

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(rows), 6))
    png += chunk(b"IEND", b"")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--pid", type=int, required=True)
    ap.add_argument("--class", dest="cls", default=None)
    ap.add_argument("--out", required=True)
    ap.add_argument("--settle", type=float, default=0.0)
    ap.add_argument("--no-fallback", action="store_true")
    args = ap.parse_args()

    if args.settle:
        time.sleep(args.settle)

    hwnd = find_window(args.pid, args.cls)
    if hwnd is None:
        print("window not found", file=sys.stderr)
        return 1

    shot = grab(hwnd, from_screen=False)
    if (shot is None or looks_blank(shot[2])) and not args.no_fallback:
        user32.SetForegroundWindow(hwnd)
        time.sleep(0.4)
        shot = grab(hwnd, from_screen=True)
    if shot is None:
        print("capture failed", file=sys.stderr)
        return 1

    w, h, pixels = shot
    out = Path(args.out)
    write_png(out, w, h, pixels)
    print(f"{out} {w}x{h} blank={looks_blank(pixels)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
