#!/usr/bin/env python3
"""motion 遮罩（stencilEnabled）的两后端基线探针——G8 迁移的对照数字。

判据（`.agents/notes/implemented/architecture/2026-12-12-motionplayer-render-manager-migration.md`
的落地记录 + `.log.md` 的设计期记录 + t13 契约）：

  1. 两后端逐帧 `frame_hash` 与逐姿态截图**逐字节相同**（C1）；
  2. 带遮罩项的帧有据可查：`[motion-stencil] refs=… capability=0
     capabilityCompiled=1 route=accurate`，两种遮罩形态 `refs=[1]` 与 `refs=[3]`
     都要出现（本机 HasStencil()==false，所以带遮罩的帧整帧走
     `renderAccurateSlaLike_0x6C9CA8` 精确路径，不做事后补救）；
  3. 直写呈现链路的**结构性证据**：`[motion-cpudirect] capture → notify →
     update … captures=N notifies=N updates=N`，三个计数必须相等且 >0；
  4. 夹具不再依赖时钟层：每个静态姿态只有 1 个不同哈希（t25 时代是 2 个，
     第二个来自 1×1 时钟层），逐帧换姿的序列是 period-5、5 个不同哈希；
  5. `[gpu-fallback]` 里不出现 `Ps*Blend` / `OperateTriangles`，也不出现
     `blendColorDropped`（带 color/alpha_threshold 的一笔必须真的被 GPU 接管）。

为什么不能用哈希计数判"呈现失效修没修"：本机实测两种状态在帧哈希上可观测等价
（静态姿态去掉时钟层后无论修不修都是每姿态 1 个哈希；逐帧换姿的 period-5 在未修
时也成立，因为 setPose 自带 dirty）。所以失效链路只由第 3 条的计数断言负责，
第 4 条只证明"夹具不再依赖时钟层"。

    python tests/smoke/repros/motion_sla_baseline.py \
        --engine out/windows/w-plugins/bin/krkr2/krkr2.exe \
        --frames 60 --output-dir out/motion-baseline

`--frames` 是每侧推进的总帧数，按姿态均分（5 个姿态 → 每个 12 帧）。

退出码：0 全部判据通过；1 判据不满足或两侧分歧；2 参数/环境问题。
"""
import argparse
import hashlib
import json
import os
import re
import sys
from pathlib import Path

_ROOT = Path(__file__).resolve().parents[1]
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in sys.path:
        sys.path.insert(0, _p)

from console_io import ensure_utf8_console  # noqa: E402
from krkr2_headless import HeadlessClient, HeadlessError  # noqa: E402

REPO_ROOT = Path(__file__).resolve().parents[3]
FIXTURE = Path(__file__).resolve().parent / "fixtures" / "motion-sla"
DEFAULT_PSB = REPO_ROOT / "tests" / "unit" / "data" / "emote" / "e-mote3.0バニラパジャマa.psb"
STENCIL_RE = re.compile(
    r"\[motion-stencil\] path=(\S+) refs=(\d+) capability=(\d) "
    r"capabilityCompiled=(\d) route=(\S+) target=(\S+) "
    r"isSoftware=(\d) gpuComposited=(\d)")
CPUDIRECT_RE = re.compile(
    r"\[motion-cpudirect\] capture → notify → update target=(\S+) "
    r"captures=(\d+) notifies=(\d+) updates=(\d+)")
FALLBACK_RE = re.compile(r"\[gpu-fallback\] (summary .*|.* methods: .*)")
PSB_TOKEN = "@PSB_PATH@"

# (序号, chara, motion, 绘制方式)。前三个姿态没有遮罩项（refs=[]），走捕获路径
# 顺带覆盖 capture→notify→update 链路；后两个各自是一种遮罩形态（refs=1 / 3），
# 走精确路径。
POSES = (
    (1, "face_parts", "口_笑", "capture"),
    (2, "face_parts", "口_怒", "capture"),
    (3, "face_parts", "涙L", "capture"),
    (4, "face_parts", "口パク", "accurate"),
    (5, "all_parts", "全体構造", "accurate"),
)


