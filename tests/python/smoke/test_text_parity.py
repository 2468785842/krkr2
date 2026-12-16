"""tools/trace/text_parity.py 的纯逻辑测试（不启动引擎）。

判据本身是 C1（文字区域 max_delta<=1 且超阈 0），这里固定住区域解析、差值统计、
接管识别与判定分支，避免工具"看起来跑了"却放过差异。
"""

import struct
import sys
import tempfile
import unittest
from pathlib import Path

_REPO = Path(__file__).resolve().parents[3]
for _path in (str(_REPO / "tests" / "smoke" / "core"),
              str(_REPO / "tools" / "trace")):
    if _path not in sys.path:
        sys.path.insert(0, _path)

import text_parity  # noqa: E402


def write_bmp(path, width, height, pixel_fn):
    """最小的 24 位 BMP：像素按自下而上写入，与 pixel_diff.decode 的假设一致。"""
    stride = ((width * 3 + 3) // 4) * 4
    body = bytearray()
    for y in range(height - 1, -1, -1):
        row = bytearray()
        for x in range(width):
            row.extend(pixel_fn(x, y))
        row.extend(b"\x00" * (stride - width * 3))
        body.extend(row)
    offset = 14 + 40
    header = b"BM" + struct.pack("<IHHI", offset + len(body), 0, 0, offset)
    info = struct.pack("<IiiHHIIiiII", 40, width, height, 1, 24, 0,
                       len(body), 2835, 2835, 0, 0)
    Path(path).write_bytes(header + info + bytes(body))


class RegionParseTests(unittest.TestCase):
    def test_fractional_region_maps_to_pixels(self):
        self.assertEqual(text_parity.parse_region("0.10,0.60,0.80,0.30",
                                                  1280, 720),
                         (128, 432, 1152, 648))

    def test_pixel_region_is_used_verbatim(self):
        self.assertEqual(text_parity.parse_region("10,20,30,40", 1280, 720),
                         (10, 20, 40, 60))

    def test_region_is_clipped_to_the_frame(self):
        self.assertEqual(text_parity.parse_region("0,0,5000,5000", 100, 50),
                         (0, 0, 100, 50))

    def test_bad_region_is_a_usage_error(self):
        for spec in ("1,2,3", "a,b,c,d", "0,0,0,0"):
            with self.assertRaises(text_parity.UsageError):
                text_parity.parse_region(spec, 100, 100)


class RegionDiffTests(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.dir = Path(self._tmp.name)

    def _pair(self, left, right):
        a = self.dir / "a.bmp"
        b = self.dir / "b.bmp"
        write_bmp(a, 8, 8, left)
        write_bmp(b, 8, 8, right)
        return a, b

    def test_identical_frames_have_no_delta(self):
        a, b = self._pair(lambda x, y: (10, 20, 30), lambda x, y: (10, 20, 30))
        diff = text_parity.region_diff(a, b, "0,0,1,1")
        self.assertEqual(diff["max_delta"], 0)
        self.assertEqual(diff["over_threshold"], 0)
        self.assertIsNone(diff["bbox"])
        # 整块同色：非背景像素为 0，判定会用这一点拦住"两边都空白"的假通过。
        self.assertEqual(diff["non_background"], 0)

    def test_single_step_delta_stays_under_the_gate(self):
        a, b = self._pair(lambda x, y: (10, 20, 30),
                          lambda x, y: (11, 20, 30) if (x, y) == (7, 7)
                          else (10, 20, 30))
        diff = text_parity.region_diff(a, b, "0,0,1,1")
        self.assertEqual(diff["max_delta"], 1)
        self.assertEqual(diff["over_threshold"], 0)
        self.assertEqual(diff["bbox"], [7, 7, 8, 8])

    def test_delta_over_the_threshold_is_counted(self):
        a, b = self._pair(lambda x, y: (10, 20, 30),
                          lambda x, y: (16, 20, 30) if (x, y) == (3, 4)
                          else (10, 20, 30))
        diff = text_parity.region_diff(a, b, "0,0,1,1")
        self.assertEqual(diff["max_delta"], 6)
        self.assertEqual(diff["over_threshold"], 1)

    def test_region_restricts_the_comparison(self):
        # 差异只在右下角，取左上角区域时应当看不到它。
        a, b = self._pair(lambda x, y: (0, 0, 0),
                          lambda x, y: (90, 0, 0) if x >= 4 and y >= 4
                          else (0, 0, 0))
        self.assertEqual(text_parity.region_diff(a, b, "0,0,0.5,0.5")
                         ["max_delta"], 0)
        self.assertEqual(text_parity.region_diff(a, b, "0,0,1,1")["max_delta"],
                         90)


class EvidenceTierTests(unittest.TestCase):
    """t44：GPU 是否参与不能靠"这台机器应该有 GPU"假定，要有日志证据。"""

    def test_text_takeover_gives_gpu_tier(self):
        self.assertEqual(
            text_parity.evidence_tier(["ApplyColorMap_d"], []),
            "gpu")

    def test_engine_route_line_gives_software_tier(self):
        lines = ["[text] route=slow(ApplyColorMap family) reason=x"]
        self.assertEqual(text_parity.evidence_tier([], lines), "software")

    def test_missing_evidence_degrades_to_software_not_failure(self):
        # CPU-only 环境：没有接管行、也没有 route 行（没开 KRKR2_GPU_STATS）。
        self.assertEqual(text_parity.evidence_tier([], ["noise"]), "software")


class ObservableTests(unittest.TestCase):
    def test_takeovers_are_collected_by_method_name(self):
        lines = ["[gpu] 接管 FillARGB", "[gpu] 接管 ApplyColorMap (1280x720)",
                 "[gpu] 接管 ApplyColorMap_d", "noise"]
        self.assertEqual(text_parity.parse_takeovers(lines),
                         {"FillARGB", "ApplyColorMap", "ApplyColorMap_d"})

    def test_upload_stats_take_the_last_cumulative_line(self):
        lines = [
            "[gpu-stats] uploads=200 bytes=611MB static=0 1280x720",
            "[gpu-stats] uploads=400 bytes=1245MB static=0 1280x720",
        ]
        stats = text_parity.parse_upload_stats(lines)
        self.assertTrue(stats["reported"])
        self.assertEqual(stats["uploads"], 400)
        self.assertEqual(stats["bytes_mb"], 1245)
        self.assertEqual(stats["sizes"], ["1280x720"])

    def test_upload_stats_absent_is_not_a_failure(self):
        stats = text_parity.parse_upload_stats(["nothing here"])
        self.assertFalse(stats["reported"])
        self.assertEqual(stats["uploads"], 0)


def sample(index=0, serial_sw=5, serial_hw=5, max_delta=0, over=0,
           non_background=5000, dialog="hello"):
    return {
        "index": index,
        "serial_a": serial_sw,
        "serial_b": serial_hw,
        "dialog_text": dialog,
        "diff": {"max_delta": max_delta, "over_threshold": over,
                 "bbox": None, "non_background": non_background},
    }


class EvaluateTests(unittest.TestCase):
    def test_matching_samples_pass(self):
        passed, reasons = text_parity.evaluate([sample(), sample(index=1,
                                                                serial_sw=9,
                                                                serial_hw=9)],
                                               max_delta=1)
        self.assertTrue(passed, reasons)

    def test_over_threshold_pixel_fails(self):
        passed, reasons = text_parity.evaluate([sample(max_delta=1, over=3)],
                                               max_delta=1)
        self.assertFalse(passed)
        self.assertTrue(any("超阈像素" in reason for reason in reasons))

    def test_max_delta_over_gate_fails(self):
        passed, reasons = text_parity.evaluate([sample(max_delta=2)],
                                               max_delta=1)
        self.assertFalse(passed)
        self.assertTrue(any("max_delta" in reason for reason in reasons))

    def test_serial_mismatch_fails(self):
        passed, reasons = text_parity.evaluate([sample(serial_sw=5,
                                                       serial_hw=6)],
                                               max_delta=1)
        self.assertFalse(passed)
        self.assertTrue(any("帧序号" in reason for reason in reasons))

    def test_blank_region_is_not_a_pass(self):
        passed, reasons = text_parity.evaluate([sample(non_background=0)],
                                               max_delta=1)
        self.assertFalse(passed)
        self.assertTrue(any("判据无效" in reason for reason in reasons))

    def test_missing_dialogue_is_not_a_pass(self):
        passed, reasons = text_parity.evaluate([sample(dialog=None)],
                                               max_delta=1)
        self.assertFalse(passed)
        self.assertTrue(any("没有出现对话文本" in reason for reason in reasons))

    def test_decode_error_is_reported(self):
        broken = sample()
        broken["diff"] = {"error": "尺寸不同"}
        passed, reasons = text_parity.evaluate([broken], max_delta=1)
        self.assertFalse(passed)
        self.assertTrue(any("尺寸不同" in reason for reason in reasons))


if __name__ == "__main__":
    unittest.main()
