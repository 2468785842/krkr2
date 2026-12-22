#!/usr/bin/env python3
"""Sample per-process, per-GPU-engine hardware busy time with Windows PDH.

Role: standalone Windows hardware-busy observer for game tests. It does not
launch a game and does not read game content. It waits for and follows the
requested process image name (for example ``krkr2.exe``) by polling the
Windows process table.

Counter contract:

* ``\\GPU Engine(*)\\Running Time`` is a cumulative PDH raw counter whose ticks
  are 100 nanoseconds. The busy time in one interval is
  ``(ticks_now - ticks_before) / 10000`` milliseconds.
* Busy time is reported separately for each
  ``(PID, LUID, phys, engine, engtype)`` instance. It is never summed across
  engines: engines can run concurrently, so such a sum is not wall time or
  utilization and can exceed 100 percent.
* The first sample for an engine instance is a baseline (``busy_ms`` is null).
* Windows PDH ``Utilization Percentage`` is cross-checked against
  ``delta_running_ticks / delta_counter_timestamp_ticks`` for matching
  instances. Passing that check verifies the 100 ns unit on the live host.
* With ``--gpu-memory``, ``GPU Process Memory(*)\\Dedicated Usage`` and
  ``Shared Usage`` are added per PID and LUID in bytes.

Output is UTF-8 JSONL: metadata, optional waiting/process events, samples,
optional unit verification, diagnostics and a final summary. Unsupported
platforms and unavailable counters produce explicit diagnostics and non-zero
exit codes.

Example (start the sampler first, then launch the game test externally)::

    python tools/trace/gpu_busy_sampler.py --process-name krkr2.exe \\
        --wait --follow-new --stop-when-exited --wait-timeout 120 \\
        --duration 600 --interval 0.25 --gpu-memory \\
        --output out/gpu-p0/gpu.jsonl
"""

from __future__ import annotations

import argparse
import ctypes
import datetime as _datetime
import json
import math
import re
import sys
import time
from pathlib import Path
from typing import Any, Callable, Iterable


SCHEMA = "krkr2.gpu_busy_sampler.v1"
GPU_ENGINE_RUNNING_PATH = r"\GPU Engine(*)\Running Time"
GPU_ENGINE_UTILIZATION_PATH = r"\GPU Engine(*)\Utilization Percentage"
GPU_PROCESS_DEDICATED_PATH = r"\GPU Process Memory(*)\Dedicated Usage"
GPU_PROCESS_SHARED_PATH = r"\GPU Process Memory(*)\Shared Usage"

# PDH GPU Engine Running Time ticks are 100 ns units. This conversion is
# verified at runtime against PDH Utilization Percentage before unit_verified
# becomes true in the output.
RUNNING_TICKS_PER_SECOND = 10_000_000
RUNNING_TICKS_PER_MS = 10_000
UNIT_VERIFY_TOLERANCE = 0.002

PDH_FMT_DOUBLE = 0x00000200
PDH_MORE_DATA = 0x800007D2
PDH_NO_DATA = 0x800007D5
PDH_CSTATUS_NO_MACHINE = 0x800007D0
PDH_CSTATUS_NO_INSTANCE = 0x800007D1
PDH_CSTATUS_NO_OBJECT = 0xC0000BB8
PDH_CSTATUS_NO_COUNTER = 0xC0000BB9
PDH_CSTATUS_INVALID_DATA = 0xC0000BBA
PDH_MEMORY_ALLOCATION_FAILURE = 0xC0000BBB
PDH_INVALID_HANDLE = 0xC0000BBC
PDH_INVALID_ARGUMENT = 0xC0000BBD
PDH_FUNCTION_NOT_FOUND = 0xC0000BBE
PDH_CALC_NEGATIVE_DENOMINATOR = 0x800007D6
PDH_CALC_NEGATIVE_TIMEBASE = 0x800007D7
PDH_CALC_NEGATIVE_VALUE = 0x800007D8

_PDH_STATUS_NAMES = {
    PDH_CSTATUS_NO_MACHINE: "PDH_CSTATUS_NO_MACHINE",
    PDH_CSTATUS_NO_INSTANCE: "PDH_CSTATUS_NO_INSTANCE",
    PDH_MORE_DATA: "PDH_MORE_DATA",
    0x800007D3: "PDH_CSTATUS_ITEM_NOT_VALIDATED",
    0x800007D4: "PDH_RETRY",
    PDH_NO_DATA: "PDH_NO_DATA",
    PDH_CALC_NEGATIVE_DENOMINATOR: "PDH_CALC_NEGATIVE_DENOMINATOR",
    PDH_CALC_NEGATIVE_TIMEBASE: "PDH_CALC_NEGATIVE_TIMEBASE",
    PDH_CALC_NEGATIVE_VALUE: "PDH_CALC_NEGATIVE_VALUE",
    PDH_CSTATUS_NO_OBJECT: "PDH_CSTATUS_NO_OBJECT",
    PDH_CSTATUS_NO_COUNTER: "PDH_CSTATUS_NO_COUNTER",
    PDH_CSTATUS_INVALID_DATA: "PDH_CSTATUS_INVALID_DATA",
    PDH_MEMORY_ALLOCATION_FAILURE: "PDH_MEMORY_ALLOCATION_FAILURE",
    PDH_INVALID_HANDLE: "PDH_INVALID_HANDLE",
    PDH_INVALID_ARGUMENT: "PDH_INVALID_ARGUMENT",
    PDH_FUNCTION_NOT_FOUND: "PDH_FUNCTION_NOT_FOUND",
}

_COUNTER_REMEDIATION = (
    "Run on Windows 10 1709+ with a WDDM 2.0+ GPU driver that exposes the "
    "GPU Engine/GPU Process Memory counter sets. Check that Performance "
    "Counters are enabled and working; remote or virtual sessions may not "
    "expose GPU Engine counters."
)

_LUID_PATTERN = r"0x[0-9A-Fa-f]+(?:_0x[0-9A-Fa-f]+)+"
_ENGINE_INSTANCE_RE = re.compile(
    rf"^pid_(?P<pid>\d+)_luid_(?P<luid>{_LUID_PATTERN})_phys_(?P<phys>\d+)"
    rf"_eng_(?P<engine>\d+)_engtype_(?P<engtype>.*)$"
)
_MEMORY_INSTANCE_RE = re.compile(
    rf"^pid_(?P<pid>\d+)_luid_(?P<luid>{_LUID_PATTERN})_phys_(?P<phys>\d+)"
    rf"(?:_part_(?P<part>\d+))?$"
)
_PID_PREFIX_RE = re.compile(r"^pid_(\d+)_")

INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value


class PlatformUnsupported(RuntimeError):
    """The sampler requires Windows PDH instead of a substitute backend."""


class CounterBackendError(RuntimeError):
    """A PDH or process-table operation failed with a structured diagnosis."""

    def __init__(
        self,
        code: str,
        message: str,
        *,
        details: dict[str, Any] | None = None,
        remediation: str | None = None,
    ) -> None:
        super().__init__(message)
        self.code = code
        self.details = details or {}
        self.remediation = remediation


class CounterUnavailable(CounterBackendError):
    """The required PDH GPU Engine counter is unavailable on this host."""


class _PdhFileTime(ctypes.Structure):
    _fields_ = [
        ("dwLowDateTime", ctypes.c_uint32),
        ("dwHighDateTime", ctypes.c_uint32),
    ]


class _RawCounter(ctypes.Structure):
    _fields_ = [
        ("CStatus", ctypes.c_uint32),
        ("TimeStamp", _PdhFileTime),
        ("FirstValue", ctypes.c_int64),
        ("SecondValue", ctypes.c_int64),
        ("MultiCount", ctypes.c_uint32),
    ]


class _RawCounterItem(ctypes.Structure):
    _fields_ = [
        ("szName", ctypes.c_wchar_p),
        ("RawValue", _RawCounter),
    ]


class _FormattedCounterValue(ctypes.Structure):
    _fields_ = [
        ("CStatus", ctypes.c_uint32),
        ("doubleValue", ctypes.c_double),
    ]


