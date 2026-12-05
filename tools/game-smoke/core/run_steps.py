#!/usr/bin/env python3
"""按 games/<id>/steps.json 驱动无头引擎，记录区域哈希与剧情位置。

游戏本体不入库：目录由 KRKR_GAMES_DIR 指向，版本由 manifest.json 里的归档哈希识别。
游戏不存在或哈希不符时打印 skipped 并以 0 退出（换版本不是失败）。

游戏目录用 `--game-root` 指定（也可给 `--games-dir`，此时取 `<games-dir>/<manifest.game_dir>`）；
`KRKR_GAMES_DIR` 只作兜底。路径给错按用法错误退 2，版本哈希不符才按 skipped 退 0。
只接受 `smoke-manifest.json` 标记过的独立副本，`--allow-original-game` 显式放行。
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
from private_copy import check_private_copy  # noqa: E402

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


def verify_archives(root, manifest):
    for archive in manifest.get("archives", []):
        path = root / archive["path"]
        if not path.is_file():
            return f"缺少归档：{path}"
        actual = sha256(path)
        if actual != archive["sha256"]:
            return f"归档哈希不符：{path}\n  manifest {archive['sha256']}\n  实际     {actual}"
    return None


def run_steps(engine, root, steps, output_dir):
    results, failures = [], []
    output_dir.mkdir(parents=True, exist_ok=True)
    with HeadlessClient(engine, root, seed=steps.get("seed", 0)) as client:
        for index, step in enumerate(steps["steps"], 1):
            action = step["action"]
            record = {"index": index, "action": action}
            try:
                if action == "step":
                    client.step(step.get("frames", 1))
                elif action == "wait_layer":
                    client.wait_for_layer(step["name"], frames=step.get("frames", 600))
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
                    client.screenshot(str(image))
                    actual = bmp_region_hash(image, step["region"])
                    record.update({"name": step.get("name"), "region": step["region"],
                                   "hash": actual, "image": image.name,
                                   "asserted": step.get("hash") is not None})
                    if step.get("hash") and step["hash"] != actual:
                        raise HeadlessError(f"区域哈希不符：期望 {step['hash']}，实际 {actual}")
                elif action == "screenshot":
                    image = output_dir / f"shot-{index}-{step['name']}.bmp"
                    client.screenshot(str(image))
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
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", help="games/<id> 里的 id")
    parser.add_argument("--engine", required=True, help="krkr2 可执行文件")
    parser.add_argument("--game-root", default=None,
                        help="游戏根目录（独立副本）；优先于 --games-dir")
    parser.add_argument("--games-dir", default=None,
                        help="含 <game_dir> 的父目录")
    parser.add_argument("--allow-original-game", action="store_true",
                        help="允许对原始安装运行（会写入 savedata）")
    parser.add_argument("--output-dir", default=None)
    args = parser.parse_args()

    entry_dir = DATA / args.game
    manifest = load_json(entry_dir / "manifest.json")
    steps = load_json(entry_dir / "steps.json")

    root, problem = resolve_game(manifest, args.game_root, args.games_dir)
    if root is None:
        print(f"usage: {problem}")
        return 2
    problem = verify_archives(root, manifest)
    if problem:
        print(f"skipped: {problem}")
        return 0
    problem = check_private_copy(root, args.allow_original_game)
    if problem:
        print(f"refused: {problem}")
        return 2

    output_dir = Path(args.output_dir) if args.output_dir else Path("out/game-steps") / args.game
    results, failures = run_steps(args.engine, root, steps, output_dir)
    report = {"game": args.game, "game_root": str(root), "steps": results,
              "passed": not failures, "failed": len(failures)}
    (output_dir / "steps-report.json").write_text(
        json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps({"game": args.game, "passed": report["passed"],
                      "steps": len(results), "failed": len(failures)}, ensure_ascii=False))
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
