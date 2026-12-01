# 无头宿主的确定性、虚拟时钟与测试工具链

Status: implemented

## 问题

无头宿主与控制协议落地后（见
[无头宿主与 stdio 控制协议](2026-12-01-headless-host-protocol.md)），仍有四件事挡着
"同样输入必然同样结果"：随机种子来自墙钟、图像异步加载跨帧完成、`Timer` 与
`-contfreq` 用真实线程睡眠、音频要真实设备。此外缺测试库、MCP 外壳与双后端对拍工具。

本轮把这几项做完，并验证到可以重复运行的程度。

## 决定

- **确定性**用一个全局开关 `krkr::determinism`：`TVPPushEnvironNoise` 直接丢弃噪声，
  于是 `Math.RandomGenerator` 的种子池保持全零、可复现；`Math.random` 的 Xorshift
  通过 `TJS::TJSSetRandomSeed()` 固定种子。图像加载在确定性模式下走同步路径
  （`tTVPAsyncImageLoader::LoadSynchronously`），复用原有的解码与完成逻辑，只是把
  完成时机收到同一次调用内。
- **虚拟时钟**放在 `krkr::virtualclock`，各平台 `TVPGetRoughTickCount32()` 先问它，
  因此引擎看到的所有时间一次性统一。定时器线程在虚拟模式下保持挂起，
  `TVPAdvanceVirtualTimers()` 每帧在引擎线程上跑同样的到期扫描，保留容量、pending
  计数与 40 次溢出保护的原语义。`-contfreq` 限速线程不再启动，帧步进即限速。
- **空音频**用 `tTVPAudioRendererNull`：无设备，按宿主给的毫秒数把缓冲区拉取后丢弃，
  播放位置随虚拟时间推进。它**采纳第一个流的格式**作为设备格式，避免为丢弃的音频
  做重采样，也避免基础 `CreateStream` 在格式不匹配时返回空指针。
- **工具链**全部放在 `tools/game-smoke/`，不引第三方包：Python 客户端库、
  自实现的 stdio MCP 服务、双引擎逐帧对拍。

## 实现位置

| 位置 | 职责 |
|---|---|
| `cpp/core/utils/Determinism.{h,cpp}` | 确定性开关与种子 |
| `cpp/core/utils/VirtualClock.{h,cpp}` | 虚拟时钟 |
| `cpp/core/utils/Random.cpp` | 确定性时丢弃环境噪声 |
| `cpp/core/tjs2/tjsMath.{h,cpp}` | `TJSSetRandomSeed`，固定 Math 的 Xorshift 种子 |
| `cpp/core/utils/impl/TimerImpl.cpp`、`TimerIntf.h` | 虚拟模式下挂起定时器线程并新增 `TVPAdvanceVirtualTimers` |
| `cpp/core/event/impl/EventImpl.cpp` | 虚拟模式下不启动 `-contfreq` 限速线程 |
| `cpp/core/visual/GraphicsLoadThread.{h,cpp}` | 确定性模式的同步图像加载 |
| `cpp/core/sound/backend/WaveMixer.{h,cpp}` | 无设备音频渲染器 |
| `cpp/core/environ/platform/Platform_*.cpp` | tick 源接入虚拟时钟 |
| `cpp/core/environ/headless/HeadlessHost.cpp` | 启动前启用三项模式，每帧推进时钟、定时器与音频 |
| `tools/game-smoke/krkr2_headless/` | 客户端库：命令封装、定位器、录制回放 |
| `tools/game-smoke/krkr2_mcp.py` | stdio MCP 服务（手写协议，无依赖） |
| `tools/game-smoke/headless_diff.py` | 双引擎逐帧哈希对拍 |
| `tools/game-smoke/headless/{deterministic,audio}/startup.tjs` | 确定性场景与音频场景 |
| `tools/game-smoke/headless_determinism.py`、`headless_mcp_probe.py` | 验收探针 |

## 证据

核对基线：分支 `dev`，HEAD `76ea288` 加本轮改动。
构建：Windows Debug（MSVC 14.44）。构建期间 `out/windows/debug/bin/krkr2/krkr2.exe`
被一个正在运行的游戏进程占用（LNK1168），因此另建 `out/windows/lean-debug`
（预设 `Windows Lean Debug Config`）验证引擎改动；两个树都用同一套源码。

