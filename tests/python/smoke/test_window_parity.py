"""Unit tests for tools/trace/window_parity.py: gates, env and report shape.

The engine itself is not started here; one test does start a stand-in process to
pin the capture supervisor (wait for both files, then stop a run that keeps
pumping frames), because that is the part that silently hangs otherwise.
"""

# Path bootstrap: imports from tests/smoke and tools/trace; this file lives in tests/python/smoke.
import sys as _sys
import pathlib as _pathlib
_REPO = _pathlib.Path(__file__).resolve().parents[3]
for _p in (str(_REPO / "tests" / "smoke" / "core"),
           str(_REPO / "tools" / "trace")):
    if _p not in _sys.path:
        _sys.path.insert(0, _p)

import argparse
import os
import sys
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
    def test_gpu_only_command_has_no_renderer_option(self):
        # t9：GPU 是唯一渲染后端，`--renderer` 已从引擎选项表删除；工具只透传
        # 游戏路径与额外参数（断言里不出现以 "/" 开头的字面量，Windows 上不保证相等）。
        engine, game = "/opt/krkr2", "/games/one"
        command = window_parity.build_command(
            engine, game, ["--loglevel=warn"])
        self.assertEqual(command, [engine, "--game", game,
                                   "--loglevel=warn"])
        self.assertNotIn("--renderer", " ".join(command))

    def test_engine_prefix_carries_the_interpreter(self):
        # 假引擎/包装脚本：Windows 上不能直接执行 .py，必须由解释器启动。
        command = window_parity.build_command(
            [sys.executable, "fake_engine.py"], "game")
        self.assertEqual(command[0], sys.executable)
        self.assertEqual(command[1], "fake_engine.py")
        self.assertEqual(command[2:4], ["--game", "game"])

    def test_engine_prefix_is_accepted_under_windows_semantics(self):
        # 模拟 Windows：即使 os.name == "nt"，构造出的 argv 也以解释器开头，
        # 不会出现"直接把脚本当程序"的 WinError 193 组合。
        with mock.patch.object(os, "name", "nt"):
            command = window_parity.build_command(
                [sys.executable, "fake_engine.py"], "game", "hardware")
        self.assertEqual(command[0], sys.executable)
        self.assertTrue(command[1].endswith(".py"))

    def test_path_like_engine_prefix_is_expanded(self):
        # 断言两侧都走同一个 Path：Windows 上它是 \opt\krkr2，写死 "/opt/krkr2"
        # 只会在 POSIX 相等（CI 上就是这么红的）。"原样传递路径"的语义由
        # os.fspath 表达：引擎路径被展开成 argv[0]，字符串形式由平台决定。
        engine = Path("/opt/krkr2")
        command = window_parity.build_command((engine,), "game", "software")
        self.assertEqual(command[0], os.fspath(engine))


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
        # 用 Path 构造：Windows 上同样是"不存在的绝对路径"。
        missing = Path("/nonexistent") / "frame.bmp"
        self.assertIsNone(window_parity.image_size(os.fspath(missing)))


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
    """A stand-in engine keeps running after writing; the tool must stop it.

    假引擎是 python 脚本、用 `[sys.executable, script]` 前缀启动：POSIX 的 shebang
    与可执行位在 Windows 上不生效，直接 `Popen(["fake-engine.sh", ...])` 会报
    WinError 193（不是有效的 Win32 程序）。前缀形式在两个平台都成立。
    """

    def fake_engine(self, tmp, body):
        script = Path(tmp) / "fake_engine.py"
        script.write_text("import os, shutil, sys, time\n" + body,
                          encoding="utf-8")
        return [sys.executable, str(script)]

    def test_waits_for_both_files_then_stops_the_run(self):
        with tempfile.TemporaryDirectory() as tmp:
            fixture = Path(tmp) / "frame.bmp"
            write_bmp(fixture, 2, 2)
            engine = self.fake_engine(
                tmp,
                f"shutil.copyfile({str(fixture)!r}, os.environ['KRKR2_CAPTURE'])\n"
                f"shutil.copyfile({str(fixture)!r}, "
                f"os.environ['KRKR2_CAPTURE_REFERENCE'])\n"
                "time.sleep(30)\n")
            game = Path(tmp) / "game"
            game.mkdir()
            (game / "startup.tjs").write_text("", encoding="utf-8")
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
            engine = self.fake_engine(tmp, "sys.exit(3)\n")
            game = Path(tmp) / "game"
            game.mkdir()
            with self.assertRaises(window_parity.RunError):
                window_parity.run_backend(engine, game, "software",
                                         Path(tmp) / "out", "left", 5,
                                         timeout=10)


class InputEffectTest(unittest.TestCase):
    """合成输入在未获焦窗口上是空操作：必须判成失败，不能假通过。"""

    def test_identical_frames_mean_the_input_did_nothing(self):
        verdict = window_parity.input_effect_verdict(
            {"max_delta": 0, "over_threshold": 0, "total": 100, "ratio": 0.0})
        self.assertFalse(verdict["passed"])
        self.assertIn("未获焦", verdict["reason"])

    def test_changed_picture_means_the_input_worked(self):
        verdict = window_parity.input_effect_verdict(
            {"max_delta": 12, "over_threshold": 40, "total": 100, "ratio": 0.4})
        self.assertTrue(verdict["passed"])
        self.assertIsNone(verdict["reason"])

    def test_comparison_error_fails_the_check(self):
        verdict = window_parity.input_effect_verdict({"error": "size mismatch"})
        self.assertFalse(verdict["passed"])
        self.assertIn("size mismatch", verdict["reason"])


class PortabilityGuardTest(unittest.TestCase):
    """防止再出现"只在 macOS 验过"的假引擎：POSIX-only 构造在 Windows 会报
    WinError 193（CreateProcess 拿到 .sh/.py 当程序）。"""

    def test_no_posix_only_fake_engines_in_python_tests(self):
        tests = Path(__file__).resolve().parent
        # 标记拆开拼：本文件自身不能包含这些字面量，否则会扫到自己。
        markers = ("#!" + "/bin/sh", "S_" + "IEXEC")
        offenders = []
        for path in sorted(tests.glob("test_*.py")):
            text = path.read_text(encoding="utf-8")
            for marker in markers:
                if marker in text:
                    offenders.append(f"{path.name}: {marker}")
        self.assertEqual(offenders, [], f"POSIX-only 假引擎会再次打断 Windows CI: "
                                       f"{offenders}")

    def test_fake_engine_entry_starts_with_the_interpreter(self):
        # 与 SupervisorTest 相同的构造方式：argv 前缀必须是 sys.executable。
        command = window_parity.build_command(
            [sys.executable, "fake_engine.py"], "game")
        self.assertEqual(Path(command[0]).name.lower()[:],
                         Path(sys.executable).name.lower())
        self.assertEqual(command[1], "fake_engine.py")


class CliTest(unittest.TestCase):
    def test_missing_engine_is_a_usage_error(self):
        missing_engine = os.fspath(Path("/nonexistent") / "krkr2")
        result = window_parity.main([
            "--engine", missing_engine, "--game", ".",
            "--output-dir", os.fspath(Path("/tmp") / "x")])
        self.assertEqual(result, 2)

    def test_missing_game_is_a_usage_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            engine = Path(tmp) / "krkr2"
            engine.write_text("")
            result = window_parity.main([
                "--engine", str(engine), "--game",
                os.fspath(Path("/nonexistent") / "game"),
                "--output-dir", str(Path(tmp) / "out")])
            self.assertEqual(result, 2)


if __name__ == "__main__":
    unittest.main()
