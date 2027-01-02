# 无头宿主与控制协议

无窗口、无显示服务器、无音频设备的宿主，用于让自动化测试和 AI 以远高于实时速度
推进游戏，并通过结构化状态代替截图判断。控制通道本身与宿主无关：同一套 JSON-RPC
方法也可以由带窗口的 SDL3 宿主提供，见[窗口宿主下的控制通道](#窗口宿主下的控制通道)。
核对日期：2026-12-09。

普通游玩使用[启动器实时事件](offline-launcher.md)，该通道与测试 RPC 互斥，不需要 step。

## 启动

```sh
krkr2 --game /games/example --headless --frames 600
krkr2 --game /games/example --headless --rpc=stdio
krkr2 --game /games/example --rpc=stdio            # 窗口 + 控制通道
krkr2 --game /games/example --headless --frames 600 --seed 7
krkr2 --game /games/example --headless --frames 600 --script-backend=ciallang
```

`--script-backend=NAME` 与桌面模式一致，两个后端在同一二进制内，因此可以只换这个参数
用同一份素材、同一帧数和种子分别跑一遍无头记录，再比对剧情位置与帧哈希。

`--headless`、`--frames N`、`--seed N`、`--rpc=stdio` 互不隐含：`--headless` 不建窗口，
`--frames N` 跑满 N 帧后退出（`N` 为 0 时只做启动），`--seed N` 选确定性种子，
`--rpc=stdio` 只决定是否提供控制通道。控制模式（无论带不带窗口）都按确定性路径运行：
虚拟时钟、固定随机源，引擎只在命令到来时推进；无头宿主即使不给 `--seed` 也使用种子 0。
参数解析与错误码见[桌面命令行](desktop-cli.md)。

无头模式复用 SDL3 宿主的平台服务（`host/sdl3/*/HostServices`、`Platform_*.cpp`、
语言 JSON 与本地资源），只是不初始化 SDL 视频子系统、不创建 `SDL_Window`、
不启动帧间等待。因此它不是第二个宿主实现，而是同一入口下的一个模式。

## 确定性与虚拟时钟

无头模式替换三样东西，使同一输入序列总是走同一条时间线：

- **虚拟时钟**：`TVPGetRoughTickCount32()` 在各平台实现里先问
  `krkr::virtualclock`，启用后返回虚拟时间。引擎看到的所有时间——`VTimer` 时间轮、
  转场 tick、`System.getTickCount`、存储缓存——都随之推进。每帧推进 `1000/60` 毫秒，
  与宿主实际耗时无关。
- **确定性种子**：`krkr::determinism::Enable()` 让 `TVPPushEnvironNoise` 丢弃所有
  环境噪声（墙钟、线程 id、内存信息、文件访问时间），`TJS::TJSSetRandomSeed()`
  固定 `Math.random` 的 Xorshift 种子。`Math.RandomGenerator` 因此也变成可复现的。
- **同步图像加载**：确定性模式下 `tTVPAsyncImageLoader::LoadRequest` 走同步路径，
  解码和 `onLoaded` 都在请求它的那次调用里完成，不会跨帧。

`Timer` 由 `TVPAdvanceVirtualTimers()` 在每帧由宿主动驱动：定时器线程保持挂起，
到期的定时器在引擎线程上按原有语义（容量、pending 计数、溢出保护）触发。
`-contfreq` 的限速线程同理不再启动，帧步进即限速。

音频使用无设备的渲染器（`TVPUseNullAudioRenderer`）：缓冲区按虚拟时间拉取后丢弃，
播放位置随游戏时间推进，不会打开真实设备。

## 与 SDL3 宿主的差异

| 项目 | SDL3 宿主 | 无头宿主 |
|---|---|---|
| 窗口 | `SDL_Window` + 呈现（SDL_GPU swapchain / SDL_Renderer） | `HeadlessWindow`（`iWindowLayer`），画面留在内存 |
| 帧节奏 | 每帧 `SDL_WaitEventTimeout(16)`，上限约 62 fps | 不留等待，连续跑满 CPU |
| 截图 | 从窗口读回像素 | 从引擎软件帧直接写 BMP，可整数降采样 |
| 原生对话框 | 平台原生框 | 不安装对话框后端；消息框退化为 stderr |
| 视频画面 | SDL 纹理叠加 | 无呈现目标，音频与时间轴照常运行 |
| 窗口尺寸约束 | 由窗口管理器决定 | `iWindowLayer` 默认值（最小 0、最大 1920×1080） |

日志在 `--rpc=stdio` 下全部改走 stderr，stdout 只承载协议。重定向从命令行解析后就开始，
因此归档校验阶段也不会污染协议流；之后懒创建的日志类别同样落在 stderr。
客户端需要持续排空 stderr，否则大量日志会把管道写满并让引擎阻塞在写入上。

## 窗口宿主下的控制通道

`--rpc=stdio` 不再隐含 `--headless`：不带 `--headless` 时由 SDL3 宿主提供同一套方法，
窗口、原生对话框、视频画面与窗口像素截图都保留，区别在以下五点：

- **仍然按命令推进**。没有任何命令时引擎不前进，窗口事件照常处理（移动、缩放、关闭请求），
  画面停在最后一次 `step` 呈现的帧。步进本身不等 16ms 帧节拍：命令一到就派发，`step N`
  只花渲染与脚本的时间；空闲时才用 16ms 的事件等待维持窗口响应。
- **时间线一致**。控制模式下窗口宿主同样启用虚拟时钟、固定随机源并使用无设备音频渲染器，
  一帧仍是 `1000/60` 毫秒；同一命令序列在两种宿主下得到相同的帧哈希（同一构建、GPU 唯一后端）。
- **`screenshot` 是窗口像素**，含留边与缩放，参数 `scale` 在该路径上不生效；无头宿主写的是
  引擎软件帧并支持整数降采样。`frame` 里的 `width`/`height`/`hash` 在两种宿主下都取自同一份
  引擎软件帧，因此可以直接跨宿主比较。
- **坐标是图层坐标**。窗口的缩放与留边不参与换算，`click`/`hit` 的 `x`/`y` 与无头宿主语义
  相同；需要窗口像素坐标时先按缩放换算。
- **原生模态框会阻塞通道**。脚本未捕获异常打开的系统对话框由人去关，关掉之前命令不会返回；
  无头宿主反而会把这类对话框降级成日志。脚本自己打开的模态窗口会持续跑帧直到关闭。

## 控制协议

换行分隔的 JSON-RPC 2.0：一行一条消息，`id` 可省略（通知，不应答）。
传输、命令表与宿主实现分三层（`cpp/core/host/control/`）：`Channel` 只负责按行收发
与 JSON-RPC 信封，`DispatchCommand()` 是两种宿主共用的方法表，`HostOps` 是宿主提供的
动作（推进几帧、截图给谁、作用于哪个窗口）。因此换命名管道或 Unix socket 只需替换
`Channel` 的读写，换宿主只需实现 `HostOps`，方法语义都不变。

`Channel` 在后台线程收行、在调用线程（引擎主线程）派发：无头宿主因此可以阻塞等待下一条
命令而完全不占 CPU，窗口宿主则能在等待期间继续处理自己的窗口事件。

命令执行在引擎主线程。**输入类命令只入队**，效果在下一次 `step` 时生效。

| 方法 | 参数 | 结果 |
|---|---|---|
| `editor.hello` | 仅 `protocolVersion`（整数 1） | `protocolVersion`、`methods`、`sharedTexture` |
| `step` | `frames`（默认 1，上限 100000） | `frames`、`live`、`frame` |
| `state` | `layers`（默认 true）、`text`（默认 false） | `frames`、`live`、`windows[]`、`frame`、可选 `text` |
| `text` | 无 | `storage`、`line`、`text`，游戏不提供时为 `null` |
| `hit` | `x`、`y` | 命中的图层（`name`/`left`/`top`/`width`/`height`/`type`/`enabled`），无命中为 `null` |
| `click` | `x`、`y`、`button`（left/right/middle）、`double` | `x`、`y` |
| `key` | `vk`、`down`（默认 true） | `vk`、`down` |
| `keypress` | `code`（字符码） | `code` |
| `screenshot` | `path`、`scale`（整数降采样，默认 1） | `path`、`frame` |
| `eval` | `script`（TJS 表达式） | `value` |
| `wait_text` | `text`、`frames`（上限，默认 600） | `found`、`frames`、`text` |
| `wait_stable` | `stable`（连续相同帧数，默认 3）、`frames` | `frames`、`stable`、`frame` |
| `quit` | `code` | `frames` |

编辑器可在启动后发送 `{"jsonrpc":"2.0","id":1,"method":"editor.hello","params":{"protocolVersion":1}}`。
默认报告 `state`、`step`、`quit` 和 `sharedTexture: false`。查询本身
不会推进场景、切换宿主或启用预览。错版、类型不符、缺项及多余参数返回宿主错误 `-32000`。
原有客户端无需握手。方法列表不限制其他测试命令，勿将整个 stdio 通道暴露给页面。

Windows x64 编辑器可为独立子进程设置 `KRKR2_EDITOR_PREVIEW=1`。仅当当前 SDL_GPU Vulkan
设备提供共享扩展时，握手才返回 `sharedTexture: true` 并列出以下两项能力。

- `editor.attach` 仅成功一次。传入已复制到本进程的 RGBA8 NT 纹理句柄 `handle` 和适配器
  `luid`（均为 16 位十六进制字符串），以及整数 `width`、`height`。导入后关闭句柄。
- `editor.frame` 接受从 1 递增的整数 `sequence`，推进一帧并将离屏快照复制到同设备的
  共享纹理，返回 `frames`、`sequence`、`serial`。提交通过 keyed mutex 同步。消费端必须
  在引用全部释放后才请求下一帧。失败或重建设备时结束本次会话，重新启动后再注册纹理。

独立 PSB 场景可通过子进程环境传入 `KRKR2_EDITOR_PSB_SEED`（十进制 uint32）。
首个 Motion 资源管理器读取后清除该变量，按原有资源加载流程处理。不要记录种子。

`frame` 是 `{valid, width, height, serial, hash}`：`serial` 每次呈现自增，
`hash` 是 RGBA 内容的 64 位哈希，与内存地址无关，可直接用于跨运行、跨后端的逐帧比对。

返回内容默认只含状态与哈希；截图必须显式请求并自行控制降采样，避免把调用方的
上下文撑爆。`eval` 能执行任意 TJS；引擎侧没有开关或门控（`HeadlessHost.cpp` 直接执行），
访问控制只能靠"不要把无头通道暴露给不可信调用方"。

## 状态树

`windows[].layers` 是从主图层开始的递归结构，字段为
`name`、`left`/`top`/`width`/`height`、`visible`、`seen`、`opacity`、`type`、
`order`、`enabled`、`hasImage`、可选 `hint`、`children`。
深度与节点数都有上限，避免异常场景让单次响应无界。

数据来自引擎侧 `tTJSNI_BaseLayer`（`cpp/core/visual/layer/LayerIntf.h`），不经过脚本，
所以不依赖游戏是否把图层暴露给 TJS。

两个局限必须明确：

- **没有图片文件名**。图层只保留像素，加载时用的存储名不保存在图层上。按图片名定位
  需要另加一个仅供测试的来源字段，目前未实现。
- **没有按钮语义**。标准 KAG 界面有完整的图层命名与可点击区域；自绘 UI 的游戏只是
  一堆无名图层，此时只能用 `hit` 加坐标判断，不能用"按文本找元素"。

`hit` 走的是真实输入路径（`GetMostFrontChildAt`），因此会触发脚本的 `onHitTest`，
可能改变结果或产生副作用。图层默认 `hitThreshold` 为 16，而不透明填充不会写入
alpha 通道，所以自绘的实心可点区域要显式设 `hitThreshold = 0` 才能命中。

`text` 取自脚本层的约定字段（`kag.conductor.curStorage`、`curLine`、
`kag.fore.messages.current.text`），字段不可用时返回 `null`，不会猜测。

## 验证

```sh
python tools/trace/headless_probe.py --engine <krkr2> --output-dir out/headless-probe
```

探针复制自编场景 `tests/smoke/core/fixtures/headless/startup.tjs` 到独立目录，检查窗口、
嵌套图层树、可见性、帧呈现、命中测试、图层改动影响画面、截图、点击到达脚本、
场景静止、表达式求值、文本查询与正常退出。

需要显示服务器与交互式桌面的场景验收只保留 Windows `sdl_windows_repro.py`：无头模式不覆盖窗口边框、
原生菜单、对话框、IME、真实窗口截图与视频画面。Linux X11 原生窗口/对话框探针已移除。

以 CMake 选项 `KRKR2_ENABLE_HEADLESS_SMOKE=ON` 可把上述探针注册为
`headless-protocol-runtime`、`headless-determinism-runtime`、`headless-mcp-runtime`
与 `headless-client-unit`；它们都不需要显示服务器，任何能构建桌面应用的平台都可运行。

窗口控制模式的验证：同一 fixture 用 `--rpc=stdio`（窗口）与 `--headless --rpc=stdio`
跑同一组 20 个 `step`，帧哈希逐帧一致，且窗口模式两次运行也一致；`state`/`hit`/`screenshot`
给出同一图层树与命中结果。

FrameStats（`KRKR2_FRAME_STATS=1`）现在同时覆盖无头与 SDL3 窗口宿主：每次引擎更新后
向 stderr 写 `[frame-stats]` 与 `[motion-stats]` 两行，后者记录 MotionPlayer 的调用数、
最大/直方图深度、重复进入、按 EvaluationPass 的图层求值与建树计数；实现共用
`FrameDiagnostics.h` 的 `ReportCounters`。无头 seed 0 同输入重复运行现在也固定
`Math.RandomGenerator`/`System.createUUID()` 的环境噪声池（`Determinism::Enable`
按 seed 重置池）。

真实游戏核对（『天神乱漫』KAG3，1280×720）：600 帧无头运行退出码 0；声明页 → 标题 →
点 START → 对话的 `storage:line` 从 `custom.ks:53` 走到 `１.ks:28`，截图与真实窗口一致；
录下 24 步交互后由两个独立进程同步推进，逐帧哈希完全一致。该游戏的 KAG 变体不提供
标准对白字段，所以 `text` 只返回 `storage`/`line`。

真实游戏的入口、数据集与退出码见[游戏与交互测试](../guides/game-testing.md)（`run_game.py`
一条命令准备副本、跑 `steps.json`、出 PNG 与位置）；本文件只描述协议与宿主行为。
`headless_game_smoke.py prepare/run` 仍在，用于只做"启动能跑到哪、有没有脚本错误"的观测。

## 未覆盖与已知限制

- 视频没有呈现目标，只有时间轴与音频照常运行，画面不参与帧哈希；其解码循环仍按
  真实时间推进，所以带视频的段落不是可重放的。
- 音频不打开设备，播放位置随虚拟时间推进，但**结束检测**仍由引擎内部的实时线程
  驱动。依赖 `SoundBuffer` 播完事件推进的游戏在无头下可能停在该处。
- `hitThreshold` 默认 16，不透明填充不写 alpha 通道，自绘的实心可点区域要显式设
  `hitThreshold = 0` 才能命中。
- 无头下窗口尺寸约束取 `iWindowLayer` 默认值（最小 0、最大 1920×1080），与真实窗口
  管理器给出的值不同。
- 虚拟时钟会把转场压缩成每帧固定 `1000/60` 毫秒的步进。步长越小越接近真实节奏，
  但长等待需要更多帧；当前步长固定，尚无命令行开关。
- 跨机器的帧哈希比较要求两边用同一份资源、同一构建/字体栈和同一个种子；同机构建下无头哈希
  可复现（t22：steps 4 次运行与 3 张 BMP sha 全同），但没有跨平台的实测证据。
- 窗口控制模式下 `screenshot` 的 `scale` 不生效（窗口像素已含缩放与留边）；需要引擎尺寸的
  帧请用无头宿主，或用 `frame` 的哈希判断。
- 窗口控制模式下，切换窗口焦点会触发 `TVPOnHostBackground`/`Foreground`，与原版窗口宿主
  一致；长时间无人操作的系统级行为（屏保、窗口最小化）不在自动化验证范围内。