确定性（`headless_determinism.py`，场景同时用 `Math.random`、`Math.RandomGenerator`
和 50 ms `Timer`）：

```
PASS same seed reproduces every frame
PASS same seed reproduces the timer count
PASS the timer actually fired
PASS frames change over time
PASS a different seed changes the frames
all checks passed (10 steps, 7 timer fires)
```

协议与状态（`headless_probe.py`）：16/16 通过，包含嵌套图层树、隐藏图层、
命中测试、图层改动改变帧哈希、截图、点击到达脚本、`wait_stable`、`eval`、
无场景时 `text` 返回 `null`、正常退出。

MCP（`headless_mcp_probe.py`）：14 项全通过，覆盖 `initialize`、`tools/list`
（12 个工具齐备）、`krkr2_start`、`step`、`layers`、`hit`、按图层名点击、
`state`、`eval`、`screenshot`、`quit` 与干净退出。

对拍（`headless_diff.py`）：

```
同一引擎、同种子：identical across 40 steps (frame hash 6058011677859713923)，退出码 0
同一引擎、不同种子：DIVERGED at step 0，仅 left 有 ('patch', 161, 76, 48, 48)，
                    仅 right 有 ('patch', 136, 76, 48, 48)，退出码 1
```

第二项既验证了分叉能被发现，也验证了种子确实改变了画面，并给出了定位到图层的差异。

空音频：单声道与立体声 WAV 都能 `play()` 且不打开设备；`sound.position` 每 15 帧
增加 240（毫秒），与 15 × 16 ms 的游戏时间严格成比例。

单元测试：`test_headless_client.py` 10 项通过（定位器偏移累加、按图层点击、
录制回放 JSON 往返、首处分叉报告）。

注册为 ctest：`headless-protocol-runtime`、`headless-determinism-runtime`、
`headless-mcp-runtime`、`headless-client-unit`，全部在 `KRKR2_ENABLE_HEADLESS_SMOKE=ON`
下启用，4 项合计约 1.6 秒。

## 真实游戏验证

用自编场景验证之后，在真实商业游戏上跑了一遍：`D:\krkr\tslm`（『天神乱漫
LUCKY or UNLUCKY!?』，Yuzusoft 2009，KAG3）。按仓库约定复制成隔离副本
`out/game-smoke/tslm-01`（13 个 XP3 加 `patch.tjs`，662 MB，不复制 `savedata`）。

- 600 帧无头运行：退出码 0，13.8 秒（约 43 fps，受图像解码限制），无异常。
- 声明页 → 标题 → 点 `start` → 进入 `１.ks` 对话，`storage:line` 从
  `custom.ks:53` 依次走到 `１.ks:28`。
- 1280×720 图层树可读，标题页有 `logo`/`chara`/`start`/`load`/`system`/`exit`
  等命名图层；`find_layer("start")` 得到 (983, 334, 222×53)，`click_layer("start")`
  进入游戏。
- 截图与真实窗口画面一致：声明页、标题页、对话页三张都能正常导出。
- **确定性对拍**：录下 24 步（含 4 次点击翻页、点 START、6 次推进对话），
  记录 10 个不同的帧哈希；再用 `headless_diff.py` 让两个独立进程按该脚本同步推进，
  `identical across 24 steps (frame hash 4170119051773278260)`，退出码 0。

一条限制：这个游戏的 KAG 变体不提供标准对白文本字段
（`kag.fore.messages.current`、`kag.current.text`、`kag.fore.messages.text` 都不存在），
所以 `text` 只返回 `storage`/`line`、`text` 为 `null`。协议位置足以判断进度，
需要正文时只能针对该游戏写 `eval` 表达式。

## 真实游戏暴露并修复的两个缺陷

**一、启动期日志泄漏到 stdout。** `PrepareDesktopLaunch` 里的
`ValidateDesktopArchive()` 会读 XP3 头并打两条 `[engine]` 日志，而日志重定向发生在
`headless::Run()`，时机更晚。这两行污染了协议流，客户端解析到
`Extra data: line 1 column 5`（`2026` 被当成 JSON 数字）。
修复：在 `PrepareDesktopLaunch` 解析出 `--rpc=stdio` 后立刻重定向；
并把 `TVPRedirectLogsToStderr` 从一个"遍历已有 logger"的动作改成
一个持久开关，让之后懒创建的类别也不会生在 stdout。

