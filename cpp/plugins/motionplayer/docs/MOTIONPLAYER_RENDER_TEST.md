# MotionPlayer 渲染调试与测试跑法

> **文档索引：** [`README.md`](README.md)  
> **版本：** 2026-06-08  
> **夹具：** `tests/unit/data/emote/e-mote3.0バニラパジャマa.psb`（decrypt seed `742877301`）
> **一键脚本：** `tests/test_files/render/run.sh`（该脚本不在仓库中，仅历史记录）\
> **可见性日志字段：** [`MOTIONPLAYER_DRAW_VISIBILITY.md`](MOTIONPLAYER_DRAW_VISIBILITY.md)  
> **矩阵 / lim：** [`MOTIONPLAYER_MATRIX_PIPELINE.md`](MOTIONPLAYER_MATRIX_PIPELINE.md)、[`MOTIONPLAYER_TVP_COORDINATES.md`](MOTIONPLAYER_TVP_COORDINATES.md)

本文说明如何在 **macOS Debug** 下编译 motionplayer、用最小 `startup.tjs` 启动 KrKr2 窗口、读 `G_PluginLog` 渲染日志，以及跑 Catch2 离屏回归。

---

## 1. 目录与前置

| 路径 | 用途 |
|------|------|
| `tests/test_files/render/startup.tjs` | 最小 Emote 可见性调试（1280×720 窗口，单帧 `progress`+`draw`） |
| `tests/test_files/render/run.sh` | 编译 / 启动 / 单测封装 |
| `tests/test_files/render/krkr_render.log` | 默认重定向的 KrKr2 标准输出（含 SDL_Log） |
| `tests/unit/data/emote/*.psb` | PSB 夹具 |
| `tests/unit/plugins/motionplayer-dll` | C++ 离屏 `drawToBitmap` 回归 |

**首次使用前：**

1. 在仓库根目录配置并构建 Debug（见 §2）。
2. 打开 `startup.tjs`，把 `kPsbPath` 改成你本机仓库里的 PSB **绝对路径**（或确认 `Storages.isExistentStorage` 能通过）。
3. （可选）在 `startup.tjs` 里取消注释 `Timer` 与 `global.__emoteTest*`，否则只画 **一帧**（适合看首帧日志）。

---

## 2. 编译

在仓库根目录：

```bash
cmake --preset="macos-debug"
cmake --build out/macos/debug --target krkr2 motionplayer-dll
```

产物：

- 可执行：`out/macos/debug/bin/krkr2/krkr2.app/Contents/MacOS/krkr2`
- 单测：`out/macos/debug/tests/unit/plugins/motionplayer-dll`

**调试开关（运行时环境变量，无需重编）：**

本仓库 `cpp/plugins/motionplayer/` 只识别三个环境变量开关，**没有** `EMOTE_DRAW_DEBUG*`
系列编译宏，也没有 `EmoteDrawDebug.h`：

| 变量 | 含义 |
|---|---|
| `KRKR2_MOTION_DEBUG_RECT=1` | 详细路由/渲染项/裁剪日志，**并往 Layer 主图像写 240×240 红块**（会污染截图） |
| `KRKR2_MOTION_DISABLE_CHILD_MERGE=1` | 关闭 `nodeType` 3/4 子 motion 合并，用于 A/B 复现旧行为 |
| `KRKR2_MOTION_DUMP_PARAMS=1` | 转储参数表条目 |

用法：

```bash
KRKR2_MOTION_DEBUG_RECT=1 ./out/macos/debug/bin/krkr2/krkr2.app/Contents/MacOS/krkr2
```

日志经 `G_PluginLog` 输出。字段与判读见
[`MOTIONPLAYER_DRAW_VISIBILITY.md`](MOTIONPLAYER_DRAW_VISIBILITY.md) §3。

循环里的诊断不再逐帧逐项各写一行：它们进入 `detail::MotionDebugAggregate`，按 key 累加
`count/first/last`，在动作切换、`Player` 析构或累计 4096 条后以
`motion debug summary: …` 的形式各打一行。渲染项清单（含 `node`/`label`）仍是每个 player
打一次；节点树（含 `clip/origin/slot(ox,oy,w,h)`）改为每个 player 每条 motion 打一次。
同一 360 帧场景的 `motion debug` 行数从 47220 降到 798。

