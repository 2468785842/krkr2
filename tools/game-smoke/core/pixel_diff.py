"""比较两帧/两组帧的像素差异，用于跨渲染后端对拍。

引擎的软件混合是定点整数加查找表，GPU 是浮点，逐像素哈希不可能相等。
这个工具把"是否一致"换成"差多少"，输出最大单通道差值、超阈像素占比和
差异包围盒，从而区分"只是舍入"和"某块区域完全没画对"。

用法：
    python tools/game-smoke/core/pixel_diff.py A.bmp B.bmp
    python tools/game-smoke/core/pixel_diff.py dirA dirB --threshold 2
    python tools/game-smoke/core/pixel_diff.py dirA dirB --json

退出码：0 在阈值内，1 超出阈值或尺寸不同，2 用法或解码错误。
"""

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from bmp_image import _read_bmp  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402


def decode(path):
    raw = Path(path).read_bytes()
    _, offset, width, rows, bpp, stride, top_down = _read_bmp(raw)
    step = bpp // 8
    pixels = bytearray(width * rows * step)
    for y in range(rows):
        src_row = y if top_down else rows - 1 - y
        start = offset + src_row * stride
        pixels[y * width * step:(y + 1) * width * step] = raw[start:start + width * step]
    return width, rows, step, pixels


def compare(a, b, threshold):
    wa, ha, stepa, pa = decode(a)
    wb, hb, stepb, pb = decode(b)
    if (wa, ha, stepa) != (wb, hb, stepb):
        return {"error": "size mismatch",
                "a": [wa, ha, stepa], "b": [wb, hb, stepb]}
    max_delta = 0
    over = 0
    box = None
    for y in range(ha):
        row = y * wa * stepa
        for x in range(wa):
            i = row + x * stepa
            worst = 0
            for c in range(stepa):
                d = abs(pa[i + c] - pb[i + c])
                if d > worst:
                    worst = d
            if worst > max_delta:
                max_delta = worst
            if worst > threshold:
                over += 1
                if box is None:
                    box = [x, y, x + 1, y + 1]
                else:
                    box[0] = min(box[0], x)
                    box[1] = min(box[1], y)
                    box[2] = max(box[2], x + 1)
                    box[3] = max(box[3], y + 1)
    total = wa * ha
    return {"width": wa, "height": ha, "max_delta": max_delta,
            "over_threshold": over, "total": total,
            "ratio": over / total if total else 0.0, "bbox": box}


def collect(path, suffixes=(".bmp", ".png")):
    p = Path(path)
    if p.is_file():
        return [p]
    if not p.is_dir():
        raise SystemExit(f"no such path: {path}")
    return sorted(f for f in p.iterdir() if f.suffix.lower() in suffixes)


def report(results, args):
    worst = max((r.get("max_delta", 0) for r in results if "error" not in r),
                default=0)
    failed = any(("error" in r) or r.get("over_threshold") for r in results)
    if args.json:
        print(json.dumps({"threshold": args.threshold, "max_delta": worst,
                          "frames": results}, indent=2))
        return 1 if failed else 0
    for r in results:
        if "error" in r:
            print(f"{r['file']}: {r['error']}")
            continue
        print(f"{r['file']}: max_delta={r['max_delta']} "
              f"over={r['over_threshold']}/{r['total']} "
              f"({r['ratio'] * 100:.3f}%) bbox={r['bbox']}")
    print(f"worst max_delta {worst} (threshold {args.threshold})")
    return 1 if failed else 0


def main():
    ensure_utf8_console()
    ap = argparse.ArgumentParser()
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--threshold", type=int, default=2,
                    help="允许的单通道差值上限（默认 2）")
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args()

    single = Path(args.a).is_file() and Path(args.b).is_file()
    files_a = collect(args.a)
    files_b = collect(args.b)
    if single:
        # 单文件比较不看文件名，直接比内容。
        results = [compare(files_a[0], files_b[0], args.threshold)]
        results[0]["file"] = files_a[0].name
        return report(results, args)
    # 两组运行可能在中途失败而产出不同的文件集合；按文件名取交集比较，
    # 缺失的文件单独报出（通常意味着其中一次跑挂了）。
    by_name_a = {f.name: f for f in files_a}
    by_name_b = {f.name: f for f in files_b}
    names_a = set(by_name_a)
    names_b = set(by_name_b)
    missing_a = sorted(names_b - names_a)
    missing_b = sorted(names_a - names_b)
    common = sorted(names_a & names_b)
    if not common:
        print("no common frames to compare")
        return 1

    results = []
    worst = 0
    failed = bool(missing_a or missing_b)
    for name in common:
        fa, fb = by_name_a[name], by_name_b[name]
        r = compare(fa, fb, args.threshold)
        r["file"] = fa.name
        results.append(r)
        if "error" in r:
            failed = True
            continue
        worst = max(worst, r["max_delta"])
        if r["over_threshold"]:
            failed = True

    if missing_a or missing_b:
        failed = True
        if missing_a:
            print(f"only in B: {', '.join(missing_a)}")
        if missing_b:
            print(f"only in A: {', '.join(missing_b)}")
    if args.json:
        print(json.dumps({"threshold": args.threshold, "max_delta": worst,
                          "frames": results, "missing_in_a": missing_a,
                          "missing_in_b": missing_b}, indent=2))
        return 1 if failed else 0
    for r in results:
        if "error" in r:
            print(f"{r['file']}: {r['error']}")
            continue
        print(f"{r['file']}: max_delta={r['max_delta']} "
              f"over={r['over_threshold']}/{r['total']} "
              f"({r['ratio'] * 100:.3f}%) bbox={r['bbox']}")
    print(f"worst max_delta {worst} (threshold {args.threshold})")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
