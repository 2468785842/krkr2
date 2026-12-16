"""Unit tests for tests/smoke/repros/sd_transition_probe.py.

The engine is not started here: what is pinned is the part that decides the
verdict — reading the `[gpu] 接管` lines out of the engine log and turning the
takeover list plus the pixel comparison into pass/fail.
"""

# Path bootstrap: imports from tests/smoke; this file lives in tests/python/smoke.
import sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[3] / "tests" / "smoke"
for _sub in ("core", "repros"):
    _p = str(_ROOT / _sub)
    if _p not in sys.path:
        sys.path.insert(0, _p)

import unittest

import backend_evidence
import sd_transition_probe


class TakeoverNamesTest(unittest.TestCase):
    def test_reads_only_takeover_lines(self):
        log = "\n".join([
            "[gpu] 接管 AlphaBlend (240x60)",
            "[gpu] 接管 ConstAlphaBlend_SD_d",
            "[gpu] 回退 ConstAlphaBlend_SD_a：取不到 opacity 参数",
            "noise",
            "[gpu] 接管 ConstAlphaBlend_SD",
        ])
        found = sd_transition_probe.takeover_names(log)
        self.assertIn("ConstAlphaBlend_SD_d", found)
        self.assertIn("ConstAlphaBlend_SD", found)
        # A fallback line must not count as a takeover of the _a variant.
        self.assertNotIn("ConstAlphaBlend_SD_a", found)
        # Other methods that do get taken over stay in the raw set; the verdict
        # only looks at EXPECTED.
        self.assertIn("AlphaBlend", found)

    def test_empty_log_has_no_takeovers(self):
        self.assertEqual(sd_transition_probe.takeover_names(""), set())

    def test_expected_set_names_all_three_variants(self):
        self.assertEqual(sorted(sd_transition_probe.EXPECTED),
                         ["ConstAlphaBlend_SD", "ConstAlphaBlend_SD_a",
                          "ConstAlphaBlend_SD_d"])


class EvidenceTierTest(unittest.TestCase):
    """证据分级：与 backend_evidence 同一口径（t44/t45）。"""

    def test_gpu_side_marks_gpu_tier(self):
        tier, detail = backend_evidence.classify_run(
            ["[gpu] 接管 ConstAlphaBlend_SD_d"], "hardware",
            set(sd_transition_probe.EXPECTED))
        self.assertEqual(tier, "gpu")
        self.assertIn("ConstAlphaBlend_SD_d", detail)

    def test_software_renderer_counts_as_software_tier(self):
        tier, detail = backend_evidence.classify_run([], "software", set())
        self.assertEqual(tier, "software")

    def test_hardware_without_takeover_has_no_evidence(self):
        tier, _ = backend_evidence.classify_run([], "hardware", set())
        self.assertIsNone(tier)

    def test_other_methods_do_not_count(self):
        # 只看 SD 三件：别的接管行不能当成本用例的证据。
        tier, _ = backend_evidence.classify_run(
            ["[gpu] 接管 AlphaBlend"], "hardware",
            set(sd_transition_probe.EXPECTED))
        self.assertIsNone(tier)


class JudgeTest(unittest.TestCase):
    """judge()：默认降级，不硬要求接管；像素判据不被另一侧掩盖。"""

    def results(self, software_tier="software", hardware_tier="gpu"):
        return [
            {"renderer": "software", "tier": software_tier, "detail": "sw"},
            {"renderer": "hardware", "tier": hardware_tier, "detail": "hw"},
        ]

    def test_default_passes_without_takeover(self):
        failures, evidence, notes = sd_transition_probe.judge(
            self.results(hardware_tier=None), None)
        self.assertEqual(failures, [])
        self.assertEqual(len(evidence), 1)  # only the software side counts
        self.assertTrue(any("没有可用证据" in note for note in notes))

    def test_require_gpu_fails_without_takeover(self):
        failures, _, _ = sd_transition_probe.judge(
            self.results(hardware_tier=None), None, require_gpu=True)
        self.assertTrue(any("--require-gpu" in item for item in failures))

    def test_no_evidence_at_all_fails(self):
        failures, _, _ = sd_transition_probe.judge(
            [{"renderer": "hardware", "tier": None, "detail": None}], None)
        self.assertTrue(any("两侧都没有" in item for item in failures))

    def test_unavailable_side_is_only_a_note(self):
        failures, evidence, notes = sd_transition_probe.judge(
            [{"renderer": "software", "tier": "software", "detail": "sw"},
             {"renderer": "hardware", "unavailable": "renderer not registered"}],
            None)
        self.assertEqual(failures, [])
        self.assertEqual(len(evidence), 1)
        self.assertTrue(any("不可用" in note for note in notes))

    def test_pixel_failure_is_not_masked_by_the_other_side(self):
        failures, _, _ = sd_transition_probe.judge(
            self.results(),
            {"max_delta": 9, "over_threshold": 12, "total": 100,
             "ratio": 0.12, "bbox": [0, 0, 2, 2]})
        self.assertTrue(any("超阈" in item for item in failures))

    def test_pixel_error_fails(self):
        failures, _, _ = sd_transition_probe.judge(self.results(),
                                                   {"error": "size mismatch"})
        self.assertTrue(any("size mismatch" in item for item in failures))


class VerdictTest(unittest.TestCase):
    """The verdict needs both halves: pixels and takeover."""

    def verdict(self, comparison, taken):
        missing = [name for name in sd_transition_probe.EXPECTED
                   if name not in taken]
        pixels_ok = ("error" not in comparison
                     and comparison["over_threshold"] == 0)
        return bool(pixels_ok and not missing), missing

    def test_pixels_and_takeover_together_pass(self):
        taken = set(sd_transition_probe.EXPECTED)
        passed, missing = self.verdict({"max_delta": 1, "over_threshold": 0},
                                       taken)
        self.assertTrue(passed)
        self.assertEqual(missing, [])

    def test_pixels_alone_do_not_pass(self):
        passed, missing = self.verdict({"max_delta": 0, "over_threshold": 0},
                                       set())
        self.assertFalse(passed)
        self.assertEqual(len(missing), 3)

    def test_takeover_alone_does_not_pass(self):
        passed, _ = self.verdict({"max_delta": 9, "over_threshold": 17},
                                 set(sd_transition_probe.EXPECTED))
        self.assertFalse(passed)

    def test_decode_error_is_a_failure(self):
        passed, _ = self.verdict({"error": "size mismatch"},
                                 set(sd_transition_probe.EXPECTED))
        self.assertFalse(passed)


if __name__ == "__main__":
    unittest.main()
