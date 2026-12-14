#!/usr/bin/env python3
"""按 games/<id>/steps.json 驱动无头引擎，记录区域哈希与剧情位置。

游戏本体不入库：目录由 KRKR_GAMES_DIR 指向，版本由 manifest.json 里的归档哈希识别。
哈希不符时默认打印 skipped 并退出 0（换版本不是失败），`--unstrict-archives`
显式跳过校验并把实际哈希记进报告，供重压/重打包过的同逻辑变体运行。

游戏目录用 `--game-root` 指定（也可给 `--games-dir`，此时取 `<games-dir>/<manifest.game_dir>`）；
`KRKR_GAMES_DIR` 只作兜底。路径给错按用法错误退 2，版本哈希不符才按 skipped 退 0。
只接受 `smoke-manifest.json` 标记过的独立副本，`--allow-original-game` 显式放行。
副本里的 `savedata/` 有存档时默认拒绝运行（读档会改变初始状态，哈希与帧时间都失真）：
`--allow-savedata` 显式放行并在报告里标注，`--purge-savedata` 只对私有副本清理。
"""

# Path bootstrap: this file lives in a subdirectory of tools/game-smoke.
import sys as _sys
import pathlib as _pathlib

import argparse
import hashlib
import json
import os
import struct
import sys
from pathlib import Path

_ROOT = _pathlib.Path(__file__).resolve().parents[1]
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)

from krkr2_headless import HeadlessClient, HeadlessError  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402
from private_copy import (check_private_copy, is_private_copy,  # noqa: E402
                          savedata_files, savedata_problem)
from private_copy import purge_savedata as purge_savedata_files  # noqa: E402

