"""alpha 图层（InternalBlendText 快速路径）左裁剪列偏移的合成帧取证。

t15 用"图层图像"直接验证了不透明图层的左裁剪列偏移，但 alpha 图层读不到墨迹
（saveLayerImage 会把透明区拍平成白色），而生产主路径恰恰是 alpha 消息层 +
硬件后端的快速路径（ltAlpha + opa>0 → 先转 additive alpha 再 AlphaBlend_a）。
同一个源指针缺陷也在那一行，所以这里改用**合成后的引擎帧**取证。

夹具 fixtures/text-clip-alpha：不透明底图上挂一个 ltAlpha 图层，同一 pen 画两行
同样的 48px 文本——参考行不裁剪，裁剪行先 setClip(CLIP_LEFT,…) 再画。

断言：
  1. 这条 alpha 图层的文字路径确实被引擎跑到，证据按后端分级（见
     tools/game-smoke/core/backend_evidence.py）：
       gpu      → `[gpu] 接管 ApplyColorMap_d/_a…` 或 `[text] fast-path glyphs=…`；
       software → `[text] route=… reason=…`（引擎记录的路径选择）。
     两类都没有才判失败——那才是"两侧都没画"的假通过。
     默认同时跑 software 与 hardware 两侧：有 GPU 的机器上 hardware 会给出接管证据，
     没有 GPU 的机器上两侧都退化成 software 级证据，像素判据照样生效。
  2. 两行都有墨迹，且参考行墨迹跨越 CLIP_LEFT（否则这个用例没有真的裁剪）。
  3. 裁剪行墨迹从 CLIP_LEFT 开始。
  4. x >= CLIP_LEFT 的所有行像素与参考行完全相等。

用法：
    python3 tools/game-smoke/repros/text_clip_alpha_repro.py --engine <krkr2>
    # 只跑一侧，或要求必须有 GPU 接管证据（GPU CI 用）
    python3 tools/game-smoke/repros/text_clip_alpha_repro.py --engine <krkr2> \
        --renderer software | --require-gpu
退出码：0 通过、1 有差异或证据不足、2 用法或运行失败。
"""

import argparse
import os
import shutil
import sys
import tempfile
from pathlib import Path

_HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(_HERE.parent / "core"))
import pixel_diff  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402

import backend_evidence  # noqa: E402
from krkr2_headless import HeadlessClient, HeadlessError  # noqa: E402

FIXTURE = _HERE / "fixtures" / "text-clip-alpha"
REF_Y = 24
CLIP_Y = 144
CLIP_LEFT = 70
STEP_FRAMES = 30
ROW_SPAN = 60  # 48px 字形 + 余量


def ink_bbox(get, background, y0, y1, width):
    points = [(x, y) for y in range(y0, y1) for x in range(width)
              if get(x, y) != background]
    if not points:
        return None
    xs = [p[0] for p in points]
    ys = [p[1] for p in points]
    return min(xs), min(ys), max(xs), max(ys)


TEXT_TAKEOVERS = ("ApplyColorMap_d", "ApplyColorMap_a", "ApplyColorMap",
                  "RemoveOpacity", "AlphaBlend_a")
RUNNERS = ("software", "hardware")


def check(image, tier):
    width, height, step, pixels = pixel_diff.decode(image)

    def get(x, y):
        index = (y * width + x) * step
        return tuple(pixels[index:index + 3])

    background = get(0, 0)
    reference = ink_bbox(get, background, 0, CLIP_Y - 4, width)
    clipped = ink_bbox(get, background, CLIP_Y - 4, height, width)
    failures = []
    if tier is None:
        failures.append(
            "stderr 既没有 [gpu] 接管 文字算子行，也没有引擎的 [text] route= 记录："
            "无法证明这次真的跑了 alpha 图层的文字合成")
    if reference is None:
        failures.append("参考行没有墨迹：合成帧里看不到 alpha 图层的文字")
    if clipped is None:
        failures.append("裁剪行没有墨迹，裁剪范围可能把字全裁掉了")
    if reference and reference[0] >= CLIP_LEFT:
        failures.append(
            f"参考行墨迹从 x={reference[0]} 开始，没有跨越 CLIP_LEFT={CLIP_LEFT}，"
            f"本用例没有真的裁剪")
    if clipped and clipped[0] != CLIP_LEFT:
        failures.append(
            f"裁剪行墨迹从 x={clipped[0]} 开始，与 CLIP_LEFT={CLIP_LEFT} 不符")
    if not failures:
        difference = 0
        first = None
        for x in range(CLIP_LEFT, width):
            for offset in range(ROW_SPAN):
                if get(x, CLIP_Y + offset) != get(x, REF_Y + offset):
                    difference += 1
                    if first is None:
                        first = (x, offset)
                    break
        if difference:
            failures.append(
                f"裁剪行与参考行有 {difference} 列不同（首个差异 {first}），"
                f"说明 alpha 图层的文字合成丢了左裁剪列偏移")
    return failures


