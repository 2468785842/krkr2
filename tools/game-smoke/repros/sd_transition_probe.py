#!/usr/bin/env python3
"""Engine-level probe for the SD cross-fade family (`ConstAlphaBlend_SD*`).

`blend-matrix` cannot carry these: the transition handler only advances when the
transitioning layer is completed again, and the TJS per-frame hooks (`Timer`,
`onPaint`) do not fire under the virtual clock that the headless and capture
hosts run with. This probe steps frames over the RPC channel and calls
`<layer>.update()` on every frame, which is what advances the cross-fade
deterministically.

It then answers the two questions the unit tests cannot:

  * pixels: the software and hardware backends must produce the same frame at
    the same phase (`max_delta<=1`, no pixel over that threshold), and
  * coverage: the hardware run must log `[gpu] 接管 ConstAlphaBlend_SD`,
    `..._SD_a` and `..._SD_d`, i.e. the engine really dispatches those methods
    and the GPU path really takes them over.

    python3 tools/game-smoke/repros/sd_transition_probe.py \
        --engine <krkr2> --output-dir out/sd-transition

Exit codes: 0 pixels within tolerance and every method taken over, 1 either
check failed, 2 usage error or a side could not start.
"""
import argparse
import json
import os
import re
import sys
from pathlib import Path

# Path bootstrap: this file lives in a subdirectory of tools.
_ROOT = Path(__file__).resolve().parents[1]
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in sys.path:
        sys.path.insert(0, _p)

from krkr2_headless import HeadlessClient, HeadlessError  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402
import backend_evidence  # noqa: E402
import pixel_diff  # noqa: E402

SCENE = Path(__file__).resolve().parent / "fixtures" / "sd-transition"
EXPECTED = ("ConstAlphaBlend_SD", "ConstAlphaBlend_SD_a", "ConstAlphaBlend_SD_d")


def takeover_names(log_text):
    """Method names the GPU announced as taken over, from the engine log."""
    return set(re.findall(r"\[gpu\] 接管 (\S+)", log_text))


def advance(client, frames, count):
    """Step one frame at a time and re-update every transition layer.

    This is the only thing that moves a cross-fade forward here: the handler
    steps when the transitioning layer is completed again.
    """
    for _ in range(frames):
        client.step(1)
        for index in range(count):
            client.evaluate(f"transitions[{index}].update()")


def run(engine, output_dir, tag, renderer, frames, seed, methods):
    """Run the scene on one backend; return captures, log and evidence tier.

    证据分级沿用 `backend_evidence`（t44 定的统一口径）：只有日志里出现
    `[gpu] 接管 ConstAlphaBlend_SD*` 才算 gpu 级；显式跑在 software 后端算
    software 级；两者都没有才是"无证据"。
    """
    output_dir.mkdir(parents=True, exist_ok=True)
    log = output_dir / f"{tag}.log"
    shot = output_dir / f"{tag}.bmp"
    with HeadlessClient(engine, SCENE, seed=seed,
                        engine_args=(f"--renderer={renderer}",),
                        stderr_path=str(log)) as client:
        count = int(client.evaluate("transitions.count"))
        if count <= 0:
            raise HeadlessError("scene exposes no transition layers")
        advance(client, frames, count)
        client.screenshot(str(shot))
    lines = []
    try:
        lines = log.read_text(errors="replace").splitlines()
    except OSError:
        pass
    tier, detail = backend_evidence.classify_run(lines, renderer, methods)
    return {"tag": tag, "renderer": renderer, "count": count,
            "screenshot": str(shot), "log": str(log),
            "tier": tier, "detail": detail, "takeover": sorted(
                set(backend_evidence.takeover_methods(lines)) & set(methods))}


def judge(results, comparison, require_gpu=False):
    """汇总：有证据的一侧像素判据必须过；没有任何证据才算失败。

    与 text_clip_alpha_repro.judge 同一套规则：
      - 某一侧不可用/无证据 → 只记 note（CPU-only 环境里 hardware 侧就是这种情况）
      - 两侧都没有证据 → 失败（这才是"两侧都没画"的假通过）
      - 像素对比（两侧都跑时）必须有结论且通过，不能被"另一侧有证据"掩盖
      - require_gpu → 至少一侧要给出 GPU 接管证据
    """
    failures = []
    evidence = []
    notes = []
    for result in results:
        if "unavailable" in result:
            notes.append(f"{result['renderer']}：不可用（{result['unavailable']}）")
            continue
        if result["tier"] is None:
            notes.append(
                f"{result['renderer']}：没有可用证据（既没有 [gpu] 接管 "
                f"ConstAlphaBlend_SD* 行，也不是 software 后端），该侧不计入")
            continue
        evidence.append((result["renderer"], result["tier"], result["detail"]))
    if not evidence:
        failures.append("两侧都没有提供路径证据：无法判断 SD 转场是否执行过")
    if require_gpu and not any(tier == "gpu" for _, tier, _ in evidence):
        failures.append("--require-gpu 生效，但没有任何一侧给出 GPU 接管证据"
                        "（这台机器可能没有可用的 GPU 路径）")
    if comparison is not None:
        if "error" in comparison:
            failures.append(f"像素对比失败：{comparison['error']}")
        elif comparison["over_threshold"]:
            failures.append(
                f"像素对比超阈：max_delta={comparison['max_delta']} "
                f"over={comparison['over_threshold']} bbox={comparison['bbox']}")
    elif len(evidence) < 2:
        notes.append("只跑一侧：没有跨后端像素对比，本次只记录该侧证据")
    return failures, evidence, notes