class _FormattedCounterItem(ctypes.Structure):
    _fields_ = [
        ("szName", ctypes.c_wchar_p),
        ("FmtValue", _FormattedCounterValue),
    ]


class _ProcessEntry32W(ctypes.Structure):
    _fields_ = [
        ("dwSize", ctypes.c_uint32),
        ("cntUsage", ctypes.c_uint32),
        ("th32ProcessID", ctypes.c_uint32),
        ("th32DefaultHeapID", ctypes.c_size_t),
        ("th32ModuleID", ctypes.c_uint32),
        ("cntThreads", ctypes.c_uint32),
        ("th32ParentProcessID", ctypes.c_uint32),
        ("pcPriClassBase", ctypes.c_long),
        ("dwFlags", ctypes.c_uint32),
        ("szExeFile", ctypes.c_wchar * 260),
    ]


def pdh_status_name(status: int) -> str:
    value = int(status) & 0xFFFFFFFF
    return _PDH_STATUS_NAMES.get(value, f"UNKNOWN_PDH_STATUS_0x{value:08X}")


def describe_pdh_status(status: int) -> str:
    value = int(status) & 0xFFFFFFFF
    return f"{pdh_status_name(value)} (0x{value:08X})"


def _status_ok(status: int) -> bool:
    return (int(status) & 0x80000000) == 0


def platform_supported(platform: str | None = None) -> bool:
    """True only for native Windows, the sole backend for this sampler."""

    return (sys.platform if platform is None else platform) == "win32"


def normalize_process_name(name: str) -> str:
    value = str(name).strip().replace("\\", "/").rsplit("/", 1)[-1]
    if not value:
        raise ValueError("process name must not be empty")
    return value.casefold()


def utc_now_iso() -> str:
    return (
        _datetime.datetime.now(_datetime.timezone.utc)
        .isoformat(timespec="milliseconds")
        .replace("+00:00", "Z")
    )


def instance_pid(instance_name: str) -> int | None:
    match = _PID_PREFIX_RE.match(instance_name)
    return int(match.group(1)) if match else None


def parse_engine_instance(instance_name: str) -> dict[str, Any] | None:
    pid = instance_pid(instance_name)
    if pid is None:
        return None
    match = _ENGINE_INSTANCE_RE.match(instance_name)
    if match:
        return {
            "pid": pid,
            "luid": match.group("luid"),
            "phys": int(match.group("phys")),
            "engine": int(match.group("engine")),
            "engtype": match.group("engtype"),
        }
    # Keep the PID and raw instance even if a future Windows build changes the
    # suffix format; do not discard the busy-time measurement.
    return {
        "pid": pid,
        "luid": None,
        "phys": None,
        "engine": None,
        "engtype": None,
    }


def parse_memory_instance(instance_name: str) -> dict[str, Any] | None:
    pid = instance_pid(instance_name)
    if pid is None:
        return None
    match = _MEMORY_INSTANCE_RE.match(instance_name)
    if match:
        return {
            "pid": pid,
            "luid": match.group("luid"),
            "phys": int(match.group("phys")),
            "part": int(match.group("part")) if match.group("part") is not None else None,
        }
    return {"pid": pid, "luid": None, "phys": None, "part": None}


def diff_engine_rows(
    previous_running: dict[str, dict[str, Any]],
    current_running: dict[str, dict[str, Any]],
    utilization: dict[str, dict[str, Any]] | None = None,
    *,
    pids: set[int] | None = None,
) -> list[dict[str, Any]]:
    """Compute one row per (PID, engine) without summing across engines."""

    del utilization  # Kept in the signature for callers; verification is separate.
    rows: list[dict[str, Any]] = []
    for instance_name, current in current_running.items():
        parsed = parse_engine_instance(instance_name)
        if parsed is None:
            continue
        pid = parsed["pid"]
        if pids is not None and pid not in pids:
            continue
        row: dict[str, Any] = {
            "instance": instance_name,
            "pid": pid,
            "luid": parsed["luid"],
            "phys": parsed["phys"],
            "engine": parsed["engine"],
            "engtype": parsed["engtype"],
            "counter_status": int(current["status"]),
            "cumulative_running_ticks_100ns": int(current["ticks"]),
            "counter_timestamp_100ns": int(current["timestamp"]),
            "delta_running_ticks_100ns": None,
            "interval_ticks_100ns": None,
            "interval_ms": None,
            "busy_ms": None,
            "busy_s": None,
            "busy_fraction": None,
            "state": "baseline",
        }
        previous = previous_running.get(instance_name)
        if not _status_ok(row["counter_status"]):
            row["state"] = "counter_error"
        elif previous is None or not _status_ok(previous["status"]):
            row["state"] = "baseline"
        else:
            delta_ticks = int(current["ticks"]) - int(previous["ticks"])
            delta_timestamp = int(current["timestamp"]) - int(previous["timestamp"])
            if delta_ticks < 0:
                row["state"] = "counter_reset"
            elif delta_timestamp <= 0:
                row["state"] = "timestamp_error"
            else:
                row.update(
                    {
                        "delta_running_ticks_100ns": delta_ticks,
                        "interval_ticks_100ns": delta_timestamp,
                        "interval_ms": delta_timestamp / RUNNING_TICKS_PER_MS,
                        "busy_ms": delta_ticks / RUNNING_TICKS_PER_MS,
                        "busy_s": delta_ticks / RUNNING_TICKS_PER_SECOND,
                        "busy_fraction": delta_ticks / delta_timestamp,
                        "state": "ok",
                    }
                )
        rows.append(row)
    rows.sort(
        key=lambda row: (
            row["pid"],
            row["luid"] or "",
            row["phys"] if row["phys"] is not None else -1,
            row["engine"] if row["engine"] is not None else -1,
            row["instance"],
        )
    )
    return rows


def build_memory_rows(
    dedicated: dict[str, dict[str, Any]] | None,
    shared: dict[str, dict[str, Any]] | None,
    *,
    pids: set[int] | None = None,
) -> list[dict[str, Any]]:
    """Group GPU Process Memory raw bytes per PID/LUID, never as a total."""

    names = sorted(set(dedicated or {}) | set(shared or {}))
    rows: list[dict[str, Any]] = []
    for instance_name in names:
        parsed = parse_memory_instance(instance_name)
        if parsed is None:
            continue
        pid = parsed["pid"]
        if pids is not None and pid not in pids:
            continue
        dedicated_item = (dedicated or {}).get(instance_name)
        shared_item = (shared or {}).get(instance_name)
        dedicated_bytes = None
        shared_bytes = None
        if dedicated_item is not None and _status_ok(dedicated_item["status"]):
            value = int(dedicated_item["value"])
            dedicated_bytes = value if value >= 0 else None
        if shared_item is not None and _status_ok(shared_item["status"]):
            value = int(shared_item["value"])
            shared_bytes = value if value >= 0 else None
        rows.append(
            {
                "instance": instance_name,
                "pid": pid,
                "luid": parsed["luid"],
                "phys": parsed["phys"],
                "part": parsed["part"],
                "dedicated_bytes": dedicated_bytes,
                "shared_bytes": shared_bytes,
            }
        )
    rows.sort(
        key=lambda row: (
            row["pid"],
            row["luid"] or "",
            row["phys"] if row["phys"] is not None else -1,
            row["part"] if row["part"] is not None else -1,
            row["instance"],
        )
    )
    return rows


