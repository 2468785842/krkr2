# 无头宿主与 stdio 控制协议

Status: implemented

## 问题

游戏验收原先只有窗口路径：`tools/game-smoke/` 装 `AfterStartup.tjs` 钩子、轮询
`out/` 下的状态文件、按真实时间等待，再靠窗口截图或 KAG `snapshotLayer` 存图。
单次 smoke 以秒计，AI 每轮迭代都在等真实时间，也无法逐帧比较两个后端的画面。

本轮目标是先拿到"无窗口 + 全速推进 + 结构化状态 + 可编程控制"，把提速和可观察性
落地；确定性、虚拟时钟与 MCP 外壳留给后续提案。

## 决定

不新写宿主，而是在现有入口下加一个模式。`iWindowLayer` 是纯虚接口，窗口工厂只有
`TVPCreateAndAddWindow` 一个入口，因此换掉这一个函数就换掉了整个窗口层；
`krkr::host::LocalServices` 明确不依赖窗口系统，`Platform_*.cpp` 是 OS 抽象而非窗口实现，
都可以整体复用。

传输选 stdio 上的换行分隔 JSON-RPC 2.0，不引入 socket 库：引擎只面对字节流，
将来换命名管道或 Unix socket 不需要改方法语义。

## 实现位置

| 位置 | 职责 |
|---|---|
| `cpp/core/environ/headless/HeadlessHost.{h,cpp}` | `HeadlessWindow`、会话、全速帧循环、`HostOps` 实现 |
| `cpp/core/environ/control/`（传输、命令表、状态探查） | 2026-12-09 起从 headless 目录拆出，见 [控制通道解绑](../architecture/2026-12-09-headless-control-decoupling.md) |
| `cpp/core/environ/sdl3/NativeServices.cpp` | 窗口工厂、视频呈现、模态绘制与截图按模式分派 |
| `cpp/core/environ/launch/LaunchOptions.*`、`DesktopLaunch.*` | `--headless`、`--rpc=stdio`、`--frames N`（四个开关现已互不隐含） |
| `cpp/core/log/TVPInitLog.*` | `TVPRedirectLogsToStderr()`，避免日志污染协议流 |
| `platforms/{windows,linux,macos}/main.cpp` | 按解析结果选择无头或 SDL3 运行 |
| `tools/game-smoke/core/fixtures/headless/startup.tjs` | 自编场景：命名图层、嵌套、隐藏图层、点击记录 |
| `tools/trace/headless_probe.py` | 16 项协议与状态检查 |

关键实现事实：

- 无头不初始化 SDL 视频子系统，也不创建 `SDL_Window`；画面来自
  `iTVPTexture2D::GetPresentationFrame()` 的 `RGBAFrame`，与 SDL 宿主上传纹理的是同一份数据。
- 帧循环直接调用 `TVPUpdateEngineFrame()`，去掉了 SDL 宿主每帧的
  `SDL_WaitEventTimeout(16)`。
- `--rpc=stdio` 下先重定向日志到 stderr，再把 stdin/stdout 设为二进制模式（Windows），
  然后才开始读命令。
- 输入类命令只入队，效果在下一次 `step` 时生效，与窗口路径的事件时序一致。
- 帧哈希用 64 位 FNV-1a 按 8 字节字折叠，与内存地址无关。

## 证据

核对基线：分支 `dev`，HEAD `76ea288`；工作区另有与本主题无关的 `layerExDraw` 改动。

构建（Windows Debug，MSVC 14.44，vcvars64 环境内）：

```sh
cmake --build out/windows/debug
ctest --test-dir out/windows/debug --output-on-failure --no-tests=error
python scripts/check_core_module_deps.py
```

- 全量测试 112/112 通过（改动完成时）；`launch` 相关 7/7 通过，其中新增
  `desktop launch parses headless and control modes`。
- `check_core_module_deps.py` 通过（12 个 foundation 目标）。
- 新增 `KRKR2_ENABLE_HEADLESS_SMOKE` 选项后注册 `headless-protocol-runtime`，
  实测 0.24–0.40 秒通过。
- 收尾复跑时全量 124 项中有 3 项失败，均在并行进行的插件工作上：
  `json_format_tests_NOT_BUILT`（新目标未构建）与两条 `motion snapshot ...`
  （motionplayer 改动）。本主题涉及的 `headless-protocol-runtime`、`launch`、
  `config manager` 各项全部通过。

协议探针：

```sh
python tools/trace/headless_probe.py \
  --engine out/windows/debug/bin/krkr2/krkr2.exe --output-dir out/headless-test/probe-04
```

16 项全部通过：窗口存活、画布 320×240、主图层名为 root、嵌套子图层、
隐藏图层 `visible=false`、帧呈现且有像素、`hit` 命中 panel 与回退 root、
图层改动改变帧哈希、截图落盘（160×120 32bpp BMP，`scale=2`）、
点击到达脚本（`60:50`）、`wait_stable`、`eval`、无场景时 `text` 返回 `null`、正常退出。

重复性（两个独立进程，相同输入序列）：

```
run A: [9761233516774706051 × 5]
run B: [9761233516774706051 × 5]
```

吞吐：同一场景 1000 帧 0.16–0.22 秒（约 4600–6400 fps）；SDL 宿主循环因每帧最多等
16 ms，上限约 62 fps。

无回归：用 `tools/game-smoke/repros/fixtures/sdl-host/startup.tjs` 启动 SDL3 宿主，窗口正常创建，
场景记录到 `ready` 与 `resize:320:240` 后由测试脚本主动终止。
不建窗口的脚本两条路径都以 0 退出且不打印错误（`Application->IsTarminate()` 已置位）。

## 完成条件与状态

- 无头跑通自编场景并正常退出：满足。
- 结构化状态（图层树、命中测试、帧哈希）可用：满足。
- 同一输入序列重复运行帧哈希一致：仅对不使用随机数的场景满足。
- 有头路径不回退：Windows 上已核对。

## 未验证与剩余问题

- Linux 与 macOS 只做了源码分派改动，未构建验证。
- 未在真实商业游戏上运行；`text` 依赖 KAG 约定字段，自绘 UI 的游戏只能拿到图层。
- 音频不替换为空输出，视频没有呈现目标，两者都不参与帧哈希。
- 确定性（固定种子、同步图像加载）与虚拟时钟未实现，见
  [无头测试宿主后续阶段](../../proposed/testing/2026-12-01-headless-test-host.md)。
- 无头下窗口尺寸约束取 `iWindowLayer` 默认值，与真实窗口管理器给出的值不同。
