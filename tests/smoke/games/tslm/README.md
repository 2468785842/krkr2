# tslm（天神乱漫）

只放数据，不放游戏文件、截图或对白：`manifest.json` 是 `data.xp3` 哈希与预期引擎/分辨率；
`steps.json` 是输入序列与区域检查点。

```sh
python tests/smoke/core/run_game.py tslm --source games-local/tslm   # macOS 加 --hash-set hash_mac
python tests/smoke/core/run_steps.py tslm --engine <krkr2> \
    --game-root out/game-smoke/tslm/games/tslm
```

步骤（与 `steps.json` 一致）：等 `start` 可见 → settle → 截图 → 点 `start` → 断言
`custom.ks`≥50（实测 158）→ `opening` 区域哈希 → `return` ×6 → 断言 `１.ks`≥1（实测 23）
→ settle 120 帧 → `dialog` 区域哈希 + 截图。

- 区域哈希与引擎版本、字体、缩放相关：更新引擎或改渲染后先重采再回填（命令见下）。
  2026-12-06 因引擎变化重采了 `dialog`，并在它前面加 settle——原取样点停在打字中途，
  字节哈希不稳定。
- 两个检查点各有三套字段：`hash`（默认断言，**Windows 默认字体栈**的历史实测值）、
  `hash_mac`（**macOS 默认字体栈**的实测值，用 `--hash-set hash_mac` 选）与 `hash_gpu`
  （历史 GPU 字段，当前为 `null` 只记录）。字体栈不同则字节哈希不同；历史上 GPU 浮点/管线
  舍入与软件定点公式差 1~2 个灰阶，字节哈希只能在同字体栈/同构建内用，跨实现要比像素
  （`max_delta<=1` 且超阈（>1）像素为 0）。GPU 是唯一渲染后端后不再有跨后端对照与
  `--renderer`/`KRKR2_GPU_COPY` 参数：macOS 直接用 `--hash-set hash_mac` 断言。

### 黄金值按平台分套（字体栈）

**字节哈希跨平台不通用**，它绑定的是「引擎版本 + 选中字体面 + 缩放」。同一段文字在不同平台
落到不同字体面，区域字节就不同，这与渲染对不对无关（实测见
`../../../../.agents/notes/implemented/game-compat/2026-12-12-tslm-checkpoint11-windows-vs-macos.md`）：

| 平台 | 默认字体面 | `dialog` 区域哈希 | `dialog` 整帧哈希 |
|---|---|---|---|
| Windows（当前，微软雅黑，GPU-only 2026-12-23 重采） | `Microsoft YaHei UI` / `Microsoft YaHei` | `dbc8d74d…`（= 本文件默认 `hash`） | `1437515593889481602` |
| Windows（2026-12-12 之前，黑体） | `SimHei` | `a14bba9b…`（旧值，已作废） | `4587837566035753839` |
| macOS（当前，系统字体） | CoreText 解析的系统字族（本机 PingFangUI 无法被 FreeType 打开，落到 Hiragino Sans GB） | `d81f12a1…`（= `hash_mac`，2026-12-17 重采） | `2804717715244668692`（2026-12-17） |
| macOS（2026-12-17 之前，内置 Noto） | `NotoSansCJK-Regular.ttc` 的 Noto CJK 面 | `03e7058d…`（旧值，已作废） | `4897082180839023005`（旧值） |

Windows 落到哪个面由引擎决定：`cpp/core/visual/font/FontImpl.cpp` 的 `TVPInitFontNames` 在 Windows
分支按候选顺序 `msyh.ttf → msyh.ttc → simhei.ttf` 取第一个能枚举到的（`d6b04635` 起补了
`.ttc`；此前只试 `msyh.ttf`/`simhei.ttf`，而本机雅黑只有 `msyh.ttc`，于是一律落到 `SimHei`），
其他平台则使用 CoreText / fontconfig / `/system/fonts` 发现的系统字体；游戏脚本写的是
`main/default.tjs` 里的 `kag.chDefaultFace = "ＭＳ ゴシック"`，两边都不装这个面，于是各自回退。
`opening` 检查点是纯画面、没有引擎文字，历史两平台/两字体都是 `600f7ffe…`；2026-12-15 因
`AlphaBlend_d` 早退修正（GPU 对齐 tvpgl，整屏最多差 1）macOS 重采为 `eca6239c…`；
2026-12-23 在 Windows Release + GPU-only 当前树重采同为 `eca6239c…`，`dialog` 重采为
`dbc8d74d…`（两次独立运行检查点 BMP 逐字节一致），旧 Windows `d66abe91…` 已作废。

2026-12-17 移除随包 Noto 字体后，macOS 改用系统字体栈：同一 Release 构建连跑两次 `dialog` 均为
`d81f12a1…`（整帧 `2804717715244668692`），检查点 BMP `max_delta=0`，13/13 步通过；`opening`
仍为 `eca6239c…`。启动日志显示私有 `PingFangUI.ttc` 被 FreeType 拒绝（error 2），随后加载可用的
系统字族 `Hiragino Sans GB`。Windows 的系统字体候选与 `hash` 未变。

**Windows 黄金值因字体栈变化重采过两次（都在 2026-12-12）**：先按 `SimHei` 采成
`a14bba9b…`（t29），引擎补上 `msyh.ttc` 候选、默认面变成微软雅黑后（`d6b04635`）再采成
`d66abe91…`（t38，两次运行同值、检查点 BMP `max_delta=0`）。旧值 `a14bba9b…` 只对「黑体」
那套字体栈成立，**不要拿它当回归基线**；同理，字节哈希既跨平台不通用，也跨字体不通用。

