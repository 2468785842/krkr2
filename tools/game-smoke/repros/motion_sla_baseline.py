#!/usr/bin/env python3
"""motion 遮罩（stencilEnabled）的两后端基线探针——G8 迁移前后的对照数字。

`2026-12-12-motionplayer-render-manager-migration.md` 要把 motion 的私有 GL 合成
换到渲染管理器，判据是「含遮罩项的 motion 在 software 与 hardware 下帧哈希 C1
一致」。这个探针跑同一段 E-mote 场景两次（`--renderer=software` / `hardware`），
逐帧记录：

  1. `frame_hash()` 序列，按姿态分段（姿态序列夹具见
     `repros/fixtures/motion-sla/startup.tjs`）；
  2. 每个姿态末帧的截图 sha256（截图含立绘像素，比 `frame_hash` 更能说明"画了什么"）；
  3. `[motion-stencil] …` 行，**按姿态逐进程归属**，用于记录 `refs` 形态与带遮罩的帧
     （`stencilEnabled` 的唯一运行时证据；迁移前 `IsSoftware()` 没有任何日志，
     只能这样取）；
  4. `[gpu-fallback] summary` 与 `renderer=` 选择行，供迁移后核对 hardware 下不再新增
     `Ps*Blend` / `OperateTriangles` 回退。

为什么不用真实游戏：本 worktree 的无头宿主启动真实游戏归档（<GAME_ROOT>）会
`startup failed: corrupted execution file`（三个不同构建同样失败，根因由 t20 单独查），
所以基线用仓库自带的 E-mote PSB 样本。夹具会**切姿态**（chara/motion）来制造真正的
画面变化：该 PSB 的 timeline/motion 在单帧内 progress 观察不到可见变化，帧内的哈希
差异只来自夹具里的 1x1 时钟层——这是已知限制，不要用"同姿态 30 帧哈希一致"当动态证据。

    python tools/game-smoke/repros/motion_sla_baseline.py \
        --engine out/windows/w-plugins/bin/krkr2/krkr2.exe \
        --frames 60 --output-dir out/motion-baseline

`--frames` 是每侧推进的总帧数，按姿态均分（默认 5 个姿态 → 每个 12 帧）；每个姿态
各起一个引擎进程，这样 stderr 里的 `[motion-stencil]` 行能精确归到该姿态（同进程
里换姿态时引擎的 stderr 是块缓冲，一帧一读只能晚几帧看到，实测两个后端分别读到
19/18 行，而关进程后各自日志都是 24 行）。

退出码：0 两侧都跑通、帧/截图一致、且拿到 ≥3 个不同帧哈希与 ≥2 种 `refs` 形态；
1 判据不满足或两侧分歧；2 参数/环境问题。
"""
import argparse
import hashlib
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

from console_io import ensure_utf8_console  # noqa: E402
from krkr2_headless import HeadlessClient, HeadlessError  # noqa: E402

REPO_ROOT = Path(__file__).resolve().parents[3]
FIXTURE = Path(__file__).resolve().parent / "fixtures" / "motion-sla"
DEFAULT_PSB = REPO_ROOT / "tests" / "data" / "emote" / "e-mote3.0バニラパジャマa.psb"
STENCIL_RE = re.compile(r"\[motion-stencil\] path=(\S+) refs=(\d+) "
                        r"target=(\S+) isSoftware=(\d) gpuComposited=(\d)")
FALLBACK_RE = re.compile(r"\[gpu-fallback\] (summary .*|.* methods: .*)")
RENDERER_RE = re.compile(r"renderer=(software|hardware)\b.*")
PSB_TOKEN = "@PSB_PATH@"

# 姿态序列：单帧 progress 不改变画面（见模块注释），切 chara/motion 才会。
# 第 5 项与前四项的遮罩形态不同（refs=3 vs refs=1）。
POSES = (
    ("face_parts", "口_笑"),
    ("face_parts", "口_怒"),
    ("face_parts", "涙L"),
    ("face_parts", "口パク"),
    ("all_parts", "全体構造"),
)


def read_lines(path):
    try:
        return Path(path).read_text(errors="replace").splitlines()
    except OSError:
        return []


def write_scene(scene_dir, psb):
    """把夹具复制到 out/ 并把 PSB 路径替换进去（夹具不含机器路径）。"""
    scene_dir.mkdir(parents=True, exist_ok=True)
    template = (FIXTURE / "startup.tjs").read_text(encoding="utf-8")
    if PSB_TOKEN not in template:
        raise SystemExit(f"fixture lost its {PSB_TOKEN} placeholder: {FIXTURE}")
    script = template.replace(PSB_TOKEN, str(psb).replace("\\", "\\\\"))
    (scene_dir / "startup.tjs").write_text(script, encoding="utf-8")


