# 无头宿主的确定性、虚拟时钟与测试工具链

Status: implemented

## 问题

无头宿主与控制协议落地后（见[无头宿主与 stdio 控制协议](2026-12-01-headless-host-protocol.md)），
仍有四件事挡着"同样输入必然同样结果"：随机种子来自墙钟、图像异步加载跨帧完成、`Timer` 与
`-contfreq` 用真实线程睡眠、音频要真实设备；此外缺测试库、MCP 外壳与双后端对拍工具。

## 决定

- 确定性用全局开关 `krkr::determinism`：丢弃环境噪声使 `Math.RandomGenerator` 种子池保持全零，
  `Math.random` 的 Xorshift 经 `TJSSetRandomSeed()` 固定；图像加载走
  `tTVPAsyncImageLoader::LoadSynchronously`，复用原解码与完成逻辑，只把完成时机收到同一次调用内。
- 虚拟时钟放在 `krkr::virtualclock`，各平台 `TVPGetRoughTickCount32()` 先问它；定时器线程在虚拟模式下挂起，
  `TVPAdvanceVirtualTimers()` 每帧在引擎线程按原语义扫描到期项；`-contfreq` 限速线程不启动。
- 空音频用 `tTVPAudioRendererNull`：无设备，采纳第一个流的格式后按宿主毫秒拉取并丢弃，播放在虚拟时间推进。
- 工具链全部放 `tools/game-smoke/`，不引第三方包：Python 客户端库、手写 stdio MCP 服务、双引擎逐帧对拍。

当前协议、状态字段与确定性行为见[无头宿主与控制协议](../../../../docs/subsystems/headless-host.md)，
本记录只保留决定与证据。

## 结果与证据入口

- 确定性探针（`Math.random` + `RandomGenerator` + 50 ms `Timer`）5 项检查全通过；协议探针 16/16；
  MCP 14 项（12 个工具）通过；单元测试 10 项通过。
- 对拍：同引擎同种子 `identical across 40 steps`；不同种子在 step 0 分叉（退出码 1），证明分叉可被发现。
- 空音频：单/立体声 WAV 均可播放且不开设备，`sound.position` 每 15 帧 +240 ms。
- 真实游戏『天神乱漫』600 帧无头运行退出 0；声明页 → 标题 → 点击 → `custom.ks:53` 到 `１.ks:28`；
  1280×720 图层树可读；录制 24 步后两进程重放帧哈希一致。
- 真实游戏暴露并修复两处：启动期归档校验日志泄漏到 stdout（解析出 `--rpc=stdio` 后立刻重定向，
  日志重定向改为持久开关）；客户端不排空 stderr 导致引擎阻塞在 `WriteFile`（`HeadlessClient` 后台线程排空并保留最后 2000 行）。
- 日志与报告在 `out/game-smoke/`、`out/windows/lean-debug`（构建期 exe 被占用时的替代树）。

## 完成条件

同一输入下帧哈希与定时器计数可复现，协议/状态/截图/MCP/对拍各有探针证据，且真实游戏能在无头模式
跑到明确剧情位置并干净退出；这些都不代表窗口、菜单、对话框、IME 或音视频输出已验收。

## 未验证

跨机器帧哈希一致（只在本机比较过同种子两次运行）；真实 TJS2/Ciallang 对拍（本机未构建 Ciallang）；
`SoundBuffer` 播完事件按真实时间推进，依赖它的脚本会停住；带视频段落不可重放；虚拟时钟步长固定
`1000/60` 毫秒且无命令行开关；Linux/macOS 只做了源码改动。
