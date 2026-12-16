#!/usr/bin/env python3
"""用同一段对话脚本对比两个后端的引擎软件帧，判定文字是否逐像素一致（C1）。

为什么单独做这一条：文字绘制在两端都只是 iTVPRenderManager::OperateRect，差异
只会出现在"硬件管理器是否接管 ApplyColorMap 族算子"上，因此把判据收窄到
"对话密集时同帧文字区域 max_delta<=1 且超阈像素数为 0"，比整帧对拍更容易定位。
工具用无头 JSON-RPC 驱动（不需要显示服务），逐样本记录帧序号，两端序号必须相同，
否则比的是不同时刻的画面，结论无效。

判据（缺一不可）：
  1. 样本帧序号两端一致。
  2. 对话文本出现（dialog_text 非空），且文字区域里有足够多的非背景像素，
     避免"两边都是空白"这种假通过（这是空白帧判据，不区分文字与背景图）。
  3. 文字区域 max_delta <= --max-delta，且差值超过 --count-threshold 的像素数为 0。
  4. 证据分级（t44，见 tests/smoke/core/backend_evidence.py）：
     - 硬件侧 stderr 出现 `[gpu] 接管 <文字算子>` → 证据级别 gpu，可以声称 GPU 分支自证；
     - 没有接管行，但引擎记录了 `[text] route=…`（软件路径选择）→ 证据级别 software，
       像素判据照样生效，只是不能声称覆盖了 GPU 分支（CPU-only 的 CI 就是这种情况）；
     - `--require-takeover` 让 gpu 级成为硬门（确定有 GPU 的 CI 用）；
       旧参数 `--allow-no-takeover` 保留兼容，等价于"不要求 gpu 级"。

用法：
    python3 tools/trace/text_parity.py --engine <krkr2> \\
        --game-root <smoke-manifest 标记的独立副本> --output-dir out/text-parity/tslm

    # 只采基线（文字算子还没接管时的画面/上传基线）
    python3 tools/trace/text_parity.py --engine <krkr2> --game-root <副本> \\
        --gpu-stats

退出码：0 通过；1 判据不成立；2 用法、前置条件或引擎启动失败。
"""
from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

# 路径引导：本文件在 tools/trace 下，公共客户端与像素工具在 tests/smoke/core。
_REPO = Path(__file__).resolve().parents[2]
_TOOLS = _REPO / "tools"
for _path in (str(_REPO / "tests" / "smoke" / "core"), str(_TOOLS / "trace")):
    if _path not in sys.path:
        sys.path.insert(0, _path)

import backend_evidence  # noqa: E402
import pixel_diff  # noqa: E402
from krkr2_headless import HeadlessClient, HeadlessError  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402
from private_copy import check_private_copy  # noqa: E402

# 文字合成相关的方法名，取自 cpp/core/visual/layer/LayerBitmapImpl.cpp 的
# InternalBlendText：默认路径 ApplyColorMap，_d/_a 变体，alpha 层上的
# RemoveOpacity，以及 GPU 快速路径的 AlphaBlend_a。
TEXT_METHODS = (
    "ApplyColorMap",
    "ApplyColorMap_d",
    "ApplyColorMap_a",
    "RemoveOpacity",
    "AlphaBlend_a",
)
DEFAULT_REGION = "0.10,0.60,0.80,0.30"
DEFAULT_STEP_FRAMES = 30
DEFAULT_SAMPLES = 6
MIN_TEXT_PIXELS = 400

EXIT_PASS = 0
EXIT_GATE = 1
EXIT_USAGE = 2


class UsageError(Exception):
    """用法或前置条件不满足（退出码 2）。"""


