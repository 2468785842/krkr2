#!/usr/bin/env python3
"""Headless game smoke test: boot a real game, follow it, and report evidence.

This is the fast counterpart of `game_smoke.py`. That tool runs a real window and
polls files written by an installed TJS hook; this one drives the engine's own
control protocol, so it needs no hook, no display server, no audio device and no
real-time waiting. Frames advance on a virtual clock, which makes the run
repeatable.

    headless_game_smoke.py prepare D:/games/example out/game-smoke/run-01
    headless_game_smoke.py run <krkr2> out/game-smoke/run-01 --seconds 25 \\
        --engine-arg=-smoke-cli=测试 --probe-engine-args

`prepare` copies archives and the compatibility patch but not savedata, and does
not install a startup hook. `run` reports the observed scenario positions, frame
hashes, exit code and captured stderr, and can write a replayable recording for
`headless_diff.py`.

Passing means: the process exited cleanly, at least one frame was presented, no
script error appeared, and (unless --no-require-kag) the game exposed a scenario
position. It does not prove anything about the window, menus, dialogs, IME,
video or audio output.
"""

# Path bootstrap: this file lives in a subdirectory of tools/game-smoke.
import sys as _sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[1]
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)
import argparse
import json
import shutil
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from game_smoke import digest  # noqa: E402
from krkr2_headless import HeadlessClient, HeadlessError, Recording, RecordingStep  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402
from private_copy import check_private_copy, stage_file  # noqa: E402

MANIFEST_NAME = "smoke-manifest.json"
REPORT_NAME = "headless-smoke-report.json"
ERROR_PATTERNS = (
    "Startup script failed",
    "An exception occurred",
    "[exception]",
    "Script Error",
    "TVPInvokeEvents",
)
DEFAULT_CHUNK = 60