class UnitVerifier:
    """Cross-check Running Time ticks against PDH Utilization Percentage."""

    def __init__(self, tolerance: float = UNIT_VERIFY_TOLERANCE) -> None:
        self.tolerance = tolerance
        self.verified = False
        self.consistent = True
        self.comparisons = 0
        self.positive_comparisons = 0
        self.max_abs_fraction_error: float | None = None

    def observe(
        self,
        previous_running: dict[str, dict[str, Any]],
        current_running: dict[str, dict[str, Any]],
        utilization: dict[str, dict[str, Any]] | None,
    ) -> dict[str, Any] | None:
        """Return a verification event once the unit is confirmed."""

        if self.verified or not utilization:
            return None
        for instance_name in sorted(current_running):
            current = current_running[instance_name]
            previous = previous_running.get(instance_name)
            reported = utilization.get(instance_name)
            if previous is None or reported is None:
                continue
            if not (_status_ok(current["status"]) and _status_ok(previous["status"])):
                continue
            if not _status_ok(reported["status"]):
                continue
            delta_ticks = int(current["ticks"]) - int(previous["ticks"])
            delta_timestamp = int(current["timestamp"]) - int(previous["timestamp"])
            if delta_ticks < 0 or delta_timestamp <= 0:
                continue
            actual_fraction = delta_ticks / delta_timestamp
            reported_fraction = float(reported["percent"]) / 100.0
            if not (math.isfinite(actual_fraction) and math.isfinite(reported_fraction)):
                self.comparisons += 1
                self.consistent = False
                continue
            error = abs(actual_fraction - reported_fraction)
            self.comparisons += 1
            if (
                delta_ticks > 0
                and actual_fraction > self.tolerance
                and reported_fraction > self.tolerance
            ):
                self.positive_comparisons += 1
            if self.max_abs_fraction_error is None or error > self.max_abs_fraction_error:
                self.max_abs_fraction_error = error
            if error > self.tolerance:
                self.consistent = False
        if self.positive_comparisons > 0 and self.consistent:
            self.verified = True
            return self.to_event()
        return None

    def as_dict(self) -> dict[str, Any]:
        return {
            "verified": self.verified,
            "running_time_unit": "100ns",
            "running_time_ticks_per_second": RUNNING_TICKS_PER_SECOND,
            "method": (
                "delta_running_time_ticks / delta_pdh_timestamp_ticks == "
                "PDH Utilization Percentage / 100"
            ),
            "tolerance_fraction": self.tolerance,
            "minimum_positive_fraction": self.tolerance,
            "comparisons": self.comparisons,
            "positive_comparisons": self.positive_comparisons,
            "max_abs_fraction_error": self.max_abs_fraction_error,
            "consistent": self.consistent,
        }

    def to_event(self) -> dict[str, Any]:
        event = {"type": "unit_verification"}
        event.update(self.as_dict())
        return event


class _PdhLibrary:
    def __init__(self) -> None:
        if not platform_supported():
            raise PlatformUnsupported(f"Windows PDH is unavailable on {sys.platform}")
        try:
            self.dll = ctypes.WinDLL("pdh.dll", use_last_error=True)
        except (AttributeError, OSError) as exc:
            raise CounterUnavailable(
                "pdh_library_unavailable",
                f"Cannot load Windows PDH library pdh.dll: {exc}",
                details={"library": "pdh.dll", "platform": sys.platform},
                remediation=_COUNTER_REMEDIATION,
            ) from exc
        try:
            self.dll.PdhOpenQueryW.argtypes = [
                ctypes.c_wchar_p,
                ctypes.c_size_t,
                ctypes.POINTER(ctypes.c_void_p),
            ]
            self.dll.PdhOpenQueryW.restype = ctypes.c_uint32
            self.dll.PdhAddEnglishCounterW.argtypes = [
                ctypes.c_void_p,
                ctypes.c_wchar_p,
                ctypes.c_size_t,
                ctypes.POINTER(ctypes.c_void_p),
            ]
            self.dll.PdhAddEnglishCounterW.restype = ctypes.c_uint32
            self.dll.PdhCollectQueryData.argtypes = [ctypes.c_void_p]
            self.dll.PdhCollectQueryData.restype = ctypes.c_uint32
            self.dll.PdhGetRawCounterArrayW.argtypes = [
                ctypes.c_void_p,
                ctypes.POINTER(ctypes.c_uint32),
                ctypes.POINTER(ctypes.c_uint32),
                ctypes.POINTER(_RawCounterItem),
            ]
            self.dll.PdhGetRawCounterArrayW.restype = ctypes.c_uint32
            self.dll.PdhGetFormattedCounterArrayW.argtypes = [
                ctypes.c_void_p,
                ctypes.c_uint32,
                ctypes.POINTER(ctypes.c_uint32),
                ctypes.POINTER(ctypes.c_uint32),
                ctypes.POINTER(_FormattedCounterItem),
            ]
            self.dll.PdhGetFormattedCounterArrayW.restype = ctypes.c_uint32
            self.dll.PdhCloseQuery.argtypes = [ctypes.c_void_p]
            self.dll.PdhCloseQuery.restype = ctypes.c_uint32
        except AttributeError as exc:
            raise CounterUnavailable(
                "pdh_api_unavailable",
                f"pdh.dll does not provide the required PDH API: {exc}",
                details={"library": "pdh.dll"},
                remediation=_COUNTER_REMEDIATION,
            ) from exc


