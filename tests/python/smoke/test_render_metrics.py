import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools" / "trace"))

import render_metrics  # noqa: E402


def line(frame, ops=1.0, **extra):
    payload = {
        "schema": "render-metrics/1",
        "frame": frame,
        "ops": {"fill": {"calls": 2, "cpu_us": ops}},
        "memory": {"texture_peak_bytes": 1024},
    }
    payload.update(extra)
    return "[render-metrics] " + json.dumps(payload)


class RenderMetricsTest(unittest.TestCase):
    def test_parse_ignores_unrelated_lines_and_reads_run_header(self):
        header = {"schema": "render-metrics/1", "type": "run", "host": "headless",
                  "build": {"commit": "abc", "dirty": False}}
        lines = [
            "noise",
            "[render-metrics-run] " + json.dumps(header),
            line(0),
            "bad [render-metrics] {not json",
            line(1),
        ]
        got_header, records = render_metrics.parse_lines(lines)
        self.assertEqual(got_header["host"], "headless")
        self.assertEqual([r["frame"] for r in records], [0, 1])

    def test_warmup_excludes_frames_and_computes_percentiles(self):
        records = [json.loads(line(i, ops=float(i)).split(" ", 1)[1])
                   for i in range(1, 21)]
        summary = render_metrics.analyze(records, warmup=10)
        self.assertEqual(summary["frames_total"], 20)
        self.assertEqual(summary["frames_included"], 10)
        self.assertEqual(summary["first_frame"], 11)
        metric = summary["metrics"]["ops.fill.cpu_us"]
        self.assertEqual(metric["n"], 10)
        self.assertAlmostEqual(metric["mean"], 15.5)
        self.assertAlmostEqual(metric["min"], 11.0)
        self.assertAlmostEqual(metric["max"], 20.0)
        self.assertGreaterEqual(metric["p95"], metric["p50"])

    def test_memory_raw_texture_and_rss_fields_are_flattened(self):
        record = json.loads(line(
            1, memory={
                "texture_bytes": 2048,
                "raw_texture_bytes": 1024,
                "rss_bytes": 4096,
                "rss_peak_bytes": 8192,
            }).split(" ", 1)[1])
        summary = render_metrics.analyze([record])
        self.assertEqual(summary["metrics"]["memory.raw_texture_bytes"]["mean"], 1024.0)
        self.assertEqual(summary["metrics"]["memory.rss_peak_bytes"]["mean"], 8192.0)

    def test_missing_fields_are_absent_not_zero(self):
        records = [json.loads(line(1).split(" ", 1)[1])]
        summary = render_metrics.analyze(records)
        self.assertIn("ops.fill.cpu_us", summary["metrics"])
        self.assertNotIn("timing.snapshot_us", summary["metrics"])

    def test_compare_reports_shared_metrics_and_delta(self):
        base = render_metrics.analyze([
            json.loads(line(i, ops=10.0).split(" ", 1)[1]) for i in range(1, 5)
        ])
        cand = render_metrics.analyze([
            json.loads(line(i, ops=15.0).split(" ", 1)[1]) for i in range(1, 5)
        ])
        rows = render_metrics.compare(base, cand)
        fill = next(r for r in rows if r["metric"] == "ops.fill.cpu_us")
        self.assertAlmostEqual(fill["base_mean"], 10.0)
        self.assertAlmostEqual(fill["cand_mean"], 15.0)
        self.assertAlmostEqual(fill["mean_delta_pct"], 50.0)
        self.assertIn("ops.fill.cpu_us", render_metrics.format_table(rows))

    def test_cli_summarize_and_compare_round_trip(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            log = root / "run.log"
            log.write_text("\n".join([
                "[render-metrics-run] " + json.dumps(
                    {"schema": "render-metrics/1", "type": "run"}),
                line(1, ops=4.0), line(2, ops=6.0), line(3, ops=8.0),
            ]) + "\n", encoding="utf-8")
            baseline = root / "base.json"
            candidate = root / "cand.json"
            table = root / "table.md"
            self.assertEqual(render_metrics.main(
                ["summarize", str(log), "--warmup", "1", "--out", str(baseline)]), 0)
            self.assertEqual(render_metrics.main(
                ["summarize", str(log), "--warmup", "0", "--out", str(candidate)]), 0)
            self.assertEqual(render_metrics.main(
                ["compare", str(baseline), str(candidate),
                 "--markdown-out", str(table)]), 0)
            self.assertIn("ops.fill.cpu_us", table.read_text(encoding="utf-8"))
            self.assertEqual(render_metrics.main(
                ["summarize", str(root / "missing.log")]), 1)


if __name__ == "__main__":
    unittest.main()