**二、客户端不读 stderr 导致引擎死锁。** 这个游戏在 `TVPRebuildAutoPathTable` 里
打出大量日志，全部写到 stderr。客户端只在 `close()` 时读 stderr，管道缓冲区写满后
引擎阻塞在 `KERNELBASE!WriteFile`，表现为 `step` 永不返回。cdb 附件的栈是
`WriteFile ← spdlog wincolor_sink ← SpdlogSink::write ← TVPAddLog ←
TVPRebuildAutoPathTable`。
修复：`HeadlessClient` 起一个后台线程持续排空 stderr，保留最后 2000 行供诊断。



## 无头游戏冒烟工具

真实游戏验证跑通后，把 `game_smoke.py` 的日常回归职责迁到无头路径，同时保留有头那条。
新增 `tools/game-smoke/headless_game_smoke.py`，两个子命令与旧工具同名：

- `prepare`：复制 XP3 与兼容 patch、不复制 savedata、逐个记录 SHA256 写入
  `smoke-manifest.json`、拒绝复用已有目录；与旧版的差别是**不安装 `AfterStartup.tjs` 钩子**
  （无头不需要，多了反而引入一个真实 Timer 与文件 IO）。
- `run`：按 60 帧/秒把 `--seconds` 换算成帧数，按 `--chunk` 采样剧情位置与帧哈希，
  报告写到 `<game>/headless-smoke-report.json`。字段对齐旧报告：命令、引擎 SHA256、
  manifest SHA256、执行/呈现帧数、帧率、不同帧哈希数、位置序列、退出码与十六进制、
  脚本错误、stderr 尾部、`forced_stop`、`passed`，另加 `--record` 输出可复跑的命令录制。
- `--probe-engine-args` 改为用 `eval System.getArgument("-name")` 直接核对，不再落盘。

保留 `game_smoke.py` 的理由：它打开真实窗口并按真实时间等待，是唯一覆盖
"真实游戏 + 真实窗口能启动"的检查；`sdl_windows_repro.py` 与 `sdl_host_repro.py`
用的是自编场景。文档把无头列为日常默认，旧工具标注为有头启动检查。

证据（同一部『天神乱漫』）：

```
prepare  D:\krkr\tslm -> out/game-smoke/tslm-02   13 files, 88 s, hook=null
run      --seconds 20                             1200/1200 帧执行、442 次呈现、43.5 s、
                                                  27.6 fps、9 个不同哈希、passed=true
         scenario positions: custom.ks:53 … title.ks:33（无需任何输入，声明页按定时器自动推进）
probe    --engine-arg=-smoke-cli=测试=a=b / -smoke-empty= / -smoke-flag
         System.getArgument -> '测试=a=b'、''、'yes'，三项全部匹配
replay   headless_diff.py --script tslm-02-recording.json
         identical across 20 steps，退出码 0
prepare  复用同一目标目录被拒绝，退出码 1
```

## 更早修复的缺陷：无设备渲染器返回空流

无设备渲染器最初直接复用 `iTVPAudioRenderer::CreateStream` 的默认实现。该实现对
需要格式转换的流（例如单声道 48 kHz WAV）会走 `CreateTVPAudioConverter`，转换器不可用
时返回空指针，`tTJSNI_WaveSoundBuffer::StartPlay` 随后解引用空的 `SoundBuffer`，
进程以 0xC0000005 退出。cdb 栈定位到 `StartPlay+0x13f`。
现在渲染器采纳第一个流的格式并保证不返回空流，单声道与立体声都验证通过。

## 未验证与剩余问题

- 跨机器帧哈希一致未验证：只在本机比较过同种子两次运行。
- 双后端对拍只验证了"同一引擎、不同种子"这种可控分叉；Ciallang 后端未在本机构建，
  真实 TJS2/Ciallang 对拍未跑。
- 音频结束检测仍由引擎内部按真实时间推进的线程驱动，无头下 `SoundBuffer` 播完事件
  不会按虚拟时间触发；依赖它推进的脚本会停住。
- 视频没有呈现目标且解码循环按真实时间推进，带视频段落不可重放。
- 虚拟时钟步长固定为 `1000/60` 毫秒，没有命令行开关。
- Linux 与 macOS 只做了源码改动，未构建验证。
- `Platform_macos.mm` 无法用当前 `.clang-format` 格式化（不支持 Objective-C），
  改动沿用手写风格。
