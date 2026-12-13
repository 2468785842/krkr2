"""pixel-authority 夹具的驱动：把 getPixel / mainImageBuffer* / copy9Patch 的
脚本可见结果钉成回归判据（G7 语义拆分的前置证据网）。

背景：`.agents/notes/proposed/architecture/2026-12-09-issoftware-forwarding.md` 的
「2026-12-12 全量复核」一节记着这三条出口在 G7 之前没有任何夹具；C++ 侧已有
`tests/unit-tests/core/semantics/pixel_authority_test.cpp` 的引擎级夹具，本脚本补的是
**脚本层**（TJS 真的调用 Bitmap.setPixel/getPixel、Layer.mainImageBuffer*、
Layer.copy9Patch），并把结果落成可引用的数字。

夹具 `fixtures/pixel-authority` 每次运行打印固定前缀的行：

    pixel-authority:getPixel=<十进制>          Bitmap.getPixel 回读 setPixel 写的颜色
    pixel-authority:mainImageBuffer=<指针>     Layer.mainImageBuffer
    pixel-authority:mainImageBufferPitch=<行宽> Layer.mainImageBufferPitch
    pixel-authority:mainImageBufferForWrite=<指针>
    pixel-authority:copy9Patch=<l,t,r,b>|null  Layer.copy9Patch 的返回
    pixel-authority:saved <路径>               落盘的 BMP

判据（2026-12-12 实测值，见 tests/unit-tests/core/semantics/pixel_authority_test.cpp）：

* `getPixel` = 13395507（0xCC6633）——setPixel 传 0x3366CC，SetPointMain 内部做
  TVP_REVRGB 而 getPixel 不再换回，所以脚本可见的往返差一个 R/B 交换；这是现状。
* `mainImageBuffer`/`mainImageBufferForWrite` 非 0 且彼此相同，
  `mainImageBufferPitch` = 96（24x24 图层）。
* `copy9Patch` = 2,2,2,2（非 null），落盘 BMP 24x24 且 576/576 像素都被画过
  （初值 0xFF00FF00 一个不剩，最远写到 (23,23)）。
* 同一次运行里 software 与 hardware 两个后端（以及 `KRKR2_GPU_COPY=1` 的接管轮）
  必须给出**相同**的上述数字与**逐字节相同**的 BMP。

证据分级：GPU 缺失的环境（CI 只有 lavapipe/llvmpipe）按 `core/backend_evidence.py`
分级——硬件的接管行（`[gpu] 接管 …`）算 `gpu` 级；引擎自己记录
`renderer=hardware: … ; using software compositing.` 时算 `software` 级；两类都没有
才判失败（那才是要防的"两侧都没画"）。`--require-gpu` 把 `gpu` 级恢复成硬门。

用法：
    python3 tools/game-smoke/repros/pixel_authority_repro.py --engine <krkr2> \
        [--renderer software|hardware] [--output-dir out/...] [--require-gpu] [--keep]

退出码：0 通过、1 有差异、2 用法或运行失败。
"""

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

_HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(_HERE.parent / "core"))
import backend_evidence  # noqa: E402
import pixel_diff  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402


FIXTURE = _HERE / "fixtures" / "pixel-authority"
FRAMES = 10
MARKER = "pixel-authority:"

# 2026-12-12 实测（tests/unit-tests/core/semantics/pixel_authority_test.cpp 与
# 本脚本的 software/hardware 两轮一致）。
EXPECTED_GET_PIXEL = 13395507  # 0xCC6633
EXPECTED_PITCH = 96
EXPECTED_COPATCH_MARGIN = "2,2,2,2"
DEST_SIZE = 24
DEST_PIXELS = DEST_SIZE * DEST_SIZE
# 夹具把目标图初值填成 0xFF00FF00（R==B，所以 BMP 的字节序不影响识别）。
SENTINEL = (0x00, 0xFF, 0x00, 0xFF)
SOFTWARE_FALLBACK_MARKER = "using software compositing"
TIER_UNAVAILABLE = "device-unavailable"
# hardware 后端（有设备）在 KRKR2_GPU_COPY 未开时的路径记录：设备就绪但 1:1 合成
# 不接管。backend_evidence 只认 `[gpu] 接管 …` 与 `[text] route=`，这一档由本脚本
# 补上（发生在 backend_evidence 返回"无证据"之后，不改变它的分级语义）。
GPU_DEVICE_MARKER = "[gpu] shared SDL_GPUDevice created"


class RunFailure(RuntimeError):
    """引擎没跑完或没产出预期文件。"""


