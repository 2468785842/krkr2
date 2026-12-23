"""Unit tests for tools/trace: pure helpers only, no engine process.

The trace tools that must boot an engine (headless_probe, headless_mcp_probe,
headless_determinism) are covered by the ctest integration entries; here we
pin the comparison logic that decides "same or diverged".
"""

# Path bootstrap: imports from tests/smoke and tools/trace; this file lives in tests/python/smoke.
import sys as _sys
import pathlib as _pathlib
_REPO = _pathlib.Path(__file__).resolve().parents[3]
for _p in (str(_REPO / "tests" / "smoke" / "core"),
           str(_REPO / "tools" / "trace")):
    if _p not in _sys.path:
        _sys.path.insert(0, _p)
import json
import struct
import tempfile
import unittest
from pathlib import Path

import diff_exec_trace
import gpu_authority_probe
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

    def test_operator_registry_rows_are_parsed(self):
        rows = scene_matrix.parse_registry(
            'const GpuOperatorSpec kGpuOperators[] = {\n'
            '        { "Copy", OpFamily::Copy, GpuParamProfile::NONE,\n'
            '          GpuParamTransform::None, true, false,\n'
            '          DstBlendOp::Screen },\n'
            '};\n')
        self.assertEqual(rows, [("Copy", "OpFamily::Copy",
                                 "GpuParamProfile::NONE",
                                 "GpuParamTransform::None", "true", "false",
                                 "DstBlendOp::Screen")])
        with self.assertRaises(scene_matrix.MatrixError):
            scene_matrix.parse_registry("no table")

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
                    "runner": "python3 tests/smoke/repros/"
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