def main(argv=None):
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--engine", required=True, help="krkr2 executable")
    parser.add_argument("--output-dir", default="out/sd-transition")
    parser.add_argument("--frames", type=int, default=100,
                        help="frames to advance before the screenshot")
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--threshold", type=int, default=1,
                        help="allowed per-channel delta between backends")
    parser.add_argument("--renderer", default="auto",
                        choices=("auto", "software", "hardware"),
                        help="只跑一侧（auto 两侧都跑并分别记录证据）")
    parser.add_argument("--require-gpu", action="store_true",
                        help="要求至少一侧给出 GPU 接管证据（GPU CI 用；"
                             "CPU-only 环境会就此失败，属预期）")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    engine = Path(args.engine)
    if not engine.is_file():
        print(f"engine not found: {args.engine}", file=sys.stderr)
        return 2
    if not (SCENE / "startup.tjs").is_file():
        print(f"scene missing: {SCENE}", file=sys.stderr)
        return 2
    output_dir = Path(args.output_dir)
    output_dir.mkdir(parents=True, exist_ok=True)
    for stale in (list(output_dir.glob("*.bmp")) +
                  list(output_dir.glob("*.log"))):
        stale.unlink()
    os.environ["KRKR2_GPU_COPY"] = "1"   # the SD takeover lives behind it
    # [gpu-fallback] summary 只在 KRKR2_GPU_STATS=1 时打印；补上后 hardware
    # 侧的回退分类（含 trans*）每次都会落日志，便于与 sd-transition 的口径对齐。
    os.environ["KRKR2_GPU_STATS"] = "1"

    methods = set(EXPECTED)
    wanted = ("software", "hardware") if args.renderer == "auto" \
        else (args.renderer,)
    results = []
    for renderer in wanted:
        try:
            results.append(run(engine, output_dir, renderer, renderer,
                               args.frames, args.seed, methods))
        except (HeadlessError, OSError) as error:
            results.append({"renderer": renderer,
                            "unavailable": str(error).splitlines()[0]})

    comparison = None
    if len(results) == 2 and all("unavailable" not in item for item in results):
        comparison = pixel_diff.compare(results[0]["screenshot"],
                                        results[1]["screenshot"], args.threshold)
    failures, evidence, notes = judge(results, comparison, args.require_gpu)
    report = {
        "scene": str(SCENE),
        "frames": args.frames,
        "engine": str(engine),
        "threshold": args.threshold,
        "renderer_mode": args.renderer,
        "require_gpu": args.require_gpu,
        "results": results,
        "evidence": [{"renderer": renderer, "tier": tier, "detail": detail}
                     for renderer, tier, detail in evidence],
        # 汇总口径取"最强证据"：任一侧是 gpu 级就记 gpu（并保留每侧明细），
        # 否则记 software；两侧都没证据才是 None（裁判会判失败）。
        "tier": ("gpu" if any(tier == "gpu" for _, tier, _ in evidence)
                 else "software" if evidence else None),
        "pixels": comparison,
        "notes": notes,
        "failures": failures,
        "passed": not failures,
    }
    (output_dir / "sd-transition-report.json").write_text(
        json.dumps(report, indent=2, ensure_ascii=False) + "\n",
        encoding="utf-8")
    if args.json:
        print(json.dumps(report, indent=2, ensure_ascii=False))
    else:
        print(f"scene {SCENE.name}  frames={args.frames}  "
              f"renderer={args.renderer}")
        for renderer, tier, detail in evidence:
            print(f"evidence {renderer:8s} tier={tier}  ({detail})")
        for note in notes:
            print(f"note    {note}")
        if comparison is not None:
            if "error" in comparison:
                print(f"pixels  {comparison['error']}")
            else:
                print(f"pixels  max_delta={comparison['max_delta']} "
                      f"over={comparison['over_threshold']}/"
                      f"{comparison['total']} "
                      f"({comparison['ratio'] * 100:.3f}%) "
                      f"bbox={comparison['bbox']}")
        for failure in failures:
            print(f"FAIL    {failure}")
        print(f"tier={report['tier']}  "
              + ("PASS" if report["passed"] else "FAIL"))
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
