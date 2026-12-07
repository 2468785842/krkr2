#!/usr/bin/env python3
"""Diff two storage-access traces (original engine vs our runtime).

Both inputs are JSONL produced by the reference-exe agents (original) and by the
runtime under test (candidate); only `storage_open` events are compared, after
normalizing the game-directory prefix and collapsing duplicate consecutive
entries (the original emits each open twice: plugin wrapper + implementation).

    python tools/reference-exe/frida/diff.py \
        --original out/l1_original.jsonl --candidate out/l1_candidate.jsonl \
        --case tools/reference-exe/cases/l1_startup.json --out out/l1_diff.json

Exit code: 0 = identical, 1 = differences, 2 = unusable input.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path


def load_events(path: Path) -> list[dict]:
    events = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            try:
                rec = json.loads(line)
            except json.JSONDecodeError:
                continue
            if isinstance(rec, dict):
                events.append(rec)
    return events


def game_root_variants(root: str) -> list[str]:
    """Paths the original and candidate report for one game copy.

    The original emits storage names as `file://./d/...` style local URLs while
    the candidate uses plain paths, so a single `--game-root` has to expand into
    every spelling either side may use.
    """
    if not root:
        return []
    raw = root.replace("\\", "/").rstrip("/")
    out = [raw, raw.lower()]
    # Backslash spelling, as the candidate logs native Windows paths.
    out.append(raw.replace("/", "\\"))
    out.append(raw.replace("/", "\\").lower())
    # D:/dir -> file://./d/dir, the local-URL form the original prints.
    if len(raw) > 1 and raw[1] == ":":
        drive = raw[0].lower()
        rest = raw[2:].lstrip("/")
        out.append(f"file://./{drive}/{rest}")
        out.append(f"file://./{drive}/{rest}".lower())
    seen: list[str] = []
    for item in out:
        if item and item not in seen:
            seen.append(item)
    return seen


def expand_prefixes(prefixes: list[str], roots: list[str]) -> list[str]:
    """Replace `{game_root}` with every spelling of each supplied game root.

    A trailing separator in the template is expanded both ways, because the
    original joins with `/` while the candidate logs native `\\` paths.
    """
    expanded: list[str] = []
    for prefix in prefixes:
        if "{game_root}" not in prefix:
            expanded.append(prefix)
            continue
        head, tail = prefix.split("{game_root}", 1)
        tails = [tail]
        if tail[:1] in ("/", "\\"):
            tails = ["/" + tail[1:], "\\" + tail[1:]]
        for root in roots:
            for variant in game_root_variants(root):
                for sep_tail in tails:
                    expanded.append(head + variant + sep_tail)
    return expanded


def collect(events: list[dict], event_name: str, rule: dict,
            roots: list[str] | None = None) -> list[str]:
    """Names in order, truncated at the configured stop event."""
    norm = rule.get("normalize") or {}
    strip = [p.lower() for p in norm.get("strip_prefixes", rule.get("strip_prefixes", []))]
    strip = [p.lower() for p in expand_prefixes(strip, roots or [])]
    drops = [p.lower() for p in norm.get("drop_patterns", rule.get("drop_patterns", []))]
    lower = norm.get("lowercase", rule.get("lowercase", True))
    dedupe = norm.get("dedupe_consecutive", rule.get("dedupe_consecutive", True))

    write_filter = rule.get("write")
    stop_at = rule.get("stop_at") or {}
    names: list[str] = []
    for rec in events:
        if write_filter is not None and "write" in rec and bool(rec.get("write")) != bool(write_filter):
            continue
        if rec.get("t") != event_name:
            if stop_at and rec.get("t") == stop_at.get("event") and rec.get("class") == stop_at.get("class"):
                break
            continue
        raw = rec.get("name")
        if not isinstance(raw, str):
            continue
        name = raw.lower() if lower else raw
        if any(d in name for d in drops):
            continue
        for prefix in strip:
            if name.startswith(prefix):
                name = name[len(prefix):]
                break
        if dedupe and names and names[-1] == name:
            continue
        names.append(name)
    return names


def diff(a: list[str], b: list[str]) -> list[dict]:
    """Ordered diff: report the first divergence plus a compact alignment."""
    out: list[dict] = []
    for i in range(max(len(a), len(b))):
        x = a[i] if i < len(a) else None
        y = b[i] if i < len(b) else None
        if x == y:
            continue
        out.append({"index": i, "original": x, "candidate": y})
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--case", required=True, help="case json (comparison rules)")
    ap.add_argument("--original", required=True)
    ap.add_argument("--candidate", required=True)
    ap.add_argument("--game-root", action="append", default=[],
                    help="replace {game_root} in the case rules; pass once per side")
    ap.add_argument("--out", default=None, help="write the diff summary here")
    ap.add_argument("--max-report", type=int, default=20)
    args = ap.parse_args()

    case_path = Path(args.case)
    if not case_path.is_file():
        sys.exit(f"case not found: {case_path}")
    case = json.loads(case_path.read_text(encoding="utf-8"))
    event_name = case.get("event", "storage_open")
    rule = dict(case.get("comparison", {}))
    rule["stop_at"] = case.get("stop_at")

    for label, p in (("original", args.original), ("candidate", args.candidate)):
        if not Path(p).is_file():
            sys.exit(f"{label} trace not found: {p}")

    a = collect(load_events(Path(args.original)), event_name, rule, args.game_root)
    b = collect(load_events(Path(args.candidate)), event_name, rule, args.game_root)

    differences = diff(a, b)
    summary = {
        "case": case.get("name"),
        "event": event_name,
        "original_count": len(a),
        "candidate_count": len(b),
        "identical": not differences,
        "difference_count": len(differences),
        "differences": differences[: args.max_report],
    }

    print(f"case={summary['case']} event={event_name}")
    print(f"original={len(a)} candidate={len(b)} differences={len(differences)}")
    for d in differences[: args.max_report]:
        print(f"  #{d['index']:<3} original={d['original']!r} candidate={d['candidate']!r}")
    if len(differences) > args.max_report:
        print(f"  ... {len(differences) - args.max_report} more")

    if args.out:
        Path(args.out).parent.mkdir(parents=True, exist_ok=True)
        Path(args.out).write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")
        print(f"summary -> {args.out}")

    return 0 if not differences else 1


if __name__ == "__main__":
    raise SystemExit(main())
