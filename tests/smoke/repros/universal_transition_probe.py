#!/usr/bin/env python3
"""Engine-level probe for the universal transition (`UnivTransBlend*`).

`sd_transition_probe.py` covers the cross-fade family (`ConstAlphaBlend_SD*`,
dispatched by `tTVPCrossFadeTransHandler`). The universal transition is a
different handler: `tTVPUniversalTransHandler` (transition name "universal",
TransIntf.cpp:719/782) blends through `UnivTransBlend` / `_d` / `_a` and needs a
`rule` image plus a `vague` option. It picks the variant from the destination
layer type and the path from `vague` (TransIntf.cpp:880: >= 512 lerp, else the
switch threshold path).

A static scene cannot advance the phase: the handler steps when the
transitioning layer is completed again, and the TJS per-frame hooks do not fire
under the virtual clock of the headless/capture hosts. This probe therefore
steps frames over the RPC channel and calls `<layer>.update()` on every frame,
like the SD probe.

It answers what the unit tests cannot:
  * pixels: independent GPU runs must match byte for byte
    (max_delta=0) in both the engine frame (reference group) and the presented
    window (window group);
  * coverage: the hardware log must announce `[gpu] 接管 UnivTransBlend`,
    `..._d` and `..._a`, and the `[gpu-fallback]` summary must not report
    transSwitch / transVariant / transParam;
  * determinism: `--repeat N` re-runs each capture and requires identical frames.

Coverage caveat: at the default frame count the switch and lerp formulas
coincide for this fixture's rule values (they all fall inside the soft band), so
the pixel comparison proves the universal handler ran, the GPU took the method
over and the result is reproducible; it does NOT isolate the switch formula
from the lerp formula. Those formulas stay covered by the sdlgpu unit tests.

    python3 tests/smoke/repros/universal_transition_probe.py \
        --engine <krkr2> --output-dir out/universal-transition

Exit codes: 0 pixels within the gate and evidence present, 1 a gate failed,
2 usage error or a side could not start.
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

# Path bootstrap: this file lives in a subdirectory of tests/smoke.
_ROOT = Path(__file__).resolve().parents[1]
for _sub in ("core", "repros"):
    _p = str(_ROOT / _sub)
    if _p not in sys.path:
        sys.path.insert(0, _p)

from krkr2_headless import HeadlessClient, HeadlessError  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402
import backend_evidence  # noqa: E402
import pixel_diff  # noqa: E402

SCENE = Path(__file__).resolve().parent / "fixtures" / "universal-transition"
EXPECTED = ("UnivTransBlend", "UnivTransBlend_d", "UnivTransBlend_a")
KINDS = ("frame", "window")
FALLBACK_CATEGORIES = ("transSwitch", "transVariant", "transParam")


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def repo_untracked():
    """仓库树里未跟踪文件的集合；git 不可用时返回 None（只告警，不判失败）。"""
    root = _ROOT.parents[1]
    try:
        completed = subprocess.run(
            ["git", "-C", str(root), "status", "--porcelain",
             "--untracked-files=all"],
            capture_output=True, text=True, encoding="utf-8",
            errors="replace", check=True)
    except (OSError, subprocess.CalledProcessError):
        return None
    return {line[3:] for line in completed.stdout.splitlines()
            if line.startswith("?? ")}


def prepare_scene(output_dir, tag):
    """Fresh scene directory per run.

    夹具在运行时写 rule.bmp，但写的是 `System.dataPath`（<project>/savedata/），
    所以产物落在这一份 per-run 副本里，不会回到仓库树。
    """
    scene = output_dir / tag / "scene"
    if scene.exists():
        shutil.rmtree(scene)
    scene.mkdir(parents=True)
    shutil.copy2(SCENE / "startup.tjs", scene / "startup.tjs")
    return scene


def advance(client, frames, count):
    """Step one frame at a time and re-update every transition layer.

    This is the only thing that moves the phase forward here: the handler steps
    when the transitioning layer is completed again.
    """
    for _ in range(frames):
        client.step(1)
        for index in range(count):
            client.evaluate(f"transitions[{index}].update()")


def run(engine, output_dir, tag, renderer, kind, frames, seed, methods):
    scene = prepare_scene(output_dir, tag)
    windowed = kind == "window"
    log = output_dir / f"{tag}.log"
    shot = output_dir / f"{tag}.bmp"
    # t9：GPU 是唯一后端，不再传 --renderer。
    with HeadlessClient(engine, scene, seed=seed,
                        stderr_path=str(log), windowed=windowed) as client:
        count = int(client.evaluate("transitions.count"))
        if count <= 0:
            raise HeadlessError("scene exposes no transition layers")
        advance(client, frames, count)
        client.screenshot(str(shot), target="window" if windowed else "frame")
    lines = log.read_text(encoding="utf-8", errors="replace").splitlines()
    tier, detail = backend_evidence.classify_run(lines, "hardware", methods)
    return {
        "tag": tag,
        "renderer": "hardware",
        "kind": kind,
        "count": count,
        "screenshot": str(shot),
        "log": str(log),
        "tier": tier,
        "detail": detail,
        "takeover": [name for name in backend_evidence.takeover_methods(lines)
                     if name in methods],
        "gpu_lines": sum(1 for line in lines if "[gpu]" in line),
        "fallback": [line.strip() for line in lines
                     if "[gpu-fallback]" in line],
    }


def judge(results, comparisons, determinism, require_gpu, max_delta):
    failures = []
    evidence = []
    seen_renderers = set()
    notes = []
    for result in results:
        if "unavailable" in result:
            failures.append(f"{result['tag']}：不可用（{result['unavailable']}）")
            continue
        if result["tier"] is None:
            failures.append(
                f"{result['tag']}：没有路径证据（既没有 [gpu] 接管 "
                f"UnivTransBlend* 行，也不是 software 后端），该次不计入")
            continue
        if result["renderer"] not in seen_renderers:
            seen_renderers.add(result["renderer"])
            evidence.append(
                (result["renderer"], result["tier"], result["detail"]))
        for line in result["fallback"]:
            for category in FALLBACK_CATEGORIES:
                if category in line:
                    failures.append(
                        f"{result['tag']}：[gpu-fallback] 出现 {category}："
                        f"{line}")
        if result["tier"] == "gpu":
            missing = [name for name in EXPECTED
                       if name not in result["takeover"]]
            if missing:
                failures.append(
                    f"{result['tag']}：GPU 接管行缺少 {missing}"
                    f"（实际 {result['takeover']}）")
    if not evidence:
        failures.append("没有可用的路径证据：无法判断转场是否执行过")
    for kind in KINDS:
        if kind not in comparisons:
            failures.append(f"{kind} 缺少独立运行的像素对比")
    if require_gpu and not any(tier == "gpu" for _, tier, _ in evidence):
        failures.append("--require-gpu 生效，但没有任何一侧给出 GPU 接管证据"
                        "（这台机器可能没有可用的 GPU 路径）")
    for kind, comparison in sorted(comparisons.items()):
        if "error" in comparison:
            failures.append(f"{kind} 组像素对比失败：{comparison['error']}")
            continue
        if comparison["max_delta"] > max_delta:
            failures.append(
                f"{kind} 组 max_delta={comparison['max_delta']} > "
                f"{max_delta}（bbox={comparison['bbox']}）")
        if comparison["over_threshold"]:
            failures.append(
                f"{kind} 组超阈：max_delta={comparison['max_delta']} "
                f"over={comparison['over_threshold']}/"
                f"{comparison['total']} bbox={comparison['bbox']}")
    for name, item in sorted(determinism.items()):
        if "error" in item:
            failures.append(f"{name} 重复对比失败：{item['error']}")
        elif not item["byte_equal"]:
            failures.append(
                f"重复运行不一致：{name} max_delta={item['max_delta']} "
                f"over={item['over_threshold']} bbox={item['bbox']}")
    return failures, evidence, notes


def main(argv=None):
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--engine", required=True, help="krkr2 executable")
    parser.add_argument("--output-dir", default="out/universal-transition")
    parser.add_argument("--frames", type=int, default=100,
                        help="frames to advance before the capture")
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--threshold", type=int, default=1,
                        help="per-channel delta that counts as over-threshold")
    parser.add_argument("--max-delta", type=int, default=0,
                        help="maximum allowed per-channel delta (this fixture "
                             "is byte-exact by design)")
    parser.add_argument("--repeat", type=int, default=2,
                        help="runs per kind (minimum two for determinism)")
    parser.add_argument("--require-gpu", action="store_true",
                        help="require at least one side to show GPU takeover "
                             "evidence (GPU CI; CPU-only CI is expected to fail)")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    engine = Path(args.engine)
    if not engine.is_file():
        print(f"engine not found: {args.engine}", file=sys.stderr)
        return 2
    if not (SCENE / "startup.tjs").is_file():
        print(f"scene missing: {SCENE}", file=sys.stderr)
        return 2
    if args.repeat < 1:
        print("--repeat must be >= 1", file=sys.stderr)
        return 2

    output_dir = Path(args.output_dir)
    output_dir.mkdir(parents=True, exist_ok=True)
    for stale in (list(output_dir.glob("*.bmp")) +
                  list(output_dir.glob("*.log"))):
        stale.unlink()

    # The takeover lives behind KRKR2_GPU_COPY; KRKR2_GPU_STATS makes the
    # [gpu-fallback] summary appear so the trans* categories can be checked.
    os.environ["KRKR2_GPU_COPY"] = "1"
    os.environ["KRKR2_GPU_STATS"] = "1"

    methods = set(EXPECTED)
    # GPU 是唯一后端。每种输出独立启动至少两次，所有后续截图与首轮比较。
    untracked_before = repo_untracked()
    results = []
    comparisons = {}
    determinism = {}
    first = {}
    for repeat in range(max(2, args.repeat)):
        for kind in KINDS:
            tag = f"gpu-{kind}-r{repeat + 1}"
            print(f"[run] {tag}", file=sys.stderr, flush=True)
            try:
                result = run(engine, output_dir, tag, "hardware", kind,
                             args.frames, args.seed, methods)
            except (HeadlessError, OSError) as error:
                results.append({"tag": tag, "renderer": "hardware",
                                "kind": kind, "unavailable": str(error)})
                continue
            results.append(result)
            if repeat == 0:
                first[kind] = result["screenshot"]
            elif kind in first:
                item = pixel_diff.compare(first[kind], result["screenshot"],
                                          args.threshold)
                if repeat == 1:
                    comparisons[kind] = item
                determinism[tag] = dict(item, byte_equal=(
                    "error" not in item and item["max_delta"] == 0))

    failures, evidence, notes = judge(results, comparisons, determinism,
                                      args.require_gpu, args.max_delta)

    # 夹具产物卫生：跑完必须没有新的未跟踪文件落进仓库树。逐轮复制到 out/ 下的
    # per-run 目录 + 夹具写 System.dataPath 是两道防线，这里做第三道断言。
    if untracked_before is None:
        notes.append("git 不可用：跳过「仓库树无新增未跟踪文件」断言")
    else:
        added = sorted((repo_untracked() or set()) - untracked_before)
        if added:
            failures.append("仓库树新增未跟踪文件（夹具不该写这里）："
                            + ", ".join(added))
        else:
            notes.append("仓库树无新增未跟踪文件")
    report = {
        "scene": str(SCENE),
        "frames": args.frames,
        "engine": str(engine),
        "engine_sha256": digest(engine),
        "renderer_mode": "hardware-only",
        "require_gpu": args.require_gpu,
        "max_delta_limit": args.max_delta,
        "threshold": args.threshold,
        "results": results,
        "evidence": [{"renderer": renderer, "tier": tier, "detail": detail}
                     for renderer, tier, detail in evidence],
        "tier": ("gpu" if any(tier == "gpu" for _, tier, _ in evidence)
                 else "software" if evidence else None),
        "comparisons": comparisons,
        "determinism": determinism,
        "notes": notes,
        "failures": failures,
        "passed": not failures,
    }
    (output_dir / "universal-transition-report.json").write_text(
        json.dumps(report, indent=2, ensure_ascii=False) + "\n",
        encoding="utf-8")
    if args.json:
        print(json.dumps(report, indent=2, ensure_ascii=False))
    else:
        print(f"scene {SCENE.name}  frames={args.frames}  "
              f"renderer=hardware-only")
        for renderer, tier, detail in evidence:
            print(f"evidence {renderer:8s} tier={tier}  ({detail})")
        for note in notes:
            print(f"note    {note}")
        for kind, comparison in sorted(comparisons.items()):
            if "error" in comparison:
                print(f"{kind:7s} {comparison['error']}")
            else:
                print(f"{kind:7s} max_delta={comparison['max_delta']} "
                      f"over={comparison['over_threshold']}/"
                      f"{comparison['total']} "
                      f"({comparison['ratio'] * 100:.3f}%) "
                      f"bbox={comparison['bbox']}")
        for name, item in sorted(determinism.items()):
            print(f"repeat {name:20s} byte_equal={item['byte_equal']}")
        for failure in failures:
            print(f"FAIL    {failure}")
        print(f"tier={report['tier']}  "
              + ("PASS" if report["passed"] else "FAIL"))
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())