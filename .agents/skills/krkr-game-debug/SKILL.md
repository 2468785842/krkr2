---
name: krkr-game-debug
description: 在隔离副本上以无头宿主 + JSON-RPC 推进真实游戏与自制脚本，复现窗口、菜单、对话框、崩溃与渲染/兼容问题，并用引擎软件帧、图层树与帧哈希取证；krkr2 的表现与原版不一致、需要对照 KiriKiri Z 源码或原版 exe 时也使用。
---

# KrKr2 运行时调试

**先看这一行**：准备截桌面、`screencapture`/`osascript`/`cliclick`、或按坐标点窗口，
说明走错了路。真实游戏与脚本行为一律用无头宿主（`--rpc=stdio`）推进，截图取引擎软件帧。

## 0. 先跑这个

```sh
python tools/game-smoke/core/run_game.py <game-id> --source <游戏安装目录>
```

一条命令：准备独立副本 → 按 `games/<id>/steps.json` 跑无头宿主 → 输出 PNG、剧情位置、帧哈希。
完整命令表（含 `--diff` 双引擎对拍、`--game-root`、退出码）与 `steps.json` 动作规格只在
[游戏与交互测试](../../../docs/guides/game-testing.md)，本技能不复写。

## 按需读取

- [reference-compare.md](reference-compare.md)：krkr2 的表现和原版不一致时读。按顺序说明怎样读调用点、查 Z 源码、
  用 `tools/reference-exe` 取原版数据并比较，以及两个脚本后端之间怎样对照。
- [source-map.md](source-map.md)：需要知道某个功能在 krkr2 和 KiriKiri Z 里各在哪个源文件时读。

## 1. 清单（开跑前逐条确认）

- [ ] **从副本启动**。`run_game.py` 自动做；`run_steps.py`、`headless_game_smoke.py run`、
      `krkr2_mcp.py`、`headless_checkpoint.py`、`headless_playthrough.py` 见到没有
      `smoke-manifest.json` 的目录一律 `refused` 退 2，`--allow-original-game` 才放行。
      引擎会把 `savedata/` 写进游戏目录，对原始安装运行会覆盖玩家的设置存档。
- [ ] **观测走协议**：`state`（图层树）、`text`（剧情位置）、`screenshot`（引擎帧）、
      `hit`、`eval`。不用桌面截图、不用坐标点击窗口。
- [ ] **游戏数据进 `tools/game-smoke/games/<id>/`**：`manifest.json`（归档 SHA256）、
      `steps.json`、`README.md`。脚本放 `out/` 只是一次性调试，不能当交付。
- [ ] **证据说清范围**：无头帧是软件帧，证明脚本状态与渲染管线，不证明窗口、菜单、
      对话框、IME、音频；这些另用 `repros/` + `drivers/` 的原生路径。
- [ ] **不复用旧产物**：新输出目录；`run_game.py` 每次会清掉输出目录里的旧 bmp/png。

## 2. 症状 → 动作

| 现在想做的事 | 正确做法 |
|---|---|
| 看画面 | `run_game.py`（PNG 直接可读）或 steps 里的 `screenshot` |
| 判断剧情走到哪 | steps 里 `text` / `expect_position`；`text` 字段游戏不给时只看 `storage`+`line` |
| 点标题/按钮 | 先查有没有可命中的图层（`hit`）；自绘 UI 常常没有，改用 `eval` 走脚本入口（§3） |
| 需要每帧数值 | 引擎侧日志开关（`KRKR2_MOTION_DEBUG_RECT`、`TJS_TRACE_EXEC` 等），或 `eval` 读状态 |
| 判断像素是否变化 | `checkpoint` 的区域哈希，比整帧哈希更抗 UI 抖动 |
| 要复现一次交互序列 | 写进 `games/<id>/steps.json`，不要留在 `out/` 的临时脚本里 |

`steps.json` 支持：`step`、`wait_layer`、`click_layer`、`click`、`key`、`text`、
`expect_position`、`checkpoint`、`screenshot`、`eval`、`quit`。

## 3. 没有可点图层时

自绘 UI（`KAGEnvPlayer` 型标题页）在无头下没有可命中图层，点击不会推进；用 `eval` 走脚本入口，
模板与判据见[游戏与交互测试](../../../docs/guides/game-testing.md)与
[`games/nekopara-vol0`](../../../tools/game-smoke/games/nekopara-vol0/README.md)。

两条容易踩的前提：编译剧本 `scn/*.ks.scn` 只有从 XP3 归档启动才解析（解包目录会让
`inXP3archivePacked=0`，正篇起不来）；`world_object.playerExecMode` 在 `Config.tjs` 之前就
初始化为 0，需要显式补 1。

## 4. 与原版不一致时

表现和原版（KiriKiri Z / 吉里吉里 2）不同时，按 [reference-compare.md](reference-compare.md) 的顺序做：
读游戏的调用点 → 读 Z 源码 → 用 `tools/reference-exe` 在原版 exe 上取数据 → 比较并找到第一处不一致 →
写测试、把结论写回对应的技能。krkr2 模块与 Z 源码的对应位置见 [source-map.md](source-map.md)。

对比两个脚本后端（TJS2 与可选的 Ciallang）时，两者编在同一二进制里，用 `--script-backend` 切换；
需要定位到函数和参数时用 `TJS_TRACE_EXEC=1` / `CIAL_TRACE_EXEC=1` 配合 `tools/trace/diff_exec_trace.py`。
命令见 [reference-compare.md](reference-compare.md)。Ciallang 尚未与原版对齐，不能用它推断原版行为。

- **插件实现**：`Plugins.link("x.dll")` 的模块名对应 `cpp/plugins/` 里的
  `NCB_MODULE_NAME`；文件名可能不同（`perspective.dll`→`layerExPerspective.cpp`）。
  未内建的插件加载失败只记日志，不能把日志的 Success/Failed 当作脚本行为已生效。

## 5. 崩溃与验收

- 崩溃：用已授权的 CLion debugger 或本机 CDB，保留匹配构建的 PDB/dSYM、异常码、
  栈、dump 与失败前操作序列；旧构建 RVA 不能套新符号；没复现就保留未解决状态。
- 承载真实窗口/对话框的验收用 `repros/` 的原生路径（Windows `sdl_windows_repro.py`），目录必须全新；
  Linux X11 原生窗口探针已移除；`drivers/macos/` 目前为空。
- 判定口径：`run_game.py`/`run_steps.py` 的 `passed` 只覆盖报告里的步骤；
  `game_smoke.py` 的定时观测允许到期终止，不能据此声称正常退出、音视频或完整剧情通过。