def run_pose(engine, scene_dir, output_dir, renderer, index, chara, motion,
             frames):
    """一个姿态一个进程：进程关了以后日志才完整，`refs` 与帧号才对得上。"""
    pose = f"{index}:{chara}/{motion}"
    log = output_dir / f"{renderer}-pose{index}.log"
    shot = output_dir / f"{renderer}-pose{index}.bmp"
    hashes = []
    with HeadlessClient(engine, scene_dir, seed=0,
                        engine_args=(f"--renderer={renderer}",),
                        stderr_path=str(log)) as client:
        client.evaluate(f'setPose("{chara}", "{motion}")')
        for _ in range(frames):
            client.evaluate("drawMotion()")
            client.step(1)
            hashes.append(client.frame_hash())
        client.screenshot(str(shot))
    entries = []
    for line in read_lines(log):
        match = STENCIL_RE.search(line)
        if match:
            entries.append({
                "path": match.group(1),
                "refs": int(match.group(2)),
                "target": match.group(3),
                "is_software": match.group(4),
                "gpu_composited": match.group(5),
            })
    return {
        "pose": pose,
        "chara": chara,
        "motion": motion,
        "log": str(log),
        "frames": frames,
        "frame_hashes": hashes,
        "distinct_frame_hashes": len(set(hashes)),
        "stencil_lines": len(entries),
        "stencil_refs": sorted({e["refs"] for e in entries}),
        "stencil_paths": sorted({e["path"] for e in entries}),
        "stencil_targets": sorted({e["target"] for e in entries}),
        "stencil_is_software": sorted({e["is_software"] for e in entries}),
        "stencil_gpu_composited": sorted(
            {e["gpu_composited"] for e in entries}),
        "stencil_every_frame": bool(entries) and len(entries) % frames == 0,
        "screenshot": str(shot),
        "sha256": hashlib.sha256(shot.read_bytes()).hexdigest()
        if shot.is_file() else None,
    }