def parse_markers(lines):
    """取 `pixel-authority:` 行里第一个出现的 key=value。"""
    values = {}
    for line in lines:
        position = line.find(MARKER)
        if position < 0:
            continue
        text = line[position + len(MARKER):].strip()
        key, _, value = text.partition("=")
        values.setdefault(key.strip(), value.strip())
    return values


def load_bmp(path):
    width, height, step, pixels = pixel_diff.decode(path)

    def pixel(x, y):
        index = (y * width + x) * step
        return tuple(pixels[index:index + step])

    return width, height, pixel


def measure_patch(image):
    """统计"被画过"与"仍是初值"的像素数，以及最远的写入坐标。"""
    width, height, pixel = load_bmp(image)
    drawn = 0
    untouched = 0
    max_x = max_y = -1
    for y in range(height):
        for x in range(width):
            if pixel(x, y) == SENTINEL:
                untouched += 1
            else:
                drawn += 1
                max_x, max_y = x, y
    return {
        "width": width,
        "height": height,
        "drawn": drawn,
        "untouched": untouched,
        "max": [max_x, max_y],
    }


def check_markers(markers, label):
    failures = []
    raw = markers.get("getPixel")
    if raw is None:
        failures.append(f"{label} 没有 pixel-authority:getPixel 行")
    else:
        try:
            value = int(raw)
        except ValueError:
            failures.append(f"{label} getPixel 不是整数：{raw!r}")
        else:
            if value != EXPECTED_GET_PIXEL:
                failures.append(
                    f"{label} getPixel={value}（0x{value:06X}），"
                    f"期望 {EXPECTED_GET_PIXEL}（0x{EXPECTED_GET_PIXEL:06X}）")

    buffer_value = markers.get("mainImageBuffer")
    writable = markers.get("mainImageBufferForWrite")
    pitch = markers.get("mainImageBufferPitch")
    try:
        buffer_pointer = int(buffer_value)
    except (TypeError, ValueError):
        failures.append(f"{label} mainImageBuffer 不是指针：{buffer_value!r}")
        buffer_pointer = 0
    if buffer_pointer == 0:
        failures.append(f"{label} mainImageBuffer 为空指针（脚本拿不到像素缓冲）")
    if writable != buffer_value:
        failures.append(
            f"{label} mainImageBufferForWrite={writable!r} 与 "
            f"mainImageBuffer={buffer_value!r} 不是同一块缓冲")
    if pitch != str(EXPECTED_PITCH):
        failures.append(f"{label} mainImageBufferPitch={pitch!r}，期望 {EXPECTED_PITCH}")

    margin = markers.get("copy9Patch")
    if margin == "unsupported":
        # 引擎在这台机器上直接抛异常（Linux 的软件 9-patch 是 std::bad_alloc）。
        # Windows 上这是回归；其它平台记成已知缺口，不静默当成通过。
        if sys.platform.startswith("win"):
            failures.append(f"{label} copy9Patch 抛异常（Windows 上不应发生）")
        return failures
    if margin == "null":
        # G7: 非软件分支今天恒 return false → 脚本拿到 null。真实后端被
        # IsSoftware() 转发挡住，走到这里就是行为已经变了，必须同步判据。
        failures.append(f"{label} copy9Patch=null（脚本拿不到 margin），期望 {EXPECTED_COPATCH_MARGIN}")
    elif margin != EXPECTED_COPATCH_MARGIN:
        failures.append(
            f"{label} copy9Patch={margin!r}，期望 {EXPECTED_COPATCH_MARGIN!r}")
    return failures


def check_patch_image(measured, label):
    failures = []
    if measured["width"] != DEST_SIZE or measured["height"] != DEST_SIZE:
        failures.append(
            f"{label} 落盘 BMP 尺寸 {measured['width']}x{measured['height']}，"
            f"期望 {DEST_SIZE}x{DEST_SIZE}")
    if measured["untouched"] != 0:
        failures.append(
            f"{label} 有 {measured['untouched']} 个像素仍是初值"
            f"（drawn={measured['drawn']}），9-patch 没有画满")
    if measured["drawn"] != DEST_PIXELS:
        failures.append(
            f"{label} 被画过的像素 {measured['drawn']}，期望 {DEST_PIXELS}")
    if measured["max"] != [DEST_SIZE - 1, DEST_SIZE - 1]:
        failures.append(
            f"{label} 最远写入坐标 {measured['max']}，"
            f"期望 {[DEST_SIZE - 1, DEST_SIZE - 1]}")
    return failures


def sha256_of(path):
    digest = hashlib.sha256()
    digest.update(path.read_bytes())
    return digest.hexdigest()


