#!/usr/bin/env python3
"""一条命令跑真实游戏：准备独立副本 → 无头推进 → PNG 截图 + 文本状态。

    python tests/smoke/core/run_game.py nekopara-vol0 \\
        --source /path/to/NEKOPARA-Vol.0

做的事：
1. 把 `--source`（或 `$KRKR_GAMES_DIR/<game_dir>`）里的 XP3 与 `patch.tjs` 复制成
   独立副本，副本目录名用 manifest 的 `game_dir`；副本里没有 savedata，引擎的写盘
   只落在副本。
2. 用 `games/<id>/steps.json` 驱动无头宿主（JSON-RPC，不建窗口、不截桌面）。
3. 把无头帧（BMP）转成 PNG，并打印剧情位置、帧哈希与产物路径。

只跑引擎软件帧：它证明脚本与渲染管线的状态，不是窗口/菜单/对话框的证据。
"""

# Path bootstrap: this file lives in a subdirectory of tests/smoke.
import sys as _sys
import pathlib as _pathlib

import argparse
import json
import shutil
from pathlib import Path

_ROOT = _pathlib.Path(__file__).resolve().parents[1]
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)

from bmp_image import convert_all  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402
from private_copy import (PRIVATE_COPY_MARKER, is_private_copy,  # noqa: E402
                          link_tree, savedata_files, stage_file)
from run_steps import (DATA, check_archives, load_json, run_steps, sha256)  # noqa: E402

MANIFEST_NAME = "smoke-manifest.json"
DEFAULT_ENGINES = (
    "out/macos/debug/bin/krkr2/krkr2.app/Contents/MacOS/krkr2",
    "out/macos/release/bin/krkr2/krkr2.app/Contents/MacOS/krkr2",
    "out/linux/debug/bin/krkr2",
    "out/windows/debug/bin/krkr2/krkr2.exe",
)


def find_engine(explicit):
    if explicit:
        return Path(explicit)
    repo = _ROOT.parents[1]
    for relative in DEFAULT_ENGINES:
        candidate = repo / relative
        if candidate.is_file():
            return candidate
    return None


def declared_archives(manifest):
    return [archive["path"] for archive in manifest.get("archives", [])]


def declared_copy_dirs(manifest):
    return list(manifest.get("copy_dirs", []))


