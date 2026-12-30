"""MotionPlayer 双进程对照的失败条件与首差定位。"""
import io
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/trace"))
import motion_ab as ab


class MotionABTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.left = Path(folder.name) / "a"
        self.right = Path(folder.name) / "b"

    def test_normal_window_log(self):
        rows = [
            "[frame-stats] frame=1 frame_total_us=99000",
            "[frame-stats] frame=3 frame_total_us=12000 window_compose_us=2500",
            "[motion-stats] frame=3 motion_batches=1 motion_batch_layers=6",
            "[frame-stats] frame=4 frame_total_us=26000 window_compose_us=3500",
            "[motion-stats] frame=4 motion_batches=3 motion_batch_layers=8",
            "[frame-stats] frame=5 frame_total_us=22000",
        ]
        for encoding in ("utf-8", "utf-16"):
            self.left.write_text("\n".join(rows), encoding=encoding)
            with patch("sys.stdout", new_callable=io.StringIO) as output:
                ab.summarize_window([str(self.left), "--end", "4", "--last", "2"])
            text = output.getvalue()
            self.assertIn("平均每批合成 3.50 笔", text)
            self.assertRegex(text, r"window_compose_ms\s+2\s+3\.000")
            self.assertIn("60 UPS 单帧预算内的样本 1 / 2", text)
        self.left.write_text("\n".join(rows + rows), encoding="utf-8")
        with patch("sys.stderr", new_callable=io.StringIO), self.assertRaises(SystemExit):
            ab.summarize_window([str(self.left)])

    def test_window_emote_times_and_visual_counts(self):
        rows = [
            "[frame-stats] frame=1 progress_us=6000",
            "[motion-stats] frame=1 emote_logic_us=500 emote_prepass_us=1000 "
            "emote_final_us=4250 emote_finish_us=250 visual_samples=7 "
            "visual_holds=0 visual_mesh_reuses=0",
            "[frame-stats] frame=2 progress_us=3000",
            "[motion-stats] frame=2 emote_logic_us=500 emote_prepass_us=1000 "
            "emote_final_us=1250 emote_finish_us=250 visual_samples=1 "
            "visual_holds=6 visual_mesh_reuses=180",
            "[frame-stats] frame=3 progress_us=0",
        ]
        self.left.write_text("\n".join(rows), encoding="utf-8")
        with patch("sys.stdout", new_callable=io.StringIO) as out:
            ab.summarize_window([str(self.left)])
        text = out.getvalue()
        self.assertRegex(text, r"emote_logic_ms\s+2\s+0\.500")
        self.assertRegex(text, r"emote_prepass_ms\s+2\s+1\.000")
        self.assertRegex(text, r"emote_final_ms\s+2\s+2\.750\s+2\.750\s+4\.250")
        self.assertRegex(text, r"emote_finish_ms\s+2\s+0\.250")
        self.assertRegex(text, r"visual_samples\s+2\s+4\.000")
        self.assertRegex(text, r"visual_holds\s+2\s+3\.000")
        self.assertRegex(text, r"visual_mesh_reuses\s+2\s+90\.000")

    @staticmethod
    def row(frame, value=0, depth=0):
        return json.dumps(dict(frame=frame, player=7, depth=depth, bounds=[0]*4, geometry=[{}],
                               nodes=[dict(acc=dict(angle=value))])) + "\n"

    def compare(self, left, right):
        self.left.write_text(left, encoding="utf-8")
        self.right.write_text(right, encoding="utf-8")
        return ab.compare_states(self.left, self.right, 1, 2)

    def test_multiple_players(self):
        rows = self.row(1) + self.row(1, depth=1) + self.row(2)
        self.assertEqual(self.compare(rows, rows)["records"], 3)

    def test_dispatch_is_distinct_from_root_state(self):
        event = '{"frame":1,"player":7,"dispatch":0}\n'
        rows = event + self.row(1) + self.row(2)
        self.assertEqual(self.compare(rows, rows)["dispatches"], 1)
        with self.assertRaisesRegex(ValueError, "dispatch"):
            self.compare(rows, rows.replace('"dispatch":0', '"dispatch":1'))

    def test_first_difference(self):
        with self.assertRaisesRegex(ValueError, r"frame=2 player=7 .*nodes\[0\].acc.angle"):
            self.compare(self.row(1) + self.row(2), self.row(1) + self.row(2, 3))

    def test_only_private_motion_prefix_is_normalized(self):
        row = {"motion": str(self.left.parent / "scene" / "folder" / "a.psb"),
               "value": -0.0}
        line = json.dumps(row, separators=(",", ":"), ensure_ascii=False).encode()
        actual = ab.normalize_motion(line, row, self.left)
        self.assertTrue(actual.startswith(b'{"motion":"<SCENE>/folder'))
        self.assertTrue(actual.endswith(b'"value":-0.0}'))
        self.assertEqual(ab.normalize_motion(line, row, self.left / "other"), line)

    def test_old_dump_is_rejected(self):
        row = '{"frame":1,"player":7,"depth":0}\n'
        with self.assertRaisesRegex(ValueError, "extended state"):
            self.compare(row, row)

    def test_incomplete_or_out_of_order(self):
        for stream in ("", self.row(1), self.row(2), self.row(1) + self.row(2, depth=1),
                       self.row(1) + self.row(2) + self.row(1),
                       self.row(1) + self.row(2).rstrip()):
            with self.subTest(stream=stream), self.assertRaises(ValueError):
                self.compare(stream, stream)
        with self.assertRaisesRegex(ValueError, "unequal"):
            self.compare(self.row(1) + self.row(2), self.row(1))

    def test_clean_environment(self):
        with patch.dict(os.environ, {ab.STATE: "old", ab.MODE: "1",
                                     "KRKR2_FRAME_STATS": "1",
                                     "KRKR2_MOTION_CHILD_STATE_FROM": "300"}):
            clean = ab.environment("full", None)
            self.assertNotIn(ab.STATE, clean)
            self.assertNotIn("KRKR2_FRAME_STATS", clean)
            self.assertEqual(clean[ab.MODE], "0")
            self.assertEqual(os.environ[ab.MODE], "1")
            traced = ab.environment("incremental", self.left)
            self.assertNotIn("KRKR2_MOTION_CHILD_STATE_FROM", traced)
            self.assertEqual(traced[ab.STATE], str(self.left))
            self.assertEqual(traced[ab.MODE], "1")

    def test_switch_and_stats_coverage(self):
        line = ("[motion-stats] frame=1 skip_candidates=3 skip_layer_hits=2 "
                "eval_final=1 plan_hits=1 skip_miss_no_final=0\n")
        self.left.write_text(line, encoding="utf-8")
        self.assertEqual(ab.counters(self.left, "incremental", 1, 1)["skip_layer_hits"], 2)
        with self.assertRaises(ValueError):
            ab.counters(self.left, "full", 1, 1)
        with self.assertRaises(ValueError):
            ab.counters(self.left, "incremental", 1, 2)

    def test_step_rejects_early_exit(self):
        class Client:
            def step(self, count):
                return dict(live=False, frames=count, frame=dict(valid=True))
        with self.assertRaises(ValueError):
            ab.step(Client(), 0, 2)

    def test_costs_require_both_streams_and_exclude_warmup(self):
        frame = ("[frame-stats] frame={} update_us=10 progress_us=5 selection_us=1 "
                 "geometry_us=2 draw_us=3 submit_us=1 wait_us=0\n")
        motion = ("[motion-stats] frame={} calls_bind=7 bind_us={} sla_us=3 "
                  "sla_prepare_us=1 sla_commands_us=0 sla_items=4 sla_item_us=2 "
                  "sla_copies=2 sla_copy_us=1 sla_mask_us=0 sla_update_us=0 "
                  "sla_submit_us=1 sla_wait_us=0\n")
        lines = "".join(frame.format(i) + motion.format(i, value)
                        for i, value in enumerate((100, 2, 4), 1))
        self.left.write_text(lines, encoding="utf-8")
        costs = ab.frame_costs(self.left, 2, 3)
        self.assertEqual(costs["bind_us"], 3)
        self.assertEqual(costs["sla_copies"], 2)
        self.assertNotIn("force_reloads", costs)
        self.assertNotIn("window_compose_us", costs)
        self.assertNotIn("motion_gpu_wait_us", costs)
        self.assertNotIn("emote_final_us", costs)
        self.assertNotIn("visual_mesh_reuses", costs)
        diagnostics = (" force_reloads=2 force_reload_us=10 reload_tree_us=4"
                       " reload_node_hits=7 reload_node_misses=0"
                       " retained_items=3 group_hits=1 group_bytes=4096"
                       " parallel_characters=2 merged_mesh_cells=5"
                       " motion_gpu_wait_us=0.375 motion_readback_bytes=12"
                       " sla_direct_grids=3 sla_mesh_items=4"
                       " parallel_projection_roots=7 parallel_surface_batches=2"
                       " parallel_surface_nodes=129 motion_deferred=3 motion_materialized=1"
                       " motion_batch_layers=5 motion_batches=2"
                       " emote_logic_us=0.625 emote_prepass_us=1.25"
                       " emote_final_us=3 emote_finish_us=0.125"
                       " visual_samples=2 visual_holds=5 visual_mesh_reuses=101")
        current = lines.replace("sla_wait_us=0", "sla_wait_us=0" + diagnostics)
        current = current.replace("draw_us=3 ", "draw_us=3 window_compose_us=1.125 ")
        self.left.write_text(current, encoding="utf-8")
        costs = ab.frame_costs(self.left, 2, 3)
        self.assertEqual(costs["force_reloads"], 2)
        self.assertEqual(costs["force_reload_us"], 10)
        self.assertEqual(costs["reload_tree_us"], 4)
        self.assertEqual(costs["reload_node_hits"], 7)
        self.assertEqual(costs["reload_node_misses"], 0)
        self.assertEqual(costs["retained_items"], 3)
        self.assertEqual(costs["group_hits"], 1)
        self.assertEqual(costs["group_bytes"], 4096)
        self.assertEqual(costs["parallel_characters"], 2)
        self.assertEqual(costs["merged_mesh_cells"], 5)
        self.assertEqual(costs["motion_gpu_wait_us"], 0.375)
        self.assertEqual(costs["motion_readback_bytes"], 12)
        self.assertEqual(costs["sla_direct_grids"], 3)
        self.assertEqual(costs["sla_mesh_items"], 4)
        self.assertEqual(costs["parallel_projection_roots"], 7)
        self.assertEqual(costs["parallel_surface_batches"], 2)
        self.assertEqual(costs["parallel_surface_nodes"], 129)
        self.assertEqual(costs["motion_deferred"], 3)
        self.assertEqual(costs["motion_materialized"], 1)
        self.assertEqual(costs["motion_batch_layers"], 5)
        self.assertEqual(costs["motion_batches"], 2)
        self.assertEqual(costs["emote_logic_us"], 0.625)
        self.assertEqual(costs["emote_prepass_us"], 1.25)
        self.assertEqual(costs["emote_final_us"], 3)
        self.assertEqual(costs["emote_finish_us"], 0.125)
        self.assertEqual(costs["visual_samples"], 2)
        self.assertEqual(costs["visual_holds"], 5)
        self.assertEqual(costs["visual_mesh_reuses"], 101)
        self.assertEqual(costs["window_compose_us"], 1.125)
        self.left.write_text(current.replace("window_compose_us=1.125 ", "", 2),
                             encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "inconsistent frame fields"):
            ab.frame_costs(self.left, 2, 3)
        self.left.write_text(current.replace(diagnostics, "", 2), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "inconsistent motion fields"):
            ab.frame_costs(self.left, 2, 3)
        self.left.write_text(lines.replace(frame.format(2), ""), encoding="utf-8")
        with self.assertRaises(ValueError):
            ab.frame_costs(self.left, 2, 3)

    def test_invalidation_requires_adjacent_same_player_write(self):
        rows = [
            dict(kind="binding", player=3, old=[10, 1], new=[10, 0]),
            dict(kind="invalidate", player=3, previous=2, input=3, phase="pre"),
            dict(kind="sync", player=4, old=[10, 0], new=[10, 1]),
            dict(kind="invalidate", player=5, previous=2, input=3, phase="pre"),
            dict(kind="no_final", player=3, leaf=True, matches_last_fingerprint=True),
        ]
        self.left.write_text("".join(json.dumps(dict(row, frame=1, seq=i)) + "\n"
                                     for i, row in enumerate(rows)), encoding="utf-8")
        result = ab.input_summary(self.left, 1, 1, 1)
        self.assertEqual(result["writes"], {"mode_only_1_to_0": 1,
                                            "parameter_unattributed": 1})
        self.assertEqual(result["final_invalidations"], {"pre": 2})
        self.assertEqual(result["leaf_misses"], 1)
        self.assertEqual(result["leaf_fingerprint_matches"], 1)
        with self.assertRaisesRegex(ValueError, "trace no_final"):
            ab.input_summary(self.left, 1, 1, 2)

    def test_local_projection_keeps_warmup_and_rejects_stale_serial(self):
        rows = [
            dict(kind="fingerprint", frame=1, serial=3, local="a"),
            dict(kind="no_final", frame=2, serial=3, local="a", leaf=True,
                 matches_last_fingerprint=False),
            dict(kind="after_sync", frame=2, serial=3, local="a",
                 matches_last_fingerprint=True),
            dict(kind="no_final", frame=3, serial=4, local="a", leaf=True,
                 matches_last_fingerprint=False),
        ]
        self.left.write_text("".join(json.dumps(dict(row, player=1, seq=i)) + "\n"
                                     for i, row in enumerate(rows)), encoding="utf-8")
        result = ab.input_summary(self.left, 2, 3, 2)
        self.assertEqual(result["leaf_misses"], 2)
        self.assertEqual(result["leaf_local_comparable"], 1)
        self.assertEqual(result["leaf_local_matches"], 1)
        self.assertEqual(result["leaf_fingerprint_matches"], 0)
        self.assertEqual(result["after_sync_comparable"], 1)
        self.assertEqual(result["after_sync_full_matches"], 1)
        self.assertEqual(result["after_sync_local_matches"], 1)