> 旧版本文要求用 `-DEMOTE_DRAW_DEBUG_CENTER=1` 等 CMake 选项开启居中贴片探针，
> 该功能对应上游 sdl3 参考实现，本仓库未移植，不要据此改 CMake。

---

## 3. 窗口 render 测试（KrKr2 + startup.tjs）

### 3.1 推荐：`run.sh`

```bash
cd /path/to/krkr2
./tests/test_files/render/run.sh build    # 仅编译
./tests/test_files/render/run.sh run      # 前台跑窗口，日志 → krkr_render.log
./tests/test_files/render/run.sh run-bg   # 后台 8s 后 kill（CI/快速采样）
./tests/test_files/render/run.sh test     # motionplayer-dll 离屏回归
./tests/test_files/render/run.sh test    # 离屏回归；调试时另设 KRKR2_MOTION_DEBUG_RECT=1
```

环境变量（可选）：

| 变量 | 默认 | 说明 |
|------|------|------|
| `KRKR2_BUILD_DIR` | `out/macos/debug` | CMake 构建目录 |
| `KRKR2_RENDER_LOG` | `tests/test_files/render/krkr_render.log` | KrKr2  stdout/stderr |
| `KRKR2_RENDER_BG_SEC` | `8` | `run-bg` 存活秒数 |

### 3.2 手动启动

```bash
KRKR=out/macos/debug/bin/krkr2/krkr2.app/Contents/MacOS/krkr2
STARTUP=/path/to/krkr2/tests/test_files/render/startup.tjs

cd tests/test_files/render && /path/to/krkr2.app/Contents/MacOS/krkr2 \
  > krkr_render.log 2>&1
```

说明：

- 在 **`tests/test_files/render`** 目录下启动，使引擎加载同目录的 `startup.tjs`（KrKr2 对 `-startup` 参数解析与 XP3 冲突，故 `run.sh` 用 `cd` + 本地 `startup.tjs`）。
- 日志里应出现：`Loading startup script: .../tests/test_files/render/startup.tjs`。
- `Plugins.link("emoteplayer.dll")`：引擎侧模块名仍为 `emoteplayer.dll`，实现链在静态库 `motionplayer` 中。

### 3.3 日志里看什么

开启 `KRKR2_MOTION_DEBUG_RECT=1` 后，`PlayerRenderItems.cpp` / `PlayerRenderTargets.cpp` /
`PlayerDrawDispatch.cpp` 会经 `G_PluginLog` 输出渲染项数量、画布尺寸、裁剪拒绝原因与源缺失键。
**注意同一开关还会向 Layer 主图像画 240×240 红块**，截图对比前必须关闭。

| 现象 | 建议 |
|------|------|
| 渲染项为 0 | 子 motion 合并是否被关掉（`KRKR2_MOTION_DISABLE_CHILD_MERGE`）→ §2.7.2 |
| paintBox 全为 `[1,1,-1,-1]` | 逐项判空导致无子层 → 同上 |
| 三角形远大于画布 | `drawAffineMatrix` 取逆方式、`patchTransforms` 顺序 → 矩阵文档 |
| 画布尺寸与预期不符 | 先查 `queryLayerCanvasSize`，取不到才回退 `activeMotion` 尺寸 |
| 透明底什么都看不见 | `AffineBlt` 的 `hda`；`Fill(0)` 后须 `hda=false` |
| 画面出现红色方块 | 这是 `KRKR2_MOTION_DEBUG_RECT` 本身的效果，不是渲染错误 |

更全说明见 [`MOTIONPLAYER_DRAW_VISIBILITY.md` §3](MOTIONPLAYER_DRAW_VISIBILITY.md)。

### 3.4 与正式游戏脚本的差异

`startup.tjs` **未**走 `AffineSourceMotion.tjs` 完整链（无每帧 `setDrawAffineTranslateMatrix`）。排查游戏内问题时，应在 `draw` 前保证：

