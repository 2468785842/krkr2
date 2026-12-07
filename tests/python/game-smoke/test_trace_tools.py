"""Unit tests for tools/trace: pure helpers only, no engine process.

The trace tools that must boot an engine (headless_probe, headless_mcp_probe,
headless_determinism) are covered by the ctest integration entries; here we
pin the comparison logic that decides "same or diverged".
"""

# Path bootstrap: this file lives in a subdirectory of tools.
import sys as _sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[3] / "tools"
for _sub in ("game-smoke/core", "trace"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)
import struct
import tempfile
import unittest
from pathlib import Path

import diff_exec_trace
import headless_checkpoint
import headless_compare
import headless_diff
import headless_playthrough


class FakeClient:
    """足够 position()/visible_names() 使用的假客户端。"""

    def __init__(self, storage="a.ks", line="7", layers=None):
        self._text = {"storage": storage, "line": line}
        self._layers = layers or {}

    def state(self, layers=True, text=False):
        result = {"windows": [{"layers": self._layers}]}
        if text:
            result["text"] = self._text
        return result


class ExecTraceTest(unittest.TestCase):
    def write(self, tmp, name, lines):
        path = Path(tmp) / name
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        return path

    def test_parse_events_keeps_matching_lines_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = self.write(tmp, "t.log", [
                "[tjs-exec] C 1 loc=1 n=foo",
                "noise without marker",
                "[cial-exec] R 2 v=1",
            ])
            events = diff_exec_trace.parse_events(path)
            self.assertEqual([event[1] for event in events], ["C", "R"])

    def test_same_stream_canonicalizes_equal(self):
        with tempfile.TemporaryDirectory() as tmp:
            a = self.write(tmp, "a.log", ["[tjs-exec] C 1 loc=1 n=foo this=#1"])
            b = self.write(tmp, "b.log", ["[tjs-exec] C 1 loc=1 n=bar this=#2"])
            left = diff_exec_trace.canonicalize(
                diff_exec_trace.parse_events(a), False, False)
            right = diff_exec_trace.canonicalize(
                diff_exec_trace.parse_events(b), False, False)
            self.assertEqual(left, right)

    def test_keeping_names_exposes_the_difference(self):
        with tempfile.TemporaryDirectory() as tmp:
            a = self.write(tmp, "a.log", ["[tjs-exec] C 1 loc=1 n=foo"])
            b = self.write(tmp, "b.log", ["[tjs-exec] C 1 loc=1 n=bar"])
            left = diff_exec_trace.canonicalize(
                diff_exec_trace.parse_events(a), True, False)
            right = diff_exec_trace.canonicalize(
                diff_exec_trace.parse_events(b), True, False)
            self.assertNotEqual(left, right)

    def test_condition_normalization(self):
        self.assertEqual(diff_exec_trace.canonical_cond("x cond=Integer(1)"), "1")
        self.assertEqual(diff_exec_trace.canonical_cond("x cond=0"), "0")
        self.assertIsNone(diff_exec_trace.canonical_cond("no condition here"))


class HeadlessDiffTest(unittest.TestCase):
    def test_reports_text_and_layer_differences(self):
        left = {"frame": {"hash": 1}, "text": {"storage": "a.ks", "line": "1"},
                "layers": [{"name": "bg", "x": 0, "y": 0, "w": 10, "h": 10}]}
        right = {"frame": {"hash": 2}, "text": {"storage": "a.ks", "line": "2"},
                 "layers": [{"name": "bg", "x": 0, "y": 5, "w": 10, "h": 10}]}
        lines = "\n".join(headless_diff.describe_difference(left, right))
        self.assertIn("text[line]", lines)
        self.assertIn("bg", lines)

    def test_pixel_only_difference_is_stated(self):
        same = {"frame": {"hash": 1}, "text": {}, "layers": []}
        other = {"frame": {"hash": 2}, "text": {}, "layers": []}
        self.assertIn("pixels", headless_diff.describe_difference(same, other)[0])


class CompareTest(unittest.TestCase):
    def test_layer_diff_classifies(self):
        diff = headless_compare.layer_diff(
            {"a": {"x": 0}, "b": {"x": 0}}, {"b": {"x": 0, "y": 1}, "c": {}})
        self.assertEqual(diff["only_left"], ["a"])
        self.assertEqual(diff["only_right"], ["c"])
        self.assertEqual([item["name"] for item in diff["changed"]], ["b"])

    def test_position_format(self):
        self.assertEqual(headless_compare.position(FakeClient("x.ks", "3")), "x.ks:3")
        self.assertIsNone(headless_compare.position(FakeClient(storage=None)))


class CheckpointTest(unittest.TestCase):
    def test_position_and_visible_names(self):
        tree = {"name": "bg", "visible": True,
                "children": [{"name": "hidden", "visible": False},
                             {"name": "text", "visible": True}]}
        client = FakeClient("a.ks", "9", tree)
        self.assertEqual(headless_checkpoint.position(client), "a.ks:9")
        self.assertEqual(headless_checkpoint.visible_names(client), {"bg", "text"})


class PlaythroughTest(unittest.TestCase):
    def test_script_errors_are_collected(self):
        stderr = "ok line\nScript Error: boom\nmore noise"
        self.assertEqual(headless_playthrough.script_errors(stderr),
                         ["Script Error: boom"])

    def test_position_from_state(self):
        self.assertEqual(
            headless_playthrough.position({"text": {"storage": "s.ks", "line": "4"}}),
            "s.ks:4")
        self.assertIsNone(headless_playthrough.position({"text": {}}))

    def test_visible_layers_uses_absolute_centres(self):
        tree = {"name": "root", "left": 10, "top": 20, "width": 100, "height": 50,
                "visible": True,
                "children": [{"name": "kid", "left": 5, "top": 5, "width": 10,
                              "height": 10, "visible": True}]}
        client = FakeClient(layers=tree)
        found = headless_playthrough.visible_layers(client)
        self.assertEqual(found["kid"], (20, 30))


class CaseRulesTest(unittest.TestCase):
    """Cases must stay machine-independent: no absolute paths from the author."""

    def setUp(self):
        import sys
        sys.path.insert(0, str(_pathlib.Path(__file__).resolve().parents[3]
                               / "tools" / "reference-exe" / "frida"))
        import diff as reference_diff
        self.diff_mod = reference_diff

    def test_placeholder_covers_both_sides(self):
        prefixes = self.diff_mod.expand_prefixes(["{game_root}/"], [r"D:\work\game"])
        self.assertIn("file://./d/work/game/", prefixes)   # original's local URL
        self.assertIn("d:\\work\\game\\", prefixes)        # candidate's native path

    def test_shipped_cases_have_no_absolute_paths(self):
        cases = _pathlib.Path(__file__).resolve().parents[3] / "tools" / "reference-exe" / "cases"
        leaks = []
        for case in cases.glob("*.json"):
            text = case.read_text(encoding="utf-8")
            for marker in ("{game_root}",):
                text = text.replace(marker, "")
            if "file://./" in text or ":\\\\" in text:
                leaks.append(case.name)
        self.assertEqual(leaks, [], f"cases embed absolute paths: {leaks}")


if __name__ == "__main__":
    unittest.main()