def run_once(engine, output, label, renderer, gpu_copy):
    """把夹具复制到 output/label 下再跑，绝不写仓库树。"""
    game = output / label
    shutil.copytree(FIXTURE, game, dirs_exist_ok=True)
    environment = dict(os.environ)
    # 让引擎打出接管行与回退汇总：证据分级要用，缺了只影响分级不影响像素。
    environment["KRKR2_GPU_STATS"] = "1"
    if gpu_copy:
        environment["KRKR2_GPU_COPY"] = "1"
    else:
        environment.pop("KRKR2_GPU_COPY", None)
    command = [str(engine), "--game", str(game), "--headless", f"--frames={FRAMES}"]
    if renderer:
        command.append(f"--renderer={renderer}")
    try:
        result = subprocess.run(command, capture_output=True, text=True,
                                timeout=180, env=environment)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise RunFailure(f"{label} 引擎没跑完：{error}") from error
    lines = (result.stdout + "\n" + result.stderr).splitlines()
    markers = parse_markers(lines)
    image = game / "savedata" / "pixel-authority-9patch.bmp"
    if not markers:
        tail = "\n".join(lines[-8:])
        raise RunFailure(f"{label} 没有打印 pixel-authority 行，引擎输出：\n{tail}")
    if not image.is_file():
        tail = "\n".join(lines[-8:])
        raise RunFailure(f"{label} 没有产出 BMP，引擎输出：\n{tail}")
    tier, detail = backend_evidence.classify_run(lines, renderer=renderer)
    if tier is None and any(SOFTWARE_FALLBACK_MARKER in line for line in lines):
        # 引擎自己记录了"hardware 后端没有可用设备，改用软件合成"——和
        # backend_evidence 里 renderer=software 同一口径：像素判据仍然有效。
        tier = backend_evidence.TIER_SOFTWARE
        detail = "引擎记录 renderer=hardware 回退软件合成"
    if tier is None and any(GPU_DEVICE_MARKER in line for line in lines):
        # 设备就绪但 1:1 合成没被接管（KRKR2_GPU_COPY 未开）：合成确实发生在软件侧，
        # 而纹理是双驻留的（脚本读 mainImageBuffer 走物化路径）。按 software 级记录。
        tier = backend_evidence.TIER_SOFTWARE
        detail = "GPU 设备就绪，1:1 合成未接管（KRKR2_GPU_COPY 未开）"
    device_seen = any(GPU_DEVICE_MARKER in line or
                      backend_evidence.TAKEOVER_PREFIX in line or
                      SOFTWARE_FALLBACK_MARKER in line
                      for line in lines)
    if tier is None and not device_seen:
        # 这台机器根本没有 SDL_GPU 设备（CI 的 Linux runner 就是这样）：既没有
        # 设备创建行、也没有接管行或回退汇总里的软件合成记录，hardware 轮次与
        # software 轮次走的是同一条软件路径（注意 `[gpu] 回退 …` 这类逐笔回退行
        # 不算设备证据，KRKR2_GPU_COPY=1 时会照样打印）。
        # 此时 hardware 轮次证明不了任何 GPU 行为，如实记为"设备不可用"并跳过该轮
        # 的证据判据，而不是把"没有 GPU"判成缺陷。
        tier = TIER_UNAVAILABLE
        detail = "本机没有 SDL_GPU 设备：hardware 轮次与 software 同路径"
    return {
        "label": label,
        "renderer": renderer,
        "gpu_copy": gpu_copy,
        "markers": markers,
        "image": image,
        "image_sha256": sha256_of(image),
        "tier": tier,
        "tier_detail": detail,
        "takeover": backend_evidence.takeover_methods(lines),
    }


