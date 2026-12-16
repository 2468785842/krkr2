"""Unit tests for the run_steps fixture mechanism: golden选择与区域哈希。

The engine is not started here. What is pinned is the part that decides whether
a checkpoint passes: which golden field is asserted, and how a region hash is
computed from a screenshot (region math and bottom-up BMP rows), because a wrong
crop silently turns a checkpoint into a constant.
"""

# Path bootstrap: imports from tests/smoke; this file lives in tests/python/smoke.
import sys as _sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[3] / "tests" / "smoke"
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)

import hashlib
import struct
import tempfile
import unittest
from pathlib import Path

import run_steps


def write_bmp(path, width, height, rows):
    """32bpp BGRA bottom-up BMP; `rows` is top-down pixel data."""
    stride = width * 4
    body = bytearray()
    for y in range(height - 1, -1, -1):
        body += bytes(rows[y])
    header = b"BM" + struct.pack("<IHHI", 14 + 40 + len(body), 0, 0, 14 + 40)
    info = struct.pack("<IiiHHIIiiII", 40, width, height, 1, 32, 0,
                       len(body), 2835, 2835, 0, 0)
    Path(path).write_bytes(header + info + bytes(body))


def solid(width, height, bgra):
    row = bytes(bgra) * width
    return [row for _ in range(height)]


class GoldenHashTest(unittest.TestCase):
    def test_default_uses_hash(self):
        step = {"hash": "a", "hash_gpu": None}
        self.assertEqual(run_steps.golden_hash(step), "a")

    def test_selected_set_is_used(self):
        step = {"hash": "a", "hash_gpu": None}
        self.assertIsNone(run_steps.golden_hash(step, "hash_gpu"))

    def test_missing_set_means_record_only(self):
        self.assertIsNone(run_steps.golden_hash({"hash": "a"}, "hash_gpu"))

    def test_null_golden_means_record_only(self):
        self.assertIsNone(run_steps.golden_hash({"hash": None}))
        self.assertIsNone(run_steps.golden_hash({}))


