# tslm（天神乱漫）

只放数据，不放游戏文件、截图或对白：`manifest.json` 是 `data.xp3` 哈希与预期引擎/分辨率；
`steps.json` 是输入序列与区域检查点。

```sh
python tools/game-smoke/core/run_game.py tslm --source games-local/tslm
python tools/game-smoke/core/run_steps.py tslm --engine <krkr2> \
    --game-root out/game-smoke/tslm/games/tslm
```

步骤（与 `steps.json` 一致）：等 `start` 可见 → settle → 截图 → 点 `start` → 断言
`custom.ks`≥50（实测 158）→ `opening` 区域哈希 → `return` ×6 → 断言 `１.ks`≥1（实测 23）
→ settle 120 帧 → `dialog` 区域哈希 + 截图。

- 区域哈希与引擎版本、字体、缩放相关：更新引擎或改渲染后先跑一次，把新哈希填回
  `steps.json`（`hash` 为 `null` 时只记录）。2026-12-06 因引擎变化重采了 `dialog`，并在它
  前面加 settle——原取样点停在打字中途，字节哈希不稳定。
- `data.xp3` 与 manifest 不符时默认 `skipped` 退 0；确认是逻辑一致的重打包变体再加
  `--unstrict-archives`，实际哈希进 `steps-report.json`。
- 不是 `smoke-manifest.json` 标记过的独立副本时拒绝运行；`run_game.py` 会自己准备干净副本，
  直连原目录只能加 `--allow-original-game`。
- 截图为无头软件帧（BMP/PNG），不含窗口边框，不是窗口截图证据。报告在
  `out/game-smoke/tslm/steps-report.json`。
