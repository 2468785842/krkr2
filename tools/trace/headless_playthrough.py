#!/usr/bin/env python3
"""Play a KAG game to the end through the headless control channel.

Unlike `headless_game_smoke.py`, which only measures how far an unattended boot
gets, this drives the story: it steps frames, watches the scenario position, and
clicks to advance when the position stops moving. Every command is recorded with
the frame hash it produced, so the same playthrough can be replayed against
another script backend with `--script`.

    headless_playthrough.py play <krkr2> <game> --script-backend=ciallang \\
        --max-frames 200000 --record out/run-cial.json --report out/run-cial-report.json
    headless_playthrough.py play <krkr2> <game> --script-backend=tjs2 \\
        --max-frames 200000 --record out/run-tjs2.json --report out/run-tjs2-report.json
    headless_playthrough.py replay <krkr2> <game> --script out/run-tjs2.json \\
        --script-backend=ciallang --report out/replay-cial-report.json

`play` stops when the game exits, the frame budget runs out, or `--stop-at`
matches a scenario position. `replay` runs the recorded commands unchanged and
reports the first step where the scenario position, the dialogue text, the layer
tree or the frame hash differs from the recording.

Passing `play` means: the game reached the frame budget or the end without a
script error or a stall. It says nothing about pixels matching another backend;
that is what `replay` reports.
"""
import argparse
import json
import sys
from pathlib import Path

_ROOT = Path(__file__).resolve().parents[2] / "tests" / "smoke"
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in sys.path:
        sys.path.insert(0, _p)

from game_smoke import digest  # noqa: E402
from krkr2_headless import (HeadlessClient, HeadlessError, Recording,
                            RecordingStep)  # noqa: E402
from private_copy import check_private_copy  # noqa: E402

REPORT_NAME = "playthrough-report.json"
ERROR_PATTERNS = (
    "Startup script failed",
    "An exception occurred",
    "[exception]",
    "Script Error",
    "TVPInvokeEvents",
    # KAG reports an unrecoverable tag failure through dm() before throwing;
    # without this the conductor just stops and the run looks like a stall.
    "致命的なエラーが発生しました",
    "Cannot convert the variable type",
)
# Message-window area used to advance dialogue when no named layer is available.
ADVANCE_POINT = (640, 600)
# Title and menu buttons clicked by name when they are visible. Dialogue is
# advanced by clicking the message area: KAG routes a click outside every
# button to the primary layer, which clears the conductor's click wait.
DEFAULT_TARGETS = ("start", "ok", "close", "戻る")


def script_errors(stderr):
    return [line for line in stderr.splitlines()
            if any(pattern in line for pattern in ERROR_PATTERNS)]


def position(state):
    text = state.get("text") or {}
    storage, line = text.get("storage"), text.get("line")
    return None if storage is None else f"{storage}:{line}"