class WindowsPdhBackend:
    """PDH wildcard query for GPU Engine Running Time and optional counters."""

    def __init__(self, include_memory: bool = False) -> None:
        self.include_memory = bool(include_memory)
        self.utilization_available = False
        self.memory_available = False
        self._utilization_error: CounterBackendError | None = None
        self._memory_error: CounterBackendError | None = None
        self._pending_diagnostics: list[dict[str, Any]] = []
        self._closed = False
        self._query = ctypes.c_void_p()
        self._running_counter = ctypes.c_void_p()
        self._utilization_counter = ctypes.c_void_p()
        self._dedicated_counter = ctypes.c_void_p()
        self._shared_counter = ctypes.c_void_p()
        self._lib = _PdhLibrary()
        self._open()

    def _open(self) -> None:
        status = self._lib.dll.PdhOpenQueryW(None, 0, ctypes.byref(self._query))
        if status != 0:
            raise CounterUnavailable(
                "pdh_query_open_failed",
                f"PdhOpenQueryW failed: {describe_pdh_status(status)}",
                details={
                    "operation": "PdhOpenQueryW",
                    "pdh_status": f"0x{int(status) & 0xFFFFFFFF:08X}",
                    "pdh_status_name": pdh_status_name(status),
                },
                remediation=_COUNTER_REMEDIATION,
            )
        try:
            self._add_required(
                self._running_counter, GPU_ENGINE_RUNNING_PATH, "running_time"
            )
            self._add_optional_utilization()
            if self.include_memory:
                self._add_optional_memory()
        except BaseException:
            self.close()
            raise

    def _add_counter(self, handle: ctypes.c_void_p, path: str) -> None:
        status = self._lib.dll.PdhAddEnglishCounterW(
            self._query, path, 0, ctypes.byref(handle)
        )
        if status != 0:
            raise CounterUnavailable(
                "counter_unavailable",
                f"PDH counter {path} is unavailable: {describe_pdh_status(status)}",
                details={
                    "counter": path,
                    "operation": "PdhAddEnglishCounterW",
                    "pdh_status": f"0x{int(status) & 0xFFFFFFFF:08X}",
                    "pdh_status_name": pdh_status_name(status),
                },
                remediation=_COUNTER_REMEDIATION,
            )

    def _add_required(
        self, handle: ctypes.c_void_p, path: str, role: str
    ) -> None:
        try:
            self._add_counter(handle, path)
        except CounterBackendError as exc:
            exc.details["role"] = role
            raise

    def _add_optional_utilization(self) -> None:
        try:
            self._add_counter(self._utilization_counter, GPU_ENGINE_UTILIZATION_PATH)
            self.utilization_available = True
        except CounterBackendError as exc:
            self._utilization_error = exc
            self._pending_diagnostics.append(
                {
                    "level": "warning",
                    "code": "unit_verification_unavailable",
                    "message": (
                        "PDH GPU Engine Utilization Percentage is unavailable; "
                        "busy_ms still uses the documented 100ns Running Time "
                        "ticks, but the unit cannot be cross-checked on this host."
                    ),
                    "details": dict(exc.details),
                    "remediation": (
                        "Check the Windows GPU performance counters; "
                        "unit_verified stays false in the output."
                    ),
                }
            )

    def _add_optional_memory(self) -> None:
        try:
            self._add_counter(self._dedicated_counter, GPU_PROCESS_DEDICATED_PATH)
            self._add_counter(self._shared_counter, GPU_PROCESS_SHARED_PATH)
            self.memory_available = True
        except CounterBackendError as exc:
            self._memory_error = exc
            self.memory_available = False
            self._pending_diagnostics.append(
                {
                    "level": "warning",
                    "code": "gpu_memory_unavailable",
                    "message": (
                        "PDH GPU Process Memory counters are unavailable; "
                        "busy-time sampling continues without memory data."
                    ),
                    "details": dict(exc.details),
                    "remediation": (
                        "Check the GPU Process Memory counter set or omit "
                        "--gpu-memory to silence this warning."
                    ),
                }
            )

    def drain_diagnostics(self) -> list[dict[str, Any]]:
        pending = self._pending_diagnostics
        self._pending_diagnostics = []
        return pending

    def _disable_utilization(self, exc: CounterBackendError) -> None:
        if not self.utilization_available and self._utilization_error is not None:
            return
        self.utilization_available = False
        self._utilization_error = exc
        self._pending_diagnostics.append(
            {
                "level": "warning",
                "code": "unit_verification_unavailable",
                "message": (
                    "PDH Utilization Percentage formatting failed; busy_ms "
                    "continues from Running Time with the documented 100ns unit, "
                    "but the unit cannot be cross-checked on this host."
                ),
                "details": dict(exc.details),
                "remediation": "Inspect the PDH status and GPU performance counters.",
            }
        )

    def _disable_memory(self, exc: CounterBackendError) -> None:
        if not self.memory_available and self._memory_error is not None:
            return
        self.memory_available = False
        self._memory_error = exc
        self._pending_diagnostics.append(
            {
                "level": "warning",
                "code": "gpu_memory_unavailable",
                "message": (
                    "PDH GPU Process Memory sampling failed; busy-time sampling "
                    "continues without memory data."
                ),
                "details": dict(exc.details),
                "remediation": "Inspect the PDH status and GPU performance counters.",
            }
        )

    def collect(self, want_utilization: bool = True) -> dict[str, Any]:
        if self._closed:
            raise CounterBackendError(
                "backend_closed", "PDH query has already been closed."
            )
        status = self._lib.dll.PdhCollectQueryData(self._query)
        if status != 0:
            raise CounterBackendError(
                "counter_collect_failed",
                f"PdhCollectQueryData failed: {describe_pdh_status(status)}",
                details={
                    "operation": "PdhCollectQueryData",
                    "pdh_status": f"0x{int(status) & 0xFFFFFFFF:08X}",
                    "pdh_status_name": pdh_status_name(status),
                },
                remediation=_COUNTER_REMEDIATION,
            )
        collected_ns = time.perf_counter_ns()
        running_raw = self._read_raw_array(self._running_counter, "Running Time")
        running = {
            name: {
                "ticks": item["value"],
                "timestamp": item["timestamp"],
                "status": item["status"],
            }
            for name, item in running_raw.items()
        }
        utilization = None
        if want_utilization and self.utilization_available:
            try:
                formatted = self._read_formatted_array(self._utilization_counter)
                utilization = {
                    name: {"percent": item["value"], "status": item["status"]}
                    for name, item in formatted.items()
                }
            except CounterBackendError as exc:
                self._disable_utilization(exc)
        dedicated = None
        shared = None
        if self.include_memory and self.memory_available:
            try:
                dedicated_raw = self._read_raw_array(
                    self._dedicated_counter, "GPU Process Memory Dedicated Usage"
                )
                shared_raw = self._read_raw_array(
                    self._shared_counter, "GPU Process Memory Shared Usage"
                )
                dedicated = {
                    name: {"value": item["value"], "status": item["status"]}
                    for name, item in dedicated_raw.items()
                }
                shared = {
                    name: {"value": item["value"], "status": item["status"]}
                    for name, item in shared_raw.items()
                }
            except CounterBackendError as exc:
                self._disable_memory(exc)
                dedicated = None
                shared = None
        return {
            "running": running,
            "utilization": utilization,
            "dedicated": dedicated,
            "shared": shared,
            "collected_ns": collected_ns,
        }

    def _read_raw_array(
        self, counter: ctypes.c_void_p, label: str
    ) -> dict[str, dict[str, int]]:
        size = ctypes.c_uint32(0)
        count = ctypes.c_uint32(0)
        status = self._lib.dll.PdhGetRawCounterArrayW(
            counter, ctypes.byref(size), ctypes.byref(count), None
        )
        if status in (PDH_NO_DATA, PDH_CSTATUS_NO_INSTANCE) and size.value == 0:
            return {}
        if status not in (0, PDH_MORE_DATA):
            raise self._counter_read_error("PdhGetRawCounterArrayW", label, status)
        if size.value == 0:
            return {}
        for _ in range(4):
            buffer = ctypes.create_string_buffer(size.value)
            count = ctypes.c_uint32(0)
            status = self._lib.dll.PdhGetRawCounterArrayW(
                counter,
                ctypes.byref(size),
                ctypes.byref(count),
                ctypes.cast(buffer, ctypes.POINTER(_RawCounterItem)),
            )
            if status == PDH_MORE_DATA:
                if size.value == 0:
                    return {}
                continue
            if status in (PDH_NO_DATA, PDH_CSTATUS_NO_INSTANCE):
                return {}
            if status != 0:
                raise self._counter_read_error(
                    "PdhGetRawCounterArrayW", label, status
                )
            items = ctypes.cast(buffer, ctypes.POINTER(_RawCounterItem))
            result: dict[str, dict[str, int]] = {}
            for index in range(count.value):
                item = items[index]
                name = item.szName
                if not name:
                    continue
                raw = item.RawValue
                timestamp = (
                    int(raw.TimeStamp.dwHighDateTime) << 32
                ) | int(raw.TimeStamp.dwLowDateTime)
                result[str(name)] = {
                    "value": int(raw.FirstValue),
                    "timestamp": timestamp,
                    "status": int(raw.CStatus),
                }
            return result
        raise CounterBackendError(
            "pdh_buffer_race",
            f"PDH array for {label} kept growing during four read attempts.",
            details={"counter_label": label},
        )

    def _read_formatted_array(
        self, counter: ctypes.c_void_p
    ) -> dict[str, dict[str, Any]]:
        size = ctypes.c_uint32(0)
        count = ctypes.c_uint32(0)
        status = self._lib.dll.PdhGetFormattedCounterArrayW(
            counter, PDH_FMT_DOUBLE, ctypes.byref(size), ctypes.byref(count), None
        )
        if status in (PDH_NO_DATA, PDH_CSTATUS_NO_INSTANCE) and size.value == 0:
            return {}
        if status not in (0, PDH_MORE_DATA):
            raise self._counter_read_error(
                "PdhGetFormattedCounterArrayW",
                "GPU Engine Utilization Percentage",
                status,
            )
        if size.value == 0:
            return {}
        for _ in range(4):
            buffer = ctypes.create_string_buffer(size.value)
            count = ctypes.c_uint32(0)
            status = self._lib.dll.PdhGetFormattedCounterArrayW(
                counter,
                PDH_FMT_DOUBLE,
                ctypes.byref(size),
                ctypes.byref(count),
                ctypes.cast(buffer, ctypes.POINTER(_FormattedCounterItem)),
            )
            if status == PDH_MORE_DATA:
                if size.value == 0:
                    return {}
                continue
            if status in (PDH_NO_DATA, PDH_CSTATUS_NO_INSTANCE):
                return {}
            if status != 0:
                raise self._counter_read_error(
                    "PdhGetFormattedCounterArrayW",
                    "GPU Engine Utilization Percentage",
                    status,
                )
            items = ctypes.cast(buffer, ctypes.POINTER(_FormattedCounterItem))
            result: dict[str, dict[str, Any]] = {}
            for index in range(count.value):
                item = items[index]
                name = item.szName
                if not name:
                    continue
                value = float(item.FmtValue.doubleValue)
                item_status = int(item.FmtValue.CStatus)
                if not math.isfinite(value):
                    item_status = PDH_CSTATUS_INVALID_DATA
                result[str(name)] = {"value": value, "status": item_status}
            return result
        raise CounterBackendError(
            "pdh_buffer_race",
            "PDH formatted array kept growing during four read attempts.",
            details={"counter_label": "GPU Engine Utilization Percentage"},
        )

    @staticmethod
    def _counter_read_error(
        operation: str, label: str, status: int
    ) -> CounterBackendError:
        return CounterBackendError(
            "counter_read_failed",
            f"{operation} failed for {label}: {describe_pdh_status(status)}",
            details={
                "operation": operation,
                "counter_label": label,
                "pdh_status": f"0x{int(status) & 0xFFFFFFFF:08X}",
                "pdh_status_name": pdh_status_name(status),
            },
            remediation=_COUNTER_REMEDIATION,
        )

    def close(self) -> None:
        if self._closed:
            return
        self._closed = True
        if self._query.value:
            try:
                self._lib.dll.PdhCloseQuery(self._query)
            finally:
                self._query = ctypes.c_void_p()


