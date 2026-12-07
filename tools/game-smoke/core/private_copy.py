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
