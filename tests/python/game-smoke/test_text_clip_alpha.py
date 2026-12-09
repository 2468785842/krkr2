"""backend_evidence 与 text-clip-alpha 判据的纯逻辑测试（不启动引擎）。

t44 的核心约束：**后端不可用时降级证据级别，但不降低像素判据**。这里固定住两件事：
①证据分级（gpu / software / 无）；②用例的汇总规则（不许用另一侧的通过掩盖有证据一侧的
像素差异，也不许在两侧都无证据时放行）。
"""

import sys
import unittest
from pathlib import Path

_ROOT = Path(__file__).resolve().parents[3] / "tools"
for _sub in ("game-smoke/core", "game-smoke/repros"):
    _path = str(_ROOT / _sub)
    if _path not in sys.path:
        sys.path.insert(0, _path)

import backend_evidence  # noqa: E402
import text_clip_alpha_repro  # noqa: E402

TEXT_METHODS = set(text_clip_alpha_repro.TEXT_TAKEOVERS)
ROUTE_LINE = ("[text] route=slow(ApplyColorMap family) "
              "reason=render-manager-reports-software")
TAKEOVER_LINE = "[gpu] 接管 ApplyColorMap_d（8bit 覆盖率查表合成）"


class EvidenceTests(unittest.TestCase):
    def test_gpu_tier_from_takeover_line_with_fullwidth_paren(self):
        tier, detail = backend_evidence.classify([TAKEOVER_LINE], TEXT_METHODS)
        self.assertEqual(tier, "gpu")
        self.assertIn("ApplyColorMap_d", detail)

    def test_non_text_takeover_does_not_count_for_text_methods(self):
        # FillARGB 被接管不能证明"文字路径跑了"。
        tier, _ = backend_evidence.classify(["[gpu] 接管 FillARGB"],
                                            TEXT_METHODS)
        self.assertIsNone(tier)

    def test_software_tier_from_engine_route_line(self):
        tier, detail = backend_evidence.classify([ROUTE_LINE], TEXT_METHODS)
        self.assertEqual(tier, "software")
        self.assertIn("route=slow", detail)

    def test_no_evidence_returns_none(self):
        self.assertEqual(backend_evidence.classify(["noise"], TEXT_METHODS),
                         (None, None))

    def test_fast_path_counter_counts_as_gpu_tier(self):
        tier, _ = backend_evidence.classify(["[text] fast-path glyphs=7"],
                                            TEXT_METHODS)
        self.assertEqual(tier, "gpu")

    def test_takeover_methods_are_deduplicated_in_order(self):
        lines = ["[gpu] 接管 ApplyColorMap_d", "[gpu] 接管 FillARGB",
                 "[gpu] 接管 ApplyColorMap_d"]
        self.assertEqual(backend_evidence.takeover_methods(lines),
                         ["ApplyColorMap_d", "FillARGB"])


def result(renderer, tier, failures=()):
    return {"renderer": renderer, "tier": tier,
            "detail": f"{tier} evidence", "failures": list(failures),
            "image": f"{renderer}.bmp"}


class JudgeTests(unittest.TestCase):
    def test_software_only_environment_passes(self):
        # CPU-only 机器：hardware 侧没有接管证据，software 侧是 software 级证据。
        failures, evidence, notes = text_clip_alpha_repro.judge(
            [result("software", "software"),
             result("hardware", None)])
        self.assertEqual(failures, [])
        self.assertEqual([entry[1] for entry in evidence], ["software"])
        self.assertTrue(any("hardware" in note and "不计入" in note
                            for note in notes))

    def test_both_backends_pass_keeps_both_tiers(self):
        failures, evidence, _ = text_clip_alpha_repro.judge(
            [result("software", "software"), result("hardware", "gpu")])
        self.assertEqual(failures, [])
        self.assertEqual([entry[1] for entry in evidence], ["software", "gpu"])

    def test_pixel_mismatch_on_gpu_side_is_not_masked(self):
        failures, _, _ = text_clip_alpha_repro.judge(
            [result("software", "software"),
             result("hardware", "gpu", ["裁剪行与参考行有 23 列不同"])])
        self.assertTrue(any("hardware" in failure and "23 列" in failure
                            for failure in failures))

    def test_no_evidence_at_all_fails(self):
        failures, evidence, _ = text_clip_alpha_repro.judge(
            [result("software", None), result("hardware", None)])
        self.assertEqual(evidence, [])
        self.assertTrue(any("两侧都没有提供路径证据" in failure
                            for failure in failures))

    def test_unavailable_side_is_tolerated_in_auto_mode(self):
        failures, evidence, notes = text_clip_alpha_repro.judge(
            [result("software", "software"),
             {"renderer": "hardware", "unavailable": "no device"}])
        self.assertEqual(failures, [])
        self.assertEqual(len(evidence), 1)
        self.assertTrue(any("不可用" in note for note in notes))

    def test_require_gpu_rejects_software_only_environment(self):
        failures, _, _ = text_clip_alpha_repro.judge(
            [result("software", "software"), result("hardware", None)],
            require_gpu=True)
        self.assertTrue(any("--require-gpu" in failure for failure in failures))

    def test_require_gpu_accepts_gpu_evidence(self):
        failures, _, _ = text_clip_alpha_repro.judge(
            [result("software", "software"), result("hardware", "gpu")],
            require_gpu=True)
        self.assertEqual(failures, [])


if __name__ == "__main__":
    unittest.main()
