# nekopara-vol0 运行期调用栈、内存与优化实施

Status: implemented

## 范围与构建身份

2026-12-17 在 macOS 26.5.1 arm64 上以无头协议、seed 0 运行 `nekopara-vol0`，从标题推进到正篇首场景
（`start.ks:18`，双 E-mote 立绘，1280×720），覆盖启动、载入、首场景稳定帧与正常 `quit`；不覆盖后续剧情、
窗口呈现、音频设备、存读档或 Windows/Linux。数据来自实际运行和采样，不是根据旧 Tracy 记录推算。

Git 基线为 `bc797433`，采集期间工作树被并行修改，因此以下数字绑定到具体二进制，不作为干净树绝对值：

| 用途 | 构建与二进制 SHA-256 前缀 |
|---|---|
| 初始 Release 冒烟/首轮时间线 | `out/macos/release`，`2143238608ba…` |
| 非 Tracy 精确时间、GPU 统计、泄漏扫描 | `-O3 -g -DNDEBUG`、`KRKR2_ENABLE_TRACY=OFF`，`593552d7d4b2…` |
| RelWithDebInfo 区域计时交叉校验 | `KRKR2_ENABLE_TRACY=ON`，`8e7d9f288b9f…` |
| 长时 RSS 序列 | 后续 Release 快照，`17bdc5a8f094…`；只用于同一进程的趋势 |

完整 xctrace XML/逐样本栈、原始日志、解析脚本与二进制快照在 `out/nekopara-profile-20261217/`（忽略）。
初始 Release 冒烟带 `--hash-set hash_gpu` 为 10/10、exit 0、墙钟 27.65 s；默认 `run_game.py` 因
`opening-room` 历史软件黄金 `c3856cfc…` 与实际 `96dca6ca…` 不同退 1，截图确认画面正常。这是旧门限，
且不同构建的画面/稳态哈希不同（同二进制重复正常）；不能拿跨构建绝对哈希判性能改动回归。

## 原生调用栈实测

Xcode Time Profiler 附着于 `593552d7…`，预热后共 1740 帧，正常退出 0；记录 68,793 个 Running 样本、
14,343 个唯一根到叶调用栈，完整逐样本回溯无截断。样本 CPU 时间合计 68.793 s：主线程 49.303 s（71.7%），
其余线程 19.490 s（28.3%）。按附着开始后的采样时间分阶段：标题 3.696 s、载入 22.122 s、稳态 42.975 s。

| 路径/函数（精确追踪） | 样本时间 | 占全段 CPU | 口径 |
|---|---:|---:|---|
| `motion::sdl3::buildSubdivMesh` | 17.497 s | 25.43% | 含内联子路径；稳态占 26.79% |
| `motion::sdl3::evaluateSurfaceChain` | 8.078 s | 11.74% | self；稳态 5.251 s |
| `motion::sdl3::buildMotionLinear` | 5.966 s | 8.67% | self；稳态 4.035 s |
| `motion::sdl3::evalBezierSurface` | 0.936 s | 1.36% | self；另有 sincos/sin 样本 |
| `motion::Player::renderToSeparateLayerAdaptor` | 8.230 s | 11.96% | inclusive |
| `renderAccurateSlaLike_0x6C9CA8` | 7.709 s | 11.21% | inclusive |
| `mach_msg2_trap` | 11.237 s | 16.33% | self，集中在 Metal 驱动提交工作线程 |
| `_platform_memset` / `_xzm_free` / `_platform_memmove` | 1.853 / 1.129 / 0.937 s | 5.70% | self，分布见完整栈 |

`tTJSInterCodeContext::ExecuteCode` inclusive 34.009 s（49.44%）**不是**脚本解释器自身慢：其中大部分是
TJS 事件进入 `EmotePlayer::progress` 等原生回调，progress inclusive 24.121 s（35.06%）。主要可优化成本
在 Motion 几何求值，而不是 TJS 字节码循环。

