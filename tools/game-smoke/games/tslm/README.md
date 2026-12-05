# tslm（天神乱漫）

只放数据，不放游戏文件、截图或对白：

- `manifest.json`：识别版本用的归档哈希（`data.xp3`）与预期引擎/分辨率。
- `steps.json`：输入序列与检查点；坐标相对窗口（0–1），检查点用区域哈希。

游戏本体放在 `games-local/`（不入库），运行：

```sh
# 推荐：准备独立副本再跑（副本里没有 savedata，标题演出是完整的）
python tools/game-smoke/core/run_game.py tslm --source games-local/tslm
# 在已准备好的副本上重跑步骤
python tools/game-smoke/core/run_steps.py tslm --engine <krkr2> \
    --game-root out/game-smoke/tslm/games/tslm
```

行为：

- `data.xp3` 的 SHA256 与 manifest 不符时打印 `skipped` 并以 0 退出（换版本不算失败）；
  游戏目录/参数给错则按用法错误退 2，不会静默通过。
- 不是 `smoke-manifest.json` 标记过的独立副本时拒绝运行（引擎会把 `savedata/` 写进游戏目录）；
  `run_game.py` 会自己准备副本，直连原目录只能加 `--allow-original-game`。
- 截图为无头合成帧（BMP/PNG），不含窗口边框；它不是窗口截图证据。

## 步骤覆盖的路径

`steps.json` 按当前版本（`data.xp3` 哈希见 manifest）的实际流程走：

1. 起始 `custom.ks:53`，3 次点消息区（`times: 3`）推进到 `custom.ks:107`，此时出现 `start`；
2. 第一次点 `start` → `title.ks:33`，第二次点 `start` → `１.ks:19`（标题是两段式的）；
3. 再点 50 次消息区 → `１.ks:106`，覆盖第一章开头的对话框与转场。

断言：位置用 `expect_position`（`custom.ks>=100`、`title.ks>=1`、`１.ks>=1`、`１.ks>=100`），
画面用两个 `checkpoint`（`opening`、`１.ks:106` 处的 `chapter1`），哈希已填回、按字节比对。

- 区域哈希与引擎版本、主题字体、缩放相关：更新引擎或改渲染后重新跑一次，把新哈希填回
  `steps.json`（`hash` 为 `null` 时只记录不断言）。
- 带 `savedata/` 的目录标题流程不同（会从 `custom.ks:53` 的后续段落开始），区域哈希也可能
  不同；这也是推荐用 `run_game.py` 准备干净副本的原因。

结算报告：`out/game-steps/tslm/steps-report.json`（或 `run_game.py` 的
`out/game-smoke/tslm/steps-report.json`），其中 `passed` 为总判定，`steps[].ok/error` 给出
第一个失败步骤。

已验证的能力与限制见 [游戏验证范围](../../../../docs/reference/game-compatibility.md)。
