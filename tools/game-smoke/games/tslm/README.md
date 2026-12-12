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
- 两个检查点各有三套字段：`hash`（默认断言，**Windows 默认字体栈**的实测值）、
  `hash_mac`（**macOS 默认字体栈**的实测值，用 `--hash-set hash_mac` 选）与 `hash_gpu`
  （GPU 合成路径，当前为 `null` 只记录）。后两者的理由见下面两节：字体栈不同则字节哈希不同；
  GPU 的浮点/管线舍入与软件定点混合不是逐字节相等（实测差 1~2 个灰阶），字节哈希只能在
  同一合成路径内用；跨后端要比像素，判据是 `max_delta<=1` 且超阈（>1）像素为 0。
  GPU 侧跑法：`KRKR2_GPU_COPY=1 run_steps.py tslm ... --hash-set hash_gpu`。

### 黄金值按平台分套（字体栈）

**字节哈希跨平台不通用**，它绑定的是「引擎版本 + 选中字体面 + 缩放」。同一段文字在不同平台
落到不同字体面，区域字节就不同，这与渲染对不对无关（实测见
`../../../../.agents/notes/proposed/game-compat/2026-12-12-tslm-checkpoint11-windows-vs-macos.md`）：

| 平台 | 默认字体面 | `dialog` 区域哈希 | `dialog` 整帧哈希 |
|---|---|---|---|
| Windows（当前，微软雅黑） | `Microsoft YaHei UI` / `Microsoft YaHei` | `d66abe91…`（= 本文件默认 `hash`） | `323935136908875092` |
| Windows（2026-12-12 之前，黑体） | `SimHei` | `a14bba9b…`（旧值，已作废） | `4587837566035753839` |
| macOS | 内置 `NotoSansCJK-Regular.ttc` 的 Noto CJK 面 | `8608802e…`（= `hash_mac`） | `4897082180839023005` |

Windows 落到哪个面由引擎决定：`cpp/core/visual/FontImpl.cpp` 的 `TVPInitFontNames` 在 WIN32
分支按候选顺序 `msyh.ttf → msyh.ttc → simhei.ttf` 取第一个能枚举到的（`d6b04635` 起补了
`.ttc`；此前只试 `msyh.ttf`/`simhei.ttf`，而本机雅黑只有 `msyh.ttc`，于是一律落到 `SimHei`），
非 WIN32 平台则落到内置 `NotoSansCJK-Regular.ttc`；游戏脚本写的是 `main/default.tjs` 里的
`kag.chDefaultFace = "ＭＳ ゴシック"`，两边都不装这个面，于是各自回退。
`opening` 检查点是纯画面、没有引擎文字，两平台/两字体都是 `600f7ffe…`，所以那套值各列相同。

**Windows 黄金值因字体栈变化重采过两次（都在 2026-12-12）**：先按 `SimHei` 采成
`a14bba9b…`（t29），引擎补上 `msyh.ttc` 候选、默认面变成微软雅黑后（`d6b04635`）再采成
`d66abe91…`（t38，两次运行同值、检查点 BMP `max_delta=0`）。旧值 `a14bba9b…` 只对「黑体」
那套字体栈成立，**不要拿它当回归基线**；同理，字节哈希既跨平台不通用，也跨字体不通用。

用法：Windows 用默认命令（`hash`）；macOS 加 `--hash-set hash_mac`：

```sh
python tools/game-smoke/core/run_steps.py tslm --engine <krkr2> \
    --game-root out/game-smoke/tslm/games/tslm --hash-set hash_mac
```

2026-12-12 第一次「Windows 重采」定稿（macOS 值不丢、挪到 `hash_mac`）：Windows 侧用
`out/windows/w-g0-clean`（`f3030206`，krkr2.exe sha256 `83D6607C…`）连跑两次，`dialog`
均为 `a14bba9b…`（黑体）、两次检查点 BMP `max_delta=0`，13/13 步通过；同配置
`--renderer=software` 与 `KRKR2_GPU_COPY=1 --renderer=hardware` 的检查点 BMP `max_delta=0`。