def judge(results, require_gpu=False):
    """按"每条有证据的侧都必须过像素判据"汇总；返回 (failures, evidence, notes)。

    `results` 里每项要么是 {"unavailable": 原因}，要么含 renderer/tier/detail/failures。
    规则：
      - 某一侧没有证据不是失败，只记进 notes（CPU-only 环境里 hardware 侧就是这种情况，
        这正是本任务要修的"把环境假设当判据"）；
      - 但两侧都没有证据必须失败（那才是"两侧都没画"的假通过）；
      - 有证据的一侧必须像素判据通过，不允许用另一侧的通过掩盖；
      - `require_gpu` 时要求至少一侧是 gpu 级证据。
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
                f"{result['renderer']}：没有可用的路径证据（既没有 [gpu] 接管 "
                f"文字算子行，也没有 [text] route= 记录），该侧结论不计入")
            continue
        evidence.append((result["renderer"], result["tier"], result["detail"]))
        for failure in result["failures"]:
            failures.append(f"{result['renderer']}：{failure}")
    if not evidence:
        failures.append(
            "两侧都没有提供路径证据：无法判断 alpha 图层文字合成是否执行过")
    if require_gpu and not any(tier == "gpu" for _, tier, _ in evidence):
        failures.append(
            "--require-gpu 生效，但没有任何一侧给出 GPU 接管证据"
            "（这台机器可能没有可用的 GPU 路径）")
    return failures, evidence, notes


def run_backend(engine, output, renderer):
    """在指定后端上跑一次夹具，返回 (截图路径, stderr 行, 证据分级, 证据说明)。"""
    game = output / renderer / "game"
    game.parent.mkdir(parents=True, exist_ok=True)
    shutil.copytree(FIXTURE, game, dirs_exist_ok=True)
    stderr_path = output / renderer / "engine.err"
    saved = os.environ.get("KRKR2_GPU_STATS")
    os.environ["KRKR2_GPU_STATS"] = "1"
    try:
        with HeadlessClient(str(engine), str(game), seed=0,
                            engine_args=["--headless",
                                         f"--set=renderer={renderer}"],
                            stderr_path=str(stderr_path)) as client:
            client.step(STEP_FRAMES)
            image = output / renderer / "composite.bmp"
            client.screenshot(str(image))
    finally:
        if saved is None:
            os.environ.pop("KRKR2_GPU_STATS", None)
        else:
            os.environ["KRKR2_GPU_STATS"] = saved
    lines = []
    try:
        lines = stderr_path.read_text(errors="replace").splitlines()
    except OSError:
        pass
    tier, detail = backend_evidence.classify(lines,
                                             methods=set(TEXT_TAKEOVERS))
    return image, lines, tier, detail


def main(argv=None):
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--engine", required=True, help="krkr2 可执行文件")
    parser.add_argument("--output-dir", default=None, help="落地目录")
    parser.add_argument("--keep", action="store_true", help="保留落地目录")
    parser.add_argument("--renderer", default="auto",
                        choices=("auto", "software", "hardware"),
                        help="只跑一侧；auto（默认）两侧都跑并分别记录证据")
    parser.add_argument("--require-gpu", action="store_true",
                        help="要求至少一侧给出 GPU 接管证据（GPU CI 用）")
    args = parser.parse_args(argv)

    engine = Path(args.engine)
    if not engine.is_file():
        print(f"错误：引擎不存在 {engine}", file=sys.stderr)
        return 2
    if not (FIXTURE / "startup.tjs").is_file():
        print(f"错误：夹具缺失 {FIXTURE}", file=sys.stderr)
        return 2

    temporary = None
    if args.output_dir:
        output = Path(args.output_dir)
        output.mkdir(parents=True, exist_ok=True)
    else:
        temporary = tempfile.TemporaryDirectory()
        output = Path(temporary.name)
    runners = RUNNERS if args.renderer == "auto" else (args.renderer,)
    results = []
    for renderer in runners:
        try:
            image, lines, tier, detail = run_backend(engine, output, renderer)
        except HeadlessError as error:
            if args.renderer != "auto":
                print(f"错误：{renderer} 引擎交互失败：{error}", file=sys.stderr)
                return 2
            # auto 模式下某一侧起不来不致命：另一侧的证据仍然有效。
            results.append({"renderer": renderer, "unavailable": str(error)})
            continue
        except OSError as error:
            if args.renderer != "auto":
                print(f"错误：{renderer} 引擎没能启动：{error}", file=sys.stderr)
                return 2
            results.append({"renderer": renderer, "unavailable": str(error)})
            continue
        results.append({
            "renderer": renderer,
            "image": image,
            "tier": tier,
            "detail": detail,
            "failures": check(image, tier),
        })

    failures, evidence, notes = judge(results, args.require_gpu)
    if failures:
        for failure in failures:
            print(f"未通过：{failure}")
        for result in results:
            if "image" in result:
                print(f"{result['renderer']} 合成帧：{result['image']}")
        if temporary and not args.keep:
            temporary.cleanup()
        return 1

    print(f"通过：CLIP_LEFT={CLIP_LEFT} 右侧与参考行逐像素一致（0 差）")
    for renderer, tier, detail in evidence:
        print(f"  {renderer:<8} 证据级别={tier}（{detail}）")
    for note in notes:
        print(f"  跳过：{note}")
    if len(evidence) == 1:
        print("  提示：只跑了一侧，证据链只覆盖 "
              f"{evidence[0][0]} 后端")
    if temporary and not args.keep:
        temporary.cleanup()
    return 0


if __name__ == "__main__":
    sys.exit(main())
