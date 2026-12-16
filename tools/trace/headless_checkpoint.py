#!/usr/bin/env python3
"""Save and reload KAG bookmarks so a scenario position can be revisited cheaply.

Driving a KAG game from the title to a late chapter takes minutes; the game's own
bookmark save already contains everything needed to resume (scenario position,
KAG variables, layer state). This tool drives to a scenario position once, saves
a bookmark through the game's own API, and then reloads that bookmark in later
runs - typically seconds instead of a full playthrough.

    headless_checkpoint.py save <krkr2> <game> --at １.ks:1560 --bookmark 20
    headless_checkpoint.py load <krkr2> <game> --bookmark 20 --expect １.ks:1560
    headless_checkpoint.py save <krkr2> <game> --at １.ks:1560 --bookmark 20 \
        --engine-arg=--script-backend=ciallang

`save` leaves `<game>/savedata/` populated; `load` needs that directory and
reports the position after loading (and, with `--expect`, whether it matched).
Bookmark numbers below 1000 are normal slots; 999/1000 are the game's own
quick/auto saves, so keep to 100..900 in disposable copies.

Exit codes: 0 on success, 1 when the position could not be reached or did not
match, 2 on argument or startup errors.
"""
import argparse
import json
import sys
import time
from pathlib import Path

_ROOT = Path(__file__).resolve().parents[2] / "tests" / "smoke"
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in sys.path:
        sys.path.insert(0, _p)

from game_smoke import digest  # noqa: E402
from krkr2_headless import HeadlessClient, HeadlessError  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402
from private_copy import check_private_copy  # noqa: E402

TITLE_BUTTONS = ("start",)
ADVANCE_POINT = (640, 600)
REPORT_NAME = "checkpoint-report.json"
ERROR_PATTERNS = (
    "Startup script failed",
    "An exception occurred",
    "[exception]",
    "Script Error",
    "致命的なエラー",
    "TJS dispatch failed",
)


def position(client):
    text = client.state(layers=False, text=True).get("text") or {}
    storage, line = text.get("storage"), text.get("line")
    return None if storage is None else f"{storage}:{line}"


def visible_names(client):
    names = set()
    root = client.state(layers=True)["windows"][0]["layers"]
    stack = [root]
    while stack:
        node = stack.pop()
        if not node:
            continue
        if node.get("visible") and node.get("name"):
            names.add(node["name"])
        stack.extend(node.get("children", ()))
    return names


def reach(client, target, frames, chunk):
    """Step and click until the scenario position equals `target`."""
    frames_used = 0
    last = None
    stuck = 0
    target_storage, _, target_line = target.rpartition(":")
    try:
        target_line_no = int(target_line)
    except ValueError:
        target_line_no = None
    while frames_used < frames:
        state = client.state(layers=False, text=True)
        if not state.get("live"):
            return False, position(client), frames_used
        current = position(client)
        if current == target:
            return True, current, frames_used
        # 跨过目标行也算到达：30 帧块可能一次推进几十行，逐帧只在接近时用。
        if target_line_no is not None and current:
            storage, _, line = current.rpartition(":")
            try:
                line_no = int(line)
            except ValueError:
                line_no = None
            if storage == target_storage and line_no is not None and \
               line_no >= target_line_no:
                return True, current, frames_used
        # 接近目标时逐帧推进：30 帧的块会一次跨过多行，永远停在目标之后。
        step = chunk
        if target_line_no is not None and current:
            storage, _, line = current.rpartition(":")
            try:
                line_no = int(line)
            except ValueError:
                line_no = None
            if storage == target_storage and line_no is not None and \
               0 <= target_line_no - line_no <= 40:
                step = 1
        client.step(step)
        frames_used += step
        current = position(client)
        stuck = stuck + 1 if current == last else 0
        last = current
        names = visible_names(client)
        button = next((name for name in TITLE_BUTTONS if name in names), None)
        if button is not None:
            client.click_layer(button)
        elif current is not None and stuck >= 1:
            client.click(*ADVANCE_POINT)
    return False, position(client), frames_used


def evaluate(client, expression):
    try:
        return client.evaluate(expression)
    except HeadlessError as error:
        return f"<error: {error}>"


