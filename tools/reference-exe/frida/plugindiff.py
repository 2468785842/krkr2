#!/usr/bin/env python3
"""Compare plugin loading between the original engine and krkr2.

Original side: `m1_storage.js` / `m3_plugin` 的 `v2link_hook` 事件（模块名）。
Candidate side: krkr2 日志里的 `Loading Plugin: <name> Success|Failed`。

    python plugindiff.py --original out/l1_original.jsonl \
        --candidate-log out/rpc-engine.err --out out/plugin_diff.json

退出码：0 无差异，1 有差异，2 输入不可用。
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

PLUGIN_LOG = re.compile(r"Loading Plugin: (\S+) (Success|Failed)")


def load_original(path: Path) -> dict[str, bool]:
    out: dict[str, bool] = {}
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if not line.strip():
            continue
        try:
            rec = json.loads(line)
        except json.JSONDecodeError:
            continue
        if rec.get("t") != "v2link_hook":
            continue
        name = rec.get("module")
        if isinstance(name, str):
            out[name.lower()] = True
    return out


def load_candidate(path: Path) -> dict[str, bool]:
    out: dict[str, bool] = {}
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        m = PLUGIN_LOG.search(line)
        if m is None:
            continue
        out[m.group(1).lower()] = m.group(2) == "Success"
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--original", required=True)
    ap.add_argument("--candidate-log", required=True)
    ap.add_argument("--out", default=None)
    args = ap.parse_args()

    for label, p in (("original", args.original), ("candidate", args.candidate_log)):
        if not Path(p).is_file():
            sys.exit(f"{label} input not found: {p}")

    a = load_original(Path(args.original))
    b = load_candidate(Path(args.candidate_log))

    both = sorted(set(a) & set(b))
    only_original = sorted(set(a) - set(b))
    only_candidate = sorted(set(b) - set(a))
    failed_on_candidate = sorted(k for k, ok in b.items() if not ok)
    failed_but_original_ok = sorted(k for k in failed_on_candidate if k in a)

    summary = {
        "loaded": both,
        "only_original": only_original,
        "only_candidate": only_candidate,
        "failed_on_candidate": failed_on_candidate,
        "regressions": failed_but_original_ok,
    }

    print(f"loaded_both={len(both)} only_original={len(only_original)} only_candidate={len(only_candidate)}")
    if only_original:
        print("  only original : " + ", ".join(only_original))
    if only_candidate:
        print("  only candidate: " + ", ".join(only_candidate))
    if failed_but_original_ok:
        print("  REGRESSION (candidate fails, original loads): " + ", ".join(failed_but_original_ok))

    if args.out:
        Path(args.out).parent.mkdir(parents=True, exist_ok=True)
        Path(args.out).write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")
        print(f"summary -> {args.out}")

    return 0 if not only_original and not failed_but_original_ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
