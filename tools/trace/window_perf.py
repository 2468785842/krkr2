#!/usr/bin/env python3
"""Window-mode paired timing for the software and GPU compositing paths.

Role: the performance gate for the GPU backend. Runs one game in a real window
with ``--frames N`` (no RPC, no frame hashing) under several renderer
configurations and reports wall time and process CPU time per configuration,
so software and hardware can be compared in the same session on the same
machine. Headless timing is NOT a performance reference (project decision 3:
headless is for correctness only), so this script refuses ``--headless``.

Lifecycle: long-lived; G10a-1 records the pre-flip reference numbers with it
and G10a-2 re-measures with the final build.
Platform: desktop with a window-capable session (Windows/Linux/macOS).
Needs: Python 3.8+, a built ``krkr2``, a game copy without ``savedata/``.

Usage::

    python tools/trace/window_perf.py --engine <krkr2> --game <game dir> \\
        --output-dir out/window-perf/baseline --frames 600 2400 --repeat 3

What is measured
----------------
* ``wall``  - wall-clock seconds from process start to exit.
* ``cpu``   - process CPU time (user + kernel) over the same span.
* ``ms_per_frame`` - each of the above divided by ``--frames``.

The window host paces frames on a ~16 ms cadence, so the wall time of a short
run is dominated by pacing rather than by rendering, and a game may stop
drawing once its opening is over (title screen waiting for input). Both make a
single per-frame number or a naive 600 -> 2400 slope misleading. Therefore:

* the totals at each frame count are reported as measured (the task's
  "600 frames" figure is the 600-frame total);
* the per-frame **slope** is taken over the frame interval in which the
  software reference's CPU time is still growing (the rendering window), not
  over the longest span.

For each configuration the minimum over ``--repeat`` runs is reported
(least-noise sample), matching the earlier flip-decision measurements.
``savedata/`` is purged before every run in a private copy so all runs share the
same initial state; a directory without ``smoke-manifest.json`` is refused.

Numbers are only comparable within one machine and one session. Record the
binary sha256, build type and switches alongside them.
"""

import argparse
import hashlib
import json
import os
import shutil
import statistics
import subprocess
import sys
import time

CONFIGURATIONS = [
    # (label, renderer, env overrides)
    ("software", "software", {}),
    ("hardware_gpu_copy_0", "hardware", {"KRKR2_GPU_COPY": "0"}),
    ("hardware_gpu_copy_1", "hardware", {"KRKR2_GPU_COPY": "1"}),
]