2026-12-12 第二次重采（字体栈换成微软雅黑，`d6b04635`）：`out/windows/w-verify` 重建后
（krkr2.exe sha256 前缀 `1AC11A1D8121`）`Font.getList(0)` 从 1 项 `SimHei` 变成
`Microsoft YaHei UI` / `Microsoft YaHei`；`dialog` 变为 `d66abe91…`、整帧
`323935136908875092`，两次运行哈希相同、检查点 BMP `max_delta=0`，13/13 步通过；
`opening` 仍是 `600f7ffe…`（无文字，不受字体影响），`hash_mac` 未动。

**macOS 侧本轮没有机器，未实跑**：`hash_mac` 取自 2026-12-09 的 macOS arm64 记录，本轮只验证了
「同一 Windows 构建 + 内置 Noto 能同时复现 `8608802e…` 与 `4897082180839023005`」。

备选强化（**不设为默认**）：如果在 `engine_args` 里固定
`--default-font=<repo>/assets/NotoSansCJK-Regular.ttc`，两平台都落到同一套 Noto 面，可以共用
`8608802e…` / `4897082180839023005` 一套黄金值（2026-12-12 在 Windows 上实测 13/13 通过）。
代价是**测的不是用户在该平台实际看到的字体栈**：字体枚举/回退本身出问题时这条检查不会报，
所以只在需要跨平台共用一份值时启用，并把上面的「每平台一套」说明一起改掉。

### 重采黄金值

```sh
B=<krkr2>            # 本机构建产物，路径按平台给
G=out/game-smoke/tslm/games/tslm   # run_game.py prepare 出来的独立副本
# 1) 把要重采的那一套 hash 置 null（Windows 改 hash，macOS 改 hash_mac），跑两次软件后端确认确定性
python3 tools/game-smoke/core/run_steps.py tslm --engine $B --game-root $G --output-dir out/game-steps/regen-1
python3 tools/game-smoke/core/run_steps.py tslm --engine $B --game-root $G --output-dir out/game-steps/regen-2
# 2) 两次的 checkpoint 哈希相同、帧逐字节相同（max_delta=0）后，把哈希回填到本平台那个字段
python3 tools/game-smoke/core/pixel_diff.py \
    out/game-steps/regen-1/checkpoint-11-dialog.bmp out/game-steps/regen-2/checkpoint-11-dialog.bmp --threshold 0
# 3) 断言打开后两端都要跑满 13 个动作，再按像素对拍跨后端
python3 tools/game-smoke/core/run_steps.py tslm --engine $B --game-root $G --output-dir out/game-steps/sw --engine-arg=--renderer=software
KRKR2_GPU_COPY=1 python3 tools/game-smoke/core/run_steps.py tslm --engine $B --game-root $G \
    --output-dir out/game-steps/hw --engine-arg=--renderer=hardware --hash-set hash_gpu
python3 tools/game-smoke/core/pixel_diff.py \
    out/game-steps/sw/checkpoint-7-opening.bmp out/game-steps/hw/checkpoint-7-opening.bmp --threshold 1
```

2026-12-08 在 **macOS** 上按上述流程重采（独立构建目录 `out/macos/team-verify`，记录时二进制
sha256 前缀 `29e2cd3b`，软件后端连跑两次哈希与像素均一致；重建后二进制 `d3a3cc44` 复跑同一
黄金值仍然通过，说明重采值不是单次构建的偶然产物）：`opening` 未变（`600f7ffe…`），`dialog`
在 macOS 字体栈下为 `8608802e…`——该值现在就是 `hash_mac`（见上一节），Windows 仍是
`a14bba9b…`。同轮实测的跨后端画面差：`opening` `max_delta=1`、超阈 0（符合判据）；
`dialog` `max_delta=2`、超阈 440/921600（0.048%，bbox 覆盖对白区）——属已知的
`AlphaBlend` 管线 `/255` 与软件 `>>8` 舍入差，不是夹具问题；该步的字节哈希对 GPU 路径
仍不适用，因此 `hash_gpu` 保持 `null`。
- `data.xp3` 与 manifest 不符时默认 `skipped` 退 0；确认是逻辑一致的重打包变体再加
  `--unstrict-archives`，实际哈希进 `steps-report.json`。
- 不是 `smoke-manifest.json` 标记过的独立副本时拒绝运行；`run_game.py` 会自己准备干净副本，
  直连原目录只能加 `--allow-original-game`。
- 截图为无头软件帧（BMP/PNG），不含窗口边框，不是窗口截图证据。报告在
  `out/game-smoke/tslm/steps-report.json`。
