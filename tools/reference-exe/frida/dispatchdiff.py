#!/usr/bin/env python3
"""Compare plugin method activity between the original engine and krkr2.

Original: `m3_plugin.js` 的 plugin_method（注册面）与 plugin_call（调用面，带方法名）。
Candidate: krkr2 `KRKR2_TRACE_DISPATCH` 写出的 dispatch_call。

按"注册面"的方法名把候选侧过滤到插件方法，再比两侧的方法集合与调用次数。

    python dispatchdiff.py --original out/plugin_io_orig.jsonl \
        --candidate out/dispatch_cand.jsonl --out out/dispatch_diff.json

退出码：0 无缺口，1 有缺口，2 输入不可用。
"""

from __future__ import annotations

import argparse
import collections
import json
import sys
from pathlib import Path


def load(path: Path, event: str, key: str) -> collections.Counter:
    counter: collections.Counter = collections.Counter()
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        line = line.strip()
        if not line:
            continue
        try:
            rec = json.loads(line)
        except json.JSONDecodeError:
            continue
        if rec.get("t") != event:
            continue
        name = rec.get(key)
        if name:
            counter[name] += 1
    return counter


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--original", required=True)
    ap.add_argument("--candidate", required=True)
    ap.add_argument("--out", default=None)
    ap.add_argument("--max-report", type=int, default=20)
    args = ap.parse_args()

    for label, p in (("original", args.original), ("candidate", args.candidate)):
        if not Path(p).is_file():
            sys.exit(f"{label} trace not found: {p}")

    registered = load(Path(args.original), "plugin_method", "method")
    orig_calls = load(Path(args.original), "plugin_call", "method")
    cand_calls = load(Path(args.candidate), "dispatch_call", "member")

    plugin_names = set(registered)
    cand_plugin = collections.Counter(
        {k: v for k, v in cand_calls.items() if k in plugin_names}
    )

    only_original = sorted(set(orig_calls) - set(cand_calls))
    only_candidate = sorted(set(cand_plugin) - set(orig_calls))

    summary = {
        "registered_methods": len(registered),
        "original_calls": sum(orig_calls.values()),
        "original_distinct": len(orig_calls),
        "candidate_plugin_calls": sum(cand_plugin.values()),
        "candidate_plugin_distinct": len(cand_plugin),
        "missing_in_candidate": only_original,
        "extra_in_candidate": only_candidate[: args.max_report],
        "original_counts": dict(orig_calls.most_common(args.max_report)),
        "candidate_counts": dict(cand_plugin.most_common(args.max_report)),
    }

    print(
        f"registered={len(registered)} "
        f"original_calls={sum(orig_calls.values())}/{len(orig_calls)} methods "
        f"candidate_plugin_calls={sum(cand_plugin.values())}/{len(cand_plugin)} methods"
    )
    if only_original:
        print("  MISSING in candidate (original called, candidate did not):")
        for name in only_original[: args.max_report]:
            print(f"    {name} (original x{orig_calls[name]})")
    else:
        print("  no method missing on the candidate side")

    if args.out:
        Path(args.out).parent.mkdir(parents=True, exist_ok=True)
        Path(args.out).write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")
        print(f"summary -> {args.out}")
    return 0 if not only_original else 1


if __name__ == "__main__":
    raise SystemExit(main())
