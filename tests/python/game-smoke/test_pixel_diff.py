import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
TOOL = REPO / "tools/game-smoke/core/pixel_diff.py"


def write_bmp(path, width, height, pixels):
    """写一张 32bpp BGRA、自下而上的最小 BMP。pixels 按行优先给出。"""
    stride = width * 4
    body = bytearray()
    for y in range(height - 1, -1, -1):
        body += pixels[y * stride:(y + 1) * stride]
    header = b"BM" + struct.pack("<IHHI", 14 + 40 + len(body), 0, 0, 14 + 40)
    info = struct.pack("<IiiHHIIiiII", 40, width, height, 1, 32, 0,
                       len(body), 2835, 2835, 0, 0)
    path.write_bytes(header + info + bytes(body))


class PixelDiffTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.base = bytearray(2 * 2 * 4)
        for i in range(4):
            self.base[i * 4 + 0] = 10 * i
            self.base[i * 4 + 3] = 255
        write_bmp(self.dir / "a.bmp", 2, 2, self.base)

    def tearDown(self):
        self.tmp.cleanup()

    def run_tool(self, a, b, threshold=None):
        cmd = [sys.executable, str(TOOL), str(a), str(b)]
        if threshold is not None:
            cmd += ["--threshold", str(threshold)]
        return subprocess.run(cmd, capture_output=True, text=True,
                              encoding="utf-8", errors="replace")

    def test_identical_frames_pass(self):
        write_bmp(self.dir / "b.bmp", 2, 2, self.base)
        result = self.run_tool(self.dir / "a.bmp", self.dir / "b.bmp")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("max_delta=0", result.stdout)

    def test_rounding_difference_within_threshold_passes(self):
        touched = bytearray(self.base)
        touched[0] += 2
        write_bmp(self.dir / "b.bmp", 2, 2, touched)
        result = self.run_tool(self.dir / "a.bmp", self.dir / "b.bmp",
                               threshold=2)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_visible_difference_fails_with_bbox(self):
        # byte 5 属于 (x=1, y=0) 那个像素的第二个通道。
        touched = bytearray(self.base)
        touched[5] = 200
        write_bmp(self.dir / "b.bmp", 2, 2, touched)
        result = self.run_tool(self.dir / "a.bmp", self.dir / "b.bmp")
        self.assertEqual(result.returncode, 1)
        self.assertIn("bbox=[1, 0, 2, 1]", result.stdout)

    def test_missing_frame_is_reported_but_common_ones_compared(self):
        (self.dir / "a").mkdir()
        (self.dir / "b").mkdir()
        write_bmp(self.dir / "a" / "one.bmp", 2, 2, self.base)
        write_bmp(self.dir / "a" / "two.bmp", 2, 2, self.base)
        write_bmp(self.dir / "b" / "one.bmp", 2, 2, self.base)
        result = self.run_tool(self.dir / "a", self.dir / "b")
        self.assertEqual(result.returncode, 1)
        self.assertIn("only in A: two.bmp", result.stdout)
        self.assertIn("one.bmp: max_delta=0", result.stdout)

    def test_size_mismatch_is_reported(self):
        write_bmp(self.dir / "b.bmp", 3, 2, bytearray(3 * 2 * 4))
        result = self.run_tool(self.dir / "a.bmp", self.dir / "b.bmp")
        self.assertEqual(result.returncode, 1)
        self.assertIn("size mismatch", result.stdout)


if __name__ == "__main__":
    unittest.main()
