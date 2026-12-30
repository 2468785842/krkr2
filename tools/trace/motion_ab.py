#!/usr/bin/env python3
"""MotionPlayer 最终层跳过的独立进程 A/A、A/B 与无诊断计时。"""
import argparse
import hashlib
import json
import math
import os
import platform
import re
import statistics
import subprocess
import sys
import time
from collections import Counter
from itertools import zip_longest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SMOKE = ROOT / "tests/smoke"
sys.path[:0] = [str(SMOKE / name) for name in ("core", "repros")]
from krkr2_headless import HeadlessClient, HeadlessError  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402
from motion_sla_baseline import DEFAULT_PSB, FIXTURE, write_scene  # noqa: E402
from private_copy import is_private_copy, link_tree  # noqa: E402
from run_steps import check_archives, load_json, sha256  # noqa: E402

MODE = "KRKR2_MOTION_SKIP_EVAL"
STATE = "KRKR2_MOTION_CHILD_STATE"
POSE = 'setPose("all_parts", "全体構造")'
HANDLER = "System.addContinuousHandler(drawAccurate)"
EMOTE_TIMES = ["emote_logic_us", "emote_prepass_us", "emote_final_us", "emote_finish_us"]
VISUAL_COUNTS = ["visual_samples", "visual_holds", "visual_mesh_reuses"]


def environment(mode, state):
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("KRKR2_MOTION_", "KRKR2_FRAME_STATS",
                                "KRKR2_GPU_STATS", "KRKR2_RENDER_METRICS"))}
    env[MODE] = "0" if mode == "full" else "1"
    env["SDL_GPU_DRIVER"] = "vulkan"
    if state:
        env.update({STATE: str(state), "KRKR2_FRAME_STATS": "1", "KRKR2_MOTION_VERIFY": "1"})
    return env


def first_field(a, b, path="$"):
    if type(a) is not type(b):
        return path
    if isinstance(a, dict):
        for key in dict.fromkeys([*a, *b]):
            field = f"{path}.{key}"
            if key not in a or key not in b:
                return field
            diff = first_field(a[key], b[key], field)
            if diff:
                return diff
    elif isinstance(a, list):
        for i, (x, y) in enumerate(zip(a, b)):
            diff = first_field(x, y, f"{path}[{i}]")
            if diff:
                return diff
        if len(a) != len(b):
            return path + ".length"
    elif a != b:
        return path
    return None


def normalize_motion(line, row, source):
    """只替换本次运行的副本前缀，保留其他字段的原始字节。"""
    motion = row.get("motion", "")
    prefix = (source.parent / "scene").as_posix() + "/"
    if not motion.replace("\\", "/").startswith(prefix):
        return line
    field = b'"motion":"' + json.dumps(motion[:len(prefix)], ensure_ascii=False)[1:-1].encode()
    return line.replace(field, b'"motion":"<SCENE>/', 1)


def compare_states(left, right, start, end):
    """顺序和字节都必须一致。逐行读取，避免长回放常驻内存。"""
    expected = start
    last = -1
    count = events = 0
    path = []
    with left.open("rb") as a, right.open("rb") as b:
        for count, (x, y) in enumerate(zip_longest(a, b), 1):
            if x is None or y is None:
                raise ValueError(f"state line {count}: unequal stream lengths")
            row = json.loads(x)
            frame = row["frame"]
            if frame < last or frame > end or not x.endswith(b"\n"):
                raise ValueError(f"invalid state line {count}, frame={frame}")
            last = frame
            if "dispatch" in row:
                events += 1
                location = "dispatch"
            else:
                depth = row["depth"]
                if depth < 0 or depth > len(path):
                    raise ValueError(f"invalid depth at line {count}")
                path[depth:] = [str(row["player"])]
                location = "path=" + "/".join(path)
                if depth == 0 and ("bounds" not in row or
                                   len(row["geometry"]) != len(row["nodes"])):
                    raise ValueError(f"missing extended state at line {count}")
            if frame >= start and row.get("depth") == 0 and frame >= expected:
                if frame != expected:
                    raise ValueError(f"missing root state frame={expected}")
                expected += 1
            if x != y:
                other = json.loads(y)
                x = normalize_motion(x, row, left)
                y = normalize_motion(y, other, right)
                if x == y:
                    continue
                row, other = json.loads(x), json.loads(y)
                field = first_field(row, other) or "raw bytes"
                raise ValueError(f"state line {count} frame={frame} "
                                 f"player={row['player']} {location} {field}")
    if expected <= end:
        raise ValueError(f"missing root state frame={expected}")
    return {"records": count, "dispatches": events}