def prepare_copy(source, destination, archives=(), copy_dirs=()):
    """准备独立副本；已有目录不复用。

    顶层有 XP3 的安装目录只链接归档、patch.tjs 与 manifest 声明的子目录；解包目录
    （没有 XP3）整树链接并排除 savedata/，因为引擎会把存档写进 --game 指向的目录。
    `copy_dirs` 用于必须随副本携带的插件目录（KAG 的 CanLoadPlugin 按文件是否
    存在决定是否加载 motion.tjs，缺 plugin/ 时 E-mote 立绘会走图片路径而消失）。
    """
    source = source.resolve()
    destination = destination.resolve()
    if destination.exists():
        raise SystemExit(f"{destination} 已存在；换 --output-dir 或加 --fresh")
    payload = {"source": str(source), "hook": None}
    if list(source.glob("*.xp3")):
        destination.mkdir(parents=True)
        files = []
        for path in sorted(source.iterdir()):
            if path.is_file() and (path.suffix.lower() == ".xp3" or
                                   path.name.lower() == "patch.tjs"):
                target = destination / path.name
                stage_file(path, target)
                files.append({"name": path.name, "size": target.stat().st_size,
                              "sha256": sha256(target)})
        for name in copy_dirs:
            path = source / name
            if not path.is_dir():
                raise SystemExit(f"manifest copy_dirs 指向的目录不存在：{path}")
            link_tree(path, destination / name)
        payload.update({"mode": "archives", "files": files,
                        "copy_dirs": list(copy_dirs)})
        count = len(files)
    else:
        if not any(source.iterdir()):
            raise SystemExit(f"{source} 是空目录")
        link_tree(source, destination, skip_top=("savedata", MANIFEST_NAME))
        file_count = total = 0
        for path in destination.rglob("*"):
            if path.is_file():
                file_count += 1
                total += path.stat().st_size
        key_files = []
        for name in archives:
            path = destination / name
            if path.is_file():
                key_files.append({"name": name, "size": path.stat().st_size,
                                  "sha256": sha256(path)})
        payload.update({"mode": "directory", "savedata_excluded": True,
                        "file_count": file_count, "bytes": total,
                        "files": key_files})
        count = file_count
    (destination / MANIFEST_NAME).write_text(
        json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")
    return destination, count


COMPARE_KEYS = ("frame", "storage", "line", "hash")


def compare_results(left, right):
    """逐步对拍；返回 (是否一致, 说明行)。只比双方都记录过的字段。"""
    lines = []
    for index, (a, b) in enumerate(zip(left, right), 1):
        if not a.get("ok") or not b.get("ok"):
            bad = a if not a.get("ok") else b
            lines.append("step %d %s: side failed: %s" %
                         (index, bad.get("action"), bad.get("error")))
            return False, lines
        for key in COMPARE_KEYS:
            if key in a and key in b and a[key] != b[key]:
                lines.append("step %d %s: %s left=%r right=%r" %
                             (index, a.get("action"), key, a[key], b[key]))
                return False, lines
    if len(left) != len(right):
        lines.append("step count differs: left=%d right=%d" % (len(left), len(right)))
        return False, lines
    return True, lines


def run_diff(args, manifest, steps, source, output_dir, left_results, left_engine):
    """同一份 steps 在另一引擎上重跑，逐步对拍。"""
    right_engine = Path(args.diff)
    if not right_engine.is_file():
        print(f"usage: --diff 指向的引擎不存在：{right_engine}")
        return 2
    diff_dir = output_dir / "diff"
    right_root = diff_dir / "games" / manifest.get("game_dir", args.game)
    if right_root.exists():
        shutil.rmtree(right_root)
    right_root, count = prepare_copy(source, right_root, declared_archives(manifest),
                                     declared_copy_dirs(manifest))
    print(f"diff: prepared {count} file(s) in {right_root}")
    archives, proceed = check_archives(right_root, manifest, args.unstrict_archives)
    if not proceed:
        return 0
    right_results, right_failures = run_steps(right_engine, right_root, steps, diff_dir,
                                              hash_set=args.hash_set)
    convert_all(diff_dir)
    report = diff_dir / "steps-report.json"
    report.write_text(json.dumps(
        {"game": args.game, "engine": str(right_engine), "game_root": str(right_root),
         "archives": archives, "steps": right_results, "passed": not right_failures},
        ensure_ascii=False, indent=2), encoding="utf-8")
    print(summarize(args.game, right_root, diff_dir, right_results, right_failures,
                    report))
    same, lines = compare_results(left_results, right_results)
    print("diff: " + ("identical" if same else "diverged at first difference:"))
    for line in lines:
        print("  " + line)
    print(f"diff: left={left_engine} right={right_engine}")
    return 0 if same else 1


def summarize(game, root, output_dir, results, failures, report_path):
    lines = [f"game: {game}", f"copy: {root}", f"output: {output_dir}"]
    position = next((r for r in reversed(results)
                     if r["action"] in ("expect_position", "text") and r.get("ok")), None)
    if position:
        lines.append("position: {}:{}".format(position.get("storage"), position.get("line")))
    quit_record = next((r for r in reversed(results) if r["action"] == "quit"), None)
    if quit_record and quit_record.get("frame_hash"):
        lines.append(f"frame_hash: {quit_record['frame_hash']}")
    shots = sorted(p.name for p in Path(output_dir).glob("*.png"))
    if shots:
        lines.append("images: " + ", ".join(shots))
    lines.append(f"report: {report_path}")
    lines.append("result: " + ("passed" if not failures else "FAILED"))
    for failure in failures:
        lines.append("  step {} {}: {}".format(
            failure.get("index"), failure.get("action"), failure.get("error")))
    return "\n".join(lines)


def main():
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("game", help="games/<id> 里的 id")
    parser.add_argument("--source", required=True,
                        help="原始游戏安装目录（含 XP3）")
    parser.add_argument("--engine", default=None, help="krkr2 可执行文件；缺省自动找本仓库构建")
    parser.add_argument("--output-dir", default=None,
                        help="默认 out/game-smoke/<id>")
    parser.add_argument("--fresh", action="store_true",
                        help="删掉已有副本后重新复制（副本必须在输出目录内）")
    parser.add_argument("--diff", default=None, metavar="OTHER_ENGINE",
                        help="再用另一个 krkr2 跑同一份 steps，逐步对拍帧哈希与剧情位置；"
                             "第一处不同即停并以 1 退出")
    parser.add_argument("--unstrict-archives", action="store_true",
                        help="归档哈希不符也继续运行，并把实际哈希记进报告")
    parser.add_argument("--hash-set", default="hash",
                        help="检查点用 steps.json 里的哪个黄金字段（默认 hash；"
                             "macOS 用 hash_mac，GPU 路径可选 hash_gpu）")
    args = parser.parse_args()

    entry_dir = DATA / args.game
    if not (entry_dir / "manifest.json").is_file():
        print(f"没有 games/{args.game}/manifest.json；先按 tests/smoke/README.md 建数据")
        return 2
    manifest = load_json(entry_dir / "manifest.json")
    steps = load_json(entry_dir / "steps.json")

    source = Path(args.source)
    if not source.is_dir():
        print(f"源目录不存在：{source}；用 --source 指到含 XP3 的安装目录或解包目录")
        return 2

    output_dir = Path(args.output_dir) if args.output_dir else Path("out/game-smoke") / args.game
    root = output_dir / "games" / manifest.get("game_dir", args.game)
    if args.fresh and root.exists():
        if output_dir.resolve() not in root.resolve().parents:
            print(f"拒绝删除输出目录之外的路径：{root}")
            return 2
        shutil.rmtree(root)
    if not root.is_dir():
        root, count = prepare_copy(source, root, declared_archives(manifest),
                               declared_copy_dirs(manifest))
        print(f"prepared {count} file(s) in {root}")
    elif not is_private_copy(root):
        print(f"refused: {root} 已存在但不是副本（缺 {PRIVATE_COPY_MARKER}）；"
              "换 --output-dir 或加 --fresh")
        return 2
    else:
        # 复用已有副本时会带着上一轮的存档：读档会让画面与帧时间都变，警告一次
        # （prepare 出来的新副本不含 savedata，所以只在复用分支提示）
        stale = savedata_files(root)
        if stale:
            shown = ", ".join(stale[:5]) + ("…" if len(stale) > 5 else "")
            print(f"warning: 复用副本里有存档（{len(stale)} 个：{shown}）——读档会改变"
                  f"初始画面与帧时间；用 --fresh 重建，或先清掉 {root}/savedata")

    archives, proceed = check_archives(root, manifest, args.unstrict_archives)
    if not proceed:
        return 0

    engine = find_engine(args.engine)
    if engine is None or not engine.is_file():
        print("找不到 krkr2；用 --engine 指定")
        return 2

    output_dir.mkdir(parents=True, exist_ok=True)
    for stale in list(output_dir.glob("*.bmp")) + list(output_dir.glob("*.png")):
        stale.unlink()
    results, failures = run_steps(engine, root, steps, output_dir,
                                  hash_set=args.hash_set)
    report_path = output_dir / "steps-report.json"
    report_path.write_text(json.dumps(
        {"game": args.game, "game_root": str(root), "source": str(source),
         "archives": archives, "steps": results, "passed": not failures,
         "failed": len(failures), "hash_set": args.hash_set},
        ensure_ascii=False, indent=2), encoding="utf-8")
    convert_all(output_dir)
    print(summarize(args.game, root, output_dir, results, failures, report_path))
    if failures:
        return 1
    if not args.diff:
        return 0
    return run_diff(args, manifest, steps, source, output_dir, results, engine)


if __name__ == "__main__":
    raise SystemExit(main())
