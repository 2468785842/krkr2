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
import json
import struct
import tempfile
import unittest
from pathlib import Path

import diff_exec_trace
import headless_checkpoint
import headless_compare
import headless_diff
import headless_playthrough
import scene_matrix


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


DISPATCH_SNIPPET = """
    Info[bmCopy].Init(mgr, "Copy", "CopyColor", "ConstAlphaBlend",
                      "ConstAlphaBlend");
    Info[bmCopyOnAlpha].Init(mgr, "CopyOpaqueImage", "CopyColor",
                             "ConstAlphaBlend_d", "ConstAlphaBlend_d");
    Info[bmCopyOnAddAlpha].Init(mgr, "CopyOpaqueImage", nullptr,
                                "ConstAlphaBlend_a", "ConstAlphaBlend_a");
    Info[bmAlpha].Init(mgr, nullptr, nullptr, "AlphaBlend", "AlphaBlend");
    Info[bmAlphaOnAlpha].Init(mgr, nullptr, nullptr, "AlphaBlend_d",
                              "AlphaBlend_d");
    Info[bmAlphaOnAddAlpha].Init(mgr, nullptr, nullptr, "AlphaBlend_a",
                                 "AlphaBlend_a");
    Info[bmAddAlphaOnAddAlpha].Init(mgr, nullptr, nullptr,
                                    "AdditiveAlphaBlend_a",
                                    "AdditiveAlphaBlend_a");
    Info[bmAddAlphaOnAlpha].Init(mgr, nullptr, nullptr, nullptr, nullptr);
    Info[bmMul].Init(mgr, nullptr, nullptr, "MulBlend", "MulBlend_HDA");
    Info[bmPsDifference5].Init(mgr, nullptr, nullptr, "PsDiff5Blend",
                               "PsDiff5Blend");
"""

DRAWABLE_SNIPPET = """
static bool inline TVPIsTypeUsingAlpha(tTVPLayerType type) {
    return type == ltAlpha || type == ltPsNormal;
}

static bool inline TVPIsTypeUsingAddAlpha(tTVPLayerType type) {
    return type == ltAddAlpha;
}
"""

BLT_IMAGE_SNIPPET = """
void tTJSNI_BaseLayer::BltImage(iTVPBaseBitmap *dest,
                                tTVPLayerType destlayertype, tjs_int destx,
                                tjs_int desty, iTVPBaseBitmap *src,
                                const tTVPRect &srcrect, tTVPLayerType drawtype,
                                tjs_int opacity, bool hda) {
    tTVPBBBltMethod met;
    switch(drawtype) {
        case ltOpaque:
            if(TVPIsTypeUsingAlpha(destlayertype))
                met = bmCopyOnAlpha;
            else if(TVPIsTypeUsingAddAlpha(destlayertype))
                met = bmCopyOnAddAlpha;
            else
                met = bmCopy;
            break;
        case ltAddAlpha:
            if(TVPIsTypeUsingAlpha(destlayertype))
                met = bmAddAlphaOnAlpha;
            else if(TVPIsTypeUsingAddAlpha(destlayertype))
                met = bmAddAlphaOnAddAlpha;
            else
                met = bmAddAlpha;
            break;
        case ltAlpha:
            if(TVPIsTypeUsingAlpha(destlayertype))
                met = bmAlphaOnAlpha;
            else if(TVPIsTypeUsingAddAlpha(destlayertype))
                met = bmAlphaOnAddAlpha;
            else
                met = bmAlpha;
            break;
        case ltPsDiff5:
            met = bmPsDifference5;
            break;
    }
}
"""

SCENE_SNIPPET = """
const CELLS = [
    [ltOpaque, ltOpaque, 0, 255],
    [ltOpaque, ltAlpha, 0, 128],
    [ltAlpha, ltOpaque, 0, 255],
    [ltPsDiff5, ltOpaque, 0, 255]
];

const FILL_CELLS = [
    [ltAlpha,    160],
    [ltAddAlpha, 160],
    [ltOpaque,   255]
];
"""

TRANS_SCENE_SNIPPET = """
const TRANS_CELLS = [
    [ltOpaque],
    [ltAlpha],
    [ltAddAlpha]
];
"""