def read_lines(path):
    try:
        return Path(path).read_text(encoding="utf-8",
                                    errors="replace").splitlines()
    except OSError:
        return []


def write_scene(scene_dir, psb):
    scene_dir.mkdir(parents=True, exist_ok=True)
    template = (FIXTURE / "startup.tjs").read_text(encoding="utf-8")
    if PSB_TOKEN not in template:
        raise SystemExit(f"fixture lost its {PSB_TOKEN} placeholder: {FIXTURE}")
    (scene_dir / "startup.tjs").write_text(
        template.replace(PSB_TOKEN, str(psb).replace("\\", "\\\\")),
        encoding="utf-8")


def parse_log(path):
    stencil = []
    cpudirect = []
    fallback = []
    for line in read_lines(path):
        m = STENCIL_RE.search(line)
        if m:
            stencil.append({
                "path": m.group(1), "refs": int(m.group(2)),
                "capability": m.group(3), "capability_compiled": m.group(4),
                "route": m.group(5), "target": m.group(6),
                "is_software": m.group(7), "gpu_composited": m.group(8),
            })
            continue
        m = CPUDIRECT_RE.search(line)
        if m:
            cpudirect.append({
                "target": m.group(1), "captures": int(m.group(2)),
                "notifies": int(m.group(3)), "updates": int(m.group(4)),
            })
            continue
        m = FALLBACK_RE.search(line)
        if m:
            fallback.append(m.group(1))
    return stencil, cpudirect, fallback


def run_pose(engine, scene_dir, output_dir, renderer, entry, frames):
    index, chara, motion, mode = entry
    pose = f"{index}:{chara}/{motion}:{mode}"
    log = output_dir / f"{renderer}-pose{index}.log"
    shot = output_dir / f"{renderer}-pose{index}.bmp"
    draw = "drawCapture()" if mode == "capture" else "drawAccurate()"
    hashes = []
    # t9：GPU 是唯一后端，不再传 --renderer。
    with HeadlessClient(engine, scene_dir, seed=0,
                        stderr_path=str(log)) as client:
        client.evaluate(f'setPose("{chara}", "{motion}")')
        for _ in range(frames):
            client.evaluate(draw)
            client.step(1)
            hashes.append(client.frame_hash())
        client.screenshot(str(shot))
    stencil, cpudirect, fallback = parse_log(log)
    return {
        "pose": pose, "mode": mode, "log": str(log), "frames": frames,
        "frame_hashes": hashes,
        "distinct_frame_hashes": len(set(hashes)),
        "stencil": stencil, "cpudirect": cpudirect, "fallback": fallback,
        "screenshot": str(shot),
        "sha256": hashlib.sha256(shot.read_bytes()).hexdigest()
        if shot.is_file() else None,
    }


def run_sequence(engine, scene_dir, output_dir, renderer, cycles):
    """同一进程里逐帧换姿：验证"画面跟着姿态走"（period-5）。"""
    log = output_dir / f"{renderer}-sequence.log"
    shot = output_dir / f"{renderer}-sequence.bmp"
    hashes = []
    # t9：GPU 是唯一后端，不再传 --renderer。
    with HeadlessClient(engine, scene_dir, seed=0,
                        stderr_path=str(log)) as client:
        for i in range(cycles):
            _, chara, motion, mode = POSES[i % len(POSES)]
            client.evaluate(f'setPose("{chara}", "{motion}")')
            # 序列阶段统一走精确路径：同一进程里换绘制方式会留下上一条管线的
            # 残留（捕获层 vs 真实子图层），那不是"画面没跟着姿态走"。
            client.evaluate("drawAccurate()")
            client.step(1)
            hashes.append(client.frame_hash())
        client.screenshot(str(shot))
    stencil, cpudirect, fallback = parse_log(log)
    period5 = all(hashes[i] == hashes[i - len(POSES)]
                  for i in range(len(POSES), len(hashes)))
    return {
        "hashes": hashes, "distinct": len(set(hashes)), "period5": period5,
        "stencil": stencil, "cpudirect": cpudirect, "fallback": fallback,
        "sha256": hashlib.sha256(shot.read_bytes()).hexdigest()
        if shot.is_file() else None,
    }