def sha256_of(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


if os.name == "nt":
    import ctypes
    from ctypes import wintypes

    _kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    _kernel32.GetProcessTimes.argtypes = [
        wintypes.HANDLE, ctypes.POINTER(wintypes.FILETIME),
        ctypes.POINTER(wintypes.FILETIME), ctypes.POINTER(wintypes.FILETIME),
        ctypes.POINTER(wintypes.FILETIME)]
    _kernel32.GetProcessTimes.restype = wintypes.BOOL

    def _child_cpu_seconds(handle):
        """user+kernel CPU seconds from an open process handle, or None.

        The handle must be the one Popen keeps (``proc._handle``): it stays
        valid after the child exits, so the reading taken right after
        ``wait()`` is the child's final total. Opening by PID would fail once
        the process is gone, and polling while it runs would miss the tail.
        """
        if not handle:
            return None
        try:
            created, exited, kernel, user = (wintypes.FILETIME() for _ in range(4))
            if not _kernel32.GetProcessTimes(
                    handle, ctypes.byref(created), ctypes.byref(exited),
                    ctypes.byref(kernel), ctypes.byref(user)):
                return None
            # FILETIME counts 100 ns ticks. The handle belongs to the child, so
            # the reading is the child's own CPU time, not the parent's.
            kernel_ticks = (kernel.dwHighDateTime << 32) | kernel.dwLowDateTime
            user_ticks = (user.dwHighDateTime << 32) | user.dwLowDateTime
            return (kernel_ticks + user_ticks) / 1e7
        except Exception:
            return None
else:
    def _child_cpu_seconds(pid):
        return None


def is_private_copy(game):
    """True when the game dir is a smoke copy (has smoke-manifest.json).

    The engine writes savedata/ into --game on every start, and a save changes
    the initial state (a game may load it and skip the opening). So every run
    must start from the same savedata-free state. savedata/ is only ever purged
    in a private copy; an original installation is never touched.
    """
    return os.path.isfile(os.path.join(game, "smoke-manifest.json"))


def purge_savedata(game):
    savedata = os.path.join(game, "savedata")
    if os.path.isdir(savedata):
        shutil.rmtree(savedata)
        return True
    return False


def run_once(engine, game, renderer, frames, env_overrides, extra_args, cwd,
            purge=True):
    purged = purge_savedata(game) if purge else False
    env = dict(os.environ)
    # KRKR2_CAPTURE* turns on the virtual clock and frame capture; a timing run
    # must not have them, so remove them explicitly.
    for key in list(env):
        if key.startswith("KRKR2_CAPTURE") or key == "KRKR2_AUTOKEY" or key == "KRKR2_AUTOCLICK":
            del env[key]
    env["KRKR2_GPU_COPY"] = "0"
    env.update(env_overrides)
    command = [engine, "--game", game, "--renderer", renderer,
               "--frames", str(frames)] + list(extra_args)
    started = time.perf_counter()
    child = subprocess.Popen(command, cwd=cwd, env=env,
                             stdout=subprocess.DEVNULL,
                             stderr=subprocess.DEVNULL)
    if os.name == "nt":
        child.wait()
        # Read the final total from Popen's own handle, which outlives the child.
        cpu = _child_cpu_seconds(getattr(child, "_handle", None))
    else:
        before = os.times()
        child.wait()
        after = os.times()
        cpu = ((after.children_user - before.children_user)
               + (after.children_system - before.children_system))
    wall = time.perf_counter() - started
    return {"command": command, "exit_code": child.returncode,
            "wall_s": wall, "cpu_s": cpu, "purged_savedata": purged}


def summarize(samples):
    wall = min(s["wall_s"] for s in samples)
    cpus = [s["cpu_s"] for s in samples if s["cpu_s"] is not None]
    cpu = min(cpus) if cpus else None
    return {"wall_s_min": wall, "cpu_s_min": cpu,
            "wall_s_all": [s["wall_s"] for s in samples],
            "cpu_s_all": [s["cpu_s"] for s in samples],
            "exit_codes": [s["exit_code"] for s in samples]}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--engine", required=True)
    parser.add_argument("--game", required=True,
                        help="game copy without savedata/ (the engine writes savedata/ into it)")
    parser.add_argument("--output-dir", required=True)
    parser.add_argument("--frames", type=int, nargs="+", default=[200, 400, 600, 800])
    parser.add_argument("--repeat", type=int, default=3)
    parser.add_argument("--config", action="append", default=[],
                        help="only run these configuration labels (repeatable)")
    parser.add_argument("--allow-savedata", action="store_true",
                        help="run even if the game dir contains savedata/ (changes the initial state)")
    parser.add_argument("--engine-arg", action="append", default=[],
                        help="extra engine argument, e.g. --loglevel=warn")
    parser.add_argument("--work-min-cpu-gain", type=float, default=0.25,
                        help="min CPU-time gain (seconds) between two frame counts for "
                             "that interval to count as rendering work")
    args = parser.parse_args(argv)

    # 子进程的 cwd 是 --output-dir（见 run_once 的 cwd 参数）。相对路径的
    # --engine/--game 会按那个目录解析，结果引擎找不到游戏、直接退 2；这里统一
    # 转成绝对路径，报告里原本也是这么记的。
    args.engine = os.path.abspath(args.engine)
    args.game = os.path.abspath(args.game)
    args.output_dir = os.path.abspath(args.output_dir)

    if not is_private_copy(args.game) and not args.allow_savedata:
        # Without a manifest this may be an original installation, whose
        # savedata/ could be real saves: never purge it, and never run here.
        print("window_perf: refusing to run: %s has no smoke-manifest.json, so "
              "it is not a private copy (the engine writes savedata/ into it). "
              "Use a private copy, or pass --allow-savedata for an original."
              % args.game, file=sys.stderr)
        return 2
    if args.allow_savedata:
        print("window_perf: --allow-savedata given: savedata/ is NOT purged "
              "between runs, so runs may not share the same initial state.",
              file=sys.stderr)

    os.makedirs(args.output_dir, exist_ok=True)
    wanted = set(args.config) if args.config else None
    results = {}
    for label, renderer, env_overrides in CONFIGURATIONS:
        if wanted is not None and label not in wanted:
            continue
        results[label] = {"renderer": renderer, "env": env_overrides, "runs": {}}
        for frames in args.frames:
            samples = [run_once(args.engine, args.game, renderer, frames,
                                env_overrides, args.engine_arg,
                                args.output_dir,
                                purge=not args.allow_savedata)
                       for _ in range(args.repeat)]
            results[label]["runs"][str(frames)] = summarize(samples)
            best = results[label]["runs"][str(frames)]
            cpu_min = best["cpu_s_min"]
            print("%-22s frames=%5d wall_min=%7.3fs cpu_min=%7s  "
                  "wall_ms/frame=%.3f cpu_ms/frame=%s exit=%s"
                  % (label, frames, best["wall_s_min"],
                     "n/a" if cpu_min is None else "%.3fs" % cpu_min,
                     best["wall_s_min"] * 1000.0 / frames,
                     "n/a" if cpu_min is None else "%.3f" % (cpu_min * 1000.0 / frames),
                     sorted(set(best["exit_codes"]))), flush=True)

    # ---- pick the frame window that contains actual rendering work -------
    # After the opening, a game may sit on its title screen waiting for input
    # and stop drawing, so CPU time stops growing with the frame count. A
    # slope taken across that idle stretch measures pacing, not rendering
    # (observed on tslm: CPU total at 600 frames ~= CPU total at 2400 frames).
    # So the slope is taken over the frames during which CPU time is still
    # growing: the largest consecutive pair of frame counts whose CPU time
    # rose by at least --work-min-cpu-gain seconds, using the software run as
    # the reference (it has no GPU work to confuse the signal).
    def pick_work_window(entry):
        points = sorted((int(f), entry["runs"][f]["cpu_s_min"])
                        for f in entry["runs"]
                        if entry["runs"][f]["cpu_s_min"] is not None)
        if len(points) < 2:
            return None
        gains = [(points[i + 1][0] - points[i][0],
                  points[i + 1][1] - points[i][1], points[i][0], points[i + 1][0])
                 for i in range(len(points) - 1)]
        gains = [g for g in gains if g[1] >= args.work_min_cpu_gain]
        if not gains:
            return None
        best = max(gains, key=lambda g: g[1])
        return best[2], best[3]

    reference = results.get("software")
    window = pick_work_window(reference) if reference else None
    if window:
        print("\nwork window: CPU time is still growing between %d and %d frames "
              "(software reference, gain >= %.2fs per run)" % (window[0], window[1], args.work_min_cpu_gain))

    slopes = {}
    if len(args.frames) >= 2:
        # Use the two extreme frame counts unless a work window was found.
        low, high = window if window else (min(args.frames), max(args.frames))
        span = float(high - low)
        for label, entry in results.items():
            if str(low) in entry["runs"] and str(high) in entry["runs"]:
                a, b = entry["runs"][str(low)], entry["runs"][str(high)]
                slopes[label] = {
                    "wall_ms_per_frame": (b["wall_s_min"] - a["wall_s_min"]) * 1000.0 / span,
                    "cpu_ms_per_frame": (b["cpu_s_min"] - a["cpu_s_min"]) * 1000.0 / span,
                    "from_frames": low, "to_frames": high}
        print("\nper-frame slope over %d -> %d frames (min of %d runs each):"
              % (low, high, args.repeat))
        base = slopes.get("software")
        for label, slope in slopes.items():
            ratio = ""
            if base and label != "software":
                ratio = "  cpu x%.2f wall x%.2f vs software" % (
                    slope["cpu_ms_per_frame"] / base["cpu_ms_per_frame"]
                    if base["cpu_ms_per_frame"] else float("nan"),
                    slope["wall_ms_per_frame"] / base["wall_ms_per_frame"]
                    if base["wall_ms_per_frame"] else float("nan"))
            print("  %-22s wall %.3f ms/frame  cpu %.3f ms/frame%s"
                  % (label, slope["wall_ms_per_frame"],
                     slope["cpu_ms_per_frame"], ratio))

    report = {
        "engine": os.path.abspath(args.engine),
        "engine_sha256": sha256_of(args.engine),
        "game": os.path.abspath(args.game),
        "frames": args.frames,
        "repeat": args.repeat,
        "engine_args": args.engine_arg,
        "savedata_purged_between_runs": not args.allow_savedata,
        "started_at": time.strftime("%Y-%m-%dT%H:%M:%S"),
        "note": "window mode only; numbers are comparable within one machine "
                "and session only; min over repeat is reported",
        "results": results,
        "work_window_frames": list(window) if window else None,
        "slopes": slopes,
    }
    out = os.path.join(args.output_dir, "window-perf-report.json")
    with open(out, "w", encoding="utf-8") as handle:
        json.dump(report, handle, ensure_ascii=False, indent=2)
    print("report: %s" % out)
    bad = [label for label, entry in results.items()
           for run in entry["runs"].values()
           if any(code != 0 for code in run["exit_codes"])]
    if bad:
        print("window_perf: non-zero exit codes in: %s" % ", ".join(sorted(set(bad))),
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())