TH32CS_SNAPPROCESS = 0x00000002
ERROR_NO_MORE_FILES = 18
WAIT_POLL_SECONDS = 0.1


class WindowsProcessTable:
    """Read PID to executable-image-name mappings via Toolhelp32 only."""

    def __init__(self) -> None:
        if not platform_supported():
            raise PlatformUnsupported(
                f"Windows Toolhelp32 process table is unavailable on {sys.platform}"
            )
        try:
            self._kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        except (AttributeError, OSError) as exc:
            raise CounterBackendError(
                "process_table_unavailable",
                f"Cannot load Windows kernel32 process table API: {exc}",
                details={"library": "kernel32", "platform": sys.platform},
            ) from exc
        try:
            self._kernel32.CreateToolhelp32Snapshot.argtypes = [
                ctypes.c_uint32,
                ctypes.c_uint32,
            ]
            self._kernel32.CreateToolhelp32Snapshot.restype = ctypes.c_void_p
            self._kernel32.Process32FirstW.argtypes = [
                ctypes.c_void_p,
                ctypes.POINTER(_ProcessEntry32W),
            ]
            self._kernel32.Process32FirstW.restype = ctypes.c_int
            self._kernel32.Process32NextW.argtypes = [
                ctypes.c_void_p,
                ctypes.POINTER(_ProcessEntry32W),
            ]
            self._kernel32.Process32NextW.restype = ctypes.c_int
            self._kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
            self._kernel32.CloseHandle.restype = ctypes.c_int
        except AttributeError as exc:
            raise CounterBackendError(
                "process_table_unavailable",
                f"kernel32 does not provide the required Toolhelp32 API: {exc}",
                details={"library": "kernel32"},
            ) from exc

    @staticmethod
    def _snapshot_error(operation: str, win32_error: int) -> CounterBackendError:
        return CounterBackendError(
            "process_snapshot_failed",
            f"{operation} failed with Windows error {win32_error}",
            details={"operation": operation, "win32_error": win32_error},
        )

    def snapshot(self) -> dict[int, str]:
        snapshot = self._kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
        if snapshot in (None, 0, INVALID_HANDLE_VALUE):
            raise self._snapshot_error(
                "CreateToolhelp32Snapshot", ctypes.get_last_error()
            )
        try:
            entry = _ProcessEntry32W()
            entry.dwSize = ctypes.sizeof(_ProcessEntry32W)
            if not self._kernel32.Process32FirstW(snapshot, ctypes.byref(entry)):
                error = ctypes.get_last_error()
                if error == ERROR_NO_MORE_FILES:
                    return {}
                raise self._snapshot_error("Process32FirstW", error)
            processes: dict[int, str] = {}
            while True:
                pid = int(entry.th32ProcessID)
                name = str(entry.szExeFile)
                if pid > 0 and name:
                    processes[pid] = name
                if not self._kernel32.Process32NextW(snapshot, ctypes.byref(entry)):
                    error = ctypes.get_last_error()
                    if error not in (0, ERROR_NO_MORE_FILES):
                        raise self._snapshot_error("Process32NextW", error)
                    break
            return processes
        finally:
            self._kernel32.CloseHandle(snapshot)


def create_backend(include_memory: bool = False) -> Any:
    return WindowsPdhBackend(include_memory=include_memory)


def create_process_table() -> Any:
    return WindowsProcessTable()


class JsonlSink:
    """Write one compact UTF-8 JSON object per line and flush every event."""

    def __init__(self, output: str = "-", *, stdout: Any = None) -> None:
        self._closed = False
        self._owns_stream = False
        if output == "-":
            self._stream = stdout if stdout is not None else sys.stdout
        else:
            path = Path(output)
            path.parent.mkdir(parents=True, exist_ok=True)
            self._stream = path.open("w", encoding="utf-8", newline="\n")
            self._owns_stream = True

    def emit(self, event: dict[str, Any]) -> None:
        if self._closed:
            raise RuntimeError("JSONL sink is closed")
        line = json.dumps(
            event, ensure_ascii=True, allow_nan=False, separators=(",", ":")
        )
        self._stream.write(line + "\n")
        self._stream.flush()

    def close(self) -> None:
        if self._closed:
            return
        self._closed = True
        if self._owns_stream:
            self._stream.close()

    def __enter__(self) -> "JsonlSink":
        return self

    def __exit__(self, exc_type: Any, exc: Any, tb: Any) -> bool:
        self.close()
        return False


def _write_stderr_text(text: str) -> None:
    try:
        safe = text.encode("ascii", "backslashreplace").decode("ascii")
        sys.stderr.write(safe)
        sys.stderr.flush()
    except OSError:
        pass


def _report_to_stderr(event: dict[str, Any]) -> None:
    if event.get("level") not in ("warning", "error"):
        return
    parts = [
        f"gpu_busy_sampler: {event.get('level')}: {event.get('code')}: "
        f"{event.get('message', '')}"
    ]
    remediation = event.get("remediation")
    if remediation:
        parts.append(f"Remediation: {remediation}")
    _write_stderr_text(" ".join(parts) + "\n")


def diagnostic_event(
    level: str,
    code: str,
    message: str,
    *,
    details: dict[str, Any] | None = None,
    remediation: str | None = None,
    timestamp_utc: str | None = None,
) -> dict[str, Any]:
    event: dict[str, Any] = {
        "type": "diagnostic",
        "schema": SCHEMA,
        "timestamp_utc": timestamp_utc or utc_now_iso(),
        "level": level,
        "code": code,
        "message": message,
        "details": dict(details or {}),
    }
    if remediation:
        event["remediation"] = remediation
    return event


def _emit_diagnostic(
    sink: JsonlSink,
    level: str,
    code: str,
    message: str,
    *,
    details: dict[str, Any] | None = None,
    remediation: str | None = None,
    report: bool = True,
    timestamp_utc: str | None = None,
) -> dict[str, Any]:
    event = diagnostic_event(
        level,
        code,
        message,
        details=details,
        remediation=remediation,
        timestamp_utc=timestamp_utc,
    )
    sink.emit(event)
    if report:
        _report_to_stderr(event)
    return event


def _flush_backend_diagnostics(sink: JsonlSink, backend: Any) -> None:
    drain = getattr(backend, "drain_diagnostics", None)
    if not callable(drain):
        return
    for item in drain() or ():
        if not isinstance(item, dict):
            continue
        level = str(item.get("level", "warning"))
        code = str(item.get("code", "backend_diagnostic"))
        message = str(item.get("message", "Backend diagnostic"))
        details = item.get("details")
        details = dict(details) if isinstance(details, dict) else {}
        remediation = item.get("remediation")
        _emit_diagnostic(
            sink,
            level,
            code,
            message,
            details=details,
            remediation=str(remediation) if remediation else None,
        )


def _normalize_target_names(names: Iterable[str] | None) -> list[str]:
    result: list[str] = []
    seen: set[str] = set()
    for raw in names or []:
        normalized = normalize_process_name(raw)
        if normalized not in seen:
            seen.add(normalized)
            result.append(normalized)
    return result


def _take_process_snapshot(process_table: Any) -> dict[int, str]:
    snapshot = process_table.snapshot()
    if not isinstance(snapshot, dict):
        raise CounterBackendError(
            "process_table_invalid",
            "The process table backend did not return a pid-to-name mapping.",
            details={"returned_type": type(snapshot).__name__},
        )
    result: dict[int, str] = {}
    for raw_pid, raw_name in snapshot.items():
        try:
            pid = int(raw_pid)
        except (TypeError, ValueError):
            continue
        name = str(raw_name or "").strip()
        if pid > 0 and name:
            result[pid] = name
    return result


