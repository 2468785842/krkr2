#!/usr/bin/env python3
"""Run a game-smoke steps.json against the ORIGINAL exe under Frida.

One steps.json drives both sides: `tools/game-smoke/core/run_steps.py` for this
repository's engine, and this script for the reference exe. Semantics of every
action match run_steps.py; the original side executes them through TJS
(`TVPExecuteExpression`) inside `steps_drive.js`.

    python tools/reference-exe/frida/steps_run.py <game-id> \
        --source "<GAME_ROOT>" [--engine-copy out/refgame/<GAME>]

`--source` is the installed game directory (read-only). A hardlinked working
copy is built with emote_copy.py unless `--game-copy` already exists.
"""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
GAMES = REPO / "tools" / "game-smoke" / "games"


def load_steps(game_id: str) -> dict:
    path = GAMES / game_id / "steps.json"
    if not path.is_file():
        sys.exit(f"steps.json not found: {path}")
    return json.loads(path.read_text(encoding="utf-8"))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("game", help="tools/game-smoke/games/<id>")
    ap.add_argument("--source", required=True, help="installed game directory")
    ap.add_argument("--game-copy", default=None,
                    help="working copy (default out/refgame/<source basename>)")
    ap.add_argument("--exe", default=None, help="entry exe inside the copy")
    ap.add_argument("--out", default=None, help="output JSONL")
    ap.add_argument("--fps", type=float, default=60.0,
                    help="frames-per-second used to convert step frames to wall clock")
    ap.add_argument("--extra-duration", type=float, default=25.0,
                    help="extra seconds appended after the last step")
    args = ap.parse_args()

    data = load_steps(args.game)
    steps = data.get("steps") or []
    if not steps:
        sys.exit(f"no steps in {args.game}")

    copy = Path(args.game_copy) if args.game_copy else (
        REPO / "out" / "refgame" / Path(args.source).resolve().name)
    if not copy.is_dir():
        rc = subprocess.call([sys.executable, str(HERE / "emote_copy.py"),
                              "--source", args.source, "--dest", str(copy)])
        if rc != 0:
            return rc

    est = sum(float(s.get("frames", 0)) for s in steps if s.get("action") == "step")
    duration = est / args.fps + args.extra_duration
    out = args.out or str(REPO / "out" / f"steps_{args.game}_orig.jsonl")

    cfg = {"steps": steps, "fps": args.fps}
    cmd = [sys.executable, str(HERE / "run.py"),
           "--game-dir", str(copy),
           "--no-hash",
           "--script", "steps_drive.js",
           "--cfg", json.dumps(cfg, ensure_ascii=False),
           "--duration", f"{duration:.1f}",
           "--out", out]
    if args.exe:
        cmd[cmd.index("--game-dir"):cmd.index("--game-dir")] = ["--exe", args.exe]
    print("run:", " ".join(cmd))
    return subprocess.call(cmd)


if __name__ == "__main__":
    sys.exit(main())
