"""Unit tests for tools/trace/window_parity.py: gates, env and report shape.

The engine itself is not started here; one test does start a stand-in process to
pin the capture supervisor (wait for both files, then stop a run that keeps
pumping frames), because that is the part that silently hangs otherwise.
"""

# Path bootstrap: this file lives in a subdirectory of tools.
import sys as _sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[3] / "tools"
for _sub in ("game-smoke/core", "trace"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)

import argparse
import os
import struct
import stat
import subprocess
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

import window_parity


def write_bmp(path, width=2, height=2, pixels=None):
    """32bpp BGRA bottom-up BMP, same shape the host capture writes."""
    pixels = pixels or bytearray(width * height * 4)
    stride = width * 4
    body = bytearray()
    for y in range(height - 1, -1, -1):
        body += pixels[y * stride:(y + 1) * stride]
    header = b"BM" + struct.pack("<IHHI", 14 + 40 + len(body), 0, 0, 14 + 40)
    info = struct.pack("<IiiHHIIiiII", 40, width, height, 1, 32, 0,
                       len(body), 2835, 2835, 0, 0)
    Path(path).write_bytes(header + info + bytes(body))


def derive_args(**overrides):
    base = dict(reference_max_delta=1, reference_max_ratio=0.0,
                window_max_delta=32, window_max_ratio=0.001,
                count_threshold=1)
    base.update(overrides)
    return argparse.Namespace(**base)


class CaptureEnvironmentTest(unittest.TestCase):
    def test_paths_come_from_the_output_directory(self):
        with tempfile.TemporaryDirectory() as tmp:
            env = window_parity.capture_environment(
                "left", tmp, 200, size="2560x1384", key="return")
        resolved = Path(tmp).resolve()
        self.assertEqual(env["KRKR2_CAPTURE"],
                         str(resolved / "left-window.bmp"))
        self.assertEqual(env["KRKR2_CAPTURE_REFERENCE"],
                         str(resolved / "left-reference.bmp"))
        self.assertEqual(env["KRKR2_CAPTURE_FRAMES"], "200")
        self.assertEqual(env["KRKR2_CAPTURE_SIZE"], "2560x1384")
        self.assertEqual(env["KRKR2_AUTOKEY"], "return")

    def test_optional_switches_are_absent_by_default(self):
        env = window_parity.capture_environment("right", "/tmp/parity", 30)
        for key in ("KRKR2_CAPTURE_SIZE", "KRKR2_AUTOKEY", "KRKR2_AUTOCLICK"):
            self.assertNotIn(key, env)

    def test_extra_env_is_applied_last(self):
        env = window_parity.capture_environment(
            "left", "/tmp/parity", 30, extra=["KRKR2_GPU_COPY=1",
                                             "KRKR2_CAPTURE_FRAMES=99"])
        self.assertEqual(env["KRKR2_GPU_COPY"], "1")
        self.assertEqual(env["KRKR2_CAPTURE_FRAMES"], "99")

    def test_host_capture_variables_are_listed_for_scrubbing(self):
        self.assertIn("KRKR2_CAPTURE", window_parity.HOST_CAPTURE_VARS)
        self.assertIn("KRKR2_AUTOCLICK", window_parity.HOST_CAPTURE_VARS)


class CommandTest(unittest.TestCase):
    def test_renderer_goes_through_set(self):
        command = window_parity.build_command(
            "/opt/krkr2", "/games/one", "hardware", ["--loglevel=warn"])
        self.assertEqual(command, ["/opt/krkr2", "--game", "/games/one",
                                   "--set", "renderer=hardware",
                                   "--loglevel=warn"])


class GateTest(unittest.TestCase):
    def comparison(self, **overrides):
        result = {"width": 2, "height": 2, "max_delta": 0, "over_threshold": 0,
                  "total": 4, "ratio": 0.0, "bbox": None}
        result.update(overrides)
        return result

    def test_reference_gate_needs_zero_pixels_over_threshold(self):
        gate = window_parity.evaluate(self.comparison(max_delta=1,
                                                      over_threshold=1,
                                                      ratio=0.25), 1, 0.0)
        self.assertFalse(gate["passed"])
        self.assertIn("ratio", gate["reason"])

    def test_window_gate_allows_a_small_ratio(self):
        gate = window_parity.evaluate(
            self.comparison(max_delta=21, over_threshold=25, total=3543040,
                            ratio=25 / 3543040), 32, 0.001)
        self.assertTrue(gate["passed"], gate["reason"])

    def test_window_gate_rejects_large_delta_even_with_few_pixels(self):
        gate = window_parity.evaluate(
            self.comparison(max_delta=59, over_threshold=1, total=1000,
                            ratio=0.001), 32, 0.001)
        self.assertFalse(gate["passed"])
        self.assertIn("max_delta", gate["reason"])

    def test_size_mismatch_is_a_failure_not_a_crash(self):
        gate = window_parity.evaluate({"error": "size mismatch"}, 1, 0.0)
        self.assertFalse(gate["passed"])
        self.assertEqual(gate["reason"], "size mismatch")