def _matching_processes(
    snapshot: dict[int, str], target_names: set[str]
) -> dict[int, str]:
    matches: dict[int, str] = {}
    for pid, raw_name in snapshot.items():
        try:
            normalized = normalize_process_name(raw_name)
        except ValueError:
            continue
        if normalized in target_names:
            matches[pid] = raw_name
    return matches


def _filter_running_to_pids(
    running: dict[str, dict[str, Any]], pids: set[int] | None
) -> dict[str, dict[str, Any]]:
    if pids is None:
        return dict(running)
    return {
        instance_name: value
        for instance_name, value in running.items()
        if instance_pid(instance_name) in pids
    }


def _purge_pid_from_running(
    running: dict[str, dict[str, Any]], pid: int
) -> dict[str, dict[str, Any]]:
    return {
        instance_name: value
        for instance_name, value in running.items()
        if instance_pid(instance_name) != pid
    }


def _process_event(action: str, pid: int, name: str, timestamp_utc: str) -> dict[str, Any]:
    return {
        "type": "process",
        "schema": SCHEMA,
        "timestamp_utc": timestamp_utc,
        "action": action,
        "pid": int(pid),
        "name": name,
    }


def _build_meta_event(
    *,
    timestamp_utc: str,
    platform_supported_now: bool,
    target_names: list[str],
    wait: bool,
    follow_new: bool,
    stop_when_exited: bool,
    wait_timeout: float | None,
    duration: float | None,
    interval: float,
    gpu_memory: bool,
) -> dict[str, Any]:
    return {
        "type": "meta",
        "schema": SCHEMA,
        "tool": "gpu_busy_sampler",
        "timestamp_utc": timestamp_utc,
        "platform": sys.platform,
        "platform_supported": bool(platform_supported_now),
        "target_process_names": list(target_names),
        "options": {
            "wait": bool(wait),
            "follow_new": bool(follow_new),
            "stop_when_exited": bool(stop_when_exited),
            "wait_timeout_s": wait_timeout,
            "duration_s": duration,
            "interval_s": interval,
            "gpu_memory": bool(gpu_memory),
        },
        "counters": {
            "required": {"running_time": GPU_ENGINE_RUNNING_PATH},
            "optional_unit_crosscheck": [GPU_ENGINE_UTILIZATION_PATH],
            "optional_memory": (
                [GPU_PROCESS_DEDICATED_PATH, GPU_PROCESS_SHARED_PATH]
                if gpu_memory
                else []
            ),
        },
        "summarization": {
            "running_time_unit": "100ns",
            "running_time_ticks_per_second": RUNNING_TICKS_PER_SECOND,
            "busy_ms_formula": "delta_running_ticks_100ns / 10000",
            "busy_time_grouping": ["pid", "luid", "phys", "engine", "engtype"],
            "cross_engine_summed": False,
            "warning": (
                "Never sum busy_ms across GPU engine rows; engines can run "
                "concurrently, so the sum is not wall time or utilization."
            ),
        },
        "memory_contract": {
            "units": "bytes",
            "grouping": "Per PID and LUID; dedicated_bytes and shared_bytes are separate.",
            "summed_across_processes": False,
        },
    }


def _build_sample_event(
    *,
    seq: int,
    baseline: bool,
    timestamp_utc: str,
    elapsed_s: float,
    active_processes: dict[int, str] | None,
    snapshot: dict[int, str],
    engine_rows: list[dict[str, Any]],
    memory_rows: list[dict[str, Any]] | None,
    gpu_memory_requested: bool,
    unit_verified: bool,
) -> dict[str, Any]:
    rows_by_pid: dict[int, list[dict[str, Any]]] = {}
    for row in engine_rows:
        rows_by_pid.setdefault(int(row["pid"]), []).append(row)
    memory_by_pid: dict[int, list[dict[str, Any]]] = {}
    if gpu_memory_requested and memory_rows is not None:
        for row in memory_rows:
            memory_by_pid.setdefault(int(row["pid"]), []).append(row)
    if active_processes is not None:
        pids = sorted(active_processes)
    else:
        pids = sorted(set(rows_by_pid) | set(memory_by_pid))
    processes: list[dict[str, Any]] = []
    for pid in pids:
        if active_processes is not None:
            name: str | None = active_processes[pid]
        else:
            name = snapshot.get(pid)
        present = pid in snapshot and (
            active_processes is None or snapshot.get(pid) == name
        )
        if gpu_memory_requested and memory_rows is not None:
            memory: list[dict[str, Any]] | None = memory_by_pid.get(pid, [])
        else:
            memory = None
        processes.append(
            {
                "pid": pid,
                "name": name,
                "present": bool(present),
                "engines": rows_by_pid.get(pid, []),
                "memory": memory,
            }
        )
    ok_count = sum(1 for row in engine_rows if row.get("state") == "ok")
    baseline_count = sum(1 for row in engine_rows if row.get("state") == "baseline")
    error_count = len(engine_rows) - ok_count - baseline_count
    memory_available = bool(gpu_memory_requested and memory_rows is not None)
    return {
        "type": "sample",
        "schema": SCHEMA,
        "seq": int(seq),
        "timestamp_utc": timestamp_utc,
        "elapsed_s": max(0.0, float(elapsed_s)),
        "baseline": bool(baseline),
        "unit_verified": bool(unit_verified),
        "cross_engine_summed": False,
        "processes": processes,
        "process_count": len(processes),
        "engine_row_count": len(engine_rows),
        "ok_engine_count": ok_count,
        "baseline_engine_count": baseline_count,
        "error_engine_count": error_count,
        "gpu_memory_requested": bool(gpu_memory_requested),
        "gpu_memory_available": memory_available,
        "memory_row_count": len(memory_rows) if memory_available else 0,
    }


def _emit_summary(
    sink: JsonlSink,
    *,
    outcome: str,
    exit_code: int,
    stop_reason: str,
    started_utc: str,
    started_monotonic: float,
    monotonic: Callable[[], float],
    now_iso: Callable[[], str],
    target_names: list[str],
    interval: float,
    duration: float | None,
    verifier: UnitVerifier,
    sample_count: int,
    baseline_count: int,
    observed_pids: set[int],
    wait_elapsed_s: float,
) -> int:
    summary = {
        "type": "summary",
        "schema": SCHEMA,
        "timestamp_utc": now_iso(),
        "outcome": outcome,
        "exit_code": int(exit_code),
        "stop_reason": stop_reason,
        "started_utc": started_utc,
        "elapsed_s": max(0.0, float(monotonic() - started_monotonic)),
        "wait_elapsed_s": max(0.0, float(wait_elapsed_s)),
        "interval_s": interval,
        "duration_s": duration,
        "target_process_names": list(target_names),
        "sample_count": sample_count,
        "baseline_sample_count": baseline_count,
        "observed_pids": sorted(observed_pids),
        "cross_engine_summed": False,
        "unit_verification": verifier.as_dict(),
    }
    sink.emit(summary)
    return int(exit_code)


def _emit_backend_exception(
    sink: JsonlSink, exc: CounterBackendError, now_iso: Callable[[], str]
) -> None:
    _emit_diagnostic(
        sink,
        "error",
        exc.code,
        str(exc),
        details=exc.details,
        remediation=exc.remediation,
        timestamp_utc=now_iso(),
    )