def counters(log, mode, start, end):
    totals = dict.fromkeys(("skip_candidates", "skip_layer_hits", "eval_final",
                            "plan_hits", "skip_miss_no_final"), 0)
    expected = start
    with log.open(encoding="utf-8") as stream:
        for line in stream:
            if "[motion-stats]" not in line:
                continue
            fields = dict(re.findall(r"(\w+)=(\d+)", line))
            frame = int(fields["frame"])
            if frame < start:
                continue
            if frame != expected or frame > end:
                raise ValueError(f"unexpected stats frame={frame}, expected={expected}")
            expected += 1
            for key in totals:
                totals[key] += int(fields[key])
    if expected != end + 1 or not (totals["eval_final"] + totals["skip_layer_hits"]):
        raise ValueError(f"missing motion stats or final evaluation ({mode})")
    if bool(totals["skip_candidates"]) != (mode == "incremental"):
        raise ValueError(f"engine did not exercise {mode} switch")
    if mode == "full" and totals["skip_layer_hits"]:
        raise ValueError("full unexpectedly skipped layers")
    return totals


def input_summary(path, start, end, misses):
    """只把同一帧、同一实例、紧邻失效的写入计为直接证据。"""
    phases = Counter()
    reasons = Counter()
    previous = {}
    no_final = 0
    leaf_misses = fingerprint_matches = 0
    saved = {}
    comparable = local_matches = 0
    pending = {}
    synced = synced_full = synced_local = 0
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            event = json.loads(line)
            if event["kind"] == "fingerprint":
                saved[event["player"]] = event
            if not start <= event["frame"] <= end:
                continue
            kind = event["kind"]
            if kind == "no_final":
                no_final += 1
                if event["leaf"]:
                    leaf_misses += 1
                    fingerprint_matches += int(event["matches_last_fingerprint"])
                    last = saved.get(event["player"])
                    if last and event["serial"] == last["serial"]:
                        comparable += 1
                        local_matches += int(event["local"] == last["local"])
                        pending[event["player"]] = (event["frame"], last)
            if kind == "after_sync":
                probe = pending.pop(event["player"], None)
                if (probe and probe[0] == event["frame"]
                        and probe[1]["serial"] == event["serial"]):
                    synced += 1
                    synced_full += int(event["matches_last_fingerprint"])
                    synced_local += int(event["local"] == probe[1]["local"])
            if kind == "invalidate" and event["previous"] == 2:
                phases[event["phase"]] += 1
                if event["input"] != 3:
                    reasons[f"input_{event['input']}"] += 1
                elif (previous.get("kind") in ("binding", "sync")
                      and previous["player"] == event["player"]
                      and previous["frame"] == event["frame"]
                      and previous["seq"] + 1 == event["seq"]):
                    old, new = previous["old"], previous["new"]
                    if old[0] == new[0] and old[1] != new[1]:
                        reasons[f"mode_only_{old[1]}_to_{new[1]}"] += 1
                    else:
                        reasons["value_changed"] += 1
                else:
                    reasons["parameter_unattributed"] += 1
            previous = event
    if no_final != misses:
        raise ValueError(f"trace no_final={no_final}, counters={misses}")
    return {"no_final": no_final, "leaf_misses": leaf_misses,
            "leaf_fingerprint_matches": fingerprint_matches,
            "leaf_local_comparable": comparable, "leaf_local_matches": local_matches,
            "after_sync_comparable": synced, "after_sync_full_matches": synced_full,
            "after_sync_local_matches": synced_local,
            "final_invalidations": phases, "writes": reasons}


def step(client, before, count):
    result = client.step(count)
    if (not result["live"] or result["frames"] != before + count
            or not result["frame"]["valid"]):
        raise ValueError(f"incomplete replay after {before} + {count}")
    return result["frame"]