源码与 self 分布一致：[Sdl3Surface.h](../../../../cpp/plugins/motionplayer/Sdl3Surface.h) 的
`evaluateSurfaceChain` 每次求值都在堆上新建 `std::vector<SurfacePoint> points`；`buildSubdivMesh` 对每个
(div+1)² 网格顶点调用它。内层对每个 SurfaceEntry/point 又调用 `buildMotionLinear`，非零角度时每个点重复
`cos/sin`；Bezier 路径另做 16 项累加。[PlayerUpdateGeometry.cpp](../../../../cpp/plugins/motionplayer/PlayerUpdateGeometry.cpp)
的 `updateEmoteSurfaceGeometry` 每帧每节点重建/复制 `chain` 与 `anchorChain`、复制 `std::string src`、
用 `substr + std::stod` 重新解析 `blank/w:h:ox:oy`、线性搜索子 Player 归属，再为 shape 与 ownIcon 各建一次
网格；先完整展开网格，之后才判断是否其实为仿射（阈值 0.02）。

### 启动期的虚拟时钟/定时器跳变

标题阶段 3.696 s CPU 中，`TVPTimer::ProgressAllTimer` self 2.358 s 加 `tTVPTimerImpl::FireNext` self
0.951 s，共 3.309 s（该阶段 89.5%，全段 4.8%）；载入/稳态不再出现。源码分析（高置信待插桩确认）：
[TVPTimer.cpp](../../../../cpp/core/utils/impl/TVPTimer.cpp) 的 `_timer_idx` 是静态对象，在主函数前用真实
平台 tick 初始化；[VirtualClock.cpp](../../../../cpp/core/utils/VirtualClock.cpp) 随后由无头宿主启用并从 0
计时。本次主机 MONOTONIC 约 2.309×10⁹ ms，首帧虚拟 tick 很小，无符号差转成约 1.986×10⁹ 的正 int，
定时器轮盘一次性追赶约 19.86 亿格；每次启动耗时量级与实测吻合。宿主机 uptime 较短时差值可能为负而整段
跳过，属于同一初值/纪元不一致的另一种表现。其余 `TVPTimer` 使用者及真实时钟模式必须一并验证。

## GPU 统计与区域交叉校验

`593552d7…`、`KRKR2_GPU_STATS=1`、额外 300 稳态帧（总 1140 帧），exit 0、墙钟 44.891 s：

- `snapshots=198778`（约 174.4 次/帧）、`snapshotKB=18577884`、`snapshotUs=7031722`（约 7.03 s 提交耗时）、
  `fullSnapshots=7646`、`snapshotAllocs=1`（复用已生效，不是反复分配纹理）。
- `uploads=375`、`bytes=58MB`，全部 `firstuse`；`readbacks=83`、`readbackKB=50755`；
  `gpu-fallback summary total=0 compose=0`；无软件回退可解释成本。
