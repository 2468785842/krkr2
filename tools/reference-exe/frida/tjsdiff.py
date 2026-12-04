#!/usr/bin/env python3
"""Compare a TJS expression corpus evaluated on the original engine and on krkr2.

Original side: `probe_eval.js` emits `{"t":"eval_result","expr":...,"ok":...,"vt":...,"value":...}`
Candidate side: `rpc.py --eval-file ... --eval-out ...` emits `{"expr":...,"response":{"result":{"value":...}}}`

vt codes (tTJSVariantType): 0 void, 1 object, 2 string, 3 octet, 4 integer, 5 real.

    python tjsdiff.py --original out/tjs_original.jsonl --candidate out/tjs_candidate.jsonl \
        --out out/tjs_diff.json

Exit code: 0 = identical, 1 = differences, 2 = unusable input.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path


def norm_number(text: str) -> object:
    try:
        f = float(text)
    except (TypeError, ValueError):
        return text
    return int(f) if f.is_integer() else f


def load_original(path: Path) -> dict[str, tuple[str, object]]:
    out: dict[str, tuple[str, object]] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        rec = json.loads(line)
        if rec.get("t") != "eval_result":
            continue
        expr = rec.get("expr")
        if expr is None:
            continue
        if not rec.get("ok"):
            out[expr] = ("error", rec.get("error"))
            continue
        vt = rec.get("vt")
        value = rec.get("value")
        if vt == 0:
            out[expr] = ("void", None)
        elif vt == 2:
            out[expr] = ("string", value)
        elif vt == 5 and value is None:
            # JSON 传不了 Inf/NaN（Frida 会变成 null），单独归类
            out[expr] = ("nonfinite", None)
        elif vt in (4, 5):
            out[expr] = ("number", norm_number(str(value)))
        else:
            out[expr] = (f"vt{vt}", value)
    return out


def load_candidate(path: Path) -> dict[str, tuple[str, object]]:
    out: dict[str, tuple[str, object]] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        rec = json.loads(line)
        expr = rec.get("expr")
        if expr is None:
            continue
        response = rec.get("response") or {}
        if "error" in response:
            out[expr] = ("error", response["error"].get("message"))
            continue
        value = ((response.get("result") or {}).get("value"))
        if value is None:
            out[expr] = ("void", None)
        elif isinstance(value, bool):
            out[expr] = ("string", "true" if value else "false")
        elif isinstance(value, (int, float)):
            out[expr] = ("number", norm_number(str(value)))
        else:
            out[expr] = ("string", value)
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--original", required=True)
    ap.add_argument("--candidate", required=True)
    ap.add_argument("--out", default=None)
    args = ap.parse_args()

    for label, p in (("original", args.original), ("candidate", args.candidate)):
        if not Path(p).is_file():
            sys.exit(f"{label} trace not found: {p}")

    a = load_original(Path(args.original))
    b = load_candidate(Path(args.candidate))
    exprs = [e for e in a if e in b]

    diffs = []
    transport_only = []
    for expr in exprs:
        if a[expr] == b[expr]:
            continue
        if a[expr][0] == "nonfinite" and b[expr][0] == "void":
            transport_only.append(expr)
            continue
        diffs.append({"expr": expr, "original": a[expr], "candidate": b[expr]})

    summary = {
        "compared": len(exprs),
        "missing_on_candidate": [e for e in a if e not in b],
        "missing_on_original": [e for e in b if e not in a],
        "differences": diffs,
        "transport_only": transport_only,
        "identical": not diffs,
    }
    print(f"compared={len(exprs)} differences={len(diffs)} transport_only={len(transport_only)}")
    for d in diffs:
        print(f"  {d['expr']:32} original={d['original']} candidate={d['candidate']}")
    if args.out:
        Path(args.out).parent.mkdir(parents=True, exist_ok=True)
        Path(args.out).write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")
        print(f"summary -> {args.out}")
    return 0 if not diffs else 1


if __name__ == "__main__":
    raise SystemExit(main())