def save(args):
    started = time.monotonic()
    client = HeadlessClient(args.engine, args.game, seed=args.seed,
                            engine_args=[f"--loglevel={args.loglevel}",
                                         *args.engine_arg])
    report = {"mode": "save", "backend": args.backend,
              "target": args.at, "bookmark": args.bookmark}
    try:
        ok, reached, frames = reach(client, args.at, args.frames, args.chunk)
        report.update({"reached": ok, "position": reached, "frames": frames})
        if not ok:
            report["error"] = "target position not reached"
            return finish(args, report, 1)
        saved = evaluate(
            client, f"kag.saveBookMark({args.bookmark}, false)")
        report["saved"] = saved
        report["files"] = sorted(p.name for p in
                                 (args.game / "savedata").glob("*"))
    finally:
        try:
            client.quit()
        except HeadlessError:
            pass
        code, stderr = client.close()
        report["exit_code"] = code
        report["engine_sha256"] = digest(args.engine)
        report["seconds"] = round(time.monotonic() - started, 1)
        report["script_errors"] = [line for line in stderr.splitlines()
                                   if any(p in line for p in ERROR_PATTERNS)]
    return finish(args, report, 0 if report.get("saved") else 1)


def load(args):
    started = time.monotonic()
    client = HeadlessClient(args.engine, args.game, seed=args.seed,
                            engine_args=[f"--loglevel={args.loglevel}",
                                         *args.engine_arg])
    report = {"mode": "load", "backend": args.backend,
              "bookmark": args.bookmark, "expect": args.expect}
    status = 0
    try:
        # 先让宿主稳定到标题，再走游戏自己的读档接口。
        for _ in range(40):
            client.step(30)
            names = visible_names(client)
            if "start" in names:
                break
        loaded = evaluate(client, f"kag.loadBookMark({args.bookmark})")
        report["loaded"] = loaded
        for _ in range(args.settle):
            client.step(1)
        position_now = position(client)
        report["position"] = position_now
        report["matched"] = (args.expect is None or position_now == args.expect)
        if not report["matched"]:
            report["error"] = f"expected {args.expect}"
            status = 1
    finally:
        try:
            client.quit()
        except HeadlessError:
            pass
        code, stderr = client.close()
        report["exit_code"] = code
        report["seconds"] = round(time.monotonic() - started, 1)
        report["script_errors"] = [line for line in stderr.splitlines()
                                   if any(p in line for p in ERROR_PATTERNS)]
    if report["script_errors"]:
        status = 1
    return finish(args, report, status)


def finish(args, report, status):
    target = args.report or (args.game / REPORT_NAME)
    target.write_text(json.dumps(report, ensure_ascii=False, indent=2),
                      encoding="utf-8")
    print(json.dumps(report, ensure_ascii=False, indent=2))
    print(f"report: {target}")
    return status


def main():
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__)
    stage = parser.add_subparsers(dest="stage", required=True)
    for name in ("save", "load"):
        sub = stage.add_parser(name)
        sub.add_argument("engine", type=Path)
        sub.add_argument("game", type=Path)
        sub.add_argument("--allow-original-game", action="store_true",
                         help="允许对原始安装运行（会写入 savedata）")
        sub.add_argument("--bookmark", type=int, default=100)
        sub.add_argument("--seed", type=int, default=0)
        sub.add_argument("--loglevel", default="warn")
        sub.add_argument("--report", type=Path)
        sub.add_argument("--engine-arg", action="append", default=[],
                         help="extra launch option (repeatable)")
        if name == "save":
            sub.add_argument("--at", required=True, help="STORAGE:LINE")
            sub.add_argument("--frames", type=int, default=60000)
            sub.add_argument("--chunk", type=int, default=30)
        else:
            sub.add_argument("--expect", help="STORAGE:LINE expected after load")
            sub.add_argument("--settle", type=int, default=5,
                             help="frames stepped after loading")
    args = parser.parse_args()
    problem = check_private_copy(args.game, args.allow_original_game)
    if problem:
        print(f"refused: {problem}")
        return 2
    args.backend = "ciallang" if any(
        a.endswith("ciallang") for a in args.engine_arg) else "tjs2"
    return save(args) if args.stage == "save" else load(args)


if __name__ == "__main__":
    sys.exit(main())