class ImageSizeTest(unittest.TestCase):
    def test_reads_the_bmp_header(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "frame.bmp"
            write_bmp(path, 3, 2)
            self.assertEqual(window_parity.image_size(path), [3, 2])

    def test_missing_file_is_none(self):
        self.assertIsNone(window_parity.image_size("/nonexistent/frame.bmp"))


class ReportTest(unittest.TestCase):
    def build_frames(self, directory, blue_offsets, size=2):
        """One window/reference pair per backend, at the given blue values."""
        paths = {}
        for side, blue in blue_offsets.items():
            for key in ("window", "reference"):
                pixels = bytearray(size * size * 4)
                pixels[0] = blue
                path = Path(directory) / f"{side}-{key}.bmp"
                write_bmp(path, size, size, pixels)
                paths[f"{side}-{key}"] = path
        return paths

    def runs(self, paths, side):
        run = {"label": side, "renderer": side, "command": [], "env": {},
               "log": "", "exit_code": 0}
        for key in ("window", "reference"):
            run[key] = str(paths[f"{side}-{key}"])
            run[f"{key}_size"] = window_parity.image_size(paths[f"{side}-{key}"])
        return run

    def test_report_keeps_reference_and_window_groups_apart(self):
        with tempfile.TemporaryDirectory() as tmp:
            paths = self.build_frames(tmp, {"left": 10, "right": 12})
            left = self.runs(paths, "left")
            right = self.runs(paths, "right")
            groups = window_parity.parity_report(left, right,
                                                derive_args())
            self.assertEqual(sorted(groups), ["reference", "window"])
            for name in ("reference", "window"):
                group = groups[name]
                self.assertEqual(group["max_delta"], 2)
                self.assertEqual(group["left"], left[name])
                self.assertEqual(group["right"], right[name])
                self.assertEqual(group["left_size"], [2, 2])

    def test_reference_group_fails_where_window_group_passes(self):
        # 32x32 with one differing pixel: 20 > the reference delta limit but
        # inside the window budget (delta <= 32, ratio <= 0.1%).
        with tempfile.TemporaryDirectory() as tmp:
            paths = self.build_frames(tmp, {"left": 0, "right": 20}, size=32)
            left = self.runs(paths, "left")
            right = self.runs(paths, "right")
            groups = window_parity.parity_report(left, right, derive_args())
            self.assertFalse(groups["reference"]["passed"])
            self.assertTrue(groups["window"]["passed"])

    def test_repeat_is_reported_as_determinism(self):
        with tempfile.TemporaryDirectory() as tmp:
            paths = self.build_frames(tmp, {"left": 10, "right": 12})
            first = self.runs(paths, "left")
            same = self.runs(paths, "left")
            report = window_parity.determinism_report([first, same], [first],
                                                     derive_args())
            self.assertEqual(sorted(report), ["left"])
            self.assertTrue(report["left"]["reference"]["passed"])
            self.assertEqual(report["left"]["window"]["max_delta"], 0)

    def test_summary_line_names_the_gate(self):
        group = {"left_size": [2, 2], "right_size": [2, 2], "max_delta": 5,
                 "over_threshold": 1, "total": 4, "ratio": 0.25,
                 "bbox": [0, 0, 1, 1], "passed": False,
                 "reason": "max_delta 5 > 1"}
        line = window_parity.describe("reference", group)
        self.assertIn("gate FAIL", line)
        self.assertIn("max_delta=5", line)


class SupervisorTest(unittest.TestCase):
    """A stand-in engine keeps running after writing; the tool must stop it."""

    def test_waits_for_both_files_then_stops_the_run(self):
        with tempfile.TemporaryDirectory() as tmp:
            fixture = Path(tmp) / "frame.bmp"
            write_bmp(fixture, 2, 2)
            engine = Path(tmp) / "fake-engine.sh"
            engine.write_text(
                "#!/bin/sh\n"
                f"cp '{fixture}' \"$KRKR2_CAPTURE\"\n"
                f"cp '{fixture}' \"$KRKR2_CAPTURE_REFERENCE\"\n"
                "sleep 30\n")
            engine.chmod(engine.stat().st_mode | stat.S_IEXEC)
            game = Path(tmp) / "game"
            game.mkdir()
            (game / "startup.tjs").write_text("")
            started = time.monotonic()
            with mock.patch.dict(os.environ, {}, clear=False):
                run = window_parity.run_backend(
                    engine, game, "software", Path(tmp) / "out", "left", 5,
                    timeout=20)
            elapsed = time.monotonic() - started
            self.assertLess(elapsed, 20, "tool waited for the scene to exit")
            self.assertTrue(Path(run["window"]).is_file())
            self.assertTrue(Path(run["reference"]).is_file())
            self.assertEqual(run["window_size"], [2, 2])
            self.assertIsNotNone(run["exit_code"])

    def test_missing_capture_is_a_run_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            engine = Path(tmp) / "fake-engine.sh"
            engine.write_text("#!/bin/sh\nexit 3\n")
            engine.chmod(engine.stat().st_mode | stat.S_IEXEC)
            game = Path(tmp) / "game"
            game.mkdir()
            with self.assertRaises(window_parity.RunError):
                window_parity.run_backend(engine, game, "software",
                                         Path(tmp) / "out", "left", 5,
                                         timeout=10)


class CliTest(unittest.TestCase):
    def test_missing_engine_is_a_usage_error(self):
        result = window_parity.main([
            "--engine", "/nonexistent/krkr2", "--game", ".",
            "--output-dir", "/tmp/x"])
        self.assertEqual(result, 2)

    def test_missing_game_is_a_usage_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            engine = Path(tmp) / "krkr2"
            engine.write_text("")
            result = window_parity.main([
                "--engine", str(engine), "--game", "/nonexistent/game",
                "--output-dir", str(Path(tmp) / "out")])
            self.assertEqual(result, 2)


if __name__ == "__main__":
    unittest.main()