- 另一次 RelWithDebInfo+Tracy（`8e7d9f28…`，额外 300 帧，1142 个连接帧/1140 个引擎帧）：
  `engine.frame` 51.974 s；`motion.progress` 16.220 s（30.71%）、`motion.draw` 7.284 s（13.79%）；
  `render.gpu.snapshot` 7.989 s（15.13%，count=198778）；`render.gpu.blend2`
  [L4061](../../../../cpp/core/visual/backend/sdlgpu/SdlGpuRenderManager.cpp#L4061) total 14.577 s（27.61%，
  count=167948）、self 7.764 s；L2897 的 `AlphaBlend_d` 另占 2.271 s。Tracy zone 可嵌套，不能相加。

两个独立构建的 snapshot 次数都是 198,778，且内部计时 7.03 s 与 Tracy 7.99 s（含插桩/调试开销）相互印证。
[SdlGpu.cpp](../../../../cpp/core/visual/backend/sdlgpu/SdlGpu.cpp) 的 `MakeSnapshot` 位于双采样混合路径，
每次把目标区域 `CopyRect` 到 scratch 后才能读写；它是 GPU 提交与驱动线程开销的上游，不是单纯 GPU 算力等待。

## 内存驻留与泄漏

Release `17bdc5a8…` 无采样器附加，持续 4440 帧（240 标题 + 480 + 120 + 3600 额外帧），exit 0、257.308 s。
进程 RSS：标题 386.4 MB，首场景 387.5 MB；稳态先升至 382 MB，随后在总约 1680 帧时降至 144 MB，之后在
约 3000/3960 帧附近再次回落，最低约 97 MB，结束时 99 MB。峰值约 387.5 MB、谷值约 97 MB；这是带大幅
回落的锯齿，不是持续单调上涨，不能直接定性为泄漏（早期不同构建曾见 283→152 MB，绝对值不可跨构建比较）。

`593552d7…` 以 `MallocStackLogging=1` 运行，在稳态暂停指令通道执行
`/usr/bin/leaks --fullStacks --noContent <pid>`，引擎随后 exit 0。leaks 报告
“1,155,293 nodes malloced for 399,053 KB；191 leaks for 12,496 total leaked bytes”，工具因发现而 exit 1。
全部 191 个块归为两条 `ROOT CYCLE: NSXPCConnection`，调用栈只在 `com.apple.AppIntents` /
`com.apple.LinkServices`（`LNProcessInstanceRegistryClient makeXPCConnection`）及 libdispatch/Foundation；
没有一条经过 `krkr2` 引擎帧。结论限定为“未发现引擎代码可达的明确泄漏栈”；Apple 框架根环是否可消不算
本项目缺陷，leaks 也不覆盖所有非 malloc/内核资源。该诊断模式把物理 footprint 抬到约 963 MB且改变帧哈希，
只能用于泄漏可达性，不能拿这些 RSS/哈希做性能基线。
## 已实施的优化
- **Motion 几何求值**（[Sdl3Surface.h](../../../../cpp/plugins/motionplayer/Sdl3Surface.h)、
  [PlayerUpdateGeometry.cpp](../../../../cpp/plugins/motionplayer/PlayerUpdateGeometry.cpp)、
  [MotionNode.h](../../../../cpp/plugins/motionplayer/MotionNode.h)）：新增 `SurfaceChainEvaluator`，对同一
  renderMethod 链按 `(surface, 5-bit mask)` 缓存线性矩阵（含 sin/cos），`SurfacePoint` 与矩阵缓存按线程复用；
  `buildSubdivMesh` / `buildRectCorners` 每次只构建一个求值器，圆/点 shape 的 65 个采样共享一个求值器。
  `updateEmoteSurfaceGeometry` 复用 `chain/infos`，锚点求值临时改根再恢复而不再复制整条 `anchorChain`，
  source 只持有引用，`blank/w:h:ox:oy` 按 source 文本缓存解析结果，网格直接复用节点缓冲，shape 的
  8×8 网格在 ownIcon 同 div 时复用。**未实施**控制网仿射早退和控制网/状态签名脏缓存，留作下一批。
- **GPU 双采样合批**（[SdlGpu.cpp](../../../../cpp/core/visual/backend/sdlgpu/SdlGpu.cpp)、
  [SdlGpu.h](../../../../cpp/core/visual/backend/sdlgpu/SdlGpu.h)）：`BlendWithDst`、`BlendWithOverRect`、
  `FillWithDstBlend` 在无模板时先落盘待处理供给上传，再在**同一个 command buffer** 内编码目标区域
  GPU copy pass 与 `Blend2Draw` render pass，只提交一次；失败取消，模板路径保留原两次提交。快照池与
  次数/字节未变；`snapshotUs` 只计 `MakeSnapshot` 内耗时（合批时不重复计共享提交），口径已同步
  [纹理呈现](../../../../docs/subsystems/render-presentation.md)。
- **定时器纪元**（[TVPTimer.cpp](../../../../cpp/core/utils/impl/TVPTimer.cpp)、
  [VirtualClock.cpp](../../../../cpp/core/utils/VirtualClock.cpp)）：`_timer_idx` 不再在静态初始化时
  读取真实时钟；`VirtualClock::Generation()` 在每次 `Enable()` 递增。TVPTimer 首次使用时按当前 tick
  初始化，纪元变化时清空旧桶、把纪元前已登记且已武装的 timer 按原间隔重新落桶，未武装者不会误触发。
- **内存减峰**：主要来自上述临时缓冲、字符串/锚点副本和节点网格缓冲复用，以及 GPU 每笔少一个短命
  command buffer；没有用改 GC 阈值或强制释放掩盖增长。
## 同机 A/B 复测
基线为干净 `fa6feb0d` 的 Release 快照（SHA-256 `5c942c4b7766…`），优化版为含以上改动的 Release
（`87a2fcbd12c8…`），同机同 seed、无 `MALLOC_STACK_LOGGING`，每轮独立 purge savedata。
| 测量 | 基线 | 优化后 | 变化 |
|---|---:|---:|---:|
| 两轮正常推进到 `opening-late` 再额外 300 帧的墙钟 | 43.770 / 43.421 s | 34.052 / 34.082 s | 均值 43.596→34.067 s，**-21.9%** |
| 其中标题 240 帧墙钟 | 均值 4.507 s | 均值 0.769 s | 少约 3.74 s（-82.9%） |
| `KRKR2_MOTION_PROFILE=1` 的 avg_progress / avg_draw | 8.603 / 3.668 ms | 6.754 / 3.505 ms | progress **-21.5%**，draw -4.4% |
| `KRKR2_GPU_STATS=1` 到额外 300 帧的墙钟 | 46.171 s | 35.699 s | **-22.7%**；均 exit 0 |
| 内置 `snapshotUs` | 7,073,662 µs | 1,273,427 µs | 只作旁证：合批后提交计时归入共享批次 |
| 持续 4440 帧 RSS | 2 次运行均 exit 0 | 同左 | 见下 |
`KRKR2_GPU_STATS=1` 的优化版 `snapshots=198762`、`snapshotKB=18576960`、`snapshotAllocs=1`、
`[gpu-fallback] summary total=0 compose=0`；快照次数/字节与基线的 `198778` / `18573305` 基本相同
（场景动画存在既有进程间不确定性），合批收益是少提交而非省拷贝。最终 Release 用官方
`run_steps.py nekopara-vol0 --hash-set hash_gpu --purge-savedata` 复跑 10/10、exit 0、墙钟 20.87 s，
首场景双立绘/对话框正常。
长时内存（`ps` RSS，4440 帧）：基线标题 377.2 MiB、首场景 637.5 MiB，稳态峰值 **659.06 MiB**
（额外 3360 帧），到额外 3420 帧回落到 556.86 MiB，最终 557.70 MiB，墙钟 217.256 s。优化版标题
379.1 MiB、首场景 640.0 MiB，稳态峰值 **651.94 MiB**（额外 1980 帧），提前到额外 2040 帧回落到
503.02 MiB，最终 513.75 MiB，墙钟 189.480 s（-12.8%）。峰值降 7.13 MiB（-1.1%，幅度小），首次
回落后的低点降 53.84 MiB（-9.7%）、终值降 43.95 MiB（-7.9%），且回收早约 1380 帧。此前调查的
387→97 MB 是另一构建的绝对值，且本机工作树在两次调查之间已有其他提交，只比较这组同基线 A/B。
## 验证、边界与后续
- 最终格式化后构建 exit 0；`timer_wheel_tests` 16 断言/2 用例、`motionplayer_blink_tests`
  6519 断言/63 用例（新增随机多层链逐位对拍旧求值器及 div=2/5/8 网格）、`sdlgpu_tests`
  12154 断言/180 用例全部通过。新增用例已登记于各自 `CMakeLists.txt` 并经 `ctest -N` 查到。
- 现有场景的 `opening_hash` / `opening_late_hash` 在重复的基线进程与重复的优化版进程之间都会变化
  （例如基线两次 `opening_hash` 已不同），属于既有非确定性；因此不拿旧绝对帧哈希作回归门限。
  本次用同场景墙钟、内置计数、RSS 和单测/截图验证，GPU 算子像素正确性由 180 个设备用例覆盖。
- **未验证**：真实窗口呈现/音频设备、完整剧情、Windows/Linux/Android 构建；模板激活的 blend2
  仍走原两提交路径，未做 ping-pong 目标，因而 snapshot 次数/字节未降，流式多笔合批也未做。
  本轮未重跑 MallocStackLogging 泄漏扫描；内存结果是一次长运行 A/B，峰值小幅下降与回收后低点/
  终值下降应分开看，不能把 RSS 回落直接称为修复了某个泄漏。
