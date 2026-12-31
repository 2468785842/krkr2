#!/usr/bin/env python3
"""解析 KRKR2_RENDER_METRICS=1 输出的逐帧 JSONL，保存基线并做分布对比。

日志行形如：
  [render-metrics-run] {"schema":"render-metrics/1","type":"run",...}
  [render-metrics] {"schema":"render-metrics/1","frame":12,...}

示例：
  python tools/trace/render_metrics.py summarize out/run.log --warmup 60 \
      --out out/baseline.json
  python tools/trace/render_metrics.py compare out/baseline.json out/candidate.json

warmup 按帧号排除：frame <= warmup 不进入统计。未出现字段记为缺失，不当作 0。
时间值单位为微秒（*_us），内存/字节值为字节；原样保留在 JSON，比较时只做相对变化。
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tests" / "smoke" / "core"))
from console_io import ensure_utf8_console  # noqa: E402

PREFIX = "[render-metrics] "
RUN_PREFIX = "[render-metrics-run] "
SCHEMA = "render-metrics-summary/1"

# 生成对比表时优先展示的字段（只展示两边都存在且非 frame 的数值叶）。
DEFAULT_FIELDS = (
    "timing.snapshot_us",
    "timing.pipeline_build_us",
    "timing.upload_us",
    "timing.readback_us",
    "submits.cpu_us",
    "fences.wait_cpu_us",
    "ops.fill.cpu_us",
    "ops.copy.cpu_us",
    "ops.alphablend.cpu_us",
    "ops.warp.cpu_us",
    "memory.texture_peak_bytes",
    "memory.raw_texture_peak_bytes",
    "memory.cpu_mirror_peak_bytes",
    "memory.glyph_atlas_peak_bytes",
    "memory.mesh_cache_peak_bytes",
    "memory.rss_peak_bytes",
    "present.interval_avg_us",
    "present.interval_max_us",
    "present.acquire_us",
    "present.sr_passes",
    "present.sr_cpu_us",
    "present.sr_texture_bytes",
    "present.fi_frames",
    "present.fi_passes",
    "present.fi_cpu_us",
    "present.fi_texture_bytes",
)


def _percentile(values: list[float], fraction: float) -> float:
    ordered = sorted(values)
    if not ordered:
        return 0.0
    if len(ordered) == 1:
        return float(ordered[0])
    position = (len(ordered) - 1) * fraction
    lower = int(position)
    upper = min(lower + 1, len(ordered) - 1)
    weight = position - lower
    return ordered[lower] * (1.0 - weight) + ordered[upper] * weight


def _flatten(value: Any, prefix: str = "") -> dict[str, float]:
    out: dict[str, float] = {}
    if isinstance(value, dict):
        for key, child in value.items():
            path = f"{prefix}.{key}" if prefix else str(key)
            out.update(_flatten(child, path))
    elif isinstance(value, (int, float)) and not isinstance(value, bool):
        out[prefix] = float(value)
    return out


def parse_lines(lines: list[str]) -> tuple[dict[str, Any] | None, list[dict[str, Any]]]:
    """返回 (run header 或 None, 逐帧记录列表)。忽略无关日志行。"""
    header: dict[str, Any] | None = None
    frames: list[dict[str, Any]] = []
    for raw in lines:
        line = raw.strip()
        if line.startswith(RUN_PREFIX):
            try:
                payload = json.loads(line[len(RUN_PREFIX):])
            except ValueError:
                continue
            if isinstance(payload, dict) and payload.get("type") == "run":
                header = payload
        elif line.startswith(PREFIX):
            try:
                payload = json.loads(line[len(PREFIX):])
            except ValueError:
                continue
            if isinstance(payload, dict) and "frame" in payload:
                frames.append(payload)
    return header, frames


def analyze(records: list[dict[str, Any]], header: dict[str, Any] | None = None,
            warmup: int = 0) -> dict[str, Any]:
    """对逐帧记录做 warmup 排除与 p50/p95 统计。"""
    included = [r for r in records if int(r.get("frame", 0)) > warmup]
    values: dict[str, list[float]] = {}
    for record in included:
        flat = _flatten(record)
        flat.pop("frame", None)
        for key, value in flat.items():
            values.setdefault(key, []).append(value)
    summary: dict[str, Any] = {}
    for key in sorted(values):
        series = values[key]
        summary[key] = {
            "n": len(series),
            "mean": sum(series) / len(series),
            "min": min(series),
            "max": max(series),
            "p50": _percentile(series, 0.50),
            "p95": _percentile(series, 0.95),
        }
    return {
        "schema": SCHEMA,
        "source_schema": (records[0].get("schema") if records else None),
        "run": header,
        "warmup": warmup,
        "frames_total": len(records),
        "frames_included": len(included),
        "first_frame": included[0]["frame"] if included else None,
        "last_frame": included[-1]["frame"] if included else None,
        "metrics": summary,
    }


def load_summary(path: Path) -> dict[str, Any]:
    return json.loads(path.read_text(encoding="utf-8"))


def compare(baseline: dict[str, Any], candidate: dict[str, Any]) -> list[dict[str, Any]]:
    """比较两份 summary 中共同字段的 mean/p50/p95 及相对变化。"""
    base_metrics = baseline.get("metrics", {})
    cand_metrics = candidate.get("metrics", {})
    rows: list[dict[str, Any]] = []
    order = [k for k in DEFAULT_FIELDS if k in base_metrics and k in cand_metrics]
    rest = sorted(set(base_metrics) & set(cand_metrics) - set(order))
    for key in order + rest:
        base = base_metrics[key]
        cand = cand_metrics[key]

        def delta(field: str) -> float | None:
            before = base.get(field)
            after = cand.get(field)
            if before is None or after is None:
                return None
            if before == 0:
                return 0.0 if after == 0 else None
            return (after - before) / abs(before) * 100.0

        rows.append({
            "metric": key,
            "base_mean": base.get("mean"),
            "cand_mean": cand.get("mean"),
            "mean_delta_pct": delta("mean"),
            "base_p50": base.get("p50"),
            "cand_p50": cand.get("p50"),
            "base_p95": base.get("p95"),
            "cand_p95": cand.get("p95"),
            "p95_delta_pct": delta("p95"),
        })
    return rows


def format_table(rows: list[dict[str, Any]]) -> str:
    lines = [
        "| metric | base mean | cand mean | Δ% | base p50 | cand p50 | base p95 | cand p95 | p95 Δ% |",
        "|---|---|---|---|---|---|---|---|---|",
    ]
    for row in rows:
        def num(value: Any) -> str:
            return "—" if value is None else f"{value:.3f}"

        def pct(value: Any) -> str:
            return "—" if value is None else f"{value:+.1f}%"

        lines.append("| " + " | ".join([
            row["metric"], num(row["base_mean"]), num(row["cand_mean"]),
            pct(row["mean_delta_pct"]), num(row["base_p50"]),
            num(row["cand_p50"]), num(row["base_p95"]),
            num(row["cand_p95"]), pct(row["p95_delta_pct"]),
        ]) + " |")
    return "\n".join(lines)


def built_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    summarize = sub.add_parser("summarize", help="从日志汇总并保存基线 JSON")
    summarize.add_argument("log", type=Path)
    summarize.add_argument("--warmup", type=int, default=0,
                           help="排除 frame <= warmup 的帧（默认 0）")
    summarize.add_argument("--out", type=Path, default=None,
                           help="基线 JSON 输出路径（缺省打印到 stdout）")
    compare_cmd = sub.add_parser("compare", help="比较两份基线 JSON")
    compare_cmd.add_argument("baseline", type=Path)
    compare_cmd.add_argument("candidate", type=Path)
    compare_cmd.add_argument("--markdown-out", type=Path, default=None)
    compare_cmd.add_argument("--json-out", type=Path, default=None)
    return parser


def main(argv: list[str] | None = None) -> int:
    ensure_utf8_console()
    parser = built_parser()
    args = parser.parse_args(argv)
    if args.command == "summarize":
        try:
            lines = args.log.read_text(encoding="utf-8",
                                       errors="replace").splitlines()
        except OSError as error:
            print(f"error: 读不了日志 {args.log}：{error}", file=sys.stderr)
            return 1
        header, records = parse_lines(lines)
        if not records:
            print(f"error: {args.log} 没有 [render-metrics] 帧", file=sys.stderr)
            return 1
        summary = analyze(records, header, args.warmup)
        text = json.dumps(summary, ensure_ascii=False, indent=2)
        if args.out:
            args.out.parent.mkdir(parents=True, exist_ok=True)
            args.out.write_text(text + "\n", encoding="utf-8")
            print(f"wrote {args.out}: {summary['frames_included']} frame(s) "
                  f"after warmup {args.warmup}")
        else:
            print(text)
        return 0
    baseline = load_summary(args.baseline)
    candidate = load_summary(args.candidate)
    rows = compare(baseline, candidate)
    if not rows:
        print("error: 两份基线没有共同指标", file=sys.stderr)
        return 1
    table = format_table(rows)
    print(table)
    if args.markdown_out:
        args.markdown_out.parent.mkdir(parents=True, exist_ok=True)
        args.markdown_out.write_text(table + "\n", encoding="utf-8")
    if args.json_out:
        args.json_out.parent.mkdir(parents=True, exist_ok=True)
        args.json_out.write_text(
            json.dumps({"baseline": baseline.get("run"),
                        "candidate": candidate.get("run"),
                        "rows": rows}, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
