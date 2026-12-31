#!/usr/bin/env python3
"""Write a tiny raw-YV12 AVI clip without ffmpeg.

Used by the video-overlay fixture: the engine's decoder accepts uncompressed
YV12 in an AVI container, so a fixture can ship *generated* media instead of
depending on an external encoder (CI and dev machines may have no ffmpeg).

The picture is deterministic and self-describing: the left half is a fixed
colour, the right half another one, so a test can assert "the overlay really
drew" from the decoded pixels instead of from "something changed".

    python3 tests/smoke/core/raw_yv12_avi.py --out colors.avi \
        --width 96 --height 64 --frames 60 --fps 24 \
        --left 0,1,254 --right 0,255,3

Left/right are RGB triples in *YV12 BT.601 limited range* after conversion.
"""
import argparse
import base64
import struct
import sys
from pathlib import Path


def rgb_to_yuv(r, g, b):
    """BT.601 limited-range YUV from 8-bit RGB (matches the decoder's inverse)."""
    y = 16 + (65.481 * r + 128.553 * g + 24.966 * b) / 255.0
    u = 128 + (-37.797 * r - 74.203 * g + 112.0 * b) / 255.0
    v = 128 + (112.0 * r - 93.786 * g - 18.214 * b) / 255.0
    clamp = lambda value: max(0, min(255, int(round(value))))
    return clamp(y), clamp(u), clamp(v)


def frame_yv12(width, height, left_rgb, right_rgb):
    """One YV12 frame: Y plane, then U and V at half resolution."""
    ly, lu, lv = rgb_to_yuv(*left_rgb)
    ry, ru, rv = rgb_to_yuv(*right_rgb)
    half = width // 2
    y_plane = bytearray()
    for _ in range(height):
        y_plane += bytes([ly]) * half + bytes([ry]) * (width - half)
    # 4:2:0 chroma, one sample per 2x2 block, split left/right at the middle.
    # NOTE plane order: the FOURCC is YV12, i.e. Y then V then U (IYUV is Y-U-V).
    # Writing U before V swaps the colour channels on decode (blue comes back red).
    u_plane = bytearray()
    v_plane = bytearray()
    for _ in range(height // 2):
        u_plane += bytes([lu]) * (half // 2) + bytes([ru]) * (width // 2 - half // 2)
        v_plane += bytes([lv]) * (half // 2) + bytes([rv]) * (width // 2 - half // 2)
    return bytes(y_plane + v_plane + u_plane)


def chunk(tag, payload):
    data = tag + struct.pack("<I", len(payload)) + payload
    if len(payload) & 1:
        data += b"\0"
    return data


# Header of a decoder-verified raw-YV12 AVI (RIFF + hdrl: avih/strl, 96x64).
# The 96x64 format and geometry stay fixed. Fill in both the container and
# stream timing so decoders don't have to guess the rate or duration.
HEADER_TEMPLATE = base64.b64decode(
    "TElTVMAAAABoZHJsYXZpaDgAAADCogAAAGADAAAAAAAQAAAAIAEAAAAAAAABAAAAACQAAGAAAABAAAAAAAAAAAAAAAAAAAAAAAAAAExJU1R0AAAAc3RybHN0cmg4AAAAdmlkc1lWMTIAAAAAAAAAAAEAAAAYAAAAAAAAACABAAAAJAAA/////wAAAAAAAAAAAAAAAGAAQABzdHJmKAAAACgAAABgAAAAQAAAAAEADABZVjEyACQAAAAAAAAAAAAAAAAAAAAAAAA=")


def avi_header(count, fps, frame_size):
    if fps <= 0:
        raise ValueError("fps must be positive")
    header = bytearray(HEADER_TEMPLATE)
    avih = header.index(b"avih") + 8
    strh = header.index(b"strh") + 8
    struct.pack_into("<II", header, avih, round(1_000_000 / fps), fps * frame_size)
    struct.pack_into("<I", header, avih + 16, count)
    # dwInitialFrames, dwScale, dwRate, dwStart, dwLength,
    # dwSuggestedBufferSize, dwQuality (default), dwSampleSize.
    struct.pack_into("<8I", header, strh + 16, 0, 1, fps, 0, count,
                     frame_size, 0xffffffff, 0)
    return bytes(header)


def write_avi(path, frames, fps, left_rgb, right_rgb, width=96, height=64):
    if (width, height) != (96, 64):
        raise SystemExit("header template is 96x64; regenerate it for other sizes")
    frame = frame_yv12(width, height, left_rgb, right_rgb)
    header = avi_header(frames, fps, len(frame))

    movi_payload = b""
    index = []
    offset = 4  # movi chunk data starts after 'movi'
    for _ in range(frames):
        entry = chunk(b"00db", frame)
        index.append((b"00db", offset, len(frame)))
        movi_payload += entry
        offset += len(entry)
    # AVI requires the media stream to sit in a LIST 'movi' chunk.
    movi = chunk(b"LIST", b"movi" + movi_payload)
    idx1 = chunk(b"idx1", b"".join(
        struct.pack("<4sIII", tag, 0x10, start, size)
        for tag, start, size in index))
    body = b"AVI " + header + movi + idx1
    riff = b"RIFF" + struct.pack("<I", len(body)) + body
    Path(path).write_bytes(riff)
    return len(riff), len(frame)


def write_avi_pairs(path, pairs, fps, width=96, height=64):
    """Write one frame per (left_rgb, right_rgb) pair at the specified rate.

    Frame-interpolation fixtures need a low, known source rate so the capture
    lands between two source frames.
    """
    if (width, height) != (96, 64):
        raise SystemExit("header template is 96x64; regenerate it for other sizes")
    if not pairs:
        raise SystemExit("at least one frame pair is required")
    frames = [frame_yv12(width, height, left, right)
              for left, right in pairs]
    header = avi_header(len(frames), fps, len(frames[0]))
    movi_payload = b""
    index = []
    offset = 4
    for frame in frames:
        entry = chunk(b"00db", frame)
        index.append((b"00db", offset, len(frame)))
        movi_payload += entry
        offset += len(entry)
    movi = chunk(b"LIST", b"movi" + movi_payload)
    idx1 = chunk(b"idx1", b"".join(
        struct.pack("<4sIII", tag, 0x10, start, size)
        for tag, start, size in index))
    body = b"AVI " + header + movi + idx1
    riff = b"RIFF" + struct.pack("<I", len(body)) + body
    Path(path).write_bytes(riff)
    return len(riff), len(frames[0])


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out", required=True)
    parser.add_argument("--width", type=int, default=96)
    parser.add_argument("--height", type=int, default=64)
    parser.add_argument("--frames", type=int, default=60)
    parser.add_argument("--fps", type=int, default=24)
    parser.add_argument("--left", default="0,1,254",
                        help="left half RGB, e.g. 0,1,254")
    parser.add_argument("--right", default="0,255,3",
                        help="right half RGB, e.g. 0,255,3")
    args = parser.parse_args(argv)

    def rgb(text):
        parts = [int(value) for value in text.split(",")]
        if len(parts) != 3 or not all(0 <= value <= 255 for value in parts):
            raise SystemExit(f"bad RGB triple: {text}")
        return tuple(parts)

    size, frame_size = write_avi(args.out, args.frames, args.fps,
                                 rgb(args.left), rgb(args.right),
                                 args.width, args.height)
    print(f"{args.out}: {size} bytes, {args.frames} frames of "
          f"{args.width}x{args.height} YV12 ({frame_size} bytes each)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