def warmup(client, actions, end):
    if actions is None:
        client.evaluate(POSE)
        client.evaluate(HANDLER)
        return step(client, 0, end)
    elapsed = 0
    for action in actions:
        if action["action"] == "step":
            count = action["frames"]
            frame = step(client, elapsed, count)
            elapsed += count
            if elapsed == end:
                return frame
        elif action["action"] == "eval":
            client.evaluate(action["script"])
        elif action["action"] not in ("text", "screenshot", "checkpoint"):
            raise ValueError(f"unsupported replay action: {action['action']}")
    raise ValueError(f"profile does not reach warmup boundary {end}")


def frame_costs(log, start, end):
    groups = {
        "frame-stats": ("update_us", "progress_us", "selection_us", "geometry_us",
                        "draw_us", "submit_us", "wait_us"),
        "motion-stats": ("calls_bind", "bind_us", "sla_us", "sla_prepare_us",
                         "sla_commands_us", "sla_items", "sla_item_us", "sla_copies",
                         "sla_copy_us", "sla_mask_us", "sla_update_us",
                         "sla_submit_us", "sla_wait_us"),
    }
    totals = Counter()
    expected = dict.fromkeys(groups, start)
    extra_fields = {}
    optional = {
        "frame-stats": {"frame_total_us", "event_wait_us", "present_us", "present_wait_us",
                        "window_compositions", "window_compose_us", "gpu_draws",
                        "render_passes", "copy_passes", "draw_batch_submits", "readback_bytes"},
        "motion-stats": {*EMOTE_TIMES, *VISUAL_COUNTS,
                         "projection_hits", "projection_misses", "parallel_characters",
                         "parallel_projection_vertices", "retained_items", "retained_commands",
                         "changed_vertices", "group_hits", "group_stores", "group_evictions",
                         "group_bytes", "merged_mesh_cells", "batched_mesh_items",
                         "sla_mesh_items", "sla_mesh_call_us", "sla_direct_grids",
                         "parallel_projection_roots", "parallel_surface_batches",
                         "parallel_surface_nodes", "motion_deferred", "motion_materialized",
                         "motion_batch_layers", "motion_batches",
                         "motion_gpu_submits", "motion_gpu_submit_us",
                         "motion_gpu_waits", "motion_gpu_wait_us", "motion_tween_reads",
                         "motion_channel_reads", "motion_state_reads", "motion_readback_bytes"},
    }
    with log.open(encoding="utf-8") as stream:
        for line in stream:
            match = re.match(r"\[(frame-stats|motion-stats)\] frame=(\d+) ", line)
            if not match:
                continue
            group, frame = match[1], int(match[2])
            if frame < start:
                continue
            if frame != expected[group] or frame > end:
                raise ValueError(f"{group}: unexpected frame {frame}")
            expected[group] += 1
            fields = dict(re.findall(r"(\w+)=(\d+(?:\.\d+)?)", line))
            # Accept older reference builds, but never count a missing
            # sample as zero midway through the measured interval.
            keys = tuple(sorted(k for k in fields if k in optional[group] or
                                (group == "motion-stats" and
                                 k.startswith(("force_reload", "reload_")))))
            if group not in extra_fields:
                extra_fields[group] = keys
                groups[group] += keys
            elif keys != extra_fields[group]:
                raise ValueError(f"inconsistent {group.split('-')[0]} fields at frame {frame}")
            for key in groups[group]:
                totals[key] += float(fields[key])
    if any(n != end + 1 for n in expected.values()) or not totals["calls_bind"]:
        raise ValueError("incomplete frame costs or no parameter bindings")
    return {key: round(value / (end - start + 1), 3) for key, value in totals.items()}


