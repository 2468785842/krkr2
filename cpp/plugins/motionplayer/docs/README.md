# MotionPlayer 文档索引

> **代码路径：** `cpp/plugins/motionplayer/`
> **样本：** [`tests/unit/data/emote/e-mote3.0バニラパジャマa.json`](../../../../tests/unit/data/emote/e-mote3.0バニラパジャマa.json)（同名 `.psb` 的 JSON 导出视图）
> **官方 API 伪代码：** [`../manual.tjs`](../manual.tjs)（日文）
> **与正版 DLL 的差异：** [motionplayer 接口面差异](../../../../.agents/notes/implemented/game-compat/2026-12-01-motionplayer-api-diff.md)（缺口清单、已补项与阻塞）

KrKr2 把原版 `motionplayer.dll` + `emoteplayer.dll` 合并为一个静态插件，同时支持
E-mote 立绘（`.psb`）与 Motion 场景（`.mtn`）。本页只做索引，实现细节在各专题文档。

## 文档

| 文档 | 权威范围 |
|---|---|
| [MOTIONPLAYER_API_GUIDE](MOTIONPLAYER_API_GUIDE.md) | TJS 加载、`Motion.EmotePlayer`/`Motion.Player` API、常量歧义、脚本调用链 |
| [MOTIONPLAYER_ARCHITECTURE](MOTIONPLAYER_ARCHITECTURE.md) | PSB 加载与初始化、节点数组与子 Player、物理预遍历、[曲面链求值](MOTIONPLAYER_ARCHITECTURE.md#曲面链求值)、绘制排序与引擎 Layer |
| [MOTIONPLAYER_PSB_STRUCT](MOTIONPLAYER_PSB_STRUCT.md) | PSB/JSON 字段字典（`metadata`、`layer`、`frameList`、`source` 等） |
| [MOTIONPLAYER_TEXTURE_WORLD_COORDS](MOTIONPLAYER_TEXTURE_WORLD_COORDS.md) | 贴图世界坐标、`coord`/`blank`/`source.origin`、`progress` 矩阵栈 |
| [MOTIONPLAYER_PROGRESS](MOTIONPLAYER_PROGRESS.md) | `progress` 入口对照、KrKr2 与 sdl3 的差别、已作废的"双路径/卡死"叙述 |
| [MOTIONPLAYER_MATRIX_PIPELINE](MOTIONPLAYER_MATRIX_PIPELINE.md) | 三套坐标空间、`renderMethod` 栈、`drawAffine` 调用链 |
| [MOTIONPLAYER_TVP_COORDINATES](MOTIONPLAYER_TVP_COORDINATES.md) | TVP 像素坐标与 GL 的差异、`setDrawAffineTranslateMatrix` |
| [MOTIONPLAYER_DRAW_VISIBILITY](MOTIONPLAYER_DRAW_VISIBILITY.md) | 立绘不显示、环境变量调试开关（`KRKR2_MOTION_DEBUG_RECT` 等）、`hda`/透明度判读 |
| [MOTIONPLAYER_HEAD_FACE_FIX](MOTIONPLAYER_HEAD_FACE_FIX.md) | 头部/头发/五官错位相对 JSON 的渐进修复（样本见上） |
| [MOTIONPLAYER_RENDER_TEST](MOTIONPLAYER_RENDER_TEST.md) | 测试入口、Catch2 `motionplayer-dll`、编译宏与测试策略 |

权威划分：字段表看 `PSB_STRUCT`（`ARCHITECTURE` §6 只留索引）；世界坐标看 `TEXTURE_WORLD_COORDS`；
TJS API 看 `API_GUIDE`（`ARCHITECTURE` §7 只留集成要点）；`progress` 行为看 `PROGRESS`；
矩阵与 draw 链看 `MATRIX_PIPELINE`；跑测试与日志看 `RENDER_TEST`。其它文档只链接，不重复大段表格。

## `sdl3/` 参考源码位置

上游对照源码**不在本仓库内**，位于工作区的
`out/upstream/krkrsdl3/plugins/emoteplayer/`（`out/` 已被 `.gitignore` 忽略，属本地检出）：

| 文件 | 用途 |
|---|---|
| `emotefile.cpp` | GPU tessellation 与 `progress` 建树 |
| `emoteplayerclass.cpp` / `.h` | Player / FBO / 根矩阵 |
| `emoteplayer.cpp` | 入口示例 |

这些是**对照源码，不是运行时文档**，也不是本仓库的编译单元。本仓库的运行时实现是
`cpp/plugins/motionplayer/` 下的 `Player*.cpp`、`RuntimeSupport.*`、`SourceCache.*`、
`NodeTree.*` 与 `EmotePlayer.cpp`；文档里凡写「TVP 实现」一律指后者。

sdl3 没有 KrKr2 的 `Player::frameProgress` / `updateLayers` 全量路径；不要用"sdl3 双路径"推断
KrKr2 必须分流（见 `MOTIONPLAYER_PROGRESS` §0）。

## 维护

1. 新增文档用 `MOTIONPLAYER_` 前缀并在本页登记；文件名全大写 + 下划线。
2. 字段/结构以 `MOTIONPLAYER_PSB_STRUCT` 为准（它与 `MOTIONPLAYER_PSB_STRUCT.md`
   记录的解析实现同步）；上游 sdl3 的 `emotefile.h` 只作对照。
   API 变更同步 `API_GUIDE` 与 `main.cpp` 的 NCB 注册。
3. 与正版 DLL 的接口差异不在这里维护，写进上面的差异 note；本页只加一行链接。
