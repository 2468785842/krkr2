"""GPU repeats compare independent frame and window captures."""
import contextlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "smoke" / "repros"))
import universal_transition_probe as probe


class TransitionTests(unittest.TestCase):
    def capture(self, delta=0, missing=False):
        def run(engine, output, tag, renderer, kind, *args):
            if missing and tag == "gpu-window-r2":
                raise OSError("missing")
            return dict(tag=tag, kind=kind, renderer=renderer, screenshot=tag,
                        tier="gpu", detail="", takeover=probe.EXPECTED, fallback=[])

        diff = dict(max_delta=delta, over_threshold=0, bbox=None)
        with tempfile.TemporaryDirectory() as directory, \
                patch.object(probe, "run", side_effect=run) as calls, \
                patch.object(probe, "repo_untracked", return_value=set()), \
                patch.object(probe.pixel_diff, "compare", return_value=diff) as compare, \
                patch.object(probe, "ensure_utf8_console"), patch.dict(probe.os.environ), \
                contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            code = probe.main(["--engine", sys.executable, "--output-dir", directory, "--json"])
            self.assertEqual(calls.call_count, 4)
            for call in compare.call_args_list:
                self.assertNotEqual(call.args[0], call.args[1])
            report = Path(directory) / "universal-transition-report.json"
            return code, json.loads(report.read_text(encoding="utf-8"))

    def test_both_outputs(self):
        code, report = self.capture()
        self.assertEqual(code, 0)
        self.assertEqual(set(report["comparisons"]), {"frame", "window"})
        self.assertEqual(len(report["determinism"]), 2)

    def test_missing_or_changed_capture_fails(self):
        self.assertEqual(self.capture(missing=True)[0], 1)
        self.assertEqual(self.capture(delta=1)[0], 1)