1. `player.progress(dt)`
2. `player.setDrawAffineTranslateMatrix(1,0,0,1,0,0)`（或脚本实际仿射）
3. `player.draw(adaptor)` — C++ 内 `PlayerDrawDispatch` 会重建渲染项并应用 `drawAffineMatrix`

---

## 4. C++ 离屏单元测试（无窗口）

```bash
out/macos/debug/tests/unit/plugins/motionplayer-dll \
  "motionplayer drawToBitmap alpha bbox regression" -s
```

| 用例 | 作用 |
|------|------|
| `motionplayer drawToBitmap alpha bbox regression` | PSB `screenSize` 800×1080 离屏，统计非透明像素与 bbox |
| `motionplayer drawToBitmap produces visible pixels` | 仅 INFO `visiblePixels` |
| `motionplayer minimal chain via TJS script` | 执行 `tests/unit/data/emote/motionplayer_render.tjs` |

**SKIP：** `visiblePixels=0` 表示矩阵/tess 路径仍无输出；修好后用 `-s` 看 `bbox=`，必要时更新用例内 `kMinVisiblePixels` 等常量。

**E-mote 变量种子（`emote_varlist_seed_test.cpp`，独立目标 `motionplayer_varlist_seed_tests`，
标签 `[varlist-zero-seed]`，**已知失败**，不并入 blink 套件）：** 用真实夹具
`tests/unit/data/emote/e-mote3.0バニラパジャマa.psb` 走 `Player::loadFromSnapshot`，断言 `variableList`
的 14 个标签 `getVariable == 0`。依据是参照 `krkrsdl3@78ed499 plugins/emoteplayer/emotefile.cpp:1050-1062`
把 `_varList` 的每个 key 插成 `0.0f`；`variableList` 是「带标签的量程表」（`face_eye_open`：
`-10 驚き … 0 通常 … 10 閉じ … 30 特殊1`），不是关键帧序列，首项不是默认值。

```sh
out/windows/debug/tests/unit/plugins/motionplayer/motionplayer_varlist_seed_tests.exe
```

**读 `KRKR2_MOTION_TRACE_TLST` 的 `tlparam` 时：** 打印的是归一化刻度
`(clamp(raw) - rangeBegin) * rangeScale`，不是脚本 `getVariable` 的原值。`全体構造` 的参数范围
`[-30,30]/division 60`，所以 `30.000` 表示 raw 0；`face_eye_open` 范围 `[-10,50]`，`10.000` 表示 raw 0
（「通常」）。要脚本口径的值用 TJS `EmotePlayer.getVariable(label)`，或自己减 `rangeBegin`。

**环境变量：**

- `KRKR2_MOTIONPLAYER_TEST_PSB` — 覆盖默认 PSB 路径（见下文 §9）。
- `KRKR2_MOTIONPLAYER_PREPARE_TIMEOUT_MS` — `motionplayer-render` 类单测超时（防挂死回归）。

---

## 5. 分层排查顺序

```mermaid
flowchart TD
    A[编译 Debug] --> B{run.sh test 通过?}
    B -->|是| C[run.sh run 看窗口 + KRKR2_MOTION_DEBUG_RECT=1]
    B -->|否| D[查渲染项数量与 paintBox]
    D --> E{渲染项为 0 或被裁空?}
    E -->|是| F[查子 motion 合并 / buildSourceCandidates]
    E -->|否| G[查 drawAffineMatrix 取逆 / AffineBlt hda]
    C --> H{画面有东西?}
    H -->|否| D
```

1. **单测** — 固定 800×1080、无 Layer 仿射，最快回归 tess。  
2. **离屏 + 红块** — 用 `KRKR2_MOTION_DEBUG_RECT=1` 区分「离屏没画」与「画了没合成」。
3. **render 窗口** — 1280×720、`EmotePlayer` 离屏绘制。  
4. **游戏 Affine 链** — `MOTIONPLAYER_MATRIX_PIPELINE.md` § AffineSourceMotion。

---

## 6. IDE / CLion