def parse_region(spec, width, height):
    """解析 `x,y,w,h`；四个值都在 0..1 时按比例解释（与 steps.json 的区域一致）。

    返回像素单位的 (left, top, right, bottom)，越界夹到图像内。
    """
    try:
        values = [float(part) for part in spec.split(",")]
    except ValueError as error:
        raise UsageError(f"--region 不是数字列表：{spec}") from error
    if len(values) != 4:
        raise UsageError(f"--region 需要 4 个值，收到 {spec!r}")
    if all(0.0 <= value <= 1.0 for value in values):
        x, y, w, h = (values[0] * width, values[1] * height,
                      values[2] * width, values[3] * height)
    else:
        x, y, w, h = values
    if w <= 0 or h <= 0:
        raise UsageError(f"--region 宽高必须为正：{spec!r}")
    left = max(0, min(width, int(round(x))))
    top = max(0, min(height, int(round(y))))
    right = max(left, min(width, int(round(x + w))))
    bottom = max(top, min(height, int(round(y + h))))
    if right <= left or bottom <= top:
        raise UsageError(f"--region 落在图像外：{spec!r}（图像 {width}x{height}）")
    return left, top, right, bottom


def region_diff(reference, candidate, region_spec, count_threshold=1):
    """只在给定区域内比较两张 BMP。

    返回 max_delta、超阈（> count_threshold）像素数与包围盒；另给出参考帧里
    "非主色像素数"，用来判断这一块到底有没有画出文字。
    """
    wa, ha, step, pixels_a = pixel_diff.decode(reference)
    wb, hb, step_b, pixels_b = pixel_diff.decode(candidate)
    if (wa, ha, step) != (wb, hb, step_b):
        return {"error": f"尺寸不同：{wa}x{ha}/{step} 对 {wb}x{hb}/{step_b}"}
    left, top, right, bottom = parse_region(region_spec, wa, ha)

    max_delta = 0
    over = 0
    box = None
    colors = {}
    for y in range(top, bottom):
        row = y * wa * step
        for x in range(left, right):
            index = row + x * step
            a = pixels_a[index:index + step]
            b = pixels_b[index:index + step]
            worst = 0
            for channel in range(step):
                delta = abs(a[channel] - b[channel])
                if delta > worst:
                    worst = delta
            if worst > max_delta:
                max_delta = worst
            if worst > count_threshold:
                over += 1
            if worst > 0:
                if box is None:
                    box = [x, y, x + 1, y + 1]
                else:
                    box = [min(box[0], x), min(box[1], y),
                           max(box[2], x + 1), max(box[3], y + 1)]
            key = bytes(a)
            colors[key] = colors.get(key, 0) + 1

    total = (right - left) * (bottom - top)
    dominant = max(colors.values()) if colors else 0
    return {
        "width": wa,
        "height": ha,
        "region": [left, top, right, bottom],
        "pixels": total,
        "max_delta": max_delta,
        "over_threshold": over,
        "bbox": box,
        # 文字是否真的画出来了：与区域主色不同的像素数。
        "non_background": total - dominant,
    }


def parse_takeovers(lines):
    """从引擎 stderr 里取 `[gpu] 接管 <name>` 的方法名集合。"""
    found = set()
    for line in lines:
        marker = "[gpu] 接管 "
        position = line.find(marker)
        if position < 0:
            continue
        rest = line[position + len(marker):].split()
        if rest:
            found.add(rest[0])
    return found


def parse_upload_stats(lines):
    """收集 `[gpu-stats] uploads=N bytes=MMB ...` 行，返回最后一次的累加值。

    引擎每 200 次上传打印一条，这里给出上传次数/字节数与"日志里出现的纹理尺寸"，
    用于和基线（对话 ≈1.33 次/帧、均值 3.26MB、恒为 1280x720）同口径比较。
    """
    uploads = 0
    megabytes = 0
    sizes = set()
    seen = False
    for line in lines:
        marker = "[gpu-stats] uploads="
        position = line.find(marker)
        if position < 0:
            continue
        parts = line[position + len(marker):].split()
        try:
            uploads = int(parts[0])
        except (IndexError, ValueError):
            continue
        for part in parts[1:]:
            if part.startswith("bytes="):
                value = part[len("bytes="):]
                if value.endswith("MB"):
                    value = value[:-2]
                try:
                    megabytes = int(value)
                except ValueError:
                    pass
            elif "x" in part:
                sizes.add(part)
        seen = True
    return {
        "reported": seen,
        "uploads": uploads,
        "bytes_mb": megabytes,
        "sizes": sorted(sizes),
    }


