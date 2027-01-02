"""Row-local straight RGBA drawing shared by the Tk dialog controls."""

import math
import struct
import zlib

MAX_PIXELS = 4 * 1024 * 1024


def rgba_png(width, height, pixels):
    """Tk 8.6 supports PNG natively. Preserve straight alpha and channel order."""
    def chunk(tag, data):
        body = tag + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))

    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    stride = width * 4
    rows = b"".join(b"\0" + pixels[i:i + stride] for i in range(0, len(pixels), stride))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
            chunk(b"IDAT", zlib.compress(rows, 1)) + chunk(b"IEND", b""))


def drawing(item, index=0):
    rows = item.get("draw", ())
    return rows[index] if item.get("ownerDraw") and 0 <= index < len(rows) else {}


def colors(row):
    return {key: f"#{row[key]:06x}" for key in ("foreground", "background")
            if row.get(key, -1) >= 0}


def rasterize(width, height, commands, resources, scale=1):
    """Match Win32DialogDrawing.h. The transparent layer excludes background and text."""
    if not commands or min(width, height) <= 0 or width * height > MAX_PIXELS:
        return None
    pixels = bytearray(width * height * 4)

    def paint(left, top, right, bottom, color):
        left, right = max(left, 0), min(width, right)
        if color < 0 or left >= right:
            return
        span = ((color & 0xFFFFFF).to_bytes(3, "big") + b"\xff") * (right - left)
        for y in range(max(top, 0), min(height, bottom)):
            offset = 4 * (y * width + left)
            pixels[offset:offset + len(span)] = span

    def coord(value):
        return round(max(-131072, min(131072, value)) * scale)

    for cmd in commands:
        color = cmd.get("color", -1)
        stroke = max(1, round(min(64, max(1, cmd.get("stroke", 1))) * scale))
        if cmd["op"] == "line":
            x1, y1, x2, y2 = (coord(cmd[k]) for k in ("x1", "y1", "x2", "y2"))
            steep = abs(y2 - y1) > abs(x2 - x1)
            if steep:
                x1, y1, x2, y2 = y1, x1, y2, x2
            if x1 > x2:
                x1, y1, x2, y2 = x2, y2, x1, y1
            before, after = stroke // 2, stroke - stroke // 2
            for x in range(max(0, x1 - before), min(x2 + after, height if steep else width)):
                t = (min(x2, max(x, x1)) - x1) / max(1, x2 - x1)
                y = math.floor(y1 + (y2 - y1) * t + 0.5)
                if steep:
                    paint(y - before, x, y + after, x + 1, color)
                else:
                    paint(x, y - before, x + 1, y + after, color)
            continue
        x1, y1 = coord(cmd["x"]), coord(cmd["y"])
        x2, y2 = coord(cmd["x"] + cmd["width"]), coord(cmd["y"] + cmd["height"])
        if x1 >= x2 or y1 >= y2:
            continue
        if cmd["op"] == "rect":
            paint(x1, y1, x2, y2, cmd.get("fill", -1))
            paint(x1, y1, x2, min(y2, y1 + stroke), color)
            paint(x1, max(y1, y2 - stroke), x2, y2, color)
            paint(x1, y1, min(x2, x1 + stroke), y2, color)
            paint(max(x1, x2 - stroke), y1, x2, y2, color)
        elif cmd["op"] == "image" and cmd["resource"] in resources:
            sw, sh, source = resources[cmd["resource"]]
            for y in range(max(0, y1), min(height, y2)):
                sy = (y - y1) * sh // (y2 - y1)
                for x in range(max(0, x1), min(width, x2)):
                    sx = (x - x1) * sw // (x2 - x1)
                    src, dst = 4 * (sy * sw + sx), 4 * (y * width + x)
                    alpha = source[src + 3]
                    if not alpha:
                        continue
                    if alpha == 255 or not pixels[dst + 3]:
                        pixels[dst:dst + 4] = source[src:src + 4]
                        continue
                    front, back = alpha * 255, pixels[dst + 3] * (255 - alpha)
                    total = front + back
                    for c in range(3):
                        value = source[src + c] * front + pixels[dst + c] * back
                        pixels[dst + c] = (value + total // 2) // total
                    pixels[dst + 3] = (total + 127) // 255
    return pixels


def layer(widget, row, size, dialog):
    import tkinter as tk

    pixels = rasterize(*size, row.get("commands"), dialog.resources, dialog.scale)
    if pixels is not None:
        return tk.PhotoImage(master=widget, data=rgba_png(*size, pixels))
    return None


def paint(widget, row, text, size, dialog):
    if not hasattr(widget, "theme_colors"):
        widget.theme_colors = {k: widget.cget(k) for k in ("foreground", "background")}
    widget.configure(text=row.get("text", text), **{**widget.theme_colors, **colors(row)})
    widget.layer = layer(widget, row, size, dialog)
    # Keep a legacy setItemBitmap preview independent of draw resources.
    widget.configure(image=widget.layer or getattr(widget, "photo", ""), compound="center")
