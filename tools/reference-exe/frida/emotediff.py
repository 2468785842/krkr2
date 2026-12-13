#!/usr/bin/env python3
"""Compare motionplayer/emoteplayer native call traces between the original
exe and krkr2.

Both sides emit the JSONL events defined in emote-schema.md:
    C  call before   {seq,kind,frame,func,self?,args}
    R  return        {seq,kind,frame,func,ret,memory?,out?}
    S  frame state   {seq,kind,frame,params,nodes}
    O  object        {seq,kind,frame,id,class,fields}

    python emotediff.py --original out/emote_orig.jsonl \
        --candidate out/emote_cand.jsonl --out out/emote_diff.json

Exit code: 0 = identical, 1 = differences, 2 = unusable input.
"""
from __future__ import annotations

import argparse
import collections
import json
import sys
from pathlib import Path

REAL_DIGITS = 6


def norm(value):
    if isinstance(value, float):
        return float(f"%.{REAL_DIGITS}g" % value)
    return value


def load(path: Path):
    events = []
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        line = line.strip()
        if not line:
            continue
        try:
            rec = json.loads(line)
        except json.JSONDecodeError:
            continue
        if "kind" not in rec:
            continue
        events.append(rec)
    return events


def index_calls(events):
    """(frame, kind, func, ordinal) -> event"""
    out = {}
    counter = collections.Counter()
    for rec in events:
        kind = rec.get("kind")
        if kind not in ("C", "R"):
            continue
        key = (rec.get("frame"), kind, rec.get("func"))
        out[key + (counter[key],)] = rec
        counter[key] += 1
    return out


def index_frames(events):
    out = {}
    for rec in events:
        if rec.get("kind") != "S":
            continue
        out[rec.get("frame")] = rec
    return out


def diff_value(a, b):
    if isinstance(a, list) and isinstance(b, list):
        if len(a) != len(b):
            return ["len", len(a), len(b)]
        for i, (x, y) in enumerate(zip(a, b)):
            d = diff_value(x, y)
            if d is not None:
                return ["[%d]" % i, d]
        return None
    return None if norm(a) == norm(b) else [a, b]


def diff_named(a, b, label):
    """Compare two dicts field by field; returns list of findings."""
    findings = []
    for key in sorted(set(a) | set(b)):
        if key not in a:
            findings.append({"type": "structure_gap", "where": f"{label}.{key}",
                             "detail": "only in candidate", "candidate": b[key]})
            continue
        if key not in b:
            findings.append({"type": "structure_gap", "where": f"{label}.{key}",
                             "detail": "only in original", "original": a[key]})
            continue
        d = diff_value(a[key], b[key])
        if d is not None:
            findings.append({"type": "value", "where": f"{label}.{key}",
                             "original": a[key], "candidate": b[key]})
    return findings


def compare_calls(orig, cand):
    key_counter = collections.Counter()
    findings = []
    for key, rec in orig.items():
        if key not in cand:
            findings.append({"type": "missing_call", "frame": key[0],
                             "kind": key[1], "func": key[2], "ordinal": key[3],
                             "original": rec})
            continue
        other = cand[key]
        if key[1] == "C":
            findings += diff_named(rec.get("self", {}).get("fields", {}),
                                   other.get("self", {}).get("fields", {}),
                                   f'frame{key[0]}.{key[2]}.self')
            findings += diff_named({"args": rec.get("args")},
                                   {"args": other.get("args")},
                                   f'frame{key[0]}.{key[2]}')
        else:
            findings += diff_named({"ret": rec.get("ret")},
                                   {"ret": other.get("ret")},
                                   f'frame{key[0]}.{key[2]}.ret')
            findings += diff_named(rec.get("memory", {}), other.get("memory", {}),
                                   f'frame{key[0]}.{key[2]}.memory')
    for key in cand:
        if key not in orig:
            findings.append({"type": "extra_call", "frame": key[0],
                             "kind": key[1], "func": key[2], "ordinal": key[3],
                             "candidate": cand[key]})
    return findings


def compare_frames(orig, cand):
    findings = []
    for frame in sorted(set(orig) | set(cand)):
        if frame not in orig:
            findings.append({"type": "extra_frame", "frame": frame})
            continue
        if frame not in cand:
            findings.append({"type": "missing_frame", "frame": frame})
            continue
        a, b = orig[frame], cand[frame]
        findings += diff_named(dict(a.get("params") or []),
                               dict(b.get("params") or []),
                               f"frame{frame}.params")
        an, bn = a.get("nodes") or [], b.get("nodes") or []
        if len(an) != len(bn):
            findings.append({"type": "node_count", "frame": frame,
                             "original": len(an), "candidate": len(bn)})
            continue
        for x, y in zip(an, bn):
            findings += diff_named(
                {k: v for k, v in x.items() if k != "label"},
                {k: v for k, v in y.items() if k != "label"},
                f'frame{frame}.node[{x.get("i")}]')
    return findings


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--original", required=True)
    ap.add_argument("--candidate", required=True)
    ap.add_argument("--out", default=None)
    ap.add_argument("--max-findings", type=int, default=50)
    args = ap.parse_args()

    for label, p in (("original", args.original), ("candidate", args.candidate)):
        if not Path(p).is_file():
            sys.exit(f"{label} input not found: {p}")

    orig = load(Path(args.original))
    cand = load(Path(args.candidate))

    findings = compare_calls(index_calls(orig), index_calls(cand))
    findings += compare_frames(index_frames(orig), index_frames(cand))
    findings = findings[: args.max_findings]

    report = {
        "original": args.original,
        "candidate": args.candidate,
        "original_events": len(orig),
        "candidate_events": len(cand),
        "findings": findings,
        "verdict": "identical" if not findings else "different",
    }
    text = json.dumps(report, ensure_ascii=False, indent=2)
    if args.out:
        Path(args.out).write_text(text + "\n", encoding="utf-8")
    else:
        print(text)

    if findings:
        first = findings[0]
        print("first divergence: " + json.dumps(first, ensure_ascii=False),
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