用法：Windows 用默认命令（`hash`）；macOS 加 `--hash-set hash_mac`：

```sh
python tests/smoke/core/run_steps.py tslm --engine <krkr2> \
    --game-root out/game-smoke/tslm/games/tslm --hash-set hash_mac
```

2026-12-12 第一次「Windows 重采」定稿（macOS 值不丢、挪到 `hash_mac`）：Windows 侧用
`out/windows/w-g0-clean`（`f3030206`，krkr2.exe sha256 `83D6607C…`）连跑两次，`dialog`
均为 `a14bba9b…`（黑体）、两次检查点 BMP `max_delta=0`，13/13 步通过；同配置
两次独立 GPU 运行的检查点 BMP `max_delta=0`（t9：GPU 唯一后端）。

2026-12-12 第二次重采（字体栈换成微软雅黑，`d6b04635`）：`out/windows/w-verify` 重建后
（krkr2.exe sha256 前缀 `1AC11A1D8121`）`Font.getList(0)` 从 1 项 `SimHei` 变成
`Microsoft YaHei UI` / `Microsoft YaHei`；当时 `dialog` 为 `d66abe91…`、整帧
`323935136908875092`，两次运行哈希相同、检查点 BMP `max_delta=0`，13/13 步通过；
`opening` 当时仍是 `600f7ffe…`（无文字，不受字体影响），`hash_mac` 未动；2026-12-15
`AlphaBlend_d` 早退修正后 `hash_mac` 的 opening 重采为 `eca6239c…`。2026-12-23 在
Windows Release（GPU-only 当前树，`cb7aee2a` 上方 P0 工作树）用同一引擎重采：
`opening = eca6239c…`、`dialog = dbc8d74d…`；同一副本两次独立运行（`--purge-savedata`）
四张 BMP `pixel_diff --threshold 0` 全部 `max_delta=0`，13/13 步通过，详见
`.agents/reports/2026-12-23-windows-gpu-p0.json`。

**历史记录**：`8608802e…` / `4897082180839023005` 是内置 Noto 时期 macOS 的旧值，已随字体资产
移除作废；当前基准见上表。

备选强化（历史）：曾经用 `--default-font` 固定仓库内置的 Noto 文件让两平台共用一套哈希；该资产已
删除，现在如需固定字体请传入用户自己的字体文件，并自行重采对应平台的黄金值。

### 重采黄金值

```sh
B=<krkr2>            # 本机构建产物，路径按平台给
G=out/game-smoke/tslm/games/tslm   # run_game.py prepare 出来的独立副本
# 1) 把要重采的那一套 hash 置 null（Windows 改 hash，macOS 改 hash_mac），同构建跑两次确认确定性
python3 tests/smoke/core/run_steps.py tslm --engine $B --game-root $G --output-dir out/game-steps/regen-1 --hash-set hash_mac
python3 tests/smoke/core/run_steps.py tslm --engine $B --game-root $G --output-dir out/game-steps/regen-2 --hash-set hash_mac
# 2) 两次的 checkpoint 哈希相同、帧逐字节相同（max_delta=0）后，把哈希回填到本平台那个字段
python3 tests/smoke/core/pixel_diff.py \
    out/game-steps/regen-1/checkpoint-11-dialog.bmp out/game-steps/regen-2/checkpoint-11-dialog.bmp --threshold 0
# 3) 回填后断言打开，跑满 13 个动作；GPU 是唯一后端，不再有 --renderer / 跨后端对照
```

2026-12-08 在 **macOS** 上按上述流程重采（独立构建目录 `out/macos/team-verify`，记录时二进制
sha256 前缀 `29e2cd3b`，连跑两次哈希与像素均一致；重建后二进制 `d3a3cc44` 复跑同一黄金值仍然
通过，说明重采值不是单次构建的偶然产物）：`opening` 未变（`600f7ffe…`），`dialog` 在 macOS
字体栈下为 `8608802e…`——该值当时就是 `hash_mac`；2026-12-15 重采后 macOS `hash_mac` 曾为
`03e7058d…`；2026-12-17 移除内置 Noto、改用系统字体后重采为 `d81f12a1…`，`opening` 仍为
`eca6239c…`。同轮的历史双后端画面差：
`opening` `max_delta=1`、超阈 0；`dialog` `max_delta=2`、超阈 440/921600（0.048%）——属已知的
`AlphaBlend` 管线 `/255` 与软件 `>>8` 舍入差；软件后端与 GPU 路径的 `hash_gpu` 字段现已作废
（保持 `null`），当前 GPU-only 回归用 `hash_mac` 与重复运行逐字节一致。
- `data.xp3` 与 manifest 不符时默认 `skipped` 退 0；确认是逻辑一致的重打包变体再加
  `--unstrict-archives`，实际哈希进 `steps-report.json`。
- 不是 `smoke-manifest.json` 标记过的独立副本时拒绝运行；`run_game.py` 会自己准备干净副本，
  直连原目录只能加 `--allow-original-game`。
- 截图为无头软件帧（BMP/PNG），不含窗口边框，不是窗口截图证据。报告在
  `out/game-smoke/tslm/steps-report.json`。
