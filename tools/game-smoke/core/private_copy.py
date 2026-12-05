"""独立副本门禁：引擎会把 savedata 写进 --game 指向的目录。

只有 `prepare` 出来、带 `smoke-manifest.json` 的目录才算副本。工具的参数一律走命令行
（`--game-root` / `--source` / `--allow-original-game`），这里只放判定，不读环境变量。
"""

from pathlib import Path

PRIVATE_COPY_MARKER = "smoke-manifest.json"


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
