# headless 与 RPC 控制通道解绑

Status: implemented

## 问题

控制通道原先写在无头宿主里：`cpp/core/environ/headless/HeadlessControl.{h,cpp}`
是传输，`HeadlessHost.cpp` 里的 `Session::Dispatch` 是命令表，`HeadlessState.cpp`
是引擎状态探查。命令行上 `--rpc=stdio`、`--frames N`、`--seed N` 都强制隐含
`--headless`，于是想用真实窗口调试时只能放弃 RPC，想用 RPC 就没有窗口、
原生对话框、视频画面与窗口像素截图。

## 决定

- 传输、命令表、宿主实现分成三层，放进 `cpp/core/environ/control/`：
  `ControlChannel`（stdio 上的 JSON-RPC 2.0）、`DispatchCommand()`（两种宿主共用的
  方法表）、`HostOps`（宿主动作：推进帧、退出、目标窗口、帧快照、截图、指针位置）。
  `ControlState` 提供图层树、命中测试、文本查询、表达式求值与帧哈希。
- `--headless`、`--frames N`、`--seed N`、`--rpc=stdio` 四个开关互不隐含。
  `--rpc=stdio` 由所选宿主提供：带 `--headless` 时不建窗口，不带时是真实 SDL3 窗口。
- 控制模式（两种宿主一致）按命令推进：虚拟时钟、固定随机源（种子 0 或 `--seed`）、
  无设备音频渲染器；窗口宿主在等待命令期间照常处理窗口事件，但不推进引擎。
- 窗口宿主的 `screenshot` 写窗口像素（含留边与缩放，`scale` 不生效），`frame` 的
  `width`/`height`/`hash` 与无头宿主一样取自引擎软件帧，可直接跨宿主比较。
- `Channel` 用后台线程收行、引擎主线程派发。无头宿主阻塞等待（与原实现等价，
  仍是零 CPU 占用），窗口宿主用非阻塞 `TryDispatch()`，避免阻塞主线程导致窗口假死。

## 实现位置

| 文件 | 职责 |
|---|---|
| `cpp/core/environ/control/ControlChannel.{h,cpp}` | stdio 传输、JSON-RPC 信封、后台收行 |
| `cpp/core/environ/control/ControlCommands.{h,cpp}` | `HostOps` 与两种宿主共用的方法表 |
| `cpp/core/environ/control/ControlState.{h,cpp}` | 原 `HeadlessState` 的图层树/命中/文本/求值/帧哈希 |
| `cpp/core/environ/headless/HeadlessHost.cpp` | 无头宿主实现 `HostOps`；控制循环改用 `control::Channel` |
| `cpp/core/environ/sdl3/SdlHost.cpp` | 窗口宿主实现 `HostOps`；`Session::paused` 只处理事件；`ControlBridge` 步进与帧快照 |
| `cpp/core/environ/launch/LaunchOptions.{h,cpp}`、`DesktopLaunch.{h,cpp}` | 四个开关独立解析；`RunOptions` 取代 `HeadlessLaunch` |
| `platforms/{windows,linux,macos}/main.cpp` | 按 `run.headless` 选宿主，其余参数一并传入 |
| `tools/game-smoke/core/krkr2_headless/client.py` | 默认追加 `--headless`，新增 `windowed=True` |

旧文件 `headless/HeadlessControl.*`、`headless/HeadlessState.*` 已删除，逻辑整体迁入
`control/`；`DispatchCommand` 与 `HeadlessHost.cpp` 原 `Session::Dispatch` 逐方法对应，
参数与结果字段未改。

## 验证

macOS arm64 Debug（`out/macos/debug`，dirty working tree）：

- `ctest` launch 范围内 `launch_tests` 全通过；参数用例改成
  `--rpc=stdio` 不再置 `headless`、`--frames`/`--seed` 不再置 `headless`、
  `--seed` 为可选值。
- `python tools/trace/headless_probe.py`：16 项检查全过；
  `headless_determinism.py`：同种子逐帧一致、换种子画面变化；
  `headless_mcp_probe.py` 与 `unittest test_headless_client.py` 全过。
- 带窗口控制通道：同一 fixture 用 `--rpc=stdio` 与 `--headless --rpc=stdio`
  各跑 20 次 `step`，帧哈希序列逐帧一致；窗口模式两次运行也一致；
  `state`/`hit`/`screenshot`（写窗口像素 BMP）/`quit` 均返回预期结果。
- `--frames 30` 在两种宿主下都按 30 帧退出（无头约 0.3 s，窗口约 0.9 s）；
  `--seed 7 --frames 20` 两种宿主均退出码 0；窗口控制模式 stdin EOF 后正常退出。
- `ctest --test-dir out/macos/debug -j 8`：305/305 通过（含 launch 8 项与
  `launch_cli_smoke`）；`clang-format 20 --dry-run --Werror` 对全部改动 C++ 文件无输出。

## 后续修正：逐帧 step 的 16ms 空闲等待

窗口控制模式最初沿用宿主每帧 `SDL_WaitEventTimeout(16)`：空闲循环在派发前先等事件，
读线程把命令交给主线程后，主线程仍要睡满这一次等待，逐帧 `step 1` 因此每帧凭空多
约 16ms，且只在 `--rpc=stdio` 下出现（正常窗口运行的事件等待与帧节奏重叠，看不出来）。