def replay(args, actions, name, mode, diagnostics, *, costs=False):
    folder = args.output_dir / name
    folder.mkdir()
    game = folder / "scene"
    if actions is None:
        write_scene(game, DEFAULT_PSB)
    else:
        link_tree(args.game_root, game, skip_top=("savedata",))
    log = folder / "engine.log"
    state = folder / "state.jsonl" if diagnostics else None
    window = args.track == "window"
    start, end = args.warmup + 1, args.end
    engine = args.reference_engine if mode == "reference" else args.engine
    switch_mode = "full" if mode == "full" else "incremental"
    env = environment(switch_mode, state)
    if costs:
        env["KRKR2_FRAME_STATS"] = "1"
    if diagnostics and args.trace_inputs and mode == "incremental":
        env["KRKR2_MOTION_TRACE"] = str(folder / "inputs.jsonl")
    client = HeadlessClient(engine, game, seed=0, windowed=window,
                            stderr_path=log, env=env)
    shots = {}
    samples = []
    try:
        frame = warmup(client, actions, start - 1)
        for n in (start - 1, end):
            # Avoid a GPU readback between warmup and the timed batch.
            if not diagnostics and n != end:
                shots[str(n)] = [frame["width"], frame["height"], frame["hash"]]
                continue
            if n == end:
                before = time.perf_counter_ns()
                if args.per_frame and not diagnostics and not costs:
                    for index in range(start, end + 1):
                        tick = time.perf_counter_ns()
                        frame = step(client, index - 1, 1)
                        samples.append((time.perf_counter_ns() - tick) / 1e6)
                else:
                    frame = step(client, start - 1, end - start + 1)
                elapsed = (time.perf_counter_ns() - before) / 1e6
            shot = folder / f"{n}.bmp"
            client.screenshot(shot, target="frame" if window else "window")
            with shot.open("rb") as image:
                magic = image.read(2)
            if shot.stat().st_size <= 54 or magic != b"BM":
                raise ValueError(f"invalid capture {shot}")
            shots[str(n)] = [frame["width"], frame["height"], frame["hash"], sha256(shot)]
        client.quit()
    finally:
        code, _ = client.close()
    if code:
        raise ValueError(f"engine exit {code}: {log}")
    with log.open(encoding="utf-8") as stream:
        if not any("driver=vulkan" in line.lower() for line in stream):
            raise ValueError(f"Vulkan not confirmed: {log}")
    result = {"name": name, "mode": mode, "shots": shots}
    if costs:
        result["mean_per_frame"] = frame_costs(log, start, end)
    elif diagnostics:
        result["counters"] = counters(log, switch_mode, start, end)
        if "KRKR2_MOTION_TRACE" in env:
            result["inputs"] = input_summary(folder / "inputs.jsonl", start, end,
                                             result["counters"]["skip_miss_no_final"])
        result["state_sha256"] = sha256(state)
    else:
        result["batch_ms"] = elapsed
        if samples:
            result["rpc_frame_ms"] = samples
            result["median_ms"] = statistics.median(samples)
            result["p95_ms"] = sorted(samples)[math.ceil(len(samples) * 0.95) - 1]
    return result


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT)


def execute(args, report):
    actions = None
    if args.game_root:
        profile = SMOKE / "games" / args.profile
        if profile.resolve().parent != (SMOKE / "games").resolve():
            raise ValueError("invalid profile")
        if not is_private_copy(args.game_root):
            raise ValueError("--game-root must be a run_game.py private copy")
        if args.output_dir.is_relative_to(args.game_root):
            raise ValueError("output cannot be inside the replay source")
        manifest = load_json(profile / "manifest.json")
        archives, ok = check_archives(args.game_root, manifest)
        if not ok or not archives:
            raise ValueError("missing or mismatched archives")
        report["archives"] = archives
        steps = profile / "steps.json"
        actions = load_json(steps)["steps"]
        report["steps_sha256"] = sha256(steps)
    else:
        report["fixture"] = {"psb": sha256(DEFAULT_PSB),
                             "startup": sha256(FIXTURE / "startup.tjs"),
                             "pose": POSE, "handler": HANDLER}
    baseline = None
    reference = "reference" if args.reference_engine else "full"
    for name, mode in ((reference, reference), ("repeat", reference),
                       ("incremental", "incremental")):
        run = replay(args, actions, name, mode, True)
        report["runs"].append(run)
        if baseline is None:
            baseline = run
            continue
        run.update(compare_states(args.output_dir / reference / "state.jsonl",
                                  args.output_dir / name / "state.jsonl",
                                  args.warmup + 1, args.end))
        if run["shots"] != baseline["shots"]:
            raise ValueError(f"{name}: frame or BMP mismatch "
                             + first_field(baseline["shots"], run["shots"]))
    report["skip_exercised"] = bool(run["counters"]["skip_layer_hits"])
    if args.require_hits and not report["skip_exercised"]:
        raise ValueError("incremental path had no skip hits")
    samples = {reference: [], "incremental": []}
    if args.costs:
        for mode in samples:
            run = replay(args, actions, f"costs-{mode}", mode, False, costs=True)
            report["runs"].append(run)
            if any(values != baseline["shots"][n][:len(values)]
                   for n, values in run["shots"].items()):
                raise ValueError(f"{mode} costs: capture mismatch")
    for i in range(args.pairs):
        modes = list(samples)
        if i % 2:
            modes.reverse()
        for mode in modes:
            run = replay(args, actions, f"pair-{i+1}-{mode}", mode, False)
            report["runs"].append(run)
            if any(values != baseline["shots"][n][:len(values)]
                   for n, values in run["shots"].items()):
                raise ValueError(f"{run['name']}: clean replay capture mismatch")
            samples[mode].append(run["batch_ms"])
    if args.pairs:
        report["median_batch_ms"] = {k: statistics.median(v) for k, v in samples.items()}