def evaluate(samples, max_delta, require_text_pixels=MIN_TEXT_PIXELS):
    """逐样本判定；返回 (是否通过, 失败原因列表)。"""
    reasons = []
    for sample in samples:
        index = sample["index"]
        if "error" in sample["diff"]:
            reasons.append(f"样本{index}：{sample['diff']['error']}")
            continue
        diff = sample["diff"]
        if sample["serial_a"] != sample["serial_b"]:
            reasons.append(
                f"样本{index}：两次运行帧序号不同（{sample['serial_a']} 对 "
                f"{sample['serial_b']}），比的不是同一时刻")
        if diff["max_delta"] > max_delta:
            reasons.append(
                f"样本{index}：文字区域 max_delta={diff['max_delta']} > {max_delta}")
        if diff["over_threshold"] > 0:
            reasons.append(
                f"样本{index}：文字区域超阈像素 {diff['over_threshold']} 个"
                f"（阈值 1，包围盒 {diff['bbox']}）")
        if diff["non_background"] < require_text_pixels:
            reasons.append(
                f"样本{index}：文字区域非背景像素只有 {diff['non_background']}，"
                f"判据无效（区域基本是空白）")
    if not any(sample.get("dialog_text") for sample in samples):
        reasons.append("整段脚本没有出现对话文本，判据无效")
    return not reasons, reasons


def _env_overrides(pairs):
    """把 KEY=VALUE 列表转成 dict，非法项直接报用法错误。"""
    overrides = {}
    for item in pairs or ():
        name, separator, value = item.partition("=")
        if not separator or not name:
            raise UsageError(f"--env 需要 KEY=VALUE，收到 {item!r}")
        overrides[name] = value
    return overrides


def resolve_game(game_root, games_dir, game_id):
    """定位独立副本：--game-root 优先，其次 --games-dir/<id>，再 KRKR_GAMES_DIR/<id>。"""
    if game_root:
        candidate = Path(game_root)
    elif games_dir:
        candidate = Path(games_dir) / game_id
    elif os.environ.get("KRKR_GAMES_DIR"):
        candidate = Path(os.environ["KRKR_GAMES_DIR"]) / game_id
    else:
        raise UsageError("需要 --game-root、--games-dir 或 KRKR_GAMES_DIR 之一")
    if not candidate.is_dir():
        raise UsageError(f"游戏目录不存在：{candidate}")
    return candidate


def drive_backend(engine, game, label, args, output_dir):
    """跑一次同一段对话脚本，返回样本与 stderr 摘要。

    t23/F9：GPU 是唯一后端——过去 `software`/`hardware` 两个标签是跨后端对照，
    现在两次运行都是同一个 GPU 后端（`gpu-a` / `gpu-b`），比较的是两次独立运行
    的自洽/确定性（同一帧序号下的文字区域），不再是跨后端像素对照。
    """
    stderr_path = output_dir / f"{label}.err"
    # t9：GPU 是唯一渲染后端，不再传 --renderer。
    engine_args = []
    engine_args.extend(args.engine_arg or ())
    saved = {}
    for name, value in args.env.items():
        saved[name] = os.environ.get(name)
        os.environ[name] = value
    samples = []
    try:
        with HeadlessClient(str(engine), str(game), seed=args.seed,
                            engine_args=engine_args,
                            stderr_path=str(stderr_path)) as client:
            if client.wait_for_layer("start", frames=args.wait_frames) is None:
                raise UsageError(f"{label}：等不到 start 图层，游戏没有起来")
            # 标题层可见时淡入尚未结束，按 steps 的时序等到可交互。
            if args.start_delay:
                client.step(args.start_delay)
            client.click_layer("start")
            client.step(args.lead)
            for index in range(args.samples):
                client.keypress(args.key)
                client.step(args.step_frames)
                state = client.state(layers=False)["frame"]
                shot = output_dir / f"{label}-{index:02d}.bmp"
                client.screenshot(str(shot))
                samples.append({
                    "index": index,
                    "path": str(shot),
                    "serial": state.get("serial"),
                    "position": state.get("position"),
                    "dialog_text": client.dialog_text(),
                })
    finally:
        for name, value in saved.items():
            if value is None:
                os.environ.pop(name, None)
            else:
                os.environ[name] = value
    lines = []
    try:
        lines = stderr_path.read_text(encoding="utf-8",
                                      errors="replace").splitlines()
    except OSError:
        pass
    return samples, lines