def run_sampler(
    args: argparse.Namespace,
    sink: JsonlSink,
    *,
    backend_factory: Callable[..., Any] = create_backend,
    process_table_factory: Callable[[], Any] = create_process_table,
    platform_check: Callable[[], bool] = platform_supported,
    monotonic: Callable[[], float] = time.monotonic,
    sleep: Callable[[float], None] = time.sleep,
    now_iso: Callable[[], str] = utc_now_iso,
) -> int:
    target_names = _normalize_target_names(getattr(args, "process_name", None) or [])
    target_set = set(target_names)
    wait = bool(getattr(args, "wait", False))
    follow_new = bool(getattr(args, "follow_new", False))
    stop_when_exited = bool(getattr(args, "stop_when_exited", False))
    wait_timeout = getattr(args, "wait_timeout", None)
    duration = getattr(args, "duration", None)
    interval = float(getattr(args, "interval", 0.5))
    include_memory = bool(getattr(args, "gpu_memory", False))
    supported = bool(platform_check())
    started_utc = now_iso()
    started_monotonic = monotonic()
    verifier = UnitVerifier()
    sample_count = 0
    baseline_count = 0
    observed_pids: set[int] = set()
    wait_elapsed_s = 0.0
    backend: Any = None
    outcome = "error"
    exit_code = 1
    stop_reason = "error"
    try:
        sink.emit(
            _build_meta_event(
                timestamp_utc=started_utc,
                platform_supported_now=supported,
                target_names=target_names,
                wait=wait,
                follow_new=follow_new,
                stop_when_exited=stop_when_exited,
                wait_timeout=wait_timeout,
                duration=duration,
                interval=interval,
                gpu_memory=include_memory,
            )
        )
        if not supported:
            _emit_diagnostic(
                sink,
                "error",
                "platform_unsupported",
                (
                    "This sampler requires native Windows PDH GPU performance "
                    f"counters; current platform is {sys.platform}."
                ),
                details={"platform": sys.platform, "required_platform": "win32"},
                remediation=(
                    "Run on Windows 10 1709+ with a WDDM 2.0+ GPU driver. "
                    "No non-Windows substitute backend is implemented."
                ),
                timestamp_utc=now_iso(),
            )
            outcome, exit_code, stop_reason = (
                "error",
                2,
                "platform_unsupported",
            )
        else:
            backend = backend_factory(include_memory=include_memory)
            process_table = process_table_factory()
            _flush_backend_diagnostics(sink, backend)
            snapshot = _take_process_snapshot(process_table)
            ready = True
            active: dict[int, str] | None = None
            if target_names:
                matches = _matching_processes(snapshot, target_set)
                if wait and not matches:
                    sink.emit(
                        {
                            "type": "waiting",
                            "schema": SCHEMA,
                            "timestamp_utc": now_iso(),
                            "process_names": list(target_names),
                            "wait_timeout_s": wait_timeout,
                        }
                    )
                    wait_started = monotonic()
                    deadline = (
                        None
                        if wait_timeout is None
                        else wait_started + float(wait_timeout)
                    )
                    poll_interval = min(interval, WAIT_POLL_SECONDS)
                    while not matches:
                        now = monotonic()
                        if deadline is not None and now >= deadline:
                            wait_elapsed_s = max(0.0, now - wait_started)
                            _emit_diagnostic(
                                sink,
                                "error",
                                "target_not_found",
                                (
                                    f"No process matching {', '.join(target_names)} "
                                    f"appeared within {float(wait_timeout):g} seconds."
                                ),
                                details={
                                    "process_names": list(target_names),
                                    "wait": True,
                                    "wait_timeout_s": float(wait_timeout),
                                    "waited_s": wait_elapsed_s,
                                },
                                remediation=(
                                    "Start the target process before the timeout, "
                                    "raise --wait-timeout, or omit --wait-timeout to "
                                    "wait indefinitely. Pass an image name such as "
                                    "krkr2.exe, not a full path."
                                ),
                                timestamp_utc=now_iso(),
                            )
                            ready = False
                            outcome, exit_code, stop_reason = (
                                "error",
                                2,
                                "target_not_found",
                            )
                            break
                        remaining = (
                            None if deadline is None else deadline - now
                        )
                        sleep_for = (
                            poll_interval
                            if remaining is None
                            else min(poll_interval, max(0.0, remaining))
                        )
                        if sleep_for > 0:
                            sleep(sleep_for)
                        snapshot = _take_process_snapshot(process_table)
                        matches = _matching_processes(snapshot, target_set)
                    if ready:
                        wait_elapsed_s = max(0.0, monotonic() - wait_started)
                if ready and not matches:
                    _emit_diagnostic(
                        sink,
                        "error",
                        "target_not_found",
                        f"No running process matches {', '.join(target_names)}.",
                        details={
                            "process_names": list(target_names),
                            "wait": False,
                        },
                        remediation=(
                            "Start the target process before running the sampler, "
                            "or pass --wait to wait for it."
                        ),
                        timestamp_utc=now_iso(),
                    )
                    ready = False
                    outcome, exit_code, stop_reason = (
                        "error",
                        2,
                        "target_not_found",
                    )
                if ready:
                    active = dict(sorted(matches.items()))
                    for pid, name in active.items():
                        observed_pids.add(pid)
                        sink.emit(_process_event("appeared", pid, name, now_iso()))
            if ready:
                target_started = monotonic()
                baseline = True
                previous_running: dict[str, dict[str, Any]] = {}
                previous_all_running: dict[str, dict[str, Any]] = {}
                seq = 0
                while True:
                    if not baseline:
                        now = monotonic()
                        if duration is not None and now - target_started >= float(duration):
                            stop_reason = "duration"
                            break
                        delay = interval
                        if duration is not None:
                            delay = min(
                                delay,
                                max(0.0, target_started + float(duration) - now),
                            )
                        if delay > 0:
                            sleep(delay)
                        snapshot = _take_process_snapshot(process_table)
                        if active is not None:
                            matches = _matching_processes(snapshot, target_set)
                            exited_pids = sorted(
                                pid for pid in active if pid not in matches
                            )
                            for pid in exited_pids:
                                name = active.pop(pid)
                                previous_running = _purge_pid_from_running(
                                    previous_running, pid
                                )
                                sink.emit(
                                    _process_event("exited", pid, name, now_iso())
                                )
                            if follow_new:
                                appeared_pids = sorted(
                                    pid for pid in matches if pid not in active
                                )
                                for pid in appeared_pids:
                                    name = matches[pid]
                                    active[pid] = name
                                    observed_pids.add(pid)
                                    previous_running = _purge_pid_from_running(
                                        previous_running, pid
                                    )
                                    sink.emit(
                                        _process_event(
                                            "appeared", pid, name, now_iso()
                                        )
                                    )
                            if stop_when_exited and not active:
                                stop_reason = "targets_exited"
                                break
                    collected = backend.collect(want_utilization=not baseline)
                    collected_monotonic = monotonic()
                    _flush_backend_diagnostics(sink, backend)
                    current_running = collected.get("running") or {}
                    active_pids = None if active is None else set(active)
                    engine_rows = diff_engine_rows(
                        previous_running,
                        current_running,
                        collected.get("utilization"),
                        pids=active_pids,
                    )
                    memory_rows = None
                    if (
                        include_memory
                        and collected.get("dedicated") is not None
                        and collected.get("shared") is not None
                    ):
                        memory_rows = build_memory_rows(
                            collected.get("dedicated") or {},
                            collected.get("shared") or {},
                            pids=active_pids,
                        )
                    if active is None:
                        observed_pids.update(row["pid"] for row in engine_rows)
                        if memory_rows:
                            observed_pids.update(row["pid"] for row in memory_rows)
                    elapsed_s = max(0.0, collected_monotonic - target_started)
                    if baseline:
                        sample_event = _build_sample_event(
                            seq=seq,
                            baseline=True,
                            timestamp_utc=now_iso(),
                            elapsed_s=elapsed_s,
                            active_processes=active,
                            snapshot=snapshot,
                            engine_rows=engine_rows,
                            memory_rows=memory_rows,
                            gpu_memory_requested=include_memory,
                            unit_verified=False,
                        )
                        sink.emit(sample_event)
                        sample_count += 1
                        baseline_count += 1
                        seq += 1
                        baseline = False
                    else:
                        was_consistent = verifier.consistent
                        unit_event = verifier.observe(
                            previous_all_running,
                            current_running,
                            collected.get("utilization"),
                        )
                        if was_consistent and not verifier.consistent:
                            _emit_diagnostic(
                                sink,
                                "warning",
                                "unit_verification_failed",
                                (
                                    "Running Time deltas did not match PDH "
                                    "Utilization Percentage within tolerance; "
                                    "busy_ms remains unverified on this host."
                                ),
                                details=verifier.as_dict(),
                                remediation=(
                                    "Inspect the Windows GPU performance counters "
                                    "before trusting cross-run busy_ms comparisons."
                                ),
                                timestamp_utc=now_iso(),
                            )
                        sample_event = _build_sample_event(
                            seq=seq,
                            baseline=False,
                            timestamp_utc=now_iso(),
                            elapsed_s=elapsed_s,
                            active_processes=active,
                            snapshot=snapshot,
                            engine_rows=engine_rows,
                            memory_rows=memory_rows,
                            gpu_memory_requested=include_memory,
                            unit_verified=verifier.verified,
                        )
                        sink.emit(sample_event)
                        sample_count += 1
                        seq += 1
                        if unit_event is not None:
                            verified_event = dict(unit_event)
                            verified_event["schema"] = SCHEMA
                            verified_event["timestamp_utc"] = now_iso()
                            sink.emit(verified_event)
                    previous_running = _filter_running_to_pids(
                        current_running, active_pids
                    )
                    previous_all_running = dict(current_running)
                outcome, exit_code = "completed", 0
                if stop_reason == "error":
                    stop_reason = "completed"
    except KeyboardInterrupt:
        _emit_diagnostic(
            sink,
            "info",
            "interrupted",
            "Sampling interrupted by Ctrl+C.",
            report=False,
            timestamp_utc=now_iso(),
        )
        outcome, exit_code, stop_reason = "interrupted", 130, "interrupted"
    except CounterUnavailable as exc:
        _emit_backend_exception(sink, exc, now_iso)
        outcome, exit_code, stop_reason = "error", 2, "counter_unavailable"
    except PlatformUnsupported as exc:
        _emit_diagnostic(
            sink,
            "error",
            "platform_unsupported",
            str(exc),
            details={"platform": sys.platform, "required_platform": "win32"},
            remediation=(
                "Run on native Windows with PDH GPU performance counters; "
                "no non-Windows substitute backend is implemented."
            ),
            timestamp_utc=now_iso(),
        )
        outcome, exit_code, stop_reason = "error", 2, "platform_unsupported"
    except CounterBackendError as exc:
        _emit_backend_exception(sink, exc, now_iso)
        outcome, exit_code, stop_reason = "error", 1, exc.code
    except Exception as exc:
        _emit_diagnostic(
            sink,
            "error",
            "sampling_failed",
            f"{type(exc).__name__}: {exc}",
            details={"exception_type": type(exc).__name__},
            remediation=(
                "Inspect the error and rerun; do not treat a partial JSONL file "
                "as a completed sampling run."
            ),
            timestamp_utc=now_iso(),
        )
        outcome, exit_code, stop_reason = "error", 1, "sampling_failed"
    finally:
        if backend is not None:
            try:
                backend.close()
            except Exception:
                pass
    return _emit_summary(
        sink,
        outcome=outcome,
        exit_code=exit_code,
        stop_reason=stop_reason,
        started_utc=started_utc,
        started_monotonic=started_monotonic,
        monotonic=monotonic,
        now_iso=now_iso,
        target_names=target_names,
        interval=interval,
        duration=duration,
        verifier=verifier,
        sample_count=sample_count,
        baseline_count=baseline_count,
        observed_pids=observed_pids,
        wait_elapsed_s=wait_elapsed_s,
    )


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=(
            "Standalone Windows GPU hardware-busy sampler using PDH GPU Engine "
            "Running Time per PID and GPU engine. It never launches a game."
        ),
        epilog=(
            "Synchronized game-test example (start the sampler first, then launch "
            "the game test in another terminal):\n"
            "  python tools/trace/gpu_busy_sampler.py --process-name krkr2.exe "
            "--wait --follow-new --stop-when-exited --wait-timeout 120 "
            "--duration 600 --interval 0.25 --gpu-memory "
            "--output out/gpu-p0/gpu.jsonl\n"
            "Busy time is reported per PID and per GPU engine and is never "
            "summed across engines."
        ),
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument(
        "--process-name",
        action="append",
        default=[],
        metavar="EXE",
        help=(
            "Executable image name to track (for example krkr2.exe), "
            "case-insensitive. Repeat for multiple names. Omit to sample all "
            "PIDs with GPU Engine instances."
        ),
    )
    parser.add_argument(
        "--wait",
        action="store_true",
        help="Wait for the first matching process before taking the baseline.",
    )
    parser.add_argument(
        "--follow-new",
        action="store_true",
        help=(
            "Automatically add matching processes that appear later, including "
            "relaunches; each new PID starts with its own baseline."
        ),
    )
    parser.add_argument(
        "--stop-when-exited",
        action="store_true",
        help=(
            "After at least one target process was seen, stop when all tracked "
            "target processes have exited."
        ),
    )
    parser.add_argument(
        "--wait-timeout",
        type=float,
        default=None,
        metavar="SECONDS",
        help=(
            "Maximum seconds to wait with --wait (default: wait until Ctrl+C). "
            "Use 0 for an immediate check."
        ),
    )
    parser.add_argument(
        "--duration",
        type=float,
        default=None,
        metavar="SECONDS",
        help=(
            "Sampling duration after the first target match; omitted means "
            "until Ctrl+C (or until targets exit with --stop-when-exited)."
        ),
    )
    parser.add_argument(
        "--interval",
        type=float,
        default=0.5,
        metavar="SECONDS",
        help="Sampling interval in seconds (default: 0.5).",
    )
    parser.add_argument(
        "--gpu-memory",
        "--include-memory",
        dest="gpu_memory",
        action="store_true",
        help=(
            "Also sample GPU Process Memory Dedicated Usage and Shared Usage "
            "in bytes, grouped per PID and LUID."
        ),
    )
    parser.add_argument(
        "--output",
        default="-",
        metavar="PATH",
        help="UTF-8 JSONL output path, or - for stdout (default: -).",
    )
    return parser