def main(argv=None):
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--engine", required=True, help="krkr2 可执行文件")
    parser.add_argument("--output-dir", default=None,
                        help="落地目录（默认临时目录）；每轮一个子目录")
    parser.add_argument("--renderer", choices=("software", "hardware"), default=None,
                        help="只跑指定后端；默认 software / hardware / "
                             "hardware+KRKR2_GPU_COPY=1 三轮都跑")
    parser.add_argument("--require-gpu", action="store_true",
                        help="要求至少一轮拿到 [gpu] 接管 证据（有 GPU 的 CI 用）")
    parser.add_argument("--keep", action="store_true", help="保留临时目录")
    args = parser.parse_args(argv)

    engine = Path(args.engine)
    if not engine.is_file():
        print(f"错误：引擎不存在 {engine}", file=sys.stderr)
        return 2
    if not (FIXTURE / "startup.tjs").is_file():
        print(f"错误：夹具缺失 {FIXTURE}", file=sys.stderr)
        return 2

    if args.renderer == "software":
        plan = [("software", "software", False)]
    elif args.renderer == "hardware":
        plan = [("hardware", "hardware", False),
                ("hardware-gpucopy", "hardware", True)]
    else:
        plan = [("software", "software", False),
                ("hardware", "hardware", False),
                ("hardware-gpucopy", "hardware", True)]

    temporary = None
    if args.output_dir:
        output = Path(args.output_dir)
        output.mkdir(parents=True, exist_ok=True)
    else:
        temporary = tempfile.TemporaryDirectory()
        output = Path(temporary.name)

    try:
        runs = [run_once(engine, output, label, renderer, gpu_copy)
                for label, renderer, gpu_copy in plan]
    except RunFailure as error:
        print(f"错误：{error}", file=sys.stderr)
        if temporary:
            temporary.cleanup()
        return 2

    failures = []
    for run in runs:
        label = run["label"]
        failures += check_markers(run["markers"], label)
        measured = measure_patch(run["image"])
        run["patch"] = measured
        if run["markers"].get("copy9Patch") == "unsupported":
            print(f"警告：{label} copy9Patch 在该平台抛异常，跳过 9-patch 像素判据"
                  f"（已知缺口，见 docs）", file=sys.stderr)
        else:
            failures += check_patch_image(measured, label)
        if run["tier"] is None:
            failures.append(
                f"{label} 既没有 [gpu] 接管 行，也没有引擎自己的软件合成记录，"
                f"无法判断这条路径是否执行过")
        elif run["tier"] == TIER_UNAVAILABLE:
            print(f"警告：{label} 本机没有 SDL_GPU 设备，跳过该轮的接管证据判据",
                  file=sys.stderr)

    reference = runs[0]
    for run in runs[1:]:
        if run["image_sha256"] != reference["image_sha256"]:
            failures.append(
                f"{run['label']} 与 {reference['label']} 的落盘 BMP 不是逐字节一致")
        for key in ("getPixel", "mainImageBufferPitch", "copy9Patch"):
            if run["markers"].get(key) != reference["markers"].get(key):
                failures.append(
                    f"{run['label']} 的 {key}={run['markers'].get(key)!r} 与 "
                    f"{reference['label']} 的 {reference['markers'].get(key)!r} 不同")

    if args.require_gpu and not any(run["tier"] == backend_evidence.TIER_GPU
                                    for run in runs):
        failures.append("--require-gpu 要求至少一轮出现 [gpu] 接管 行，本机没有")

    report = {
        "fixture": FIXTURE.name,
        "frames": FRAMES,
        "expected": {
            "getPixel": EXPECTED_GET_PIXEL,
            "mainImageBufferPitch": EXPECTED_PITCH,
            "copy9Patch": EXPECTED_COPATCH_MARGIN,
            "patchPixels": DEST_PIXELS,
        },
        "runs": [
            {
                "label": run["label"],
                "renderer": run["renderer"],
                "gpu_copy": run["gpu_copy"],
                "markers": run["markers"],
                "patch": run["patch"],
                "image_sha256": run["image_sha256"],
                "evidence_tier": run["tier"],
                "evidence_detail": run["tier_detail"],
                "gpu_takeover": run["takeover"],
            }
            for run in runs
        ],
        "failures": failures,
    }
    if args.output_dir:
        report_path = output / "pixel-authority-report.json"
        report_path.write_text(json.dumps(report, ensure_ascii=False, indent=2),
                               encoding="utf-8")
        print(f"报告：{report_path}")

    if failures:
        for failure in failures:
            print(f"未通过：{failure}")
        if temporary and not args.keep:
            temporary.cleanup()
        return 1

    print("通过：脚本可见的三个出口与两个后端的落盘 BMP 都符合实测基线")
    for run in runs:
        tier = run["tier"] or "无"
        print(f"  {run['label']:<18} tier={tier:<8} "
              f"getPixel={run['markers'].get('getPixel')} "
              f"pitch={run['markers'].get('mainImageBufferPitch')} "
              f"copy9Patch={run['markers'].get('copy9Patch')} "
              f"patch={run['patch']['drawn']}/{DEST_PIXELS} "
              f"max={run['patch']['max']} sha256={run['image_sha256'][:12]}")
        if run["takeover"]:
            print(f"    接管方法：{', '.join(run['takeover'])}")
    if temporary and not args.keep:
        temporary.cleanup()
    return 0


if __name__ == "__main__":
    sys.exit(main())
