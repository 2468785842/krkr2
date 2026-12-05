# games-local

本地私有游戏目录，内容不入库（`.gitignore` 忽略本目录下除本文件外的一切）。

用途：放不想提交的补充素材、额外游戏的 `manifest.json`/`steps.json` 或临时解包目录。
`tools/game-smoke/games/<id>/` 只存可分发的数据（归档哈希、输入序列、检查点），
真实游戏本体不入库；运行器用显式参数指向它，例如：

```sh
# 准备副本并跑（推荐，不会写原始安装的 savedata）
python tools/game-smoke/core/run_game.py tslm --source games-local/tslm
# 或对已有副本跑步骤
python tools/game-smoke/core/run_steps.py tslm --engine <krkr2> --games-dir games-local
```

哈希不符或游戏不存在时，执行器打印 `skipped` 并以 0 退出，不判失败。