DATA = Path(__file__).resolve().parents[1] / "games"
KEY_CODES = {"return": 0x0D, "enter": 0x0D, "space": 0x20, "escape": 0x1B}


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def load_json(path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


def bmp_region_hash(path, region):
    """region 为窗口相对坐标 (x, y, w, h)，0–1；返回该区域像素的 SHA256。"""
    raw = Path(path).read_bytes()
    if raw[:2] != b"BM":
        raise ValueError("not a BMP")
    offset = struct.unpack_from("<I", raw, 10)[0]
    width, height = struct.unpack_from("<ii", raw, 18)
    bpp = struct.unpack_from("<H", raw, 28)[0]
    if bpp not in (24, 32):
        raise ValueError(f"unsupported BMP depth: {bpp}")
    stride = ((width * bpp + 31) // 32) * 4
    rx, ry, rw, rh = region
    x0, y0 = int(rx * width), int(ry * abs(height))
    x1, y1 = min(width, x0 + max(1, int(rw * width))), min(abs(height), y0 + max(1, int(rh * abs(height))))
    digest = hashlib.sha256()
    for row in range(y0, y1):
        flip = row if height < 0 else abs(height) - 1 - row
        start = offset + flip * stride + x0 * (bpp // 8)
        digest.update(raw[start:start + (x1 - x0) * (bpp // 8)])
    return digest.hexdigest()


def golden_hash(step, hash_set="hash"):
    """该检查点要断言的黄金值；None 表示只记录。

    同一份 steps.json 里可以同时放多种口径的黄金值（例如 `hash` 给软件合成、
    `hash_gpu` 给 GPU 路径），由 `--hash-set` 选择用哪一个。GPU 合成的像素与软件
    定点混合不是逐位相等，画面回归要用 pixel_diff 按容差判，不靠字节哈希。
    """
    return step.get(hash_set)


def resolve_game(entry, game_root=None, games_dir=None):
    """解析游戏目录：--game-root > --games-dir/<game_dir> > $KRKR_GAMES_DIR/<game_dir>。"""
    game_dir_name = entry.get("game_dir", entry["id"])
    if game_root:
        root = Path(game_root)
        source = "--game-root"
    else:
        parent = games_dir or os.environ.get("KRKR_GAMES_DIR")
        if not parent:
            return None, ("缺少游戏目录：用 --game-root <目录> 或 --games-dir <含 "
                          f"{game_dir_name} 的父目录>")
        root = Path(parent) / game_dir_name
        source = "--games-dir" if games_dir else "KRKR_GAMES_DIR"
    if not root.is_dir():
        return None, (f"{source} 指向的游戏目录不存在：{root}。"
                      f"--games-dir 要指向含 {game_dir_name} 的父目录")
    return root, None


def inspect_archives(root, manifest):
    """登记 manifest 声明归档的实际哈希，不做判定。缺文件时 actual 为 None。"""
    observations = []
    for archive in manifest.get("archives", []):
        path = root / archive["path"]
        present = path.is_file()
        actual = sha256(path) if present else None
        observations.append({
            "path": archive["path"],
            "size": path.stat().st_size if present else None,
            "expected": archive["sha256"],
            "actual": actual,
            "match": present and actual == archive["sha256"],
        })
    return observations


def archive_problem(observations):
    """把不符项拼成说明；全部相符返回 None。"""
    problems = []
    for item in observations:
        if item["match"]:
            continue
        if item["actual"] is None:
            problems.append(f"缺少归档：{item['path']}")
        else:
            problems.append(f"归档哈希不符：{item['path']}\n"
                            f"  manifest {item['expected']}\n  实际     {item['actual']}")
    return "\n".join(problems) or None


def check_archives(root, manifest, unstrict=False):
    """返回 (观测列表, 是否继续)。默认严格：不符即停止并指向跳过开关。"""
    observations = inspect_archives(root, manifest)
    problem = archive_problem(observations)
    if problem is None:
        return observations, True
    if not unstrict:
        print(f"skipped: {problem}")
        print("（版本不同不算失败；确认是逻辑一致的变体后加 --unstrict-archives "
              "跳过校验，实际哈希会记进报告）")
        return observations, False
    print(f"note: {problem}\n  --unstrict-archives：已记录实际哈希，继续运行")
    return observations, True


def savedata_decision(root, allow_savedata, purge_savedata, is_private):
    """存档门禁的纯判定。

    返回 (报告字段, 要打印的消息或 None, 退出码或 None)。退出码为 None 表示继续运行。
    """
    savedata = {"present": False, "allowed": False, "files": [], "purged": []}
    files = savedata_files(root)
    if not files:
        return savedata, None, None
    savedata.update({"present": True, "files": files})
    if purge_savedata:
        if not is_private:
            return (savedata,
                    "refused: --purge-savedata 只对私有副本（含 smoke-manifest.json）"
                    "生效；原始安装里的 savedata 可能是真实存档", 2)
        removed = purge_savedata_files(root)
        savedata.update({"allowed": True, "purged": removed})
        shown = ", ".join(removed[:5]) + ("…" if len(removed) > 5 else "")
        return (savedata,
                f"note: 已删除 savedata 下 {len(removed)} 个存档文件：{shown}", None)
    if allow_savedata:
        savedata["allowed"] = True
        return (savedata,
                "warning: 本次运行包含存档（--allow-savedata）——对拍与基准哈希"
                "可能因此失真", None)
    return savedata, f"refused: {savedata_problem(root, files)}", 2


def run_steps(engine, root, steps, output_dir, hash_set="hash",
              windowed=False, screenshot_target=None):
    shot_target = screenshot_target or ("frame" if windowed else "window")
    results, failures = [], []
    output_dir.mkdir(parents=True, exist_ok=True)
    with HeadlessClient(engine, root, seed=steps.get("seed", 0),
                        engine_args=tuple(steps.get("engine_args") or ()),
                        windowed=windowed,
                        stderr_path=str(output_dir / "engine.err.log")) as client:
        for index, step in enumerate(steps["steps"], 1):
            action = step["action"]
            # 步骤级过滤：同一个 steps.json 也驱动原版 exe
            # （tools/reference-exe/frida/steps_run.py）。`only` 为 "engine" 时
            # 只在本仓库引擎执行（例如只有本引擎需要的 E-mote 解密种子），
            # "reference" 时只在原版执行；缺省两侧都跑。
            only = step.get("only")
            if only is not None:
                targets = [only] if isinstance(only, str) else list(only)
                if "engine" not in targets and "both" not in targets:
                    record = {"index": index, "action": action,
                              "skipped": "only=" + ",".join(map(str, targets))}
                    results.append(record)
                    continue
            record = {"index": index, "action": action}
            try:
                if action == "step":
                    client.step(step.get("frames", 1))
                elif action == "wait_layer":
                    # wait_for_layer 超时只返回 None，不判失败会让后续步骤点空。
                    layer = client.wait_for_layer(step["name"],
                                                  frames=step.get("frames", 600))
                    if layer is None:
                        raise HeadlessError(
                            f"图层 {step['name']!r} 在 {step.get('frames', 600)} 帧内没有可见")
                elif action == "click_layer":
                    client.click_layer(step["name"])
                elif action == "click":
                    # times/frames 让"点消息区推进剧情"能写成一步，避免几十条重复。
                    for _ in range(step.get("times", 1)):
                        client.click(step["x"], step["y"])
                        if step.get("frames"):
                            client.step(step["frames"])
                elif action == "key":
                    code = KEY_CODES.get(step["code"].lower(), step.get("vk"))
                    if code is None:
                        raise ValueError(f"未知按键：{step['code']}")
                    for _ in range(step.get("times", 1)):
                        client.keypress(code)
                        client.step(step.get("frames", 1))
                elif action == "eval":
                    value = client.evaluate(step["script"])
                    record["value"] = value
                elif action == "text":
                    current = client.text() or {}
                    record.update({"storage": current.get("storage"),
                                   "line": current.get("line"),
                                   "text": current.get("text")})
                elif action == "expect_position":
                    text = client.text() or {}
                    storage, line = text.get("storage"), text.get("line")
                    try:
                        line_no = int(line)
                    except (TypeError, ValueError):
                        line_no = 0
                    record.update({"storage": storage, "line": line})
                    if storage != step["storage"] or line_no < step.get("min_line", 0):
                        raise HeadlessError(
                            f"剧情位置不符：期望 {step['storage']}:>={step.get('min_line', 0)}，实际 {storage}:{line}")
                elif action == "checkpoint":
                    image = output_dir / f"checkpoint-{index}-{step['name']}.bmp"
                    client.screenshot(str(image), target=shot_target)
                    actual = bmp_region_hash(image, step["region"])
                    expected = golden_hash(step, hash_set)
                    record.update({"name": step.get("name"), "region": step["region"],
                                   "hash": actual, "golden": expected,
                                   "hash_set": hash_set, "image": image.name,
                                   "asserted": expected is not None})
                    if expected and expected != actual:
                        raise HeadlessError(
                            f"区域哈希不符（{hash_set}）：期望 {expected}，实际 {actual}")
                elif action == "screenshot":
                    image = output_dir / f"shot-{index}-{step['name']}.bmp"
                    client.screenshot(str(image), target=shot_target)
                    record["image"] = image.name
                elif action == "quit":
                    # 取哈希要在 quit 之前：引擎收到 quit 后可能立刻关闭通道。
                    record["frame_hash"] = client.frame_hash()
                    client.quit()
                else:
                    raise ValueError(f"未知动作：{action}")
                if action != "quit":
                    record["frame"] = client.frame_hash()
                record["ok"] = True
            except (HeadlessError, ValueError, KeyError) as exc:
                record.update({"ok": False, "error": str(exc)})
                failures.append(record)
            results.append(record)
            if not record["ok"]:
                break
    return results, failures


def main():
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", help="games/<id> 里的 id")
    parser.add_argument("--engine", required=True, help="krkr2 可执行文件")
    parser.add_argument("--game-root", default=None,
                        help="游戏根目录（独立副本）；优先于 --games-dir")
    parser.add_argument("--games-dir", default=None,
                        help="含 <game_dir> 的父目录")
    parser.add_argument("--allow-savedata", action="store_true",
                        help="副本里已有存档也继续运行（报告会标注本次运行包含存档；"
                             "对拍与基准哈希会因读档而失真，仅用于调试）")
    parser.add_argument("--purge-savedata", action="store_true",
                        help="先删掉私有副本 savedata/ 下的存档再运行（会打印删了什么；"
                             "原始安装目录不允许）")
    parser.add_argument("--allow-original-game", action="store_true",
                        help="允许对原始安装运行（会写入 savedata）")
    parser.add_argument("--unstrict-archives", action="store_true",
                        help="归档哈希不符也继续运行，并把实际哈希记进报告")
    parser.add_argument("--output-dir", default=None)
    parser.add_argument("--hash-set", default="hash",
                        help="检查点用 steps.json 里哪个字段做黄金哈希（默认 hash；"
                             "GPU 路径可用 hash_gpu 之类的只记录字段）")
    parser.add_argument("--windowed", action="store_true",
                        help="建真实窗口运行（默认无头）。帧推进仍由命令驱动，"
                             "适合验证呈现路径与窗口内的速度")
    parser.add_argument("--screenshot-target", choices=("window", "frame"),
                        default=None,
                        help="截图取哪一份像素：window=窗口像素（默认，无头时就是"
                             "引擎帧），frame=引擎软件帧（图层尺寸）。带窗口时用 "
                             "frame 才能与无头录制的检查点哈希直接比较")
    parser.add_argument("--engine-arg", action="append", default=[],
                        metavar="ARG",
                        help="附加给引擎的参数（可重复），例如 "
                             "--engine-arg=--frames=600；"
                             "t9 起不再有 --renderer（GPU 唯一后端）")
    args = parser.parse_args()

    entry_dir = DATA / args.game
    manifest = load_json(entry_dir / "manifest.json")
    steps = load_json(entry_dir / "steps.json")
    if args.engine_arg:
        steps["engine_args"] = [*(steps.get("engine_args") or ()),
                                *args.engine_arg]

    root, problem = resolve_game(manifest, args.game_root, args.games_dir)
    if root is None:
        print(f"usage: {problem}")
        return 2
    archives, proceed = check_archives(root, manifest, args.unstrict_archives)
    if not proceed:
        return 0
    problem = check_private_copy(root, args.allow_original_game)
    if problem:
        print(f"refused: {problem}")
        return 2

    # 存档会让游戏直接读档、改变初始状态：对拍与基准哈希都会失真且不报错。
    savedata, message, code = savedata_decision(
        root, args.allow_savedata, args.purge_savedata, is_private_copy(root))
    if message:
        print(message)
    if code is not None:
        return code

    output_dir = Path(args.output_dir) if args.output_dir else Path("out/game-steps") / args.game
    results, failures = run_steps(args.engine, root, steps, output_dir,
                                  windowed=args.windowed,
                                  hash_set=args.hash_set,
                                  screenshot_target=args.screenshot_target)
    report = {"game": args.game, "game_root": str(root), "archives": archives,
              "hash_set": args.hash_set, "savedata": savedata,
              "steps": results, "passed": not failures, "failed": len(failures)}
    (output_dir / "steps-report.json").write_text(
        json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps({"game": args.game, "passed": report["passed"],
                      "steps": len(results), "failed": len(failures)}, ensure_ascii=False))
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