def run_side(engine, scene_dir, output_dir, renderer, frames):
    per_pose = max(1, frames // len(POSES))
    poses = [run_pose(engine, scene_dir, output_dir, renderer, entry, per_pose)
             for entry in POSES]
    sequence = run_sequence(engine, scene_dir, output_dir, renderer,
                            len(POSES) * 4)
    stencil = [s for p in poses + [sequence] for s in p["stencil"]]
    cpudirect = [c for p in poses + [sequence] for c in p["cpudirect"]]
    fallback = [f for p in poses + [sequence] for f in p["fallback"]]
    return {
        "renderer": renderer,
        "frames_per_pose": per_pose,
        "poses": poses,
        "sequence": sequence,
        "distinct_frame_hashes": len({h for p in poses
                                      for h in p["frame_hashes"]}),
        "stencil_refs_forms": sorted({s["refs"] for s in stencil}),
        "stencil_routes": sorted({s["route"] for s in stencil}),
        "stencil_capability": sorted({s["capability"] for s in stencil}),
        "stencil_capability_compiled": sorted(
            {s["capability_compiled"] for s in stencil}),
        "stencil_paths": sorted({s["path"] for s in stencil}),
        "cpudirect_lines": len(cpudirect),
        "cpudirect_last": cpudirect[-1] if cpudirect else None,
        "cpudirect_balanced": all(
            c["captures"] == c["notifies"] == c["updates"] for c in cpudirect),
        "fallback": fallback,
        "log_lines": sum(len(read_lines(p["log"])) for p in poses),
    }


def compare(sides):
    left, right = sides
    for lp, rp in zip(left["poses"], right["poses"]):
        if lp["frame_hashes"] != rp["frame_hashes"]:
            return {"reason": "frame hash differs", "pose": lp["pose"],
                    "software": lp["frame_hashes"][:3],
                    "hardware": rp["frame_hashes"][:3]}
        if lp["sha256"] != rp["sha256"]:
            return {"reason": "pose screenshot differs", "pose": lp["pose"],
                    "software": lp["sha256"], "hardware": rp["sha256"]}
    if left["sequence"]["hashes"] != right["sequence"]["hashes"]:
        return {"reason": "sequence frame hash differs"}
    if left["sequence"]["sha256"] != right["sequence"]["sha256"]:
        return {"reason": "sequence screenshot differs"}
    return None


BAD_FALLBACK = ("PsAddBlend", "PsSubBlend", "PsMulBlend", "PsScreenBlend",
                "OperateTriangles")


def judge(sides, divergence):
    failures = []
    notes = []
    for side in sides:
        if "unavailable" in side:
            failures.append(f"{side['renderer']} 侧不可用：{side['unavailable']}")
            continue
        name = side["renderer"]
        # 1) 夹具不再依赖时钟层：每个静态姿态 1 个哈希，全侧 5 个。
        for pose in side["poses"]:
            if pose["distinct_frame_hashes"] != 1:
                failures.append(
                    f"{name}/{pose['pose']} 有 "
                    f"{pose['distinct_frame_hashes']} 个不同哈希（应为 1）："
                    f"夹具可能仍在依赖时钟层或内容在漂")
        if side["distinct_frame_hashes"] != len(POSES):
            failures.append(
                f"{name} 侧逐姿态共 {side['distinct_frame_hashes']} 个不同哈希"
                f"（应为 {len(POSES)}）")
        # 2) 逐帧换姿：period-5 且 5 个不同哈希。
        if not side["sequence"]["period5"]:
            failures.append(f"{name} 侧逐帧换姿不是 period-5：画面没跟着姿态走")
        if side["sequence"]["distinct"] != len(POSES):
            failures.append(
                f"{name} 侧逐帧换姿只有 {side['sequence']['distinct']} 个不同"
                f"哈希（应为 {len(POSES)}）")
        # 3) 遮罩形态与路由。
        if side["stencil_refs_forms"] != [1, 3]:
            failures.append(
                f"{name} 侧遮罩形态 {side['stencil_refs_forms']}（应同时有 1 与 3）")
        if side["stencil_capability"] != ["0"]:
            notes.append(f"{name} 侧 stencil capability={side['stencil_capability']}")
        if side["stencil_capability_compiled"] != ["1"]:
            failures.append(
                f"{name} 侧 capabilityCompiled="
                f"{side['stencil_capability_compiled']}：模板能力接缝没编进来")
        for expected_route in ("accurate",):
            if expected_route not in side["stencil_routes"]:
                failures.append(
                    f"{name} 侧遮罩帧没有走 {expected_route} 路由："
                    f"{side['stencil_routes']}")
        # 4) 直写呈现链路的结构性证据。
        if side["cpudirect_lines"] <= 0:
            failures.append(f"{name} 侧没有 [motion-cpudirect] 行：捕获链路没跑")
        elif not side["cpudirect_balanced"]:
            failures.append(
                f"{name} 侧 capture/notify/update 计数不等："
                f"{side['cpudirect_last']}")
        elif side["cpudirect_last"]["captures"] <= 0:
            failures.append(f"{name} 侧 capture 计数为 0")
        # 5) 回退汇总：不出现 Ps*Blend / OperateTriangles，也没有
        #    blendColorDropped（带颜色参数的一笔必须真被接管）。
        joined = " ".join(side["fallback"])
        for bad in BAD_FALLBACK:
            if bad in joined:
                failures.append(f"{name} 侧回退汇总出现 {bad}：{joined}")
        if "blendColorDropped" in joined:
            failures.append(
                f"{name} 侧出现 blendColorDropped：带颜色的那一笔没被接管")
    if divergence is not None:
        failures.append(f"两后端不一致：{divergence}")
    return failures, notes


def main(argv=None):
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--engine", required=True, help="krkr2 executable")
    parser.add_argument("--psb", default=str(DEFAULT_PSB))
    parser.add_argument("--output-dir", default="out/motion-baseline")
    parser.add_argument("--frames", type=int, default=60,
                        help="每侧推进的总帧数，按姿态均分")
    parser.add_argument("--repeat", type=int, default=1,
                        help="额外重复次数（GPU 重复确定性）")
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

    os.environ["KRKR2_GPU_STATS"] = "1"
    os.environ["KRKR2_GPU_COPY"] = "1"
    os.environ["KRKR2_MOTION_TRACE_STENCIL"] = "1"
    os.environ["KRKR2_MOTION_TRACE_CPUDIRECT"] = "1"

    # t9：GPU 唯一后端——两侧都跑 GPU，跨"后端"对比变成跨运行确定性。
    wanted = ("gpu",) + tuple(f"gpu-repeat{i}" for i in range(1, args.repeat + 1))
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
        "engine": str(engine), "psb": str(psb),
        "fixture": str(FIXTURE / "startup.tjs"), "scene": str(scene_dir),
        "frames": args.frames,
        "poses": [f"{i}:{c}/{m}:{mode}" for i, c, m, mode in POSES],
        "renderer_mode": "hardware-only",
        "sides": sides, "divergence": divergence,
        "notes": notes, "failures": failures, "passed": not failures,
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
            print(f"{side['renderer']:8s} distinct={side['distinct_frame_hashes']} "
                  f"seq_distinct={side['sequence']['distinct']} "
                  f"period5={side['sequence']['period5']} "
                  f"refs={side['stencil_refs_forms']} "
                  f"routes={side['stencil_routes']} "
                  f"capability={side['stencil_capability']}"
                  f"/{side['stencil_capability_compiled']} "
                  f"cpudirect={side['cpudirect_lines']} "
                  f"balanced={side['cpudirect_balanced']}")
            for pose in side["poses"]:
                print(f"         {pose['pose']:34s} "
                      f"distinct={pose['distinct_frame_hashes']} "
                      f"shot={str(pose['sha256'])[:16]} "
                      f"refs={sorted({s['refs'] for s in pose['stencil']})} "
                      f"cpudirect={len(pose['cpudirect'])}")
            for line in side["fallback"]:
                print(f"         [gpu-fallback] {line}")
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