class SceneMatrixTest(unittest.TestCase):
    """The matrix must follow the engine tables and the fixture, not memory."""

    def setUp(self):
        self.dispatch = scene_matrix.parse_dispatch(DISPATCH_SNIPPET)
        self.alpha, self.add_alpha = scene_matrix.parse_alpha_types(
            DRAWABLE_SNIPPET)
        self.mapping = scene_matrix.parse_blt_image(BLT_IMAGE_SNIPPET)
        self.cells = scene_matrix.parse_cells(SCENE_SNIPPET)

    def test_dispatch_keeps_all_four_names(self):
        self.assertEqual(self.dispatch["bmCopy"],
                         ["Copy", "CopyColor", "ConstAlphaBlend",
                          "ConstAlphaBlend"])
        self.assertEqual(self.dispatch["bmMul"][1], None)
        self.assertEqual(self.dispatch["bmMul"][3], "MulBlend_HDA")

    def test_alpha_types_come_from_drawable(self):
        self.assertEqual(self.alpha, {"ltAlpha", "ltPsNormal"})
        self.assertEqual(self.add_alpha, {"ltAddAlpha"})

    def test_blt_image_keeps_the_destination_branch_order(self):
        self.assertEqual(self.mapping["ltOpaque"],
                         ["bmCopyOnAlpha", "bmCopyOnAddAlpha", "bmCopy"])
        self.assertEqual(self.mapping["ltAddAlpha"],
                         ["bmAddAlphaOnAlpha", "bmAddAlphaOnAddAlpha",
                          "bmAddAlpha"])
        self.assertEqual(self.mapping["ltPsDiff5"], ["bmPsDifference5"])

    def test_fill_cells_parse_type_and_opacity(self):
        fills = scene_matrix.parse_fill_cells(SCENE_SNIPPET)
        self.assertEqual(fills, [("ltAlpha", 160), ("ltAddAlpha", 160),
                                 ("ltOpaque", 255)])

    def test_transition_cells_parse_layer_types(self):
        self.assertEqual(scene_matrix.parse_trans_cells(TRANS_SCENE_SNIPPET),
                         ["ltOpaque", "ltAlpha", "ltAddAlpha"])

    def test_fill_and_transition_tables_map_to_method_names(self):
        self.assertEqual(scene_matrix.FILL_METHODS["ltAlpha"],
                         "ConstColorAlphaBlend_d")
        self.assertEqual(scene_matrix.FILL_METHODS["ltAddAlpha"],
                         "ConstColorAlphaBlend_a")
        self.assertEqual(scene_matrix.TRANS_METHODS["ltOpaque"],
                         "ConstAlphaBlend_SD")
        self.assertEqual(scene_matrix.TRANS_METHODS["ltAlpha"],
                         "ConstAlphaBlend_SD_d")
        self.assertEqual(scene_matrix.TRANS_METHODS["ltAddAlpha"],
                         "ConstAlphaBlend_SD_a")

    def test_blocked_entry_needs_a_reason_and_is_not_coverage(self):
        with tempfile.TemporaryDirectory() as tmp:
            matrix = self.matrix()
            matrix["methods"]["ConstColorAlphaBlend"]["blocked"] = "  "
            problems = scene_matrix.check(matrix, tmp and
                                          self.write_repo(tmp, matrix))
            self.assertTrue(any("blocked needs a reason" in p
                                for p in problems), problems)

    def test_cells_parse_hold_alpha_and_opacity(self):
        self.assertEqual(self.cells[0], ("ltOpaque", "ltOpaque", False, 255))
        self.assertEqual(self.cells[1], ("ltOpaque", "ltAlpha", False, 128))

    def test_method_name_follows_opacity_and_hold_alpha(self):
        self.assertEqual(
            scene_matrix.method_name("bmCopy", False, 255, self.dispatch),
            "Copy")
        self.assertEqual(
            scene_matrix.method_name("bmCopy", False, 128, self.dispatch),
            "ConstAlphaBlend")
        self.assertEqual(
            scene_matrix.method_name("bmCopy", True, 255, self.dispatch),
            "CopyColor")
        self.assertEqual(
            scene_matrix.method_name("bmMul", True, 255, self.dispatch),
            "MulBlend_HDA")

    def test_cell_method_uses_the_destination_kind(self):
        def resolve(cell):
            return scene_matrix.cell_method(
                cell, self.mapping, self.alpha, self.add_alpha, self.dispatch)

        self.assertEqual(resolve(("ltOpaque", "ltAlpha", False, 255)),
                         ("bmCopyOnAlpha", "CopyOpaqueImage"))
        self.assertEqual(resolve(("ltOpaque", "ltAlpha", False, 128)),
                         ("bmCopyOnAlpha", "ConstAlphaBlend_d"))
        self.assertEqual(resolve(("ltAddAlpha", "ltAddAlpha", False, 255)),
                         ("bmAddAlphaOnAddAlpha", "AdditiveAlphaBlend_a"))
        self.assertEqual(resolve(("ltAlpha", "ltOpaque", True, 255)),
                         ("bmAlpha", "AlphaBlend"))

    def write_repo(self, tmp, matrix):
        root = Path(tmp)
        (root / "cpp").mkdir(parents=True, exist_ok=True)
        (root / "cpp" / "dispatch.cpp").write_text(DISPATCH_SNIPPET)
        (root / "cpp" / "layer.cpp").write_text(BLT_IMAGE_SNIPPET)
        (root / "cpp" / "drawable.h").write_text(DRAWABLE_SNIPPET)
        (root / "cpp" / "unit.cpp").write_text("SECTION(\"multiply\")")
        scene = root / "scene"
        scene.mkdir()
        (scene / "startup.tjs").write_text(SCENE_SNIPPET)
        trans = root / "trans-scene"
        trans.mkdir()
        (trans / "startup.tjs").write_text(TRANS_SCENE_SNIPPET)
        (root / "matrix.json").write_text(json.dumps(matrix, indent=2))
        return root

    # Methods the SCENE_SNIPPET / TRANS_SCENE_SNIPPET cells really reach.
    SCENE_COVERED = ("Copy", "ConstAlphaBlend_d", "AlphaBlend", "PsDiff5Blend",
                     "ConstColorAlphaBlend_d", "ConstColorAlphaBlend_a")
    TRANS_COVERED = ("ConstAlphaBlend_SD", "ConstAlphaBlend_SD_d",
                     "ConstAlphaBlend_SD_a")

    def matrix(self):
        methods = {}
        for bm, names in self.dispatch.items():
            for name in {name for name in names if name}:
                methods[name] = {"bm": bm, "family": "stub",
                                 "scene": ("blend-matrix"
                                           if name in self.SCENE_COVERED
                                           else None),
                                 "unit": ("multiply"
                                          if name == "MulBlend" else None)}
        methods["FillMask"] = {"bm": None, "family": "mask", "dispatch": False,
                               "used_by": "mask fill", "scene": None,
                               "unit": None}
        for name in self.SCENE_COVERED:
            methods.setdefault(name, {"bm": None, "family": "fill",
                                      "dispatch": False,
                                      "used_by": "fill", "scene": None,
                                      "unit": None})
            methods[name]["scene"] = "blend-matrix"
        for name in self.TRANS_COVERED:
            methods[name] = {"bm": None, "family": "transition",
                             "dispatch": False, "used_by": "cross fade",
                             "scene": "sd-transition", "unit": None}
        methods["ConstColorAlphaBlend"] = {
            "bm": None, "family": "fill", "dispatch": False,
            "used_by": "opaque face", "scene": None,
            "blocked": "uninitialised opacity in FillColor"}
        return {
            "version": 1,
            "sources": {
                "dispatch": "cpp/dispatch.cpp",
                "blt_image": "cpp/layer.cpp",
                "layer_types": "cpp/drawable.h",
                "unit_tests": "cpp/unit.cpp",
            },
            "unimplemented_dispatch": ["bmAddAlphaOnAlpha"],
            "scenes": {
                "blend-matrix": {
                    "path": "scene",
                    "scene_file": "startup.tjs",
                    "runner": "python3 tools/trace/window_parity.py ...",
                },
                "sd-transition": {
                    "path": "trans-scene",
                    "scene_file": "startup.tjs",
                    "runner": "python3 tools/game-smoke/repros/"
                              "sd_transition_probe.py ...",
                },
            },
            "methods": methods,
        }

    def test_consistent_matrix_reports_nothing(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = self.write_repo(tmp, self.matrix())
            self.assertEqual(scene_matrix.check(self.matrix(), root), [])

    def test_unscened_method_is_reported_as_drift(self):
        with tempfile.TemporaryDirectory() as tmp:
            matrix = self.matrix()
            matrix["methods"]["ConstAlphaBlend_d"]["scene"] = None
            root = self.write_repo(tmp, matrix)
            problems = scene_matrix.check(matrix, root)
            self.assertTrue(any("ConstAlphaBlend_d" in p and "blank" in p
                                for p in problems), problems)

    def test_missing_dispatch_name_is_reported(self):
        with tempfile.TemporaryDirectory() as tmp:
            matrix = self.matrix()
            del matrix["methods"]["MulBlend_HDA"]
            root = self.write_repo(tmp, matrix)
            problems = scene_matrix.check(matrix, root)
            self.assertTrue(any("MulBlend_HDA" in p for p in problems),
                            problems)

    def test_unknown_unit_text_is_reported(self):
        with tempfile.TemporaryDirectory() as tmp:
            matrix = self.matrix()
            matrix["methods"]["MulBlend"]["unit"] = "no such section"
            root = self.write_repo(tmp, matrix)
            problems = scene_matrix.check(matrix, root)
            self.assertTrue(any("no such section" in p for p in problems),
                            problems)

    def test_missing_scene_path_is_reported(self):
        with tempfile.TemporaryDirectory() as tmp:
            matrix = self.matrix()
            matrix["scenes"]["blend-matrix"]["path"] = "nowhere"
            root = self.write_repo(tmp, matrix)
            problems = scene_matrix.check(matrix, root)
            self.assertTrue(any("nowhere" in p for p in problems), problems)

    def test_repository_matrix_matches_the_engine(self):
        root = _pathlib.Path(__file__).resolve().parents[3]
        # 显式 UTF-8：Windows 的默认编码是 cp1252，矩阵里有中文，按平台默认读会
        # 直接 UnicodeDecodeError（CI 上就是这个测试报的错）。
        matrix = json.loads((root / "tools" / "trace" /
                             "scene_matrix.json").read_text(encoding="utf-8"))
        problems = scene_matrix.check(matrix, root)
        self.assertEqual(problems, [],
                         "scene_matrix.json is stale; update it after "
                         "changing blend dispatch or the fixture")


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
