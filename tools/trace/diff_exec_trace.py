#!/usr/bin/env python3
"""Diff Ciallang/TJS2 execution traces.

Both backends can emit single-line execution events for the same script run:

  CIAL_TRACE_EXEC=1  (Ciallang)  -> [cial-exec] C/R/N/B ...
  TJS_TRACE_EXEC=1   (TJS2)      -> [tjs-exec] C/R/B ...

Use the same game/script and the same starting point on both backends, then:

  python3 tools/trace/diff_exec_trace.py cial.log tjs2.log

The tool normalizes engine-specific labels (function names, this=..., native
calls logged as N on Ciallang but as C on TJS2), compares events in execution
order and prints the first divergences. Exit code 1 means the event streams
diverged. Exit code 2 means an input had no trace events.
"""

# Path bootstrap: imports from tests/smoke; this file lives in tools/trace.
import sys as _sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[2] / "tests" / "smoke"
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)

import argparse
import re
import sys

EVENT = re.compile(r"^\[(cial|tjs)-exec\] (.*)$")


def parse_events(path):
    events = []
    with open(path, "r", encoding="utf-8", errors="replace") as stream:
        for line in stream:
            match = EVENT.match(line.strip())
            if not match:
                continue
            engine, body = match.group(1), match.group(2)
            parts = body.split(" ", 1)
            if len(parts) != 2:
                continue
            kind, rest = parts[0], parts[1]
            events.append((engine, kind, rest))
    return events


def field(text, prefix):
    index = text.find(prefix)
    if index < 0:
        return None
    value = text[index + len(prefix):]
    end = value.find(" ")
    return value if end < 0 else value[:end]


def canonical_cond(text):
    index = text.find("cond=")
    if index < 0:
        return None
    value = text[index + 5:].strip()
    wrapped = re.fullmatch(r"Integer\((-?\d+)\)", value)
    if wrapped:
        return wrapped.group(1)
    return value


def strip_fields(text, drop_names, drop_this):
    # Drop "n=<...>" / "this=<...>" while respecting spaces inside values is not
    # needed: argument lists come last and names/this have no spaces in practice
    # (function name, DataObject(class=X) / Object(typeId=N)).
    if drop_names:
        text = re.sub(r"(?:^| )n=\S+", "", text)
    if drop_this:
        text = re.sub(r"(?:^| )this=\S+", "", text)
    return text.strip()


def canonicalize(events, keep_names, keep_this):
    """Return normalized event list: tuples of comparable strings."""
    out = []
    pending_native = None
    for engine, kind, rest in events:
        if engine == "cial" and kind == "N":
            if " args=[" in rest:
                # N <seq> <loc> argc=N args=[...] -> treat as a call event so it
                # lines up with TJS2, where native calls also pass through FuncCall.
                seq_end = rest.find(" ")
                loc_rest = rest[seq_end + 1:]
                out.append(("C", loc_rest))
            elif " r=" in rest:
                ret = rest.split(" r=", 1)[1]
                out.append(("R", "v=" + ret))
            continue
        if kind == "C":
            seq_end = rest.find(" ")
            body = rest[seq_end + 1:] if seq_end >= 0 else rest
            body = strip_fields(body, not keep_names, not keep_this)
            out.append(("C", body))
        elif kind == "R":
            seq_end = rest.find(" ")
            body = rest[seq_end + 1:] if seq_end >= 0 else rest
            body = strip_fields(body, not keep_names, not keep_this)
            out.append(("R", body))
        elif kind == "B":
            seq_end = rest.find(" ")
            body = rest[seq_end + 1:] if seq_end >= 0 else rest
            cond = canonical_cond(body)
            taken = field(body, "taken=")
            loc = body.split(" taken=", 1)[0]
            out.append(("B", f"{loc} taken={taken} cond={cond}"))
        else:
            out.append((kind, rest))
    return out


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cial_trace", help="Ciallang log/trace file")
    parser.add_argument("tjs_trace", help="TJS2 log/trace file")
    parser.add_argument("--keep-names", action="store_true",
                        help="compare function/method names too (default: ignore)")
    parser.add_argument("--keep-this", action="store_true",
                        help="compare receiver summaries too (default: ignore)")
    parser.add_argument("--max-diffs", type=int, default=8,
                        help="stop after N divergences (default: 8)")
    parser.add_argument("--context", type=int, default=2,
                        help="events of context around each divergence")
    args = parser.parse_args(argv)

    cial_events = parse_events(args.cial_trace)
    tjs_events = parse_events(args.tjs_trace)
    if not cial_events:
        print(f"no [cial-exec] events in {args.cial_trace}", file=sys.stderr)
        return 2
    if not tjs_events:
        print(f"no [tjs-exec] events in {args.tjs_trace}", file=sys.stderr)
        return 2

    cial = canonicalize(cial_events, args.keep_names, args.keep_this)
    tjs = canonicalize(tjs_events, args.keep_names, args.keep_this)

    print(f"cial events: {len(cial)}  tjs events: {len(tjs)}")
    divergences = 0
    limit = min(len(cial), len(tjs))
    index = 0
    while index < limit and divergences < args.max_diffs:
        if cial[index] != tjs[index]:
            divergences += 1
            print(f"\n=== divergence #{divergences} at event {index}")
            start = max(0, index - args.context)
            for i in range(start, index):
                print(f"  [{i}] {cial[i][0]} {cial[i][1]}")
            print(f"  [{index}] CIAL: {cial[index][0]} {cial[index][1]}")
            print(f"  [{index}] TJS2: {tjs[index][0]} {tjs[index][1]}")
            index += 1
        else:
            index += 1

    if len(cial) != len(tjs) and divergences < args.max_diffs:
        divergences += 1
        print(f"\n=== event count differs: cial={len(cial)} tjs={len(tjs)}")

    if divergences:
        print(f"\nDIVERGED ({divergences} difference(s) reported)")
        return 1
    print("execution traces match (after normalization)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
