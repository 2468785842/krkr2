# 无头宿主与控制协议

无窗口、无显示服务器、无音频设备的宿主，用于让自动化测试和 AI 以远高于实时速度
推进游戏，并通过结构化状态代替截图判断。核对日期：2026-12-01。

## 启动

```sh
krkr2 --game /games/example --headless --frames 600
krkr2 --game /games/example --rpc=stdio
krkr2 --game /games/example --headless --frames 600 --seed 7
krkr2 --game /games/example --headless --frames 600 --script-backend=ciallang
```

`--script-backend=NAME` 与桌面模式一致，两个后端在同一二进制内，因此可以只换这个参数
用同一份素材、同一帧数和种子分别跑一遍无头记录，再比对剧情位置与帧哈希。

`--headless` 表示不创建窗口；`--frames N` 表示跑满 N 帧后退出（`N` 为 0 时只做启动）；
`--seed N` 指定确定性种子（默认 0）；`--rpc=stdio` 隐含 `--headless`，改为按命令推进。
参数解析与错误码见[桌面命令行](desktop-cli.md)。

无头模式复用 SDL3 宿主的平台服务（`environ/sdl3/*/HostServices`、`Platform_*.cpp`、
JSON 配置与本地资源），只是不初始化 SDL 视频子系统、不创建 `SDL_Window`、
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
| 窗口 | `SDL_Window` + `SDL_Renderer` | `HeadlessWindow`（`iWindowLayer`），画面留在内存 |
| 帧节奏 | 每帧 `SDL_WaitEventTimeout(16)`，上限约 62 fps | 不留等待，连续跑满 CPU |
| 截图 | 从窗口读回像素 | 从引擎软件帧直接写 BMP，可整数降采样 |
| 原生对话框 | 平台原生框 | 不安装对话框后端；消息框退化为 stderr |
| 视频画面 | SDL 纹理叠加 | 无呈现目标，音频与时间轴照常运行 |
| 窗口尺寸约束 | 由窗口管理器决定 | `iWindowLayer` 默认值（最小 0、最大 1920×1080） |

日志在 `--rpc=stdio` 下全部改走 stderr，stdout 只承载协议。重定向从命令行解析后就开始，
因此归档校验阶段也不会污染协议流；之后懒创建的日志类别同样落在 stderr。
客户端需要持续排空 stderr，否则大量日志会把管道写满并让引擎阻塞在写入上。

## 控制协议

换行分隔的 JSON-RPC 2.0：一行一条消息，`id` 可省略（通知，不应答）。
传输与语义分离：`ControlServer` 只负责按行收发与 JSON-RPC 信封，`ControlHost` 才是
引擎侧的方法实现。将来换命名管道或 Unix socket 只需替换 `ControlServer` 的读写，
方法语义不变。

命令执行在引擎主线程。**输入类命令只入队**，效果在下一次 `step` 时生效。

| 方法 | 参数 | 结果 |
|---|---|---|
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

数据来自引擎侧 `tTJSNI_BaseLayer`（`cpp/core/visual/LayerIntf.h`），不经过脚本，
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

探针复制自编场景 `tools/game-smoke/core/fixtures/headless/startup.tjs` 到独立目录，检查窗口、
嵌套图层树、可见性、帧呈现、命中测试、图层改动影响画面、截图、点击到达脚本、
场景静止、表达式求值、文本查询与正常退出。

需要显示服务器与交互式桌面的场景验收只保留 Windows `sdl_windows_repro.py`：无头模式不覆盖窗口边框、
原生菜单、对话框、IME、真实窗口截图与视频画面。Linux X11 原生窗口/对话框探针已移除。

以 CMake 选项 `KRKR2_ENABLE_HEADLESS_SMOKE=ON` 可把上述探针注册为
`headless-protocol-runtime`、`headless-determinism-runtime`、`headless-mcp-runtime`
与 `headless-client-unit`；它们都不需要显示服务器，任何能构建桌面应用的平台都可运行。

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
- 跨机器的帧哈希比较要求两边用同一份资源、同一个渲染器和同一个种子；软件渲染保证了
  这一点，但没有跨平台的实测证据。