WINDOW_TIMES = """frame_total_us event_wait_us present_wait_us update_us present_us
progress_us selection_us geometry_us draw_us sla_prepare_us sla_mesh_call_us
sla_mask_us window_compose_us motion_gpu_submit_us motion_gpu_wait_us
readback_wait_us submit_us""".split() + EMOTE_TIMES
WINDOW_COUNTS = """nodes grids sla_mesh_items sla_direct_grids window_compositions
gpu_draws render_passes copy_passes submits draw_batch_submits
motion_gpu_submits motion_gpu_waits motion_tween_reads motion_channel_reads
motion_state_reads motion_readback_bytes readback_bytes
motion_deferred motion_materialized motion_batch_layers motion_batches
parallel_projection_roots parallel_surface_batches parallel_surface_nodes""".split() + VISUAL_COUNTS


def summarize_window(argv):
    p = argparse.ArgumentParser(prog="motion_ab.py window-log",
                                description="按帧号汇总普通窗口的 KRKR2_FRAME_STATS 日志")
    p.add_argument("log", type=Path, help="同一次运行的 stderr 文本")
    p.add_argument("--start", type=int, help="开始帧号，含该帧")
    p.add_argument("--end", type=int, help="结束帧号，含该帧")
    p.add_argument("--last", type=int, help="只取所选范围内最后 N 帧")
    a = p.parse_args(argv)
    if a.last is not None and a.last < 1:
        p.error("--last 必须大于零")
    if a.start is not None and a.end is not None and a.start > a.end:
        p.error("--start 不能大于 --end")
    rows = {}
    if not a.log.is_file():
        p.error(f"找不到日志 {a.log}")
    with a.log.open("rb") as stream:
        encoding = "utf-16" if stream.read(2) in (b"\xff\xfe", b"\xfe\xff") else "utf-8-sig"
    with a.log.open(encoding=encoding, errors="replace") as stream:
        for line in stream:
            match = re.search(r"\[(frame|motion)-stats\]\s+frame=(\d+)\s+", line)
            if not match:
                continue
            section, number = match[1], int(match[2])
            if (a.start is not None and number < a.start) or (a.end is not None and number > a.end):
                continue
            parts = rows.setdefault(number, {})
            if section in parts:
                p.error(f"帧 {number} 有重复的 {section}-stats，请只输入一个进程的日志")
            parts[section] = {k: float(v) for k, v in re.findall(
                r"(\w+)=(\d+(?:\.\d+)?)", line[match.end():]) if k in WINDOW_TIMES or k in WINDOW_COUNTS}
    frames = [i for i in sorted(rows) if "frame" in rows[i]]
    if a.last:
        frames = frames[-a.last:]
    if not frames:
        p.error("选定区间没有 frame-stats，请确认日志和帧号")
    data = [dict(rows[i]["frame"], **rows[i].get("motion", {})) for i in frames]
    print(f"帧号 {frames[0]} 至 {frames[-1]}，共 {len(data)} 帧，区间内缺帧 {frames[-1]-frames[0]+1-len(data)}")
    print("时间单位为毫秒，计时区间可嵌套。字节和次数均按帧统计。缺失字段不补零。")
    print(f"{'metric':28} {'n':>7} {'mean':>12} {'p50':>12} {'p95':>12} {'max':>12}")
    for key in WINDOW_TIMES + WINDOW_COUNTS:
        values = sorted(row[key] for row in data if key in row)
        if not values:
            continue
        if key in WINDOW_TIMES:
            values = [x / 1000 for x in values]
            key = key[:-3] + "_ms"
        n = len(values)
        print(f"{key:28} {n:7d} {statistics.mean(values):12.3f} {statistics.median(values):12.3f}"
              f" {values[math.ceil(.95*n)-1]:12.3f} {values[-1]:12.3f}")
    batched = [row for row in data if "motion_batches" in row and "motion_batch_layers" in row]
    batches = sum(row["motion_batches"] for row in batched)
    if batches:
        print(f"平均每批合成 {sum(row['motion_batch_layers'] for row in batched)/batches:.2f} 笔")
    total = [row["frame_total_us"] for row in data if "frame_total_us" in row]
    if total:
        for rate in (30, 60):
            print(f"落在 {rate} UPS 单帧预算内的样本 {sum(t <= 1e6/rate for t in total)} / {len(total)}")
        print("预算按 frame_total_us 估算。实际 UPS 以普通窗口的 [frame-rates] 采样为准。")


