"""独立副本门禁：引擎会把 savedata 写进 --game 指向的目录。

只有 `prepare` 出来、带 `smoke-manifest.json` 的目录才算副本。工具的参数一律走命令行
（`--game-root` / `--source` / `--allow-original-game`），这里只放判定，不读环境变量。
"""

from pathlib import Path
import os
import shutil

PRIVATE_COPY_MARKER = "smoke-manifest.json"

# 脚本与配置会被插装、热补丁就地改写，必须真复制：硬链接会让这些改动直接落到
# 原始安装上。素材（XP3、图片、音频）只读参与，链接后共享数据、省掉数 GB 复制。
EDITABLE_SUFFIXES = {
    ".tjs", ".ks", ".txt", ".csv", ".json", ".ini", ".xml", ".cfg", ".ksd",
}


def is_private_copy(root):
    return (Path(root) / PRIVATE_COPY_MARKER).is_file()


# savedata/ 里引擎自己写的日志不算存档：它们不影响游戏初始状态。
SAVEDATA_LOG_SUFFIXES = {".log"}


def savedata_files(root):
    """savedata/ 下会被当成存档的文件（排除引擎日志），按相对路径排序。

    对拍与性能采集必须用无存档副本：存档会让游戏启动后直接读档，对话框内容、
    淡入进度甚至标题页都不同，哈希与帧时间都不可比。
    """
    directory = Path(root) / "savedata"
    if not directory.is_dir():
        return []
    files = []
    for path in sorted(directory.rglob("*")):
        if not path.is_file():
            continue
        if path.suffix.lower() in SAVEDATA_LOG_SUFFIXES:
            continue
        files.append(str(path.relative_to(directory)))
    return files


def savedata_problem(root, files=None):
    """返回拒绝原因；None 表示没有会改变初始状态的存档。"""
    files = savedata_files(root) if files is None else files
    if not files:
        return None
    shown = ", ".join(files[:5]) + ("…" if len(files) > 5 else "")
    return (
        f"{Path(root).resolve()}/savedata 里有存档（{len(files)} 个：{shown}）。"
        "存档会改变游戏初始状态（直接读档 / 清除标记不同），对话框内容与帧时间都不再"
        "可比，对拍与基准哈希会失真。请换一份无存档的副本，或加 --allow-savedata 显式"
        "承认本次运行包含存档；私有副本可用 --purge-savedata 清掉（会写明删了什么）。")


def purge_savedata(root):
    """删掉 savedata/ 下的存档（保留目录），返回被删的相对路径列表。

    只应由显式 `--purge-savedata` 调用，并且调用方要先确认是私有副本——真实安装里的
    savedata 可能是用户的存档。
    """
    directory = Path(root) / "savedata"
    removed = []
    if not directory.is_dir():
        return removed
    for path in sorted(directory.rglob("*")):
        if not path.is_file():
            continue
        # 与检测口径一致：引擎日志不算存档，不删（它们会被下一次运行重新写）。
        if path.suffix.lower() in SAVEDATA_LOG_SUFFIXES:
            continue
        removed.append(str(path.relative_to(directory)))
        path.unlink()
    return removed


def check_private_copy(root, allow_original=False):
    """返回拒绝原因；None 表示可以运行。"""
    if allow_original or is_private_copy(root):
        return None
    root = Path(root).resolve()
    return (
        f"{root} 不是独立副本（缺 {PRIVATE_COPY_MARKER}）。引擎会把 savedata 写进游戏目录，"
        f"不能对原始安装运行；用 --allow-original-game 显式放行，或用 "
        f"tools/game-smoke/core/run_game.py <game-id> --source {root} 准备副本。")


def link_or_copy(path, target):
    """优先硬链接，跨卷或文件系统拒绝时回落复制。"""
    try:
        os.link(path, target)
        return "link"
    except OSError:
        shutil.copy2(path, target)
        return "copy"


def stage_file(path, target):
    """素材硬链接，脚本与配置真复制。

    返回 "link" 或 "copy"，供调用方统计。判定按后缀而不是大小：素材再小也链接，
    脚本再大也复制。
    """
    path = Path(path)
    if path.suffix.lower() in EDITABLE_SUFFIXES:
        shutil.copy2(path, target)
        return "copy"
    return link_or_copy(path, target)


def link_tree(source, destination, skip_top=()):
    """按 stage_file 的规则把目录树建到 destination。

    skip_top 里的名字只在顶层排除，用于不随副本带的 savedata/ 与旧 manifest。
    """
    source, destination = Path(source), Path(destination)
    counts = {"link": 0, "copy": 0}
    destination.mkdir(parents=True)
    for root, directories, names in os.walk(source):
        current = Path(root)
        relative = current.relative_to(source)
        (destination / relative).mkdir(parents=True, exist_ok=True)
        if not relative.parts and skip_top:
            directories[:] = [d for d in directories if d not in skip_top]
        for name in names:
            if not relative.parts and name in skip_top:
                continue
            counts[stage_file(current / name, destination / relative / name)] += 1
    return counts
