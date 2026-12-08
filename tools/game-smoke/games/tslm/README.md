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

- 区域哈希与引擎版本、字体、缩放相关：更新引擎或改渲染后先重采再回填（命令见下）。
  2026-12-06 因引擎变化重采了 `dialog`，并在它前面加 settle——原取样点停在打字中途，
  字节哈希不稳定。
- 两个检查点各有两个字段：`hash`（软件合成路径的黄金值，默认断言）与 `hash_gpu`
  （GPU 合成路径，当前为 `null` 只记录）。理由是 GPU 的浮点/管线舍入与软件定点混合不是
  逐字节相等（实测差 1~2 个灰阶），字节哈希只能在同一合成路径内用；跨后端要比像素，
  判据是 `max_delta<=1` 且超阈（>1）像素为 0。GPU 侧跑法：
  `KRKR2_GPU_COPY=1 run_steps.py tslm ... --hash-set hash_gpu`。

### 重采黄金值

```sh
B=<krkr2>            # 本机构建产物，路径按平台给
G=out/game-smoke/tslm/games/tslm   # run_game.py prepare 出来的独立副本
# 1) 把 steps.json 的两个 hash 置 null，跑两次软件后端确认确定性
python3 tools/game-smoke/core/run_steps.py tslm --engine $B --game-root $G --output-dir out/game-steps/regen-1
python3 tools/game-smoke/core/run_steps.py tslm --engine $B --game-root $G --output-dir out/game-steps/regen-2
# 2) 两次的 checkpoint 哈希相同、帧逐字节相同（max_delta=0）后，把哈希回填 steps.json
python3 tools/game-smoke/core/pixel_diff.py \
    out/game-steps/regen-1/checkpoint-11-dialog.bmp out/game-steps/regen-2/checkpoint-11-dialog.bmp --threshold 0
# 3) 断言打开后两端都要跑满 13 个动作，再按像素对拍跨后端
python3 tools/game-smoke/core/run_steps.py tslm --engine $B --game-root $G --output-dir out/game-steps/sw --engine-arg=--set=renderer=software
KRKR2_GPU_COPY=1 python3 tools/game-smoke/core/run_steps.py tslm --engine $B --game-root $G \
    --output-dir out/game-steps/hw --engine-arg=--set=renderer=hardware --hash-set hash_gpu
python3 tools/game-smoke/core/pixel_diff.py \
    out/game-steps/sw/checkpoint-7-opening.bmp out/game-steps/hw/checkpoint-7-opening.bmp --threshold 1
```

2026-12-08 按上述流程重采（独立构建目录 `out/macos/team-verify`，记录时二进制 sha256 前缀
`29e2cd3b`，软件后端连跑两次哈希与像素均一致；重建后二进制 `d3a3cc44` 复跑同一黄金值仍然
通过，说明重采值不是单次构建的偶然产物）：`opening` 未变（`600f7ffe…`），`dialog` 从
`a14bba9b…` 更新为 `8608802e…`。同轮实测的跨后端画面差：`opening` `max_delta=1`、超阈 0（符合判据）；
`dialog` `max_delta=2`、超阈 440/921600（0.048%，bbox 覆盖对白区）——属已知的
`AlphaBlend` 管线 `/255` 与软件 `>>8` 舍入差，不是夹具问题；该步的字节哈希对 GPU 路径
仍不适用，因此 `hash_gpu` 保持 `null`。
- `data.xp3` 与 manifest 不符时默认 `skipped` 退 0；确认是逻辑一致的重打包变体再加
  `--unstrict-archives`，实际哈希进 `steps-report.json`。
- 不是 `smoke-manifest.json` 标记过的独立副本时拒绝运行；`run_game.py` 会自己准备干净副本，
  直连原目录只能加 `--allow-original-game`。
- 截图为无头软件帧（BMP/PNG），不含窗口边框，不是窗口截图证据。报告在
  `out/game-smoke/tslm/steps-report.json`。