def _validate_args(parser: argparse.ArgumentParser, args: argparse.Namespace) -> None:
    if not math.isfinite(args.interval) or args.interval <= 0:
        parser.error("--interval must be a positive finite number")
    if args.duration is not None and (
        not math.isfinite(args.duration) or args.duration <= 0
    ):
        parser.error("--duration must be a positive finite number")
    if args.wait_timeout is not None and (
        not math.isfinite(args.wait_timeout) or args.wait_timeout < 0
    ):
        parser.error("--wait-timeout must be a non-negative finite number")
    try:
        args.process_name = _normalize_target_names(args.process_name)
    except ValueError as exc:
        parser.error(f"--process-name: {exc}")
    if not args.process_name:
        if args.wait:
            parser.error("--wait requires --process-name")
        if args.wait_timeout is not None:
            parser.error("--wait-timeout requires --wait")
        if args.follow_new:
            parser.error("--follow-new requires --process-name")
        if args.stop_when_exited:
            parser.error("--stop-when-exited requires --process-name")
    elif args.wait_timeout is not None and not args.wait:
        parser.error("--wait-timeout requires --wait")


def main(
    argv: list[str] | None = None,
    *,
    backend_factory: Callable[..., Any] = create_backend,
    process_table_factory: Callable[[], Any] = create_process_table,
    platform_check: Callable[[], bool] = platform_supported,
    monotonic: Callable[[], float] = time.monotonic,
    sleep: Callable[[float], None] = time.sleep,
    stdout: Any = None,
) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    _validate_args(parser, args)
    try:
        sink = JsonlSink(args.output, stdout=stdout)
    except OSError as exc:
        _write_stderr_text(f"gpu_busy_sampler: cannot open output: {exc}\n")
        return 1
    try:
        return run_sampler(
            args,
            sink,
            backend_factory=backend_factory,
            process_table_factory=process_table_factory,
            platform_check=platform_check,
            monotonic=monotonic,
            sleep=sleep,
        )
    except OSError as exc:
        _write_stderr_text(f"gpu_busy_sampler: output write failed: {exc}\n")
        return 1
    finally:
        try:
            sink.close()
        except OSError:
            pass


if __name__ == "__main__":
    raise SystemExit(main())