修法两处：控制循环先 `TryDispatch()` 再空闲 pump；`Channel::SetWakeup` 让读线程在命令
入队时推一个 `SDL_EVENT_USER`，把 `SDL_WaitEventTimeout` 立刻唤醒。控制模式步进时
事件等待超时同时改为 0，空闲时仍是 16ms。

实测（tslm，`KRKR2_GPU_COPY=0`，相同 `steps.json`，逐帧 `step 1`）：software 启动 logo
25.2→7.8ms/帧、游戏内 25.5→3.5ms/帧；hardware 33.8ms/帧（logo）与 14.4ms/帧（游戏内）。

## 窗口控制模式渲染器实测

同一份 `steps.json`（推进到 `１.ks:24`，画面含背景与立绘），每 90 帧点一次推进剧情，
900 帧平均，`KRKR2_GPU_COPY=0`，macOS arm64 Debug：

| 渲染器 | fps | CPU/帧 | 占墙钟 | RSS |
|---|---|---|---|---|
| software | 168.6 | 3.43ms | 58% | 445→487MB |
| hardware | 61.2 | 16.62ms | 102% | 1.66→1.25GB |

hardware 日志为 `[gpu-fallback] total=2848 geometry=2848`（全部 `AlphaBlend_d` 几何回退），
GPU 合成路径仍比软件慢，但比修上传缓冲前好很多（见下）。

### 逐帧定位（Tracy + `sample`）

logo 播放段（进程启动后前 60 帧）每帧全部落在 `TVPUpdateEngineFrame` 里，呈现约 0ms：
software 7.9ms/帧、hardware 33.3ms/帧；到标题后降到 1.9/11.5ms，游戏内 0.8/10.8ms。
`sample` 主线程 3153 个样本里 `tTJSNI_BaseLayer::CopySelf` 占 721（23%），其下
`Independ` 656（21%）→ `SoftwarePassthrough::CreateTexture2D` 420（13%）→
`HybridTexture::EnsureGpu` 222（7%）；`Download`/`SyncToSoftware` 只有 18/14，
`paeth` 14，`PresentGpu` 2。即 logo 动画每帧整屏复制图层，hardware 路径把它变成
写时复制的新纹理 + 整幅上传；`EnsureGpu` 每次上传还新建并清零一个整幅缓冲
（1280x960 约 4.9MB）。

已修：`EnsureGpu` 改用线程内复用缓冲（行内容每次整行覆盖，不依赖旧字节）。实测
logo 段 hardware 30.8→19.6ms/帧、游戏内 14.4→8.4ms/帧，900 帧基准 34.8→61.2fps；
software 不变，改动前后同一场景截图 `max_delta=0`。

### 仍慢的部分与两次未采用的做法

**写时复制（已定位，未修）**：呈现租约让引擎纹理引用计数为 2，`Independ()` 每帧判共享并
复制整幅纹理。实测把帧首的呈现租约释放后，帧成本大幅下降（逐帧 `step 1`：software
7.2/2.7ms、hardware 7.3/2.7ms，logo/游戏内；租约在时 hardware 为 20.7/8.4ms），
但 GPU 截帧随即读到无效纹理（窗口截图全黑），说明释放后引擎纹理在截帧时刻不再可采样。
该做法已回退；要采用需窗口持有"呈现那一刻"的副本（在呈现命令缓冲内生成），并与截帧、
`--rpc` 截图语义一起验证。同尺寸纹理池只省分配，省不掉复制与上传，收益小于这条。

**`AlphaBlend_d` 子矩形（已实现并验证，因配置回退）**：改用现有 `BlendRegion`
（viewport+scissor+源原点）接管子矩形/偏移，回退计数 781~2848 → 0，软件/硬件窗口像素
判据不变（`max_delta=17`、0.026% 超阈，与改前相同）。成本取决于 `KRKR2_GPU_COPY`：
同一场景逐帧 30 步，`GPU_COPY=1` 11.1→9.8ms/帧（−12%），`GPU_COPY=0` 11.0→11.8ms/帧
（+7%，900 帧基准 16.62→26.09ms CPU/帧）。原因是 `GPU_COPY=0` 时其余算子仍在 CPU，
把 `AlphaBlend_d` 单独推给 GPU 会引入纹理上传/回读来回。因此没有留在树里，等
`GPU_COPY=1` 成为默认或做混合路径调度时再启用。

## 风险与未验证

- 只在本机 macOS 构建与运行验证；Windows、Linux、Android 未编译验证。
  Android 入口不处理 `--headless`，仍只走窗口宿主（与改动前一致）。
- 未用真实游戏验证窗口控制通道：视频画面、原生对话框、IME 与真实窗口截图仍无实测证据。
- 窗口控制模式下，脚本未捕获异常打开的原生模态框会阻塞通道直到人去关闭；
  脚本自己打开的模态窗口会持续跑帧直到关闭。这是保留原生行为的代价，已写进
  `docs/subsystems/headless-host.md`。
- 窗口控制模式的 `screenshot` 忽略 `scale`；需要引擎尺寸帧时用无头宿主或 `frame` 哈希。
- 外部脚本若仍只传 `--rpc=stdio` 且依赖“没有窗口”，现在会打开真实窗口；
  仓库内工具已统一显式传 `--headless`，仓库外调用方需要自行补上。
