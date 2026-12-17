# tslm checkpoint 11 区域哈希与 macOS 黄金值不符：字体栈差异，不是渲染缺陷

Status: implemented

> 2026-12-17 生命周期同步：本调查已闭环，随 motionplayer / 游戏兼容专题移入
> `implemented/game-compat/`；未采纳的可选强化与未验证范围仍保留在正文。

> **后续（2026-12-17）**：`assets/` 与随包 Noto 字体已删除，非 Windows 平台改用系统字体
> （macOS 经 CoreText 解析，本机落到 Hiragino Sans GB）。macOS `hash_mac` 的 `dialog` 重采为
> `d81f12a1…`、整帧 `2804717715244668692`，`opening` 仍为 `eca6239c…`，13/13 通过。
> 见[移除随包资源记录](../simplification/2026-12-17-remove-bundled-assets.md)。

> 历史命令：`--renderer` 与软件渲染后端已于 2026-12-15 删除，下文含 `--renderer=software` 的命令
> 仅作历史复现记录；当前实现见[纹理呈现 · 架构决定](../../../../docs/subsystems/render-presentation.md#架构决定gpu-唯一渲染后端)。

> **后续（2026-12-12，`d6b04635`）**：WIN32 字体候选补上了 `msyh.ttc`（顺序
> `msyh.ttf → msyh.ttc → simhei.ttf`），默认面从黑体变微软雅黑，`Font.getList(0)` 从 1 项变
> 2 项。Windows 的 `dialog` 黄金值因此**第二次重采**：`a14bba9b…` → **`d66abe91…`**
> （整帧 `323935136908875092`，两次运行同值、检查点 BMP `max_delta=0`，13/13 步通过）；
> `hash_mac`（`8608802e…` / `4897082180839023005`）不动。本文 §4 的"按 Windows 重采 `hash`"
> 建议已按此执行，"可选强化（两平台共用 Noto）"没有采纳。本节之前的行号与实测是当时的现场。

## 结论

差异由**引擎选中的字体面**造成，不是渲染缺陷，也不是本轮 GPU 改动：

- Windows 上引擎的字体表只有 **1 个面**（`SimHei`），游戏脚本要的 `"ＭＳ ゴシック"` 不在表里，
  `FontSystem::GetBeingFont` 回退到默认面；macOS 走 `FontImpl.cpp` 的非 WIN32 分支，默认面来自
  内置 `NotoSansCJK-Regular.ttc`。同一段文字因此得到不同字形位图，区域字节哈希必然不同。
- 决定性反证：**同一个 Windows 构建**加 `--default-font=assets/NotoSansCJK-Regular.ttc` 后，
  同时命中 macOS 记录的两个值——区域 `8608802e…`、整帧 `4897082180839023005`，且 13/13 步全过。
  ⇒ 光栅与合成管线跨平台逐字节一致，差别只在字体面。
- 差异只在文字：第 1–7 步（含标题画面）逐帧哈希完全相同，**首个差异帧是第 8 步**（第一次按
  return 之后消息窗出现文字）；两字体检查点像素差 `max_delta=253`、超阈 1 像素
  `2965/921600 (0.322%)`、bbox `[353,577,583,611]` 正好是那行文字，图形区域 `max_delta=0`。

## 1. 复跑（固定命令、seed=0、每轮 purge 存档）

```sh
# 默认（Windows 字体表 = SimHei）
python tests/smoke/core/run_steps.py tslm --engine <krkr2> \
    --game-root <副本>/games/tslm --purge-savedata --output-dir out/t28/run1
# 同一场景换字体（复现 macOS 那条路径）
python tests/smoke/core/run_steps.py tslm --engine <krkr2> \
    --game-root <副本>/games/tslm --purge-savedata --output-dir out/t28/run-noto \
    --engine-arg=--default-font=<repo>/assets/NotoSansCJK-Regular.ttc
# 取默认配置的整帧哈希（hash_set 的黄金值为 null，故不拦失败）
python tests/smoke/core/run_steps.py tslm --engine <krkr2> \
    --game-root <副本>/games/tslm --purge-savedata --output-dir out/t28/run-simhei \
    --hash-set hash_gpu
```

| 配置 | 退码 | opening 区域 / 帧 | dialog 区域 / 帧 | 步数 |
|---|---|---|---|---|
| 默认（SimHei）第 1 次 | 1 | `600f7ffe…` ✓ / `5808765315596139332` | `a14bba9b…` / `4587837566035753839` | 11（第 11 步断言失败） |
| 默认 第 2 次 | 1 | 同上 | `a14bba9b…`（**逐字节相同**） | 同上 |
| `--renderer=software` | 1 | 同上 | `a14bba9b…` | 同上 |
| `--renderer=hardware` + `KRKR2_GPU_COPY=1` | 1 | 同上 | `a14bba9b…` | 同上 |
| `--default-font=Noto` 第 1/2 次 | 0 | `600f7ffe…` ✓ / 同上 | `8608802e…` ✓ / `4897082180839023005` | **13/13** |

同一配置两次跑：检查点 BMP `max_delta=0`、整帧哈希相同 ⇒ **稳定值，不是抖动**；
software 与 hardware 的检查点 BMP 也 `max_delta=0` ⇒ 与本轮 GPU 路径无关。

## 2. 判定依据

- **运行时字体事实**（无头 RPC `eval`）：`kag.chDefaultFace = "ＭＳ ゴシック"`（`main/default.tjs:56`
  赋值）；`(new Font()).getList(0)` 默认配置返回 **1 项 = `SimHei`**，加 `--default-font` 后返回
  **9 项 Noto CJK 面、无 SimHei**。
- **代码路径**：`cpp/core/visual/font/FontImpl.cpp:196-236` 的 `TVPInitFontNames` 先试
  `settings.font.defaultFont`，WIN32 分支只试 `file://./c/Windows/Fonts/msyh.ttf` 与
  `simhei.ttf` 并 `break`；本机 `msyh` 只有 `msyh.ttc`（19 704 352 B），没有 `.ttf`，于是落到
  `simhei.ttf`。非 WIN32 平台跳过该分支，落到内置 `NotoSansCJK-Regular.ttc`。
  因此 Windows 只认一个面，macOS 用 Noto —— 游戏请求的日文字体两边都不在表里，但**回退面不同**。
- **像素定位**：SimHei vs Noto 的 `checkpoint-11-dialog.bmp` 差 `max_delta=253`、
  `over=2965/921600`、bbox `[353,577,583,611]`；`checkpoint-7-opening.bmp`（纯画面，无引擎文字）
  `max_delta=0`。
- **逐帧**：第 1–7 步帧哈希两配置相同，第 8 步（`key return×6`，文字首次出现）起不同。

## 3. 为什么不算缺陷

- 同字体重复跑逐字节一致、两后端一致、纯图形区域与 macOS 黄金值逐字节一致；
- 给同一字体后 Windows 复现 macOS 的区域哈希**和**整帧哈希（`4897082180839023005`）；
- 历史同型先例：`2026-12-06` 那个提交同时把 nekopara 的 opening-room 检查点「按 Windows Debug
  重采（原值采自 macOS，区域字节不同）」——跨平台黄金值不通用已被团队处理过一次。
  本案例的 dialog 值也变过三次：`53bcabe1…`(2026-12-05) → `a14bba9b…`(2026-12-06) →
  `8608802e…`(2026-12-09 macOS arm64 重采)。Windows 今天仍复现 `a14bba9b…`，说明它就是
  Windows 侧的稳定签名。

## 4. G9 门限建议：**按 Windows 重采 `hash`**

理由：

1. `run_steps.py` 的黄金值是单字段（`--hash-set` 只是多套值，没有「按平台例外」机制）。保留
   macOS 值当例外，等于让这条 13 步检查在 Windows 上**永远**红；该步的真回归会被淹没，也会养成
   忽略红的习惯。
2. 区域字节哈希本来就绑定引擎版本 + 字体 + 缩放（`games/tslm/README.md` 已写明），跨平台比较
   应该用 `pixel_diff`（`max_delta` / 超阈比例），不是字节哈希。
3. macOS 值不用丢：runner 已支持 `--hash-set`，把 macOS 采的值放 `hash_mac`，`hash` 用 Windows
   值（`a14bba9b…`）；G9 的 Windows 门限命令保持 `run_steps.py tslm …`（默认 `hash`）。

可选强化（需 captain 决策，不在本任务实施）：在 tslm 的 `engine_args` 里固定
`--default-font=<内置 Noto>`，两平台共用 `8608802e…` / `4897082180839023005` 这一套黄金值——
实测可行且 13/13；代价是门限不再覆盖「各平台默认字体」这一环境差异，且要求两平台都带同一份
内置字体资产。

## 5. 附带发现（单独评估，本任务不改）

- ~~WIN32 字体枚举只试 `msyh.ttf`/`simhei.ttf`，不认 `msyh.ttc`~~——**已修**（`d6b04635`：
  候选顺序改为 `msyh.ttf → msyh.ttc → simhei.ttf`，第一个真的枚举出字体的胜出）。
  它确实是文本保真度限制而不是配置问题，修完后所有非 SimHei 的字体请求不再一律落到黑体。
- `kag.chDefaultSize`、`kag.foreGroundLayer` 在这个 KAG 版本不存在，探针里只能取
  `chDefaultFace`；`patch.tjs` 还把 `System.getFontInfoMap` 覆盖成空表，字体可用性只能靠
  `Font.getList` 判断。

## 6. 证据位置

`out/t28/`（不入库）：`run1`、`run2`、`run-sw`、`run-hw`、`run-simhei`、`run-noto`、`run-noto2`
的 `steps-report.json` 与检查点 BMP，`fontprobe*.log`（字体表 dump）。