def visible_layers(client):
    """Map name -> absolute centre of every visible layer."""
    found = {}
    root = client.state(layers=True)["windows"][0]["layers"]
    stack = [(root, 0, 0)]
    while stack:
        node, offset_x, offset_y = stack.pop()
        if not node:
            continue
        left = offset_x + node.get("left", 0)
        top = offset_y + node.get("top", 0)
        name = node.get("name") or ""
        width, height = node.get("width", 0), node.get("height", 0)
        if node.get("visible") and name and width > 0 and height > 0:
            found[name] = (left + width // 2, top + height // 2)
        for child in node.get("children", ()):
            stack.append((child, left, top))
    return found


def record_step(client, recording, method, params):
    client.call(method, **params)
    if method != "eval":
        client.wait_stable()
    state = client.state(layers=False, text=True)
    recording.append(RecordingStep(method, params, state["frame"]["hash"],
                                   state["frame"]["serial"], position(state)))
    return state


SKIP_HOLD_KEY = 17  # VK_CONTROL: KAG fast-forwards text until the next stop.


def load_bookmark(client, bookmark):
    """Resume from a KAG bookmark saved by the game itself (or by TJS2)."""
    for _ in range(40):
        client.step(30)
        if "start" in visible_layers(client):
            break
    return client.evaluate(f"kag.loadBookMark({bookmark})")


def play(engine, game, backend, seed, max_frames, chunk, stuck_limit, targets,
         stop_at, record_path, report_path, loglevel, max_stalls, skip,
         choices, resume=0):
    recording = Recording(seed=seed)
    samples = []
    stalls = 0
    clicked = {}
    frames = 0
    live = True
    exit_code, stderr, killed = None, "", False

    client = HeadlessClient(engine, game, seed=seed,
                            engine_args=[f"--loglevel={loglevel}",
                                         f"--script-backend={backend}"])
    try:
        resumed = None
        if resume:
            resumed = load_bookmark(client, resume)
            client.step(2)
        if skip:
            client.key(SKIP_HOLD_KEY, True)
        while frames < max_frames and live:
            step = min(chunk, max_frames - frames)
            record_step(client, recording, "step", {"frames": step})
            frames += step
            state = client.state(layers=False, text=True)
            live = bool(state.get("live"))
            current = position(state)
            samples.append({"frame": state["frames"], "position": current,
                            "hash": state["frame"]["hash"], "live": live})
            if current is not None and stop_at and stop_at in current:
                break
            if len(samples) >= 2 and samples[-2]["position"] != current:
                stalls = 0
                continue
            stalls += 1
            if stalls < stuck_limit:
                continue
            stalls = 0
            # Nothing moves: advance. A choice entry wins over a menu button,
            # because the story cannot continue before one is picked. After a
            # choice the title's start button is the only other named click
            # worth making: a running story advances by clicking the message
            # area, while a titled menu button such as the window's close stays
            # visible and would swallow every click without moving the story.
            layers = visible_layers(client)
            target = next((name for name in choices if name in layers), None)
            if target is None and "start" in layers:
                target = "start"
            if target is not None:
                x, y = layers[target]
                clicked[target] = clicked.get(target, 0) + 1
            else:
                x, y = ADVANCE_POINT
                clicked["advance"] = clicked.get("advance", 0) + 1
                # A dialog that covers the message area needs its own button.
                if clicked["advance"] % max_stalls == 0:
                    fallback = next(
                        (name for name in targets
                         if name in layers and name != "start"), None)
                    if fallback is not None:
                        x, y = layers[fallback]
                        clicked[fallback] = clicked.get(fallback, 0) + 1
            if max(clicked.values()) > max_stalls:
                break
            record_step(client, recording, "click", {"x": x, "y": y})
            frames += 1
        final_state = client.state(layers=False)
    finally:
        try:
            client.quit()
        except HeadlessError:
            killed = True
        exit_code, stderr = client.close()

    errors = script_errors(stderr)
    positions = [sample["position"] for sample in samples
                 if sample["position"] is not None]
    transitions = [position for index, position in enumerate(positions)
                   if index == 0 or positions[index - 1] != position]
    report = {
        "mode": "play",
        "engine": str(engine),
        "engine_sha256": digest(engine),
        "game": str(game),
        "script_backend": backend,
        "seed": seed,
        "resumed_from": resume,
        "resume_result": resumed,
        "frames": frames,
        "frames_executed": final_state["frames"],
        "alive_at_end": live,
        "forced_stop": killed,
        "exit_code": exit_code,
        "exit_code_hex": f"0x{exit_code & 0xffffffff:08X}"
        if exit_code is not None else None,
        "script_errors": errors,
        "stderr_tail": stderr.splitlines()[-12:],
        "positions": transitions,
        "events": len(recording.steps),
        "clicks": clicked,
        "report_frame_hash": final_state["frame"]["hash"],
        "samples": samples,
    }
    target = report_path or (game / REPORT_NAME)
    target.write_text(json.dumps(report, ensure_ascii=False, indent=2),
                      encoding="utf-8")
    if record_path:
        recording.save(record_path)

    summary = {key: value for key, value in report.items()
               if key not in ("samples", "stderr_tail")}
    summary["report"] = str(target)
    summary["recording"] = str(record_path) if record_path else None
    print(json.dumps(summary, ensure_ascii=False, indent=2))
    return 0 if not errors and exit_code == 0 else 1


def replay(engine, game, backend, seed, script_path, report_path, loglevel,
           detail):
    recording = Recording.load(script_path)
    mismatches = []
    exit_code, stderr, killed = None, "", False
    differences = 0
    position_mismatches = 0

    client = HeadlessClient(engine, game, seed=seed,
                            engine_args=[f"--loglevel={loglevel}",
                                         f"--script-backend={backend}"])
    try:
        for index, step in enumerate(recording.steps):
            client.call(step.method, **step.params)
            if step.method != "eval":
                client.wait_stable()
            state = client.state(layers=False, text=True)
            frame = state["frame"]
            observed = position(state)
            story = step.position is not None and observed != step.position
            if story:
                position_mismatches += 1
            if story or frame["hash"] != step.frame_hash:
                differences += 1
                if len(mismatches) < detail:
                    mismatches.append({
                        "step": index,
                        "method": step.method,
                        "params": step.params,
                        "expected_position": step.position,
                        "observed_position": observed,
                        "position_differs": story,
                        "expected_hash": step.frame_hash,
                        "observed_hash": frame["hash"],
                        "hash_differs": frame["hash"] != step.frame_hash,
                    })
            if not state["live"]:
                break
    finally:
        try:
            client.quit()
        except HeadlessError:
            killed = True
        exit_code, stderr = client.close()

    errors = script_errors(stderr)
    report = {
        "mode": "replay",
        "engine": str(engine),
        "engine_sha256": digest(engine),
        "game": str(game),
        "script_backend": backend,
        "script": str(script_path),
        "seed": seed,
        "steps": len(recording.steps),
        "diverged_steps": differences,
        "position_mismatches": position_mismatches,
        "first_mismatches": mismatches,
        "forced_stop": killed,
        "exit_code": exit_code,
        "script_errors": errors,
        "stderr_tail": stderr.splitlines()[-12:],
    }
    target = report_path or (game / "playthrough-replay-report.json")
    target.write_text(json.dumps(report, ensure_ascii=False, indent=2),
                      encoding="utf-8")
    summary = {key: value for key, value in report.items()
               if key not in ("stderr_tail", "first_mismatches")}
    summary["report"] = str(target)
    summary["first_mismatches"] = [
        {key: value for key, value in item.items() if key != "params"}
        for item in mismatches[:3]
    ]
    print(json.dumps(summary, ensure_ascii=False, indent=2))
    return 0 if differences == 0 and not errors and exit_code == 0 else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    stage = parser.add_subparsers(dest="stage", required=True)
    for name in ("play", "replay"):
        sub = stage.add_parser(name)
        sub.add_argument("engine", type=Path)
        sub.add_argument("game", type=Path)
        sub.add_argument("--allow-original-game", action="store_true",
                         help="允许对原始安装运行（会写入 savedata）")
        sub.add_argument("--script-backend", default="tjs2",
                         choices=("tjs2", "ciallang"))
        sub.add_argument("--seed", type=int, default=0)
        sub.add_argument("--report", type=Path)
        sub.add_argument("--loglevel", default="warn")
        if name == "play":
            sub.add_argument("--max-frames", type=int, default=120000)
            sub.add_argument("--chunk", type=int, default=30)
            sub.add_argument("--stuck", type=int, default=3,
                             help="stalled samples before a click")
            sub.add_argument("--max-stalls", type=int, default=400)
            sub.add_argument("--click-target", action="append", default=[])
            sub.add_argument("--stop-at", help="stop when the position matches")
            sub.add_argument("--record", type=Path)
            sub.add_argument("--no-skip", dest="skip", action="store_false",
                             help="do not fast-forward with the skip key")
            sub.add_argument("--resume", type=int, default=0, metavar="BOOKMARK",
                             help="load this KAG bookmark before playing")
            sub.add_argument("--choice", action="append", default=[],
                             help="layer name to click at a choice (repeatable)")
        else:
            sub.add_argument("--script", type=Path, required=True)
            sub.add_argument("--detail", type=int, default=10)
    args = parser.parse_args()

    problem = check_private_copy(args.game, args.allow_original_game)
    if problem:
        print(f"refused: {problem}")
        return 2
    if args.stage == "play":
        targets = tuple(args.click_target) or DEFAULT_TARGETS
        return play(args.engine, args.game, args.script_backend, args.seed,
                    args.max_frames, args.chunk, args.stuck, targets,
                    args.stop_at, args.record, args.report, args.loglevel,
                    args.max_stalls, args.skip, tuple(args.choice),
                    args.resume)
    return replay(args.engine, args.game, args.script_backend, args.seed,
                  args.script, args.report, args.loglevel, args.detail)


if __name__ == "__main__":
    sys.exit(main())
