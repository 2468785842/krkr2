# 外部参考与适用边界

核对日期：2026-10-31。以下是阅读过的项目首页/文档，不是全量代码审计或兼容性背书。
“本项目二开”和“同生态移植”分别标明；不因同名 krkr 就假定代码可以直接合并。

| 资料 | 关系与可借鉴内容 | 应注意的边界 |
|---|---|---|
| [colorcard/KrKr2Emulator_Tutorial](https://github.com/colorcard/KrKr2Emulator_Tutorial) | 面向本项目的教程，可帮助理解目录、KAG 和媒体链路 | 教程将 SDL2 描述为输入层；当前本地清单无 SDL 依赖，tvpsdl.cpp 未见 SDL 调用，必须以本地实现复核。 |
| [Kirikiri SDL 项目](https://github.com/krkrsdl2/krkrsdl2) · [项目说明](https://krkrsdl2.github.io/krkrsdl2/en/) | 基于 Kirikiri 2/Z 的同生态移植；可研究平台层、draw device 和构建分层 | 项目说明明确不支持未经修改的商业游戏，不能直接作为本模拟器的兼容承诺。 |
| [krkrsdl3/krkrsdl3](https://github.com/krkrsdl3/krkrsdl3/tree/c774f5e5a34a2aea1a6435bfd479f20109157fab) | `plugins/motionPlayer.cpp` 加载 `emoteplayer.dll`。`plugins/emoteplayer/emotefile.cpp`、`emoterunner.cpp` 与 `emoteframeselect.h` 是本仓库 E-mote 控制轨和关键帧求值的行为参考。 | 保留本仓库的类、绑定和 RenderManager；许可见 [上游 LICENSE](https://github.com/krkrsdl3/krkrsdl3/blob/c774f5e5a34a2aea1a6435bfd479f20109157fab/LICENSE)，含 W.Dee 与贡献者版权及 krkrsdl3 补充条款。 |
| [Wamsoft 系统架构](https://wamsoft.github.io/krkrz_dev/en/specification/system/) | Kirikiri Z 衍生实现的文档；介绍 SDL3 GENERIC、原生 Windows 和静态库形态共享核心 | 文档属于该实现，非当前仓库现状；可参考“共用语义核心、分开平台绑定”，不能直接替换本项目渲染协议。 |
| [clevebitr/Krkr2Next](https://github.com/clevebitr/Krkr2Next) | 相关 Android 二开，README 描述 Kotlin/Compose 壳、C++ 核心及 EGL/GLES3 | Android 专用方案；可研究 bridge/engine_api 和宿主生命周期，不能推定跨桌面可复用或已经完整移除全部依赖。 |
| [OWCramer/KiriKit](https://github.com/OWCramer/KiriKit) | README 明确说明使用 krkr2 核心和独立环境、Metal、音视频及宿主胶水 | 聚焦 Apple 平台；可参考壳与合成器分离，不能直接当作跨平台方案。 |

本地历史资料另见 [Core 模块解耦](../../.agents/notes/archived/architecture/2026-06-09-core-module-decoupling.md) 和 [Rust 文档](../../.agents/notes/archived/architecture/2026-11-03-rust-overview.md)。
前者部分事实已被后续实现更新，例如 XP3 工具已使用工具专用 CreateStream 和共享归档基础层，见 [当前架构](../architecture.md)。

## AetherKrkr（仅行为参考，不复制代码）

[AetherKiri/AetherKrkr](https://github.com/AetherKiri/AetherKrkr) 是 AetherKiri 主仓
拆出的 krkr2 运行时，含 `plugins/motionplayer/`（`EmotePlayer.cpp`、`PlayerCore.cpp`、
`PlayerRender.cpp`、`PlayerUpdateLayers.cpp` 等）。

- **许可：GPL-3.0-or-later**，与本项目 MIT 许可及 KiriKiri 系上游 BSD 许可不兼容。**只作行为参考**：
  读其矩阵/时间线/渲染链路的处理方式，不复制代码、不搬运文件。
- **不可整目录替换**：该插件由 AetherKiri 主仓以 submodule 消费，依赖宿主提供的
  `KRKR2_ENGINE_ABI_INCLUDE_DIR`、`engine_gpu_bridge.h` 等 ABI 头与 Godot 渲染桥，
  构建目标不是独立 DLL。
- 参考检出：`out/thirdparty/AetherKrkr`（`out/` 已忽略），提交 `3797c56`（2026-11-30）。

已读并对齐的行为（结论记在本仓库实现与 note，未贴其代码）：

| 主题 | 参考位置 | 结论 |
|---|---|---|
| `setDrawAffineTranslateMatrix` | `PlayerQuery.cpp:1864-1940` | 原样存矩阵（不取逆），矩阵变化时失效已缓存渲染项并重算顶点 |
| 顶点变换 | `PlayerUpdateLayers.cpp:4563-4568` | 顶点统一按 `dam × p + t` 变换后写入 `paintBox` |
| 子 Player 传矩阵 | `PlayerUpdateLayers.cpp:2143-2146, 3976-3977` | 父 Player 的 `drawAffineMatrix` 原样下发给子 Player |
| 相机偏移 | `PlayerUpdateLayers.cpp:1924-1929` | 相机 delta 也用 `dam` 变换后取整 |

## 平台库原始资料

- [SDL3 文档](https://wiki.libsdl.org/SDL3/FrontPage)：平台窗口/输入及媒体 API，查具体平台支持和生命周期约定。
- [Sokol](https://github.com/floooh/sokol)：独立 C 头文件模块；sokol_app 以单窗口模型为主，平台壳与 sokol_gfx 可分别评估。
- [GLFW FAQ](https://www.glfw.org/faq)：桌面窗口/输入和图形上下文，当前官方平台范围不含 Android。
- [MiniFB](https://github.com/emoon/minifb)：像素缓冲呈现和事件，适合软件渲染验证；移动端能力有单独限制。

这些资料只辅助选型，不预设本项目必须引入更多库。优先复用已满足契约的代码，并用同机测量决定精简收益。

## 本轮代码来源

`cpp/core/visual/image/PVRTCDecoder.cpp` 保留 cocos2d-x 4.0 中 `cocos/base/pvr.cpp` 的
Imagination Technologies PVRTC 2/4 bpp 解码器，来源提交
`e3438ed3fd10a304b7ca2cd3dad9b29fead818d2`。只去除 Cocos 头文件并增加 RenderHost 入口；
版权和上游许可随 `licenses/PVRTCDecoder.txt` 打包。独立构建的端点/输出边界回归
不等于所有 PVRTC 纹理的像素验收。