class RegionHashTest(unittest.TestCase):
    """A checkpoint must hash exactly the region it names."""

    WIDTH, HEIGHT = 8, 4

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        # Left half red-ish, right half blue-ish, so a mis-cropped region shows.
        rows = []
        for _ in range(self.HEIGHT):
            row = bytes([0, 0, 200, 255]) * (self.WIDTH // 2) + \
                bytes([200, 0, 0, 255]) * (self.WIDTH // 2)
            rows.append(row)
        self.rows = rows
        self.path = self.dir / "frame.bmp"
        write_bmp(self.path, self.WIDTH, self.HEIGHT, rows)

    def tearDown(self):
        self.tmp.cleanup()

    def expected(self, x0, y0, x1, y1):
        digest = hashlib.sha256()
        for y in range(y0, y1):
            digest.update(self.rows[y][x0 * 4:x1 * 4])
        return digest.hexdigest()

    def test_full_frame_matches_all_pixels(self):
        actual = run_steps.bmp_region_hash(self.path, [0, 0, 1, 1])
        self.assertEqual(actual, self.expected(0, 0, self.WIDTH, self.HEIGHT))

    def test_left_half_only(self):
        actual = run_steps.bmp_region_hash(self.path, [0, 0, 0.5, 1])
        self.assertEqual(actual, self.expected(0, 0, 4, self.HEIGHT))

    def test_second_half_only_differs(self):
        left = run_steps.bmp_region_hash(self.path, [0, 0, 0.5, 1])
        right = run_steps.bmp_region_hash(self.path, [0.5, 0, 0.5, 1])
        self.assertNotEqual(left, right)

    def test_region_is_stable_across_reload(self):
        first = run_steps.bmp_region_hash(self.path, [0.25, 0.25, 0.5, 0.5])
        second = run_steps.bmp_region_hash(self.path, [0.25, 0.25, 0.5, 0.5])
        self.assertEqual(first, second)

    def test_pixel_outside_region_does_not_matter(self):
        before = run_steps.bmp_region_hash(self.path, [0, 0, 0.5, 1])
        rows = [bytearray(row) for row in self.rows]
        rows[0][4 * 6 + 0] ^= 0xFF  # pixel (6, 0) is in the right half
        write_bmp(self.path, self.WIDTH, self.HEIGHT,
                  [bytes(row) for row in rows])
        after = run_steps.bmp_region_hash(self.path, [0, 0, 0.5, 1])
        self.assertEqual(before, after)

    def test_pixel_inside_region_changes_hash(self):
        before = run_steps.bmp_region_hash(self.path, [0, 0, 0.5, 1])
        rows = [bytearray(row) for row in self.rows]
        rows[1][4 * 2 + 1] ^= 0xFF  # pixel (2, 1) is in the left half
        write_bmp(self.path, self.WIDTH, self.HEIGHT,
                  [bytes(row) for row in rows])
        after = run_steps.bmp_region_hash(self.path, [0, 0, 0.5, 1])
        self.assertNotEqual(before, after)

    def test_top_down_rows_are_flipped(self):
        # The engine writes bottom-up BMPs; the hash must not depend on that.
        flipped = self.dir / "flipped.bmp"
        body = bytearray()
        for row in self.rows:            # top-down order, negative height
            body += row
        header = b"BM" + struct.pack("<IHHI", 14 + 40 + len(body), 0, 0,
                                     14 + 40)
        info = struct.pack("<IiiHHIIiiII", 40, self.WIDTH, -self.HEIGHT, 1, 32,
                           0, len(body), 2835, 2835, 0, 0)
        flipped.write_bytes(header + info + bytes(body))
        self.assertEqual(run_steps.bmp_region_hash(flipped, [0, 0, 0.5, 1]),
                         run_steps.bmp_region_hash(self.path, [0, 0, 0.5, 1]))


class SavedataGateTest(unittest.TestCase):
    """存档门禁：含存档默认拒绝，显式放行要留痕，清理只对私有副本。"""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.savedata = self.root / "savedata"
        self.savedata.mkdir()

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, name):
        (self.savedata / name).write_bytes(b"x")

    def test_no_savedata_directory_is_allowed(self):
        self.savedata.rmdir()
        self.assertEqual(run_steps.savedata_files(self.root), [])
        report, message, code = run_steps.savedata_decision(
            self.root, False, False, True)
        self.assertIsNone(message)
        self.assertIsNone(code)
        self.assertFalse(report["present"])

    def test_engine_logs_alone_are_not_saves(self):
        self.write("krkr.console.log")
        self.assertEqual(run_steps.savedata_files(self.root), [])
        _, message, code = run_steps.savedata_decision(
            self.root, False, False, True)
        self.assertIsNone(code, message)

    def test_save_slot_is_refused_with_actionable_message(self):
        self.write("data999.ksd")
        _, message, code = run_steps.savedata_decision(
            self.root, False, False, True)
        self.assertEqual(code, 2)
        self.assertIn("data999.ksd", message)
        self.assertIn("--allow-savedata", message)
        self.assertIn("--purge-savedata", message)

    def test_allow_savedata_runs_and_marks_the_report(self):
        self.write("data999.ksd")
        report, message, code = run_steps.savedata_decision(
            self.root, True, False, True)
        self.assertIsNone(code)
        self.assertIn("包含存档", message)
        self.assertTrue(report["present"])
        self.assertTrue(report["allowed"])
        self.assertEqual(report["files"], ["data999.ksd"])

    def test_purge_removes_slots_but_keeps_logs(self):
        self.write("data999.ksd")
        self.write("krkr.console.log")
        report, message, code = run_steps.savedata_decision(
            self.root, False, True, True)
        self.assertIsNone(code)
        self.assertEqual(report["purged"], ["data999.ksd"])
        self.assertIn("data999.ksd", message)
        self.assertFalse((self.savedata / "data999.ksd").exists())
        self.assertTrue((self.savedata / "krkr.console.log").exists())

    def test_purge_is_refused_on_a_non_private_copy(self):
        self.write("data999.ksd")
        _, message, code = run_steps.savedata_decision(
            self.root, False, True, False)
        self.assertEqual(code, 2)
        self.assertIn("私有副本", message)
        self.assertTrue((self.savedata / "data999.ksd").exists())


if __name__ == "__main__":
    unittest.main()
