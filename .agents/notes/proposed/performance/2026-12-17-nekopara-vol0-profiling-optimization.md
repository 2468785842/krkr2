# nekopara-vol0 运行期调用栈、内存与优化方案调查

Status: proposed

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

## 优化顺序与验收建议

1. **Motion 几何求值（最高优先，风险低到中）。** 在 [Sdl3Surface.h](../../../../cpp/plugins/motionplayer/Sdl3Surface.h)
   引入每帧每节点构建一次的链求值器：按 `(surface, mask)` 预计算 2×2 线性矩阵（含 sin/cos）与条件项，网格
   内层只查表做向量乘加；`SurfacePoint` 用可复用 scratch/定长小缓冲，避免每个顶点 malloc/free。再在
   [PlayerUpdateGeometry.cpp](../../../../cpp/plugins/motionplayer/PlayerUpdateGeometry.cpp) 缓存每节点的 surface
   类型/尺寸/blank 解析结果与祖先拓扑，复用 `chain/infos` 和锚点求值（勿每节点复制 `anchorChain`/字符串）。
   `buildSubdivMesh` 独占 25.43% 全段样本（稳态 26.79%），但只能把其中可消除的分配、重复矩阵/三角和元数据
   作为收益上界，必须扣掉仍需做的向量和 Bezier 运算；先落这些等价改造，再量收益。
2. **仿射/未变化网格早退（第二批次）。** 在不改变 0.02 判定结果的前提下先由控制网/状态判断是否仿射，避免
   “先全量展开再丢弃”；shape 与 ownIcon 若用同一网格只求一次；为节点缓存几何签名，仅状态变化才重算。
   收益取决于本场景实际变形节点比例，先加计数/Tracy 子 zone 再决定是否值得。
3. **GPU 双采样快照与 blend2（最高收益潜力，风险高）。** 先按 blend 方法名加计数，确认 167,948 次 L4061
   blend2 和 198,778 次 snapshot 的头部来源；对连续写同一目标、需要读旧目标像素的算子，评估 ping-pong
   目标（读 scratch、写另一张，省每次整区拷贝）或合批；能用固定管线/单次 shader 表达的不要走双采样。
   保留局部 region、opacity、alpha 阈值、读回与 GPU-only 契约，禁止以软件回退换速度。验收看 snapshot
   次数/字节/提交耗时与 `render.gpu.blend2`、驱动线程 self 同降，单看 GPU 时间不够。
4. **定时器初值与虚拟时钟纪元（低风险启动优化）。** 把 `_timer_idx` 改为首次使用时或时钟切换时按当前
   虚拟/真实 tick 初始化，并让切换前登记的 timer 重新落桶；不要简单改 headless 起始值为真实 uptime，
   那会把墙钟依赖带进确定性。验收需覆盖虚拟时钟、真实时钟、一次性/周期 timer；目标消除标题阶段约 3.3 s
   一次性 CPU，稳态帧率收益为零。当前根因是源码推断，先记录首个 `ProgressAllTimer` 的 `past` 复验。
5. **内存只做有栈归因的减峰。** 目前无引擎泄漏证据，不盲目调 TJS GC 阈值。先复用第 1 项的临时缓冲并
   去掉每帧字符串/拓扑重建，观察峰值 387 MB、稳态锯齿是否降低；若仍高，再用 Allocations 的存活栈归因
   到具体缓存并设上限，验收包含长时 3600+ 帧不单调上涨。

建议实施时从干净/冻结的 Release 快照重新采同场景基线与 A/B（固定 seed、帧数、无 `MALLOC_STACK_LOGGING`）；
保留同机同构建的相对占比。功能门限至少包含 `motionplayer` 单测、首场景截图/区域哈希或同构建像素 diff、
GPU fallback 仍为 0、leak 栈无引擎帧；这些是待实施验收项，本轮未修改源码、未验证任何优化后的收益。
