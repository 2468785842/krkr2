"""Unit tests for tools/trace/gpu_busy_sampler.py (pure fakes, no engine).

These tests pin PDH instance parsing, the 100ns Running Time conversion,
per-engine (never summed) output, optional memory bytes, process waiting and
fleeting follow-new baselines, unit cross-checking, JSONL diagnostics and CLI
validation. Real Windows PDH availability is verified by a separate live smoke
run; these tests also simulate unsupported platforms and missing counters.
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
import contextlib
import io
import json
import math
import tempfile
import unittest
from pathlib import Path

import gpu_busy_sampler as sampler


PID_A = 1234
PID_B = 2345
ENGINE_A = "pid_1234_luid_0x00000000_0x000113AD_phys_0_eng_0_engtype_3D"
ENGINE_B = "pid_1234_luid_0x00000000_0x000113AD_phys_0_eng_1_engtype_Copy"
ENGINE_NEW = "pid_2345_luid_0x00000000_0x000116CF_phys_0_eng_0_engtype_3D"
ENGINE_STALE = "pid_5678_luid_0x00000000_0x000116CF_phys_0_eng_0_engtype_3D"
MEM_A = "pid_1234_luid_0x00000000_0x000113AD_phys_0"
MEM_NEW = "pid_2345_luid_0x00000000_0x000116CF_phys_0"


def run_item(ticks, timestamp, status=0):
    return {"ticks": ticks, "timestamp": timestamp, "status": status}


def util_item(percent, status=0):
    return {"percent": percent, "status": status}


def mem_item(value, status=0):
    return {"value": value, "status": status}


def make_args(**overrides):
    values = {
        "process_name": [],
        "wait": False,
        "follow_new": False,
        "stop_when_exited": False,
        "wait_timeout": None,
        "duration": 1.0,
        "interval": 0.5,
        "gpu_memory": False,
        "output": "-",
    }
    values.update(overrides)
    return argparse.Namespace(**values)


def make_sink():
    stream = io.StringIO()
    return sampler.JsonlSink("-", stdout=stream), stream


def read_events(stream):
    return [json.loads(line) for line in stream.getvalue().splitlines() if line]


def events_of(events, event_type):
    return [event for event in events if event.get("type") == event_type]


class FakeClock:
    def __init__(self, start=100.0, on_sleep=None):
        self.now = float(start)
        self.sleeps = []
        self.on_sleep = on_sleep

    def monotonic(self):
        return self.now

    def sleep(self, seconds):
        self.sleeps.append(seconds)
        self.now += seconds
        if self.on_sleep is not None:
            self.on_sleep(self.now)


class FakeProcessTable:
    def __init__(self, initial=None):
        self.processes = dict(initial or {})

    def snapshot(self):
        return dict(self.processes)


class ScriptedBackend:
    def __init__(self, collections, pending_diagnostics=None):
        self.collections = list(collections)
        self.pending_diagnostics = list(pending_diagnostics or [])
        self.calls = []
        self.closed = False

    def collect(self, want_utilization=True):
        self.calls.append(bool(want_utilization))
        if not self.collections:
            raise AssertionError("unexpected collect() call")
        item = self.collections.pop(0)
        utilization = item.get("utilization")
        if not want_utilization:
            utilization = None
        return {
            "running": dict(item.get("running", {})),
            "utilization": dict(utilization) if utilization is not None else None,
            "dedicated": (
                dict(item["dedicated"])
                if item.get("dedicated") is not None
                else None
            ),
            "shared": (
                dict(item["shared"]) if item.get("shared") is not None else None
            ),
            "collected_ns": 0,
        }

    def drain_diagnostics(self):
        pending = self.pending_diagnostics
        self.pending_diagnostics = []
        return pending

    def close(self):
        self.closed = True


class InstanceParsingTest(unittest.TestCase):
    def test_normalize_process_name_is_case_insensitive_basename(self):
        self.assertEqual(sampler.normalize_process_name("dir/sub/KRKR2.EXE"), "krkr2.exe")
        self.assertEqual(
            sampler.normalize_process_name(r"dir\sub\KrKr2.Exe"), "krkr2.exe"
        )
        with self.assertRaises(ValueError):
            sampler.normalize_process_name("   ")

    def test_parse_engine_instance(self):
        parsed = sampler.parse_engine_instance(
            "pid_16844_luid_0x00000000_0x000113AD_phys_0_eng_3_engtype_GDI Render"
        )
        self.assertEqual(
            parsed,
            {
                "pid": 16844,
                "luid": "0x00000000_0x000113AD",
                "phys": 0,
                "engine": 3,
                "engtype": "GDI Render",
            },
        )
        self.assertIsNone(sampler.parse_engine_instance("not_a_gpu_instance"))
        fallback = sampler.parse_engine_instance("pid_7_future_suffix")
        self.assertEqual(fallback["pid"], 7)
        self.assertIsNone(fallback["luid"])
        self.assertIsNone(fallback["engine"])

    def test_parse_memory_instance_with_optional_part(self):
        parsed = sampler.parse_memory_instance(
            "pid_21292_luid_0x00000000_0x000116CF_phys_0_part_1"
        )
        self.assertEqual(parsed["pid"], 21292)
        self.assertEqual(parsed["luid"], "0x00000000_0x000116CF")
        self.assertEqual(parsed["phys"], 0)
        self.assertEqual(parsed["part"], 1)
        plain = sampler.parse_memory_instance(MEM_A)
        self.assertEqual(plain["pid"], PID_A)
        self.assertIsNone(plain["part"])
        self.assertIsNone(sampler.parse_memory_instance("wrong"))

    def test_platform_supported_is_native_windows_only(self):
        self.assertTrue(sampler.platform_supported("win32"))
        self.assertFalse(sampler.platform_supported("linux"))
        self.assertFalse(sampler.platform_supported("darwin"))
        self.assertFalse(sampler.platform_supported("cygwin"))

    def test_pdh_status_names(self):
        self.assertEqual(sampler.pdh_status_name(sampler.PDH_MORE_DATA), "PDH_MORE_DATA")
        described = sampler.describe_pdh_status(0xC0000BBA)
        self.assertIn("PDH_CSTATUS_INVALID_DATA", described)
        self.assertIn("0xC0000BBA", described)
        self.assertTrue(sampler._status_ok(0))
        self.assertTrue(sampler._status_ok(1))
        self.assertFalse(sampler._status_ok(0x800007D2))
        self.assertFalse(sampler._status_ok(0xC0000BBA))


class DiffEngineRowsTest(unittest.TestCase):
    def test_first_sample_is_baseline(self):
        current = {
            ENGINE_A: run_item(1_000_000, 100_000_000),
            ENGINE_B: run_item(2_000_000, 100_000_000),
        }
        rows = sampler.diff_engine_rows({}, current)
        self.assertEqual(len(rows), 2)
        for row in rows:
            self.assertEqual(row["state"], "baseline")
            self.assertIsNone(row["busy_ms"])
            self.assertIsNone(row["delta_running_ticks_100ns"])

    def test_delta_converts_100ns_ticks_to_ms_per_engine_without_sum(self):
        previous = {
            ENGINE_A: run_item(1_000_000, 100_000_000),
            ENGINE_B: run_item(2_000_000, 100_000_000),
        }
        current = {
            ENGINE_A: run_item(1_250_000, 100_500_000),
            ENGINE_B: run_item(2_500_000, 100_500_000),
        }
        rows = sampler.diff_engine_rows(previous, current)
        by_engine = {row["engine"]: row for row in rows}
        self.assertEqual(by_engine[0]["delta_running_ticks_100ns"], 250_000)
        self.assertEqual(by_engine[0]["interval_ticks_100ns"], 500_000)
        self.assertEqual(by_engine[0]["interval_ms"], 50.0)
        self.assertEqual(by_engine[0]["busy_ms"], 25.0)
        self.assertEqual(by_engine[0]["busy_s"], 0.025)
        self.assertAlmostEqual(by_engine[0]["busy_fraction"], 0.5)
        self.assertEqual(by_engine[1]["busy_ms"], 50.0)
        self.assertEqual(by_engine[0]["state"], "ok")
        self.assertEqual(by_engine[1]["state"], "ok")
        self.assertNotIn("total_busy_ms", rows[0])

    def test_pids_filter_keeps_only_requested_process(self):
        current = {
            ENGINE_A: run_item(10, 10),
            ENGINE_STALE: run_item(20, 10),
        }
        rows = sampler.diff_engine_rows({}, current, pids={PID_A})
        self.assertEqual([row["pid"] for row in rows], [PID_A])

    def test_counter_errors_do_not_produce_busy_values(self):
        good = run_item(1_000_000, 100_000_000)
        invalid = run_item(1_000_000, 100_000_000, status=0xC0000BBA)
        rows = sampler.diff_engine_rows(
            {ENGINE_A: invalid}, {ENGINE_A: good}
        )
        self.assertEqual(rows[0]["state"], "baseline")
        rows = sampler.diff_engine_rows(
            {ENGINE_A: good}, {ENGINE_A: invalid}
        )
        self.assertEqual(rows[0]["state"], "counter_error")
        self.assertIsNone(rows[0]["busy_ms"])
        self.assertEqual(rows[0]["cumulative_running_ticks_100ns"], 1_000_000)
        rows = sampler.diff_engine_rows(
            {ENGINE_A: run_item(2_000_000, 100_000_000)},
            {ENGINE_A: run_item(1_000_000, 100_500_000)},
        )
        self.assertEqual(rows[0]["state"], "counter_reset")
        self.assertIsNone(rows[0]["busy_ms"])
        rows = sampler.diff_engine_rows(
            {ENGINE_A: good}, {ENGINE_A: run_item(1_500_000, 100_000_000)}
        )
        self.assertEqual(rows[0]["state"], "timestamp_error")
        self.assertIsNone(rows[0]["busy_ms"])


class MemoryRowsTest(unittest.TestCase):
    def test_memory_bytes_are_separate_per_pid_and_luid(self):
        dedicated = {
            MEM_A: mem_item(104_714_240),
            MEM_NEW: mem_item(4_096),
        }
        shared = {
            MEM_A: mem_item(15_065_888),
            MEM_NEW: mem_item(0),
        }
        rows = sampler.build_memory_rows(dedicated, shared)
        self.assertEqual([row["pid"] for row in rows], [PID_A, PID_B])
        self.assertEqual(rows[0]["dedicated_bytes"], 104_714_240)
        self.assertEqual(rows[0]["shared_bytes"], 15_065_888)
        self.assertEqual(rows[1]["dedicated_bytes"], 4_096)
        self.assertEqual(rows[1]["shared_bytes"], 0)
        self.assertNotIn("total_bytes", rows[0])

    def test_invalid_memory_values_become_null_and_missing_counter_is_null(self):
        dedicated = {
            MEM_A: mem_item(100, status=0xC0000BBA),
            MEM_NEW: mem_item(-5),
        }
        shared = {MEM_NEW: mem_item(77)}
        rows = sampler.build_memory_rows(dedicated, shared)
        self.assertIsNone(rows[0]["dedicated_bytes"])
        self.assertIsNone(rows[0]["shared_bytes"])
        self.assertIsNone(rows[1]["dedicated_bytes"])
        self.assertEqual(rows[1]["shared_bytes"], 77)

    def test_memory_pid_filter_and_unknown_instance(self):
        dedicated = {MEM_A: mem_item(10), "junk": mem_item(1)}
        shared = {MEM_A: mem_item(20)}
        rows = sampler.build_memory_rows(dedicated, shared, pids={PID_A})
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0]["pid"], PID_A)


class UnitVerifierTest(unittest.TestCase):
    def test_matching_busy_fraction_verifies_100ns_unit_once(self):
        verifier = sampler.UnitVerifier()
        previous = {ENGINE_A: run_item(1_000_000, 100_000_000)}
        current = {ENGINE_A: run_item(1_250_000, 100_500_000)}
        utilization = {ENGINE_A: util_item(50.0)}
        event = verifier.observe(previous, current, utilization)
        self.assertIsNotNone(event)
        self.assertEqual(event["type"], "unit_verification")
        self.assertTrue(event["verified"])
        self.assertEqual(event["running_time_unit"], "100ns")
        self.assertEqual(verifier.comparisons, 1)
        self.assertEqual(verifier.positive_comparisons, 1)
        self.assertLess(verifier.max_abs_fraction_error, 1e-12)
        self.assertIsNone(verifier.observe(previous, current, utilization))

    def test_mismatch_marks_unverified_and_reports_no_success_event(self):
        verifier = sampler.UnitVerifier()
        previous = {ENGINE_A: run_item(1_000_000, 100_000_000)}
        current = {ENGINE_A: run_item(1_250_000, 100_500_000)}
        event = verifier.observe(
            previous, current, {ENGINE_A: util_item(10.0)}
        )
        self.assertIsNone(event)
        self.assertFalse(verifier.verified)
        self.assertFalse(verifier.consistent)
        self.assertGreater(verifier.max_abs_fraction_error, 0.002)

    def test_zero_samples_are_recorded_but_do_not_verify_scale(self):
        verifier = sampler.UnitVerifier()
        previous = {ENGINE_A: run_item(1_000_000, 100_000_000)}
        current = {ENGINE_A: run_item(1_000_000, 100_500_000)}
        utilization = {ENGINE_A: util_item(0.0)}
        self.assertIsNone(verifier.observe(previous, current, utilization))
        self.assertEqual(verifier.comparisons, 1)
        self.assertEqual(verifier.positive_comparisons, 0)
        self.assertFalse(verifier.verified)
        self.assertTrue(verifier.consistent)
        positive_current = {ENGINE_A: run_item(1_500_000, 100_500_000)}
        event = verifier.observe(previous, positive_current, {ENGINE_A: util_item(100.0)})
        self.assertIsNotNone(event)
        self.assertTrue(event["verified"])

    def test_near_zero_fraction_does_not_prove_the_tick_scale(self):
        verifier = sampler.UnitVerifier()
        previous = {ENGINE_A: run_item(0, 100_000_000)}
        current = {ENGINE_A: run_item(100, 100_500_000)}
        event = verifier.observe(
            previous, current, {ENGINE_A: util_item(0.002)}
        )
        self.assertIsNone(event)
        self.assertEqual(verifier.comparisons, 1)
        self.assertEqual(verifier.positive_comparisons, 0)
        self.assertFalse(verifier.verified)
        self.assertTrue(verifier.consistent)
        meaningful = {ENGINE_A: run_item(250_000, 100_500_000)}
        event = verifier.observe(
            previous, meaningful, {ENGINE_A: util_item(50.0)}
        )
        self.assertIsNotNone(event)
        self.assertTrue(event["verified"])

    def test_invalid_or_nonfinite_utilization_is_not_trusted(self):
        verifier = sampler.UnitVerifier()
        previous = {ENGINE_A: run_item(0, 100_000_000)}
        current = {ENGINE_A: run_item(100_000, 100_500_000)}
        self.assertIsNone(
            verifier.observe(
                previous, current, {ENGINE_A: util_item(2.0, status=0xC0000BBA)}
            )
        )
        self.assertEqual(verifier.comparisons, 0)
        self.assertIsNone(
            verifier.observe(
                previous, current, {ENGINE_A: util_item(float("nan"))}
            )
        )
        self.assertFalse(verifier.consistent)
        self.assertFalse(verifier.verified)
        self.assertIsNone(verifier.max_abs_fraction_error)


class JsonlSinkTest(unittest.TestCase):
    def test_sink_creates_parent_and_writes_utf8_jsonl(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "nested" / "gpu.jsonl"
            sink = sampler.JsonlSink(str(path))
            sink.emit({"type": "meta", "name": "Game.exe"})
            sink.emit({"type": "summary", "ok": True})
            sink.close()
            raw = path.read_bytes()
            self.assertTrue(raw.endswith(b"\n"))
            events = [json.loads(line) for line in raw.decode("utf-8").splitlines()]
            self.assertEqual([event["type"] for event in events], ["meta", "summary"])
            self.assertEqual(events[0]["name"], "Game.exe")

    def test_sink_rejects_nan_and_closed_writes(self):
        stream = io.StringIO()
        sink = sampler.JsonlSink("-", stdout=stream)
        with self.assertRaises(ValueError):
            sink.emit({"value": math.nan})
        sink.close()
        with self.assertRaises(RuntimeError):
            sink.emit({"type": "meta"})


class RunSamplerTest(unittest.TestCase):
    def test_wait_follow_new_baseline_unit_verify_memory_and_stop_on_exit(self):
        table = FakeProcessTable({999: "other.exe"})

        def schedule(now):
            if now >= 100.1 and PID_A not in table.processes:
                table.processes[PID_A] = "krkr2.exe"
            if now >= 101.1 and PID_B not in table.processes:
                table.processes[PID_B] = "krkr2.exe"
            if now >= 101.6:
                table.processes.clear()

        clock = FakeClock(100.0, schedule)
        collections = [
            {
                "running": {
                    ENGINE_A: run_item(1_000_000, 100_000_000),
                    ENGINE_B: run_item(0, 100_000_000),
                },
                "utilization": {
                    ENGINE_A: util_item(10.0),
                    ENGINE_B: util_item(5.0),
                },
                "dedicated": {MEM_A: mem_item(1_048_576)},
                "shared": {MEM_A: mem_item(2_048)},
            },
            {
                "running": {
                    ENGINE_A: run_item(1_500_000, 105_000_000),
                    ENGINE_B: run_item(250_000, 105_000_000),
                },
                "utilization": {
                    ENGINE_A: util_item(10.0),
                    ENGINE_B: util_item(5.0),
                },
                "dedicated": {MEM_A: mem_item(2_097_152)},
                "shared": {MEM_A: mem_item(4_096)},
            },
            {
                "running": {
                    ENGINE_A: run_item(2_000_000, 110_000_000),
                    ENGINE_B: run_item(500_000, 110_000_000),
                    ENGINE_NEW: run_item(100_000, 110_000_000),
                },
                "utilization": {
                    ENGINE_A: util_item(10.0),
                    ENGINE_B: util_item(5.0),
                },
                "dedicated": {
                    MEM_A: mem_item(3_145_728),
                    MEM_NEW: mem_item(4_096),
                },
                "shared": {MEM_A: mem_item(8_192), MEM_NEW: mem_item(0)},
            },
        ]
        backend = ScriptedBackend(collections)
        factory_memory_flags = []

        def backend_factory(include_memory=False):
            factory_memory_flags.append(include_memory)
            return backend

        args = make_args(
            process_name=["KRKR2.EXE"],
            wait=True,
            follow_new=True,
            stop_when_exited=True,
            wait_timeout=2.0,
            duration=10.0,
            interval=0.5,
            gpu_memory=True,
        )
        sink, stream = make_sink()
        code = sampler.run_sampler(
            args,
            sink,
            backend_factory=backend_factory,
            process_table_factory=lambda: table,
            platform_check=lambda: True,
            monotonic=clock.monotonic,
            sleep=clock.sleep,
        )
        events = read_events(stream)
        self.assertEqual(code, 0)
        self.assertEqual(backend.calls, [False, True, True])
        self.assertEqual(factory_memory_flags, [True])
        self.assertTrue(backend.closed)
        self.assertEqual(
            [event["type"] for event in events],
            [
                "meta", "waiting", "process", "sample", "sample",
                "unit_verification", "process", "sample", "process",
                "process", "summary",
            ],
        )
        meta = events[0]
        self.assertEqual(meta["target_process_names"], ["krkr2.exe"])
        self.assertTrue(meta["options"]["wait"])
        self.assertTrue(meta["options"]["gpu_memory"])
        self.assertFalse(meta["summarization"]["cross_engine_summed"])
        self.assertEqual(meta["summarization"]["running_time_ticks_per_second"], 10_000_000)
        idle = events[1]
        self.assertEqual(idle["process_names"], ["krkr2.exe"])
        self.assertEqual(idle["wait_timeout_s"], 2.0)

        process_events = events_of(events, "process")
        self.assertEqual(
            [(e["action"], e["pid"], e["name"]) for e in process_events],
            [
                ("appeared", PID_A, "krkr2.exe"),
                ("appeared", PID_B, "krkr2.exe"),
                ("exited", PID_A, "krkr2.exe"),
                ("exited", PID_B, "krkr2.exe"),
            ],
        )
        samples = events_of(events, "sample")
        self.assertEqual([s["seq"] for s in samples], [0, 1, 2])
        self.assertEqual([s["baseline"] for s in samples], [True, False, False])
        self.assertEqual([s["unit_verified"] for s in samples], [False, True, True])
        self.assertTrue(all(s["cross_engine_summed"] is False for s in samples))
        self.assertTrue(all("total_busy_ms" not in s for s in samples))

        baseline = samples[0]
        self.assertEqual(baseline["process_count"], 1)
        proc_a = baseline["processes"][0]
        self.assertEqual((proc_a["pid"], proc_a["name"], proc_a["present"]),
                         (PID_A, "krkr2.exe", True))
        self.assertEqual([row["state"] for row in proc_a["engines"]],
                         ["baseline", "baseline"])
        self.assertTrue(all(row["busy_ms"] is None for row in proc_a["engines"]))
        self.assertEqual(len(proc_a["memory"]), 1)
        self.assertEqual(proc_a["memory"][0]["dedicated_bytes"], 1_048_576)
        self.assertEqual(proc_a["memory"][0]["shared_bytes"], 2_048)
        self.assertTrue(baseline["gpu_memory_available"])
        self.assertEqual(baseline["memory_row_count"], 1)

        first_delta = samples[1]["processes"][0]
        by_type = {row["engtype"]: row for row in first_delta["engines"]}
        self.assertEqual(by_type["3D"]["busy_ms"], 50.0)
        self.assertEqual(by_type["Copy"]["busy_ms"], 25.0)
        self.assertEqual(by_type["3D"]["interval_ms"], 500.0)
        self.assertEqual(first_delta["memory"][0]["dedicated_bytes"], 2_097_152)
        self.assertEqual(first_delta["memory"][0]["shared_bytes"], 4_096)

        second_delta = {p["pid"]: p for p in samples[2]["processes"]}
        self.assertEqual(sorted(second_delta), [PID_A, PID_B])
        new_engine = second_delta[PID_B]["engines"][0]
        self.assertEqual(new_engine["state"], "baseline")
        self.assertIsNone(new_engine["busy_ms"])
        self.assertEqual(
            second_delta[PID_B]["memory"][0]["dedicated_bytes"], 4_096
        )
        self.assertEqual(second_delta[PID_B]["memory"][0]["shared_bytes"], 0)

        verification = events_of(events, "unit_verification")
        self.assertEqual(len(verification), 1)
        self.assertTrue(verification[0]["verified"])
        self.assertEqual(verification[0]["running_time_unit"], "100ns")
        self.assertEqual(verification[0]["positive_comparisons"], 2)

        summary = events[-1]
        self.assertEqual(summary["outcome"], "completed")
        self.assertEqual(summary["exit_code"], 0)
        self.assertEqual(summary["stop_reason"], "targets_exited")
        self.assertEqual(summary["sample_count"], 3)
        self.assertEqual(summary["baseline_sample_count"], 1)
        self.assertEqual(summary["observed_pids"], [PID_A, PID_B])
        self.assertAlmostEqual(summary["wait_elapsed_s"], 0.1)
        self.assertTrue(summary["unit_verification"]["verified"])
        self.assertFalse(summary["cross_engine_summed"])

    def test_wait_timeout_emits_explicit_target_not_found_exit_2(self):
        table = FakeProcessTable()
        clock = FakeClock(100.0)
        backend = ScriptedBackend([])
        args = make_args(
            process_name=["krkr2.exe"],
            wait=True,
            wait_timeout=0.25,
            duration=1.0,
            interval=0.5,
        )
        sink, stream = make_sink()
        with contextlib.redirect_stderr(io.StringIO()):
            code = sampler.run_sampler(
                args,
                sink,
                backend_factory=lambda include_memory=False: backend,
                process_table_factory=lambda: table,
                platform_check=lambda: True,
                monotonic=clock.monotonic,
                sleep=clock.sleep,
            )
        events = read_events(stream)
        self.assertEqual(code, 2)
        self.assertEqual(backend.calls, [])
        self.assertTrue(backend.closed)
        diagnostics = events_of(events, "diagnostic")
        self.assertEqual(len(diagnostics), 1)
        self.assertEqual(diagnostics[0]["level"], "error")
        self.assertEqual(diagnostics[0]["code"], "target_not_found")
        self.assertTrue(diagnostics[0]["details"]["wait"])
        self.assertEqual(diagnostics[0]["details"]["wait_timeout_s"], 0.25)
        self.assertIn("remediation", diagnostics[0])
        summary = events[-1]
        self.assertEqual(summary["outcome"], "error")
        self.assertEqual(summary["exit_code"], 2)
        self.assertEqual(summary["stop_reason"], "target_not_found")
        self.assertEqual(summary["sample_count"], 0)
        self.assertAlmostEqual(clock.sleeps[-1], 0.05)

    def test_missing_process_without_wait_exits_2_before_any_sample(self):
        backend = ScriptedBackend([])
        clock = FakeClock(100.0)
        args = make_args(process_name=["krkr2.exe"], duration=1.0)
        sink, stream = make_sink()
        with contextlib.redirect_stderr(io.StringIO()):
            code = sampler.run_sampler(
                args,
                sink,
                backend_factory=lambda include_memory=False: backend,
                process_table_factory=lambda: FakeProcessTable(),
                platform_check=lambda: True,
                monotonic=clock.monotonic,
                sleep=clock.sleep,
            )
        events = read_events(stream)
        self.assertEqual(code, 2)
        self.assertEqual(backend.calls, [])
        self.assertEqual(clock.sleeps, [])
        diagnostic = events_of(events, "diagnostic")[0]
        self.assertEqual(diagnostic["code"], "target_not_found")
        self.assertFalse(diagnostic["details"]["wait"])
        self.assertEqual(events[-1]["exit_code"], 2)

    def test_inconsistent_unit_emits_warning_and_stays_unverified(self):
        table = FakeProcessTable({PID_A: "krkr2.exe"})
        clock = FakeClock(100.0)
        collections = [
            {"running": {ENGINE_A: run_item(1_000_000, 100_000_000)},
             "utilization": {ENGINE_A: util_item(10.0)}},
            {"running": {ENGINE_A: run_item(1_250_000, 105_000_000)},
             "utilization": {ENGINE_A: util_item(10.0)}},
        ]
        backend = ScriptedBackend(collections)
        args = make_args(
            process_name=["krkr2.exe"], duration=0.5, interval=0.5
        )
        sink, stream = make_sink()
        with contextlib.redirect_stderr(io.StringIO()):
            code = sampler.run_sampler(
                args,
                sink,
                backend_factory=lambda include_memory=False: backend,
                process_table_factory=lambda: table,
                platform_check=lambda: True,
                monotonic=clock.monotonic,
                sleep=clock.sleep,
            )
        events = read_events(stream)
        self.assertEqual(code, 0)
        self.assertEqual(events_of(events, "unit_verification"), [])
        diagnostic = events_of(events, "diagnostic")[0]
        self.assertEqual(diagnostic["level"], "warning")
        self.assertEqual(diagnostic["code"], "unit_verification_failed")
        samples = events_of(events, "sample")
        self.assertEqual(len(samples), 2)
        self.assertFalse(samples[1]["unit_verified"])
        summary = events[-1]
        self.assertFalse(summary["unit_verification"]["verified"])
        self.assertFalse(summary["unit_verification"]["consistent"])
        self.assertEqual(summary["outcome"], "completed")

    def test_optional_memory_diagnostic_is_jsonl_and_sampling_continues(self):
        table = FakeProcessTable({PID_A: "krkr2.exe"})
        clock = FakeClock(100.0)
        pending = [
            {
                "level": "warning",
                "code": "gpu_memory_unavailable",
                "message": "PDH GPU Process Memory counters are unavailable.",
                "details": {"counter": sampler.GPU_PROCESS_DEDICATED_PATH},
                "remediation": "Continue without --gpu-memory or inspect PDH.",
            }
        ]
        collections = [
            {"running": {ENGINE_A: run_item(1_000_000, 100_000_000)}},
            {"running": {ENGINE_A: run_item(1_500_000, 105_000_000)}},
        ]
        backend = ScriptedBackend(collections, pending_diagnostics=pending)
        args = make_args(
            process_name=["krkr2.exe"],
            duration=0.5,
            interval=0.5,
            gpu_memory=True,
        )
        sink, stream = make_sink()
        with contextlib.redirect_stderr(io.StringIO()):
            code = sampler.run_sampler(
                args,
                sink,
                backend_factory=lambda include_memory=False: backend,
                process_table_factory=lambda: table,
                platform_check=lambda: True,
                monotonic=clock.monotonic,
                sleep=clock.sleep,
            )
        events = read_events(stream)
        self.assertEqual(code, 0)
        diagnostic = events_of(events, "diagnostic")[0]
        self.assertEqual(diagnostic["code"], "gpu_memory_unavailable")
        self.assertEqual(diagnostic["level"], "warning")
        self.assertEqual(diagnostic["remediation"], pending[0]["remediation"])
        samples = events_of(events, "sample")
        self.assertEqual(len(samples), 2)
        self.assertTrue(samples[1]["gpu_memory_requested"])
        self.assertFalse(samples[1]["gpu_memory_available"])
        self.assertEqual(samples[1]["memory_row_count"], 0)
        self.assertIsNone(samples[1]["processes"][0]["memory"])
        self.assertEqual(backend.calls, [False, True])
        self.assertEqual(events[-1]["outcome"], "completed")

    def test_without_process_filter_samples_all_gpu_pids_with_presence(self):
        table = FakeProcessTable({PID_A: "Game.exe"})
        clock = FakeClock(100.0)
        collections = [
            {
                "running": {
                    ENGINE_A: run_item(1_000_000, 100_000_000),
                    ENGINE_STALE: run_item(0, 100_000_000),
                }
            },
            {
                "running": {
                    ENGINE_A: run_item(1_500_000, 105_000_000),
                    ENGINE_STALE: run_item(100_000, 105_000_000),
                }
            },
        ]
        backend = ScriptedBackend(collections)
        args = make_args(duration=0.5, interval=0.5)
        sink, stream = make_sink()
        code = sampler.run_sampler(
            args,
            sink,
            backend_factory=lambda include_memory=False: backend,
            process_table_factory=lambda: table,
            platform_check=lambda: True,
            monotonic=clock.monotonic,
            sleep=clock.sleep,
        )
        events = read_events(stream)
        self.assertEqual(code, 0)
        self.assertEqual(events_of(events, "process"), [])
        samples = events_of(events, "sample")
        self.assertEqual(len(samples), 2)
        procs0 = {p["pid"]: p for p in samples[0]["processes"]}
        self.assertEqual(sorted(procs0), [PID_A, 5678])
        self.assertEqual(procs0[PID_A]["name"], "Game.exe")
        self.assertTrue(procs0[PID_A]["present"])
        self.assertIsNone(procs0[5678]["name"])
        self.assertFalse(procs0[5678]["present"])
        self.assertIsNone(procs0[PID_A]["memory"])
        procs1 = {p["pid"]: p for p in samples[1]["processes"]}
        self.assertEqual(procs1[PID_A]["engines"][0]["busy_ms"], 50.0)
        self.assertEqual(procs1[5678]["engines"][0]["busy_ms"], 10.0)
        self.assertFalse(procs1[PID_A]["present"] is False)
        summary = events[-1]
        self.assertEqual(summary["observed_pids"], [PID_A, 5678])
        self.assertEqual(summary["stop_reason"], "duration")
        self.assertFalse(summary["unit_verification"]["verified"])

    def test_keyboard_interrupt_emits_summary_and_exit_130(self):
        table = FakeProcessTable({PID_A: "krkr2.exe"})
        clock = FakeClock(100.0)
        collections = [
            {"running": {ENGINE_A: run_item(1_000_000, 100_000_000)}}
        ]
        backend = ScriptedBackend(collections)
        args = make_args(
            process_name=["krkr2.exe"], duration=None, interval=0.5
        )
        sink, stream = make_sink()

        def raise_interrupt(_seconds):
            raise KeyboardInterrupt

        code = sampler.run_sampler(
            args,
            sink,
            backend_factory=lambda include_memory=False: backend,
            process_table_factory=lambda: table,
            platform_check=lambda: True,
            monotonic=clock.monotonic,
            sleep=raise_interrupt,
        )
        events = read_events(stream)
        self.assertEqual(code, 130)
        self.assertTrue(backend.closed)
        diagnostic = events_of(events, "diagnostic")[0]
        self.assertEqual(diagnostic["code"], "interrupted")
        self.assertEqual(diagnostic["level"], "info")
        summary = events[-1]
        self.assertEqual(summary["outcome"], "interrupted")
        self.assertEqual(summary["exit_code"], 130)
        self.assertEqual(summary["stop_reason"], "interrupted")
        self.assertEqual(summary["sample_count"], 1)

    def test_runtime_backend_error_emits_diagnostic_exit_1(self):
        class BrokenBackend:
            def __init__(self):
                self.closed = False

            def collect(self, want_utilization=True):
                raise sampler.CounterBackendError(
                    "counter_collect_failed",
                    "PdhCollectQueryData failed: PDH_NO_DATA (0x800007D5)",
                    details={"operation": "PdhCollectQueryData"},
                    remediation="Inspect PDH status.",
                )

            def close(self):
                self.closed = True

        backend = BrokenBackend()
        sink, stream = make_sink()
        with contextlib.redirect_stderr(io.StringIO()):
            code = sampler.run_sampler(
                make_args(process_name=["krkr2.exe"], duration=1.0),
                sink,
                backend_factory=lambda include_memory=False: backend,
                process_table_factory=lambda: FakeProcessTable(
                    {PID_A: "krkr2.exe"}
                ),
                platform_check=lambda: True,
                monotonic=lambda: 100.0,
                sleep=lambda _seconds: None,
            )
        events = read_events(stream)
        self.assertEqual(code, 1)
        self.assertTrue(backend.closed)
        diagnostic = events_of(events, "diagnostic")[0]
        self.assertEqual(diagnostic["level"], "error")
        self.assertEqual(diagnostic["code"], "counter_collect_failed")
        self.assertEqual(diagnostic["details"]["operation"], "PdhCollectQueryData")
        self.assertEqual(diagnostic["remediation"], "Inspect PDH status.")
        summary = events[-1]
        self.assertEqual(summary["outcome"], "error")
        self.assertEqual(summary["exit_code"], 1)
        self.assertEqual(summary["sample_count"], 0)


class CliTest(unittest.TestCase):
    def test_parser_defaults_normalization_and_memory_alias(self):
        parser = sampler.build_parser()
        defaults = parser.parse_args([])
        sampler._validate_args(parser, defaults)
        self.assertEqual(defaults.process_name, [])
        self.assertEqual(defaults.interval, 0.5)
        self.assertEqual(defaults.output, "-")
        self.assertFalse(defaults.gpu_memory)

        args = parser.parse_args(
            [
                "--process-name", "dir/KRKR2.EXE",
                "--process-name", "krkr2.exe",
                "--wait", "--follow-new", "--stop-when-exited",
                "--wait-timeout", "1.5", "--duration", "2",
                "--interval", "0.25", "--gpu-memory",
            ]
        )
        sampler._validate_args(parser, args)
        self.assertEqual(args.process_name, ["krkr2.exe"])
        self.assertTrue(args.wait)
        self.assertTrue(args.follow_new)
        self.assertTrue(args.stop_when_exited)
        self.assertTrue(args.gpu_memory)

        alias = parser.parse_args(["--include-memory"])
        sampler._validate_args(parser, alias)
        self.assertTrue(alias.gpu_memory)

    def test_invalid_cli_combinations_exit_2(self):
        parser = sampler.build_parser()
        bad_argv = [
            ["--wait"],
            ["--wait-timeout", "1"],
            ["--follow-new"],
            ["--stop-when-exited"],
            ["--process-name", "krkr2.exe", "--wait-timeout", "1"],
            ["--process-name", "krkr2.exe", "--wait", "--wait-timeout", "-1"],
            ["--process-name", "   "],
            ["--interval", "0"],
            ["--interval", "nan"],
            ["--duration", "0"],
            ["--duration", "inf"],
        ]
        for argv in bad_argv:
            with self.subTest(argv=argv):
                args = parser.parse_args(argv)
                with contextlib.redirect_stderr(io.StringIO()):
                    with self.assertRaises(SystemExit) as raised:
                        sampler._validate_args(parser, args)
                self.assertEqual(raised.exception.code, 2)

    def test_main_unsupported_platform_emits_explicit_diagnostic(self):
        stream = io.StringIO()

        def boom(*_args, **_kwargs):
            raise AssertionError("backend must not be created when unsupported")

        with contextlib.redirect_stderr(io.StringIO()):
            code = sampler.main(
                ["--duration", "1", "--output", "-"],
                backend_factory=boom,
                process_table_factory=boom,
                platform_check=lambda: False,
                stdout=stream,
            )
        events = read_events(stream)
        self.assertEqual(code, 2)
        self.assertFalse(events[0]["platform_supported"])
        diagnostic = events_of(events, "diagnostic")[0]
        self.assertEqual(diagnostic["level"], "error")
        self.assertEqual(diagnostic["code"], "platform_unsupported")
        self.assertEqual(diagnostic["details"]["required_platform"], "win32")
        self.assertIn("remediation", diagnostic)
        summary = events[-1]
        self.assertEqual(summary["outcome"], "error")
        self.assertEqual(summary["exit_code"], 2)
        self.assertEqual(summary["stop_reason"], "platform_unsupported")

    def test_main_counter_unavailable_emits_jsonl_diagnostics_and_exit_2(self):
        stream = io.StringIO()

        def unavailable(include_memory=False):
            raise sampler.CounterUnavailable(
                "counter_unavailable",
                "PDH counter path is unavailable: PDH_CSTATUS_NO_OBJECT",
                details={
                    "counter": sampler.GPU_ENGINE_RUNNING_PATH,
                    "operation": "PdhAddEnglishCounterW",
                },
                remediation="Enable GPU performance counters on Windows.",
            )

        with contextlib.redirect_stderr(io.StringIO()):
            code = sampler.main(
                ["--duration", "1", "--output", "-"],
                backend_factory=unavailable,
                platform_check=lambda: True,
                stdout=stream,
            )
        events = read_events(stream)
        self.assertEqual(code, 2)
        diagnostic = events_of(events, "diagnostic")[0]
        self.assertEqual(diagnostic["level"], "error")
        self.assertEqual(diagnostic["code"], "counter_unavailable")
        self.assertEqual(diagnostic["details"]["counter"],
                         sampler.GPU_ENGINE_RUNNING_PATH)
        self.assertEqual(diagnostic["remediation"],
                         "Enable GPU performance counters on Windows.")
        summary = events[-1]
        self.assertEqual(summary["outcome"], "error")
        self.assertEqual(summary["exit_code"], 2)
        self.assertEqual(summary["stop_reason"], "counter_unavailable")


if __name__ == "__main__":
    unittest.main()
