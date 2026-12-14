# 无头测试宿主后续阶段：跨机器复现与音视频确定性

Status: proposed

## 问题

（术语：本文的"双后端"指**脚本后端** TJS2/Ciallang，不是渲染后端；渲染后端的 GPU-only 决定见
[纹理呈现](../../../../docs/subsystems/render-presentation.md#架构决定gpu-唯一渲染后端)。）

无头宿主、确定性、虚拟时钟、测试库、MCP 外壳与双后端对拍都已落地，见
[无头宿主与 stdio 控制协议](../../implemented/testing/2026-12-01-headless-host-protocol.md)
与[无头宿主的确定性、虚拟时钟与测试工具链](../../implemented/testing/2026-12-01-headless-determinism-and-tools.md)。
剩下的是"跨环境复现"和"音视频"两块，都不阻塞日常回归，但限制了帧哈希证据的适用范围。

## 已知事实与证据

核对基线：分支 `dev`，HEAD `76ea288` 加本轮改动；证据见上述 implemented note。

- 同机、同种子、同命令序列的帧哈希已经一致；跨机器未验证。
- 双后端对拍工具只对"同一引擎、不同种子"验证过，真实的 TJS2/Ciallang 对拍未跑
  （本机没有构建 Ciallang 后端）。
- 音频：无设备渲染器按虚拟时间推进播放位置，但结束检测在
  `tTVPWaveSoundBufferThread` 中由真实时间的 `Event.WaitFor` 驱动
  （`cpp/core/sound/backend/WaveImpl.cpp` 的播放线程与解码线程各自睡眠），
  因此 `SoundBuffer` 播完事件不会随虚拟时间触发。
- 视频：`BasePlayer::Process()` 是带 `Sleep(10)` 的实时循环
  （`cpp/core/movie/ffmpeg/VideoPlayer.cpp:537`、`:582`），且无头没有呈现目标。
- 虚拟时钟步长固定 `1000/60` 毫秒（`HeadlessHost.cpp` 的 `kFrameStepMs`）。

## 建议下一步

按价值排序，每项可独立验收。

| 项目 | 内容 | 规模 |
|---|---|---|
| A | 帧步长命令行开关（`--frame-step-ms`），用于按需放慢转场 | 半天 |
| B | 音频线程虚拟化：让播放/解码线程的睡眠也按虚拟时间，恢复播完事件 | 2–3 天 |
| C | 跨机器复现：记录渲染器、字体、资源哈希与平台，并在两个平台各跑一次同种子对拍 | 1–2 天（需第二台机器或 CI） |
| D | 真实双后端对拍：构建 Ciallang 后端，用现有 `headless_diff.py` 跑一段剧情 | 依赖后端构建，约 2–3 天 |
| E | 视频确定性：无头下把视频标记为非确定性并从帧哈希排除，或改为按虚拟时间出帧 | 3–5 天，优先级最低 |

B 的做法与已完成的 `tTVPTimerThread` 一致：虚拟模式下线程挂起，由宿主在帧边界推进；
解码线程还需要在 `--frames` 模式下同步 drain，否则帧边界上没有新解码数据。

## 完成条件

- 同一场景在同一种子下，两个平台各跑一次，逐帧哈希一致（C）。
- `SoundBuffer` 播完事件在无头下按虚拟时间触发（B）。
- 真实 TJS2/Ciallang 用同一段剧情跑出首处分叉帧（D）。

## 风险与备选方案

- 音频线程虚拟化的改造面与 `tTVPTimerThread` 同级，且播放线程同时承担 label 事件与
  缓冲区调度，改错会静默改变混音时序。备选：只虚拟化解码侧的 drain，接受 label
  事件的时间抖动，并在工具文档里说明。
- 跨机器一致性依赖字体渲染与图像解码的完全一致；若某平台字体回退不同，帧哈希天然
  不同。备选：跨平台只比较图层树与文本，像素哈希只在同平台比较。
- 视频确定性收益最低：多数 KAG 游戏的视频只在 OP/ED，标记为非确定性比改造更划算。