def main():
    ensure_utf8_console()
    if sys.argv[1:2] == ["window-log"]:
        return summarize_window(sys.argv[2:])
    p = argparse.ArgumentParser(description=__doc__,
                                epilog="汇总普通窗口日志请用 motion_ab.py window-log --help")
    p.add_argument("--engine", type=Path, required=True)
    p.add_argument("--reference-engine", type=Path, help="比较两个构建，两侧均开启最终层跳过")
    p.add_argument("--output-dir", type=Path, required=True)
    p.add_argument("--track", choices=("headless", "window"), default="headless")
    p.add_argument("--game-root", type=Path, help="run_game.py 生成的副本，缺省使用公开夹具")
    p.add_argument("--profile", help="与 --game-root 配套的固定步进场景 ID")
    p.add_argument("--pairs", type=int, default=0, help="另跑无诊断的交替计时对数")
    p.add_argument("--require-hits", action="store_true")
    p.add_argument("--trace-inputs", action="store_true", help="记录增量诊断轮的参数与失效顺序")
    p.add_argument("--costs", action="store_true", help="独立统计强制重载、参数绑定与分层绘制耗时，不转储状态")
    p.add_argument("--per-frame", action="store_true", help="逐帧计时，包含 RPC 往返开销")
    args = p.parse_args()
    if args.per_frame and not args.pairs:
        p.error("--per-frame requires --pairs")
    if bool(args.game_root) != bool(args.profile) or args.pairs < 0:
        p.error("provide both --game-root and --profile, or neither; pairs >= 0")
    args.output_dir = args.output_dir.resolve()
    args.engine = args.engine.resolve(strict=True)
    if args.reference_engine:
        args.reference_engine = args.reference_engine.resolve(strict=True)
    if args.game_root:
        args.game_root = args.game_root.resolve(strict=True)
        args.warmup, args.end = (720, 900) if args.track == "window" else (840, 1740)
    else:
        args.warmup, args.end = 20, 200 if args.reference_engine else 80
    args.output_dir.mkdir(parents=True, exist_ok=False)
    report = {"engine_sha256": sha256(args.engine), "platform": platform.platform(),
              "runner_sha256": sha256(Path(__file__)), "per_frame": args.per_frame,
              "source_commit": git("rev-parse", "HEAD").decode().strip(),
              "tracked_diff_sha256": hashlib.sha256(git("diff", "--binary", "HEAD")).hexdigest(),
              "seed": 0, "track": args.track, "switch": MODE, "runs": [],
              "frames": [args.warmup + 1, args.end], "passed": False}
    if args.reference_engine:
        report["reference_sha256"] = sha256(args.reference_engine)
    try:
        execute(args, report)
        report["passed"] = True
    except (OSError, ValueError, KeyError, HeadlessError) as exc:
        report["error"] = str(exc)
    finally:
        path = args.output_dir / "report.json"
        path.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n",
                        encoding="utf-8")
        print(path)
    if not report["passed"]:
        print(report["error"], file=sys.stderr)
        return 1
    print("A/A and A/B matched; skip hits:", report["skip_exercised"])
    return 0


if __name__ == "__main__":
    sys.exit(main())