def prepare(source, destination):
    """Stage a game copy without savedata or hook; assets are hard-linked."""
    source, destination = source.resolve(), destination.resolve()
    if not source.is_dir() or not list(source.glob("*.xp3")):
        raise ValueError("Source must be a game directory containing XP3 archives")
    if destination.exists() or source == destination or source in destination.parents:
        raise ValueError("Use a new destination outside the source game directory")
    destination.mkdir(parents=True)
    files = []
    for path in sorted(source.iterdir()):
        if path.is_file() and (path.suffix.lower() == ".xp3" or
                               path.name.lower() == "patch.tjs"):
            target = destination / path.name
            stage_file(path, target)
            files.append({"name": path.name, "size": target.stat().st_size,
                          "sha256": digest(target)})
    (destination / MANIFEST_NAME).write_text(
        json.dumps({"source": str(source), "hook": None, "files": files},
                   ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"prepared {len(files)} file(s) in {destination}")


def parse_engine_arg(argument):
    """Split a -name[=value] engine option into (name, expected value)."""
    if not argument.startswith("-") or argument.startswith("--"):
        return None
    name, sep, value = argument.partition("=")
    return name, (value if sep else "yes")


def probe_arguments(client, engine_args):
    """Compare System.getArgument with what the command line asked for."""
    results = []
    for argument in engine_args:
        parsed = parse_engine_arg(argument)
        if parsed is None:
            continue
        name, expected = parsed
        expression = 'System.getArgument("{}")'.format(name.replace('"', ""))
        try:
            actual = client.evaluate(expression)
        except HeadlessError as error:
            actual = f"<error: {error}>"
        results.append({"argument": argument, "name": name,
                        "expected": expected, "actual": actual,
                        "matched": actual == expected})
    return results


def script_errors(stderr):
    return [line for line in stderr.splitlines()
            if any(pattern in line for pattern in ERROR_PATTERNS)]


def run(engine, game, frames, seed, engine_args, probe, record, report_path,
        loglevel, require_kag, chunk):
    engine, game = engine.resolve(), game.resolve()
    launch_args = [f"--loglevel={loglevel}"] + list(engine_args)
    command = [str(engine), "--game", str(game), "--headless", "--rpc=stdio",
               "--seed", str(seed)] + launch_args

    samples = []
    probes = []
    recording = Recording(seed=seed)
    started = time.monotonic()
    exit_code, stderr = None, ""
    killed = False
    live = True

    client = HeadlessClient(engine, game, seed=seed, engine_args=launch_args)
    try:
        if probe:
            probes = probe_arguments(client, engine_args)

        remaining = frames
        while remaining > 0 and live:
            step = min(chunk, remaining)
            try:
                client.call("step", frames=step)
            except HeadlessError:
                live = False
                break
            recording.append(
                RecordingStep("step", {"frames": step}, client.frame()["hash"],
                              client.frame()["serial"]))
            remaining -= step
            state = client.state(layers=False, text=True)
            live = bool(state.get("live"))
            text = state.get("text") or {}
            samples.append({
                "frame": state["frames"],
                "presentations": state["frame"]["serial"],
                "hash": state["frame"]["hash"],
                "storage": text.get("storage"),
                "line": text.get("line"),
                "live": live,
            })
    finally:
        try:
            client.quit()
        except HeadlessError:
            killed = True
        exit_code, stderr = client.close()

    elapsed = time.monotonic() - started
    positions = sorted({f"{sample['storage']}:{sample['line']}"
                        for sample in samples
                        if sample["storage"] is not None})
    hashes = {sample["hash"] for sample in samples}
    errors = script_errors(stderr)

    report = {
        "mode": "headless",
        "engine": str(engine),
        "engine_sha256": digest(engine),
        "game": str(game),
        "command": command,
        "seed": seed,
        "frames_requested": frames,
        "frames_executed": samples[-1]["frame"] if samples else 0,
        "frames_presented": samples[-1]["presentations"] if samples else 0,
        "elapsed_seconds": round(elapsed, 2),
        "frames_per_second": round(samples[-1]["frame"] / elapsed, 1)
        if samples and elapsed else 0,
        "distinct_frame_hashes": len(hashes),
        "scenario_positions": positions,
        "first_position": positions[0] if positions else None,
        "last_position": positions[-1] if positions else None,
        "alive_at_end": live,
        "forced_stop": killed,
        "exit_code": exit_code,
        "exit_code_hex": f"0x{exit_code & 0xffffffff:08X}"
        if exit_code is not None else None,
        "script_errors": errors,
        "stderr_tail": [line for line in stderr.splitlines()[-8:]],
        "engine_argument_probe_passed": all(item["matched"] for item in probes)
        if probes else None,
        "engine_arguments": probes,
        "samples": samples,
    }
    passed = (exit_code == 0 and report["frames_presented"] > 0 and not errors
              and (bool(positions) or not require_kag))
    report["passed"] = passed

    manifest = game / MANIFEST_NAME
    if manifest.is_file():
        report["manifest_sha256"] = digest(manifest)

    target = report_path or (game / REPORT_NAME)
    target.write_text(json.dumps(report, ensure_ascii=False, indent=2),
                      encoding="utf-8")
    if record:
        recording.save(record)

    summary = {key: value for key, value in report.items()
               if key not in ("samples", "stderr_tail", "engine_arguments")}
    summary["report"] = str(target)
    summary["samples"] = len(samples)
    if record:
        summary["recording"] = str(record)
    print(json.dumps(summary, ensure_ascii=False, indent=2))
    return 0 if passed else 1


def main():
    ensure_utf8_console()
    parser = argparse.ArgumentParser(
        description="Headless game smoke test over the engine control channel")
    stage = parser.add_subparsers(dest="stage", required=True)

    prepare_parser = stage.add_parser("prepare", help="copy a game for testing")
    prepare_parser.add_argument("source", type=Path)
    prepare_parser.add_argument("destination", type=Path)

    run_parser = stage.add_parser("run", help="boot the copy and follow it")
    run_parser.add_argument("engine", type=Path)
    run_parser.add_argument("game", type=Path)
    run_parser.add_argument("--seconds", type=float,
                            help="game seconds to run (60 frames per second)")
    run_parser.add_argument("--frames", type=int,
                            help="frame budget; overrides --seconds")
    run_parser.add_argument("--seed", type=int, default=0)
    run_parser.add_argument("--engine-arg", action="append", default=[],
                            help="-name[=value] passed to the engine (repeatable)")
    run_parser.add_argument("--probe-engine-args", action="store_true",
                            help="check System.getArgument against the command line")
    run_parser.add_argument("--record", type=Path,
                            help="write a replayable command recording")
    run_parser.add_argument("--report", type=Path,
                            help=f"report path (default <game>/{REPORT_NAME})")
    run_parser.add_argument("--loglevel", default="warn")
    run_parser.add_argument("--allow-original-game", action="store_true",
                            help="允许对原始安装运行（会写入 savedata）")
    run_parser.add_argument("--chunk", type=int, default=DEFAULT_CHUNK,
                            help="frames per sample")
    run_parser.add_argument("--no-require-kag", dest="require_kag",
                            action="store_false",
                            help="pass even if the game exposes no KAG position")

    args = parser.parse_args()
    if args.stage == "prepare":
        try:
            prepare(args.source, args.destination)
        except ValueError as error:
            print(f"error: {error}", file=sys.stderr)
            return 2
        return 0

    frames = args.frames
    if frames is None:
        frames = int(round((args.seconds if args.seconds is not None else 25)
                           * 60))
    if frames <= 0:
        print("error: frame budget must be positive", file=sys.stderr)
        return 2
    problem = check_private_copy(args.game, args.allow_original_game)
    if problem:
        print(f"refused: {problem}")
        return 2
    return run(args.engine, args.game, frames, args.seed, args.engine_arg,
               args.probe_engine_args, args.record, args.report, args.loglevel,
               args.require_kag, max(1, args.chunk))


if __name__ == "__main__":
    sys.exit(main())