1. **Executable：** `out/macos/debug/bin/krkr2/krkr2.app/Contents/MacOS/krkr2`  
2. **Program arguments：** `-startup $ProjectFileDir$/tests/test_files/render/startup.tjs`  
3. **Working directory：** 仓库根 `$ProjectFileDir$`（与 `Storages` / 日志路径一致）  
4. **Unit test：** Catch2 目标 `motionplayer-dll`，过滤器 `motionplayer drawToBitmap*`

---

## 7. 相关文档

完整索引见 **[`README.md`](README.md)**。常用：`MOTIONPLAYER_DRAW_VISIBILITY.md`、`MOTIONPLAYER_MATRIX_PIPELINE.md`；上游参考源码在 `out/upstream/krkrsdl3/plugins/emoteplayer/`（本地检出，不入库）。

---

## 8. 常见问题

**Q: `PSB not found`**  
A: 修改 `startup.tjs` 的 `kPsbPath` 为本地绝对路径。

**Q: 窗口一闪就关 / 只一帧**  
A: 启用 `Timer`（`startup.tjs` 底部注释块）并保留 `global.__emoteTestWin` 等防 GC。

**Q: 开了 `KRKR2_MOTION_DEBUG_RECT=1` 却没看到日志**  
A: 确认链接的是刚编译的 `motionplayer`，且该变量在启动进程的环境里确实存在（Windows 用 `$env:KRKR2_MOTION_DEBUG_RECT=1`）。

**Q: `create motionWorkLayer failed`**  
A: 无 `Motion.Player` 工作层时可能出现，最小 Emote 测试通常可忽略。

**Q: 单测与窗口结论不一致**  
A: 单测直接 `drawToBitmap`，`lim` = PSB `screenSize`（800×1080）；窗口路径的画布取自目标 Layer（`queryLayerCanvasSize`，取不到才回退 `activeMotion` 尺寸），仿射在逐顶点阶段应用。

---

## 9. 附录：测试策略与分层目标

> 原独立文档 `motionplayer-render-test-feasibility.md` 已并入本节。

### 9.1 目标优先级

| 优先级 | 目标 | 可自动化 |
|--------|------|----------|
| P0 | `motionplayer-dll`：`drawToBitmap` 离屏回归不挂死、有可见像素统计 | ✅ |
| P0 | `motionplayer-render`：`advanceByMilliseconds` + `prepareRenderItems` 在超时内返回 | ✅ |
| P1 | 快照加载后节点树 / render item 数量合理 | ✅ |
| P2 | 像素级 golden（与参考帧比对） | ⚠️ 需 `tools/psb-export` + visual-test |
| P3 | 完整 TJS `EmotePlayer.draw` + KAG 窗口 | ⚠️ 本目录 `run.sh run` |

**不作硬性断言：** 历史文档中「NEKOPARA 卡死 = 子 Player 全量 `updateLayers`」**未证实**，已作废（见 [`MOTIONPLAYER_PROGRESS.md`](MOTIONPLAYER_PROGRESS.md) §0）。

### 9.2 管线切入点

```mermaid
flowchart LR
    A[PSB load] --> B[play / onFindMotion]
    B --> C[buildNodeTree]
    C --> D[advanceByMilliseconds / emotenode progress]
    D --> E[prepareRenderItems / drawToBitmap]
    E --> F[Layer 像素]
```

| 阶段 | 无 GL 可测 | 本仓库入口 |
|------|------------|------------|
| 解析 + 建树 | ✅ | `motionplayer-dll`、`motionplayer-render.cpp` |
| Emote 步进 | ✅ | `EmotePlayer::progress` → `advanceByMilliseconds` |
| 像素输出 | 需离屏位图 | `motionplayer-dll` `drawToBitmap*` |

### 9.3 技术选型

| 层级 | 选型 |
|------|------|
| 框架 | Catch2 v3 |
| 夹具 | 真实 PSB + decrypt seed `742877301` |
| 超时 | `KRKR2_MOTIONPLAYER_PREPARE_TIMEOUT_MS` |
| Golden（可选 P2） | psb-export + Python compare |
