"""Unit tests for the BMP→PNG helper and the private-copy gate. No engine needed."""

# Path bootstrap: this file lives in a subdirectory of tools/game-smoke.
import sys as _sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[3] / "tools" / "game-smoke"
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)
import os
import struct
import tempfile
import unittest
from pathlib import Path

import bmp_image
import run_steps
from frame_pixels import rgb_rows
from private_copy import check_private_copy


def write_bmp(path, width, height, rows, top_down=False):
    """写一张 32bpp BMP；rows 为自上而下的 BGRA 行。"""
    stride = width * 4
    pixels = bytearray()
    order = rows if top_down else list(reversed(rows))
    for row in order:
        pixels += row
    header = bytearray(54)
    header[0:2] = b"BM"
    struct.pack_into("<I", header, 2, 54 + len(pixels))
    struct.pack_into("<I", header, 10, 54)
    struct.pack_into("<I", header, 14, 40)
    struct.pack_into("<ii", header, 18, width, -height if top_down else height)
    struct.pack_into("<H", header, 26, 1)
    struct.pack_into("<H", header, 28, 32)
    struct.pack_into("<I", header, 34, stride * height)
    path.write_bytes(bytes(header) + bytes(pixels))


class BmpImageTest(unittest.TestCase):
    def test_bottom_up_bgra_becomes_rgba_png(self):
        with tempfile.TemporaryDirectory() as tmp:
            bmp = Path(tmp) / "frame.bmp"
            png = Path(tmp) / "frame.png"
            red_bgra = bytes([0, 0, 255, 255]) * 2
            green_bgra = bytes([0, 255, 0, 255]) * 2
            write_bmp(bmp, 2, 2, [red_bgra, green_bgra])
            self.assertEqual(bmp_image.bmp_to_png(bmp, png), (2, 2))
            rows = [row for _, _, _, row in rgb_rows(png)]
            self.assertEqual(rows[0], bytearray([255, 0, 0, 255] * 2))

    def test_top_down_rows_are_not_flipped(self):
        with tempfile.TemporaryDirectory() as tmp:
            bmp = Path(tmp) / "frame.bmp"
            png = Path(tmp) / "frame.png"
            top_bgra = bytes([0, 0, 255, 255]) * 2
            bottom_bgra = bytes([0, 255, 0, 255]) * 2
            write_bmp(bmp, 2, 2, [top_bgra, bottom_bgra], top_down=True)
            bmp_image.bmp_to_png(bmp, png)
            rows = [row for _, _, _, row in rgb_rows(png)]
            self.assertEqual(rows[1], bytearray([0, 255, 0, 255] * 2))


class PrivateCopyGateTest(unittest.TestCase):
    def test_original_install_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            problem = check_private_copy(Path(tmp))
            self.assertIn("smoke-manifest.json", problem)

    def test_prepared_copy_passes(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "smoke-manifest.json").write_text("{}", encoding="utf-8")
            self.assertIsNone(check_private_copy(Path(tmp)))

    def test_allow_original_flag(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertIsNone(check_private_copy(Path(tmp), allow_original=True))


class GameRootResolutionTest(unittest.TestCase):
    """--game-root / --games-dir 优先于 $KRKR_GAMES_DIR，且不会静默退 0。"""

    entry = {"id": "demo", "game_dir": "DEMO"}

    def test_game_root_wins(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "DEMO"
            root.mkdir()
            os.environ["KRKR_GAMES_DIR"] = "/nonexistent"
            try:
                resolved, problem = run_steps.resolve_game(
                    self.entry, game_root=str(root))
            finally:
                os.environ.pop("KRKR_GAMES_DIR", None)
            self.assertIsNone(problem)
            self.assertEqual(resolved, root)

    def test_games_dir_joins_game_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "DEMO").mkdir()
            resolved, problem = run_steps.resolve_game(self.entry, games_dir=tmp)
            self.assertIsNone(problem)
            self.assertEqual(resolved, Path(tmp) / "DEMO")

    def test_missing_argument_is_reported(self):
        os.environ.pop("KRKR_GAMES_DIR", None)
        resolved, problem = run_steps.resolve_game(self.entry)
        self.assertIsNone(resolved)
        self.assertIn("--game-root", problem)


if __name__ == "__main__":
    unittest.main()
