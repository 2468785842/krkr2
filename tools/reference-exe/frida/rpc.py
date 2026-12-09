#!/usr/bin/env python3
"""Drive krkr2's headless JSON-RPC channel (--rpc=stdio).

Usage examples:
    python rpc.py --game <dir> --frames 600 --screenshot out/krkr2_title.bmp
    python rpc.py --game <dir> --eval "1+1" --frames 60
    python rpc.py --game <dir> --text --frames 120

Each call is one JSON object per line on stdin; the response is one line on
stdout. This wrapper only sends the subset the reference-exe work needs.
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
DEFAULT_EXE = REPO / "out" / "windows" / "debug" / "bin" / "krkr2" / "krkr2.exe"


def send(proc: subprocess.Popen, method: str, **params) -> dict:
    request = {"jsonrpc": "2.0", "id": 1, "method": method, "params": params}
    proc.stdin.write((json.dumps(request) + "\n").encode("utf-8"))
    proc.stdin.flush()
    while True:
        line = proc.stdout.readline()
        if not line:
            raise RuntimeError("rpc channel closed")
        text = line.decode("utf-8", "replace").strip()
        if not text:
            continue
        try:
            response = json.loads(text)
        except json.JSONDecodeError:
            continue  # engine log line leaked onto stdout
        if "result" in response or "error" in response:
            return response


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", default=str(DEFAULT_EXE))
    ap.add_argument("--game", required=True)
    ap.add_argument("--frames", type=int, default=0, help="step this many frames first")
    ap.add_argument("--screenshot", default=None, help="write a BMP here")
    ap.add_argument("--eval", default=None, help="TJS expression to evaluate")
    ap.add_argument("--eval-file", default=None, help="JSON case file with an expressions array")
    ap.add_argument("--eval-out", default=None, help="write per-expression rows as JSONL here")
    ap.add_argument("--text", action="store_true", help="dump script text")
    ap.add_argument("--state", action="store_true", help="dump window/layer state")
    ap.add_argument("--out", default=None, help="write all responses as JSON")
    ap.add_argument("--timeout", type=float, default=120.0)
    args = ap.parse_args()

    cmd = [
        str(Path(args.exe).resolve()),
        "--game",
        str(Path(args.game).resolve()),
        "--rpc=stdio",
        "--headless",
        "--seed",
        "1",
    ]
    proc = subprocess.Popen(
        cmd,
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=open(REPO / "out" / "rpc-engine.err", "wb"),
        cwd=str(REPO),
    )
    results: list[dict] = []
    try:
        remaining = args.frames
        while remaining > 0:
            chunk = min(60, remaining)
            r = send(proc, "step", frames=chunk)
            remaining -= chunk
            results.append(r)
            print(json.dumps({"step": args.frames - remaining, "frames": r.get("result", {}).get("frames")}, ensure_ascii=False), flush=True)
        if args.screenshot:
            results.append(send(proc, "screenshot", path=str(Path(args.screenshot).resolve())))
        if args.eval:
            results.append(send(proc, "eval", script=args.eval))

        if args.eval_file:
            import json as _json
            case = _json.loads(Path(args.eval_file).read_text(encoding="utf-8"))
            out_path = Path(args.eval_out) if args.eval_out else None
            rows = []
            for expr in case.get("expressions", []):
                r = send(proc, "eval", script=expr)
                row = {"expr": expr, "response": r}
                rows.append(row)
                print(_json.dumps(row, ensure_ascii=False), flush=True)
            results.append({"eval_file": str(args.eval_file), "count": len(rows)})
            if out_path:
                out_path.parent.mkdir(parents=True, exist_ok=True)
                with out_path.open("w", encoding="utf-8", newline="\n") as f:
                    for row in rows:
                        f.write(_json.dumps(row, ensure_ascii=False) + "\n")
        if args.text:
            results.append(send(proc, "text"))
        if args.state:
            results.append(send(proc, "state", layers=True))
    finally:
        try:
            proc.stdin.close()
        except OSError:
            pass
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()

    for r in results:
        print(json.dumps(r, ensure_ascii=False))
    if args.out:
        Path(args.out).parent.mkdir(parents=True, exist_ok=True)
        Path(args.out).write_text(json.dumps(results, ensure_ascii=False, indent=2), encoding="utf-8")
    return 0 if all("error" not in r for r in results) else 1


if __name__ == "__main__":
    raise SystemExit(main())