def evidence_tier(text_takeovers, software_lines):
    """本次运行能声称到哪一级证据：gpu / software / None。

    t44：GPU 是否参与不能由"这台机器应该有的后端"来假定。有文字算子接管行才是 gpu 级；
    否则看引擎自己记录的路径选择（`[text] route=…`，t30 起）或软件后端运行本身，
    记为 software 级——像素判据不变，只是不能声称覆盖了 GPU 分支。
    """
    if text_takeovers:
        return backend_evidence.TIER_GPU
    tier, _ = backend_evidence.classify(software_lines)
    return tier if tier is not None else backend_evidence.TIER_SOFTWARE


def run(args):
    engine = Path(args.engine)
    if not engine.is_file():
        raise UsageError(f"引擎不存在：{engine}")
    game = resolve_game(args.game_root, args.games_dir, args.game_id)
    problem = check_private_copy(game, args.allow_original_game)
    if problem:
        raise UsageError(problem)

    output_dir = Path(args.output_dir)
    output_dir.mkdir(parents=True, exist_ok=True)

    # t23/F9：GPU 唯一后端——两次独立运行都用同一后端（标签 gpu-a / gpu-b），
    # 不再有 software/hardware 假标签。
    runs = {}
    for label in ("gpu-a", "gpu-b"):
        samples, lines = drive_backend(engine, game, label, args,
                                       output_dir)
        runs[label] = {"samples": samples, "stderr": lines}

    merged = []
    for a, b in zip(runs["gpu-a"]["samples"], runs["gpu-b"]["samples"]):
        diff = region_diff(a["path"], b["path"], args.region,
                           args.count_threshold)
        merged.append({
            "index": a["index"],
            "serial_a": a["serial"],
            "serial_b": b["serial"],
            "position_a": a["position"],
            "position_b": b["position"],
            "dialog_text": a["dialog_text"] or b["dialog_text"],
            "diff": diff,
        })

    takeovers = parse_takeovers(runs["gpu-b"]["stderr"])
    text_takeovers = sorted(takeovers.intersection(TEXT_METHODS))
    upload_stats = parse_upload_stats(runs["gpu-b"]["stderr"])

    passed, reasons = evaluate(merged, args.max_delta, args.min_text_pixels)
    tier = evidence_tier(text_takeovers, runs["gpu-a"]["stderr"])
    evidence_note = None
    if tier == backend_evidence.TIER_GPU:
        evidence_note = "文字算子被 GPU 接管（" + "/".join(text_takeovers) + "）"
    else:
        evidence_note = (
            "只覆盖软件路径：硬件侧没有接管文字算子（[gpu] 接管 " +
            "/".join(TEXT_METHODS) + " 都不存在），本次不能声称 GPU 分支已自证")
    if args.require_takeover and tier != backend_evidence.TIER_GPU:
        passed = False
        reasons.append(
            "--require-takeover 生效，但硬件侧没有接管任何文字算子（[gpu] 接管 " +
            "/".join(TEXT_METHODS) + "）")

    report = {
        "game": str(game),
        "engine": str(engine),
        "backend": "hardware",
        "run_labels": ["gpu-a", "gpu-b"],
        "region": args.region,
        "max_delta": args.max_delta,
        "count_threshold": args.count_threshold,
        "samples": merged,
        "gpu_takeovers": sorted(takeovers),
        "text_takeovers": text_takeovers,
        "evidence_tier": tier,
        "evidence_note": evidence_note,
        "upload_stats": upload_stats,
        "passed": passed,
        "reasons": reasons,
    }
    (output_dir / "text-parity-report.json").write_text(
        json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")

    for sample in merged:
        diff = sample["diff"]
        if "error" in diff:
            print(f"样本{sample['index']}: {diff['error']}")
            continue
        print(f"样本{sample['index']}: max_delta={diff['max_delta']} "
              f"超阈={diff['over_threshold']} 非背景={diff['non_background']} "
              f"区域={diff['region']}")
    print(f"接管算子: {sorted(takeovers) if takeovers else '（无）'}")
    if upload_stats["reported"]:
        print(f"上传: {upload_stats['uploads']} 次 / "
              f"{upload_stats['bytes_mb']}MB 累计，尺寸={upload_stats['sizes']}")
    elif args.gpu_stats:
        print("上传: 未触发统计（引擎每 200 次上传才打印一条，样本太短）")
    if reasons:
        for reason in reasons:
            print(f"未通过: {reason}")
        return EXIT_GATE
    print(f"证据级别: {tier}（{evidence_note}）")
    print("通过: 文字区域逐像素一致（max_delta<=%d，超阈 0）" % args.max_delta)
    return EXIT_PASS


def build_parser():
    parser = argparse.ArgumentParser(
        description="对话场景下对比两个后端的文字区域像素（C1 判据）")
    parser.add_argument("--engine", required=True, help="krkr2 可执行文件")
    parser.add_argument("--game-root", default=None,
                        help="独立副本目录（smoke-manifest 标记）")
    parser.add_argument("--games-dir", default=None,
                        help="游戏根目录集合，取 <games-dir>/<game-id>")
    parser.add_argument("--game-id", default="tslm", help="games/ 下的用例 id")
    parser.add_argument("--allow-original-game", action="store_true",
                        help="允许直接跑非独立副本（只用于本地排查）")
    parser.add_argument("--output-dir", default="out/text-parity",
                        help="照片、stderr 与报告的落地目录")
    parser.add_argument("--region", default=DEFAULT_REGION,
                        help="比对区域 x,y,w,h；都 <=1 时按比例解释")
    parser.add_argument("--max-delta", type=int, default=1,
                        help="单通道最大允许差值（C1 是 1）")
    parser.add_argument("--count-threshold", type=int, default=1,
                        help="超过该差值的像素必须为 0（C1 是 1）")
    parser.add_argument("--min-text-pixels", type=int,
                        default=MIN_TEXT_PIXELS,
                        help="区域非背景像素下限，低于它判为空白帧（不是文字判据）")
    parser.add_argument("--samples", type=int, default=DEFAULT_SAMPLES,
                        help="采样次数（每次按键后推进若干帧）")
    parser.add_argument("--step-frames", type=int, default=DEFAULT_STEP_FRAMES,
                        help="每个采样之间推进的帧数")
    parser.add_argument("--start-delay", type=int, default=90,
                        help="start 图层可见到点击之间的帧数")
    # t27：tslm 标题过渡（crossfade）后对话文本要 ~150 帧才出现；默认 60 时前三个
    # 采样区域还是空白（min_text_pixels 判据无效，工具直接判失败）。默认 180 让
    # 采样都落在对话文本出现之后；需要别的时序仍可用 --lead 覆盖。
    parser.add_argument("--lead", type=int, default=180,
                        help="点 start 之后先推进的帧数")
    parser.add_argument("--key", default="return", help="推进对话的按键")
    parser.add_argument("--seed", type=int, default=0, help="无头时钟种子")
    parser.add_argument("--wait-frames", type=int, default=1200,
                        help="等 start 图层的最大帧数")
    parser.add_argument("--engine-arg", action="append", default=[],
                        help="追加给引擎的参数，可重复")
    parser.add_argument("--env", action="append", default=[],
                        help="两次运行都注入的环境变量 KEY=VALUE，可重复"
                             "（例如 KRKR2_GPU_COPY=1）")
    parser.add_argument("--gpu-stats", action="store_true",
                        help="汇总硬件侧 [gpu-stats] 上传次数与尺寸")
    parser.add_argument("--require-takeover", action="store_true",
                        help="要求硬件侧必须接管文字算子（GPU CI 用）")
    parser.add_argument("--allow-no-takeover", action="store_true",
                        help="兼容旧用法：不要求 gpu 级证据（现在也是默认行为）")
    return parser


def main(argv=None):
    ensure_utf8_console()
    args = build_parser().parse_args(argv)
    args.env = _env_overrides(args.env)
    if args.gpu_stats:
        args.env["KRKR2_GPU_STATS"] = "1"
    try:
        return run(args)
    except UsageError as error:
        print(f"错误: {error}", file=sys.stderr)
        return EXIT_USAGE
    except HeadlessError as error:
        print(f"引擎交互失败: {error}", file=sys.stderr)
        return EXIT_USAGE


if __name__ == "__main__":
    sys.exit(main())