def run_side(engine, scene_dir, output_dir, renderer, frames):
    per_pose = max(1, frames // len(POSES))
    poses = [
        run_pose(engine, scene_dir, output_dir, renderer, index, chara,
                 motion, per_pose)
        for index, (chara, motion) in enumerate(POSES, 1)
    ]
    all_hashes = [(p["pose"], i + 1, h)
                  for p in poses for i, h in enumerate(p["frame_hashes"])]
    fallback = []
    renderer_lines = []
    for pose in poses:
        lines = read_lines(pose["log"])
        text = "\n".join(lines)
        fallback.extend(FALLBACK_RE.findall(text))
        renderer_lines.extend(RENDERER_RE.findall(text))
    return {
        "renderer": renderer,
        "frames_per_pose": per_pose,
        "frame_hashes": all_hashes,
        "distinct_frame_hashes": len({h for _, _, h in all_hashes}),
        "distinct_hashes_per_pose": {
            p["pose"]: p["distinct_frame_hashes"] for p in poses
        },
        "poses": poses,
        "stencil_lines": sum(p["stencil_lines"] for p in poses),
        "stencil_refs_forms": sorted(
            {r for p in poses for r in p["stencil_refs"]}),
        "stencil_refs_by_pose": {p["pose"]: p["stencil_refs"] for p in poses},
        "stencil_paths": sorted({x for p in poses for x in p["stencil_paths"]}),
        "stencil_is_software": sorted(
            {x for p in poses for x in p["stencil_is_software"]}),
        "stencil_gpu_composited": sorted(
            {x for p in poses for x in p["stencil_gpu_composited"]}),
        "fallback_summary": fallback,
        "renderer_lines": renderer_lines,
        "log_lines": sum(len(read_lines(p["log"])) for p in poses),
    }


def compare(sides):
    """两侧逐帧哈希与逐姿态截图对比；返回分歧描述或 None。"""
    left, right = sides
    if len(left["frame_hashes"]) != len(right["frame_hashes"]):
        return {"reason": "frame count differs",
                "software": len(left["frame_hashes"]),
                "hardware": len(right["frame_hashes"])}
    for (lp, lf, lh), (rp, rf, rh) in zip(left["frame_hashes"],
                                          right["frame_hashes"]):
        if lh != rh:
            return {"reason": "frame hash differs", "pose": lp, "frame": lf,
                    "software": lh, "hardware": rh}
    for lpose, rpose in zip(left["poses"], right["poses"]):
        if lpose["sha256"] != rpose["sha256"]:
            return {"reason": "pose screenshot differs", "pose": lpose["pose"],
                    "software": lpose["sha256"], "hardware": rpose["sha256"]}
    return None


def judge(sides, divergence):
    failures = []
    notes = []
    for side in sides:
        if "unavailable" in side:
            failures.append(f"{side['renderer']} 侧不可用：{side['unavailable']}")
            continue
        if side["distinct_frame_hashes"] < 3:
            failures.append(
                f"{side['renderer']} 侧只有 {side['distinct_frame_hashes']} 个"
                f"不同帧哈希（要求 ≥3）：姿态序列没产生画面变化")
        if len(side["stencil_refs_forms"]) < 2:
            failures.append(
                f"{side['renderer']} 侧的 [motion-stencil] refs 形态只有 "
                f"{side['stencil_refs_forms']}（要求 ≥2 种）")
        if side["renderer"] == "hardware" and not side["fallback_summary"]:
            notes.append("hardware 侧没有 [gpu-fallback] 行"
                         "（KRKR2_GPU_STATS 未生效或本次没有回退计数）")
        static_poses = [pose for pose, n
                        in side["distinct_hashes_per_pose"].items() if n <= 2]
        if static_poses:
            notes.append(
                f"{side['renderer']} 侧这些姿态内部只有 ≤2 个哈希（帧内没有姿态动画，"
                f"差异来自 1x1 时钟层；动态证据来自姿态序列）：{static_poses}")
    if divergence is not None:
        failures.append(f"两后端不一致：{divergence}")
    return failures, notes


def main(argv=None):
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--engine", required=True, help="krkr2 executable")
    parser.add_argument("--psb", default=str(DEFAULT_PSB),
                        help="E-mote PSB 夹具（默认仓库样本）")
    parser.add_argument("--output-dir", default="out/motion-baseline")
    parser.add_argument("--frames", type=int, default=60,
                        help="每侧推进的总帧数，按姿态均分")
    parser.add_argument("--renderer", default="auto",
                        choices=("auto", "software", "hardware"))
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    engine = Path(args.engine)
    if not engine.is_file():
        print(f"engine not found: {args.engine}", file=sys.stderr)
        return 2
    psb = Path(args.psb)
    if not psb.is_file():
        print(f"psb not found: {args.psb}", file=sys.stderr)
        return 2
    if not (FIXTURE / "startup.tjs").is_file():
        print(f"fixture missing: {FIXTURE / 'startup.tjs'}", file=sys.stderr)
        return 2

    output_dir = Path(args.output_dir)
    output_dir.mkdir(parents=True, exist_ok=True)
    for stale in list(output_dir.glob("*.log")) + list(output_dir.glob("*.bmp")):
        stale.unlink()
    scene_dir = output_dir / "scene"
    write_scene(scene_dir, psb.resolve())

    # 遮罩日志要 KRKR2_MOTION_TRACE_STENCIL；[gpu-fallback] 要 KRKR2_GPU_STATS。
    os.environ["KRKR2_GPU_STATS"] = "1"
    os.environ["KRKR2_GPU_COPY"] = "1"
    os.environ["KRKR2_MOTION_TRACE_STENCIL"] = "1"

    wanted = (("software", "hardware") if args.renderer == "auto"
              else (args.renderer,))
    sides = []
    for renderer in wanted:
        try:
            sides.append(run_side(engine, scene_dir, output_dir, renderer,
                                  args.frames))
        except (HeadlessError, OSError) as error:
            sides.append({"renderer": renderer,
                          "unavailable": str(error).splitlines()[0]})

    divergence = None
    if len(sides) == 2 and all("unavailable" not in s for s in sides):
        divergence = compare(sides)
    failures, notes = judge(sides, divergence)
    report = {
        "engine": str(engine),
        "psb": str(psb),
        "fixture": str(FIXTURE / "startup.tjs"),
        "scene": str(scene_dir),
        "frames": args.frames,
        "poses": [f"{i}:{c}/{m}" for i, (c, m) in enumerate(POSES, 1)],
        "renderer_mode": args.renderer,
        "sides": sides,
        "divergence": divergence,
        "notes": notes,
        "failures": failures,
        "passed": not failures,
    }
    (output_dir / "motion-sla-baseline-report.json").write_text(
        json.dumps(report, indent=2, ensure_ascii=False) + "\n",
        encoding="utf-8")
    if args.json:
        print(json.dumps(report, indent=2, ensure_ascii=False))
    else:
        print(f"psb {psb.name}  frames={args.frames}  poses={len(POSES)}")
        for side in sides:
            if "unavailable" in side:
                print(f"{side['renderer']:8s} unavailable: "
                      f"{side['unavailable']}")
                continue
            print(f"{side['renderer']:8s} distinct_hashes="
                  f"{side['distinct_frame_hashes']} "
                  f"stencil_lines={side['stencil_lines']} "
                  f"refs_forms={side['stencil_refs_forms']} "
                  f"path={side['stencil_paths']} "
                  f"isSoftware={side['stencil_is_software']} "
                  f"gpuComposited={side['stencil_gpu_composited']}")
            for pose in side["poses"]:
                first = pose["frame_hashes"][0] if pose["frame_hashes"] else None
                print(f"         {pose['pose']:30s} "
                      f"hashes={pose['distinct_frame_hashes']} "
                      f"refs={pose['stencil_refs']} "
                      f"stencil_lines={pose['stencil_lines']} "
                      f"shot={str(pose['sha256'])[:16]} "
                      f"first_hash={first}")
            for line in side["fallback_summary"]:
                print(f"         {line}")
        if divergence:
            print(f"compare DIVERGED: {divergence}")
        else:
            print("compare frame hashes and per-pose screenshots identical")
        for note in notes:
            print(f"note    {note}")
        for failure in failures:
            print(f"FAIL    {failure}")
        print("result: " + ("passed" if report["passed"] else "FAILED"))
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())

