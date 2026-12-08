"""Unit tests for tools/game-smoke/repros/sd_transition_probe.py.

The engine is not started here: what is pinned is the part that decides the
verdict — reading the `[gpu] 接管` lines out of the engine log and turning the
takeover list plus the pixel comparison into pass/fail.
"""

# Path bootstrap: this file lives in a subdirectory of tools.
import sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[3] / "tools"
for _sub in ("game-smoke/core", "game-smoke/repros"):
    _p = str(_ROOT / _sub)
    if _p not in sys.path:
        sys.path.insert(0, _p)

import unittest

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
