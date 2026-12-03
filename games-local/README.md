# games-local

本地私有游戏目录，内容不入库（`.gitignore` 忽略本目录下除本文件外的一切）。

用途：放不想提交的补充素材、额外游戏的 `manifest.json`/`steps.json` 或临时解包目录。
`tools/game-smoke/games/<id>/` 只存可分发的数据（归档哈希、输入序列、检查点），
真实游戏本体一律通过环境变量 `KRKR_GAMES_DIR` 指向，例如：

```sh
export KRKR_GAMES_DIR="$PWD/games-local"
python tools/game-smoke/core/run_steps.py tslm
```

哈希不符或游戏不存在时，执行器打印 `skipped` 并以 0 退出，不判失败。