class GpuAuthorityProbeTest(unittest.TestCase):
    """GPU 权威探针的解析与配置口径：只用日志文本，不启动引擎。"""

    SUMMARY = ("[gpu-stats] summary uploads=18576 bytes=11406MB static=0 "
               "snapshots=9971 snapshotKB=62803 snapshotUs=741075 "
               "fullSnapshots=20 fullSnapshotKB=20000 snapshotAllocs=47 "
               "readbacks=32663 readbackKB=11748000 localUploads=33 localKB=9 "
               "uploadSizes=lt16k:15134,16-64k:192,ge4m:0 "
               "readbackSizes=lt16k:29408,1m-4m:3227,ge4m:0")

    def test_area_cache_and_draw_batch_counts(self):
        old = gpu_authority_probe.parse_stats_summary([self.SUMMARY])
        current = gpu_authority_probe.parse_stats_summary([
            self.SUMMARY + " areaHits=0 areaMisses=2 batchDraws=33 batchSubmits=2"
            " passStarts=5 passReuses=4 pipelineHits=7 pipelineBuilds=3"
        ])
        for key, value in (("areaHits", 0), ("areaMisses", 2),
                           ("batchDraws", 33), ("batchSubmits", 2),
                           ("passStarts", 5), ("passReuses", 4),
                           ("pipelineHits", 7), ("pipelineBuilds", 3)):
            self.assertIsNone(old[key])
            self.assertEqual(current[key], value)

    def test_stats_summary_keeps_the_last_line_and_canonical_fields(self):
        stats = gpu_authority_probe.parse_stats_summary([
            "[gpu-stats] uploads=200 bytes=3MB static=0 1280x720",
            self.SUMMARY,
            "[gpu-fallback] notHybrid methods: Copy=89154",
        ])
        self.assertTrue(stats["reported"])
        self.assertEqual(stats["uploads"], 18576)
        # 引擎只按 MiB 打印 bytes=，还原成字节时保留这个粒度，同时留原始值。
        self.assertEqual(stats["uploadBytesLoggedMB"], 11406)
        self.assertEqual(stats["uploadBytes"], 11406 * 1024 * 1024)
        self.assertEqual((stats["readbacks"], stats["readbackKB"]), (32663, 11748000))
        self.assertEqual((stats["snapshots"], stats["snapshotUs"]), (9971, 741075))
        self.assertEqual(stats["localUploads"], 33)
        self.assertEqual(stats["uploadSizes"]["lt16k"], 15134)
        self.assertEqual(stats["readbackSizes"]["1m-4m"], 3227)
        self.assertIn("uploads=18576", stats["raw"])
        self.assertIn("localUploads=33", stats["raw"])

    # 带 rect* 的“新引擎”summary：t3 起 `[gpu-stats] summary` 末尾追加四个
    # rect 字段，验收口径是"整层 = uploads − rectUploads"（见 tools/trace/README.md）。
    SUMMARY_WITH_RECT = (SUMMARY + " rectUploads=17949 rectUploadKB=882927 "
                         "rectReadbacks=32232 rectReadbackKB=437698")

    @staticmethod
    def probe_result(stats):
        return {
            "probe": {"config": "hardware",
                      "env": {"KRKR2_GPU_COPY": "0"},
                      "game": {"stepsId": "nekopara-vol0"}},
            "stats": stats,
            "fallback": {"reported": True, "total": 0, "byKind": {}},
            "takeovers": [],
            "report": {"passed": True},
        }

    def test_stats_summary_reads_rect_fields_and_derives_whole_layer_counts(self):
        stats = gpu_authority_probe.parse_stats_summary([self.SUMMARY_WITH_RECT])
        self.assertEqual((stats["rectUploads"], stats["rectReadbacks"]),
                         (17949, 32232))
        self.assertEqual((stats["rectUploadKB"], stats["rectReadbackKB"]),
                         (882927, 437698))
        # 整层 = 总数 − 只搬子矩形的那部分。
        self.assertEqual(stats["wholeUploads"], 18576 - 17949)
        self.assertEqual(stats["wholeReadbacks"], 32663 - 32232)
        self.assertTrue(stats["rectFieldsReported"])
        row = gpu_authority_probe.summarize_line(self.probe_result(stats))
        self.assertEqual((row["wholeUploads"], row["wholeReadbacks"]), (627, 431))
        self.assertEqual(row["note"], "families 未上报（引擎/探针版本较旧）")
        self.assertEqual(gpu_authority_probe.cell(row["wholeUploads"]), "627")

    def test_missing_rect_fields_are_none_and_never_zero(self):
        # 老引擎/老探针没有这四个字段：一律 None，派生量也 None，summary 的备注
        # 如实标注；`--merge` 用 cell() 渲染成 "—"，绝不当 0。
        stats = gpu_authority_probe.parse_stats_summary([self.SUMMARY])
        for key in ("rectUploads", "rectUploadKB", "rectReadbacks",
                    "rectReadbackKB", "wholeUploads", "wholeReadbacks"):
            self.assertIsNone(stats[key])
        self.assertFalse(stats["rectFieldsReported"])
        row = gpu_authority_probe.summarize_line(self.probe_result(stats))
        self.assertIsNone(row["wholeUploads"])
        self.assertIsNone(row["wholeReadbacks"])
        self.assertFalse(row["rectFieldsReported"])
        self.assertIn("rect* 未上报", row["note"])
        self.assertEqual(gpu_authority_probe.cell(row["wholeUploads"]), "—")
        # merge 表里同一份数据也必须标出来（备注列不是空）。
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "probe.json"
            path.write_text(json.dumps(self.probe_result(stats),
                                       ensure_ascii=False), encoding="utf-8")
            markdown = Path(tmp) / "table.md"
            self.assertEqual(gpu_authority_probe.merge([str(path)], markdown), 0)
            text = markdown.read_text(encoding="utf-8")
        self.assertIn("整层上传", text)
        self.assertIn("rect* 未上报", text)
        row_cells = [c.strip() for c in text.splitlines()[-1].strip("|").split("|")]
        self.assertEqual(row_cells[5], "—")   # 整层上传列
        self.assertEqual(row_cells[8], "—")   # 整层回读列

    def test_stats_summary_absent_is_not_zero(self):
        # 软件后端没有 GPU 合成设备：缺汇总行必须是"未上报"，不能当成 0 次搬运。
        self.assertIsNone(gpu_authority_probe.parse_stats_summary(
            ["shell noise", "[gpu] 接管 Copy"]))

    def test_fallback_summary_parses_counts_and_methods(self):
        fallback = gpu_authority_probe.parse_fallback_summary([
            "[gpu-fallback] summary total=89174 notHybrid=89154 geometry=20",
            "[gpu-fallback] notHybrid methods: Copy=89154",
            "[gpu-fallback] geometry methods: RemoveConstOpacity=20",
        ])
        self.assertTrue(fallback["reported"])
        self.assertEqual(fallback["total"], 89174)
        self.assertEqual(fallback["byKind"], {"notHybrid": 89154, "geometry": 20})
        self.assertEqual(fallback["byMethod"]["notHybrid"], {"Copy": 89154})
        self.assertEqual(fallback["byMethod"]["geometry"],
                         {"RemoveConstOpacity": 20})

    def test_fallback_summary_absent_is_reported_false(self):
        fallback = gpu_authority_probe.parse_fallback_summary(["no marker"])
        self.assertFalse(fallback["reported"])
        self.assertIsNone(fallback["total"])

    def test_takeovers_strip_trailing_annotations(self):
        names = gpu_authority_probe.parse_takeovers([
            "[gpu] 接管 FillARGB",
            "[gpu] 接管 CopyColor (1280x720)",
            "[gpu] 接管 Copy（重采样 Area 1280x720→1279x719）",
            "[gpu] 接管 Copy（任意几何：顶点透视绘制）",
            "[gpu] 接管 AlphaBlend_d opa=255（sopa 表 + 目标 alpha 修正）",
        ])
        self.assertEqual(names, ["AlphaBlend_d", "Copy", "CopyColor", "FillARGB"])

    def test_strict_mode_distinguishes_consumers_from_substitution(self):
        families = {name: dict.fromkeys(gpu_authority_probe.FAMILY_FIELDS, 0)
                    for name in gpu_authority_probe.FAMILY_ORDER}
        result = {"report": {"passed": True},
                  "fallback": {"reported": True, "total": 0},
                  "stats": {"families": families, "fallbackSyncRequests": 0}}
        families["unknown"]["substitutionReadbacks"] = 5
        self.assertTrue(gpu_authority_probe.strict_passed(result))
        for group, field in (("fill", "substitutionReadbacks"),
                             ("copy", "fallbackHits"),
                             ("unknown", "cpuMutationReuploads")):
            families[group][field] = 1
            self.assertFalse(gpu_authority_probe.strict_passed(result))
            families[group][field] = 0
        del families["warp"]
        self.assertFalse(gpu_authority_probe.strict_passed(result))

    def test_gpu_switch_override_is_local_and_independent(self):
        args = gpu_authority_probe.built_parser().parse_args([
            "--switch", "KRKR2_GPU_WARP_ALPHA=0",
            "--switch", "KRKR2_GPU_MOTION_STENCIL=1"])
        _, extra, env = gpu_authority_probe.build_environment("hardware", args.switch)
        self.assertEqual(extra["KRKR2_GPU_WARP_ALPHA"], "0")
        self.assertEqual(env["KRKR2_GPU_MOTION_STENCIL"], "1")
        self.assertEqual(env["KRKR2_GPU_RESIZE_COPY"], "1")
        self.assertNotIn("KRKR2_GPU_COPY", env)
        _, _, default = gpu_authority_probe.build_environment("hardware")
        self.assertEqual(default["KRKR2_GPU_RESIZE_COPY"], "1")
        self.assertNotIn("KRKR2_GPU_WARP_ALPHA", default)
        self.assertNotIn("KRKR2_GPU_MOTION_STENCIL", default)

    def test_gpu_sync_and_family_counters_preserve_missing_fields(self):
        stats = gpu_authority_probe.parse_stats_summary([
            self.SUMMARY + " fenceWaits=3 presentUploads=0 cpuSyncRequests=2"
            " fallbackSyncRequests=1 families=fill:2,1,4,0,0;copy:5,2,8,3,12"])
        self.assertEqual(stats["familyTotals"]["fallbackHits"], 7)
        self.assertEqual(stats["families"]["copy"]["cpuMutationReuploadBytes"], 12)
        self.assertEqual(stats["fenceWaits"], 3)
        self.assertEqual(stats["presentUploads"], 0)
        self.assertEqual(stats["cpuSyncRequests"], 2)
        self.assertEqual(stats["fallbackSyncRequests"], 1)
        old = gpu_authority_probe.parse_stats_summary([self.SUMMARY])
        self.assertIsNone(old["fenceWaits"])
        self.assertIsNone(old["families"])

    def test_hardware_config_matches_product_defaults_instead_of_inheriting(self):
        # 父 shell 里的旧开关（已作废的 COPY=1、诊断用的 RESIZE=0）都不能漏进
        # 产品默认档；三档都按产品默认 RESIZE_COPY=1 量测。
        import os
        saved = {name: os.environ.get(name) for name in
                 ("KRKR2_GPU_COPY", "KRKR2_GPU_RESIZE_COPY")}
        os.environ["KRKR2_GPU_COPY"] = "1"
        os.environ["KRKR2_GPU_RESIZE_COPY"] = "0"
        try:
            renderer, extra, env = gpu_authority_probe.build_environment("hardware")
            self.assertEqual(renderer, "hardware")
            self.assertNotIn("KRKR2_GPU_COPY", env)
            self.assertEqual(env["KRKR2_GPU_RESIZE_COPY"], "1")
            self.assertEqual(extra, {"KRKR2_GPU_RESIZE_COPY": "1"})
            self.assertEqual(env["KRKR2_GPU_STATS"], "1")
            for alias in ("hardware-copy1", "hardware-copy1-resize"):
                renderer, extra, env = gpu_authority_probe.build_environment(alias)
                self.assertEqual(renderer, "hardware")
                self.assertEqual(env["KRKR2_GPU_RESIZE_COPY"], "1")
                self.assertNotIn("KRKR2_GPU_COPY", env)
            with self.assertRaises(KeyError):
                gpu_authority_probe.build_environment("software")
        finally:
            for name, value in saved.items():
                if value is None:
                    os.environ.pop(name, None)
                else:
                    os.environ[name] = value

    def test_unique_dir_never_reuses_a_non_empty_output_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp) / "run"
            self.assertEqual(gpu_authority_probe.unique_dir(base), base)
            base.mkdir()
            self.assertEqual(gpu_authority_probe.unique_dir(base), base)  # 空目录可复用
            (base / "steps-report.json").write_text("{}", encoding="utf-8")
            self.assertEqual(gpu_authority_probe.unique_dir(base),
                             Path(tmp) / "run-2")

    def test_merge_orders_rows_by_config_and_marks_missing_stats(self):
        import contextlib
        import io
        base = {"schema": gpu_authority_probe.SCHEMA,
                "probe": {"config": "hardware", "game": {"stepsId": "g"}},
                "stats": {"reported": True, "uploads": 3, "uploadBytes": 3 << 20,
                          "readbacks": 2, "readbackKB": 7, "snapshots": 1,
                          "snapshotUs": 5, "localUploads": 0},
                "fallback": {"reported": True, "total": 4,
                             "byKind": {"notHybrid": 4}},
                "takeovers": ["Copy"], "report": {"passed": True}}
        # t23：software 档已删除；"没有统计行"的占位口径改用
        # hardware-copy1-resize（CONFIGS 中最后的一档）来验证。
        missing = json.loads(json.dumps(base))
        missing["probe"]["config"] = "hardware-copy1-resize"
        missing["stats"] = {"reported": False}
        missing["fallback"] = {"reported": False, "total": None, "byKind": {}}
        missing["takeovers"] = []
        with tempfile.TemporaryDirectory() as tmp:
            paths = []
            for name, payload in (("hw", base), ("other", missing)):
                path = Path(tmp) / f"{name}.json"
                path.write_text(json.dumps(payload), encoding="utf-8")
                paths.append(str(path))
            table_path = Path(tmp) / "summary.md"
            buffer = io.StringIO()
            with contextlib.redirect_stdout(buffer):
                code = gpu_authority_probe.merge(paths, str(table_path))
            self.assertEqual(code, 0)
            table = table_path.read_text(encoding="utf-8")
        rows = [line for line in table.splitlines() if line.startswith("|")]
        # 表按 CONFIGS 固定顺序（hardware → hardware-copy1 → hardware-copy1-resize）
        # 出，与输入顺序无关。
        self.assertTrue(rows[2].startswith("| hardware |"), table)
        self.assertTrue(rows[3].startswith("| hardware-copy1-resize |"), table)
        self.assertIn("notHybrid=4", table)
        # 缺失统计的空口径用占位符，不能写成 0。
        self.assertIn("| — |", table)


if __name__ == "__main__":
    unittest.main()
