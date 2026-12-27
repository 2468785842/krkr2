# MotionPlayer / E-mote 性能优化实施计划

Status: proposed

## 目标与起点

目标是在复杂待机、多人同屏和连续曲面变形场景降低整帧耗时与长帧波动，保持默认画面和脚本行为。只处理 MotionPlayer 及其所需的渲染接口，不改宿主帧率、全局调度或其他图层的质量。附件中的 33 项技术按下表分组，编号沿用原文。各项收益待测，不预设加速倍数。

依据为 `d08ee3a6` + 2026-12-21 dirty working tree。先接续[扁平求值计划](2026-12-19-motionplayer-flat-evaluation.md)的验收，进度以[执行记录](2026-12-19-motionplayer-flat-evaluation.log.md)末两节和当前代码为准。

- [PlayerFrameProgress.cpp](../../../../cpp/plugins/motionplayer/PlayerFrameProgress.cpp) 已使用求值计划和分遍调度。[求值测试](../../../../tests/unit/plugins/motionplayer/motion_evaluation_test.cpp)已有版本失效、静态叶跳过、眨眼随机数、重名锚点与相机覆盖。先核对缺口，沿用现有节点和计划。
- [PlayerUpdateGeometry.cpp](../../../../cpp/plugins/motionplayer/PlayerUpdateGeometry.cpp) 已有遍内路径复用。历史 Windows Tracy 样本中，分层绘制自身时间高于几何，之后是选择求值。[PlayerRenderTargets.cpp](../../../../cpp/plugins/motionplayer/PlayerRenderTargets.cpp) 的 `motion.draw.sla` 包含驱动调用，不能从 CPU 区间推断 GPU 饱和。历史单次墙钟和局部闭包基准不足以放行本轮。

## 2026-12-21 首批实施记录

- 基于 `d08ee3a6` 的 dirty working tree，新增[双进程工具](../../../../tools/trace/motion_ab.py)与[用法](../../../../tools/trace/README.md#motionplayer-最终层跳过对照)。当前 Full 只关闭最终层跳过，保留共享的调度器、锚点裁剪、几何缓存。Verify 先对照两次 Full，再对照 Incremental。扩展状态覆盖包围盒、节点四角、网格与派发尝试。ID、顺序、浮点文本和内部标志严格比较，保留首差。未验证旧二进制、绘制项顺序、命中查询和回调返回值。
- [公开夹具实测](../../../reports/2026-12-21-motion-final-ab.json)通过一致性检查，但没有实际跳过，不能据此宣称优化收益。独立实例单测覆盖静态叶复用、透明度写入失效和再次复用。
- 追加 `--trace-inputs` 后，公开夹具的子播放器首次失效均紧接 `PlayerVariable.cpp::bindParameterValue` 的同值模式 1→0 写入，根播放器的参数失效未归到具体写入。例：第 80 帧 Player 10 的 `face_eye_open` 由 [10,1] 变为 [10,0]。同帧后续仍有物理相关数值变化和重建。由于 `PlayerUpdateChildMotion.cpp` 用模式控制子动画分支，保留模式写入与失效。下一步仅对未换源、未覆盖的静态叶检查 Final 入口的完整输入能否恢复一致。
- 叶节点复查已完成。第 80 帧 Player 5 的 `head_UD` 从 [30,1] 改为 [30,0]，`canSkipFinalLayerEvaluation` 先检查，随后 `PlayerUpdateLayerEval.cpp::updateLayersPhase1_PreLoop` 才同步回 [30,1]。按结果序号对齐上次 Final 后，Player 5、8、9、13、14 在同步后局部指纹一致，包含祖先输入的完整指纹仍不同。保留现有跳过条件。下一步验证这些叶节点实际消费的祖先参数、父级几何与可见性依赖，再决定是否试验只复用节点主循环结果。
- 真实场景受阻。安装目录的 `data.xp3` SHA-256 为 `6384cd1a312d64574339fe9066120bcd7cd997b9a4b0378ca4b1ddffe9d2cfbf`，缺少清单要求的 `patch.xp3`。隔离副本首次推进前报 `startup failed: corrupted execution file`。同目录压缩包也未列出补丁。保留原黄金步骤与校验，不将公开夹具计为真实窗口 900 帧或无头 1740 帧验收。
- 待补匹配版本后按原双轨复采，另补动态事件与粒子场景、多实例共享资源、分层绘制 CPU/GPU 归因与内存峰值。其余平台未验。

## 2026-12-22 网格几何计算

- [实测报告](../../../reports/2026-12-22-motion-geometry.json)以分层提交优化后的二进制为基线。Windows Release Vulkan 隔离回放，固定 seed 0。首轮新旧版各有一次第 720 帧画面偏离目标，原因未定位。整组重跑，三对起止哈希及结束帧截图均匹配，关闭诊断计时第 721–900 帧，每轮均帧耗时的中位数 36.67 → 33.50 ms（−8.63%）。各轮负载不同，不能直接用上轮绝对耗时推算累计收益。
- 统计另跑，几何区间均值 12.36 → 8.28 ms（约 −33%）。每帧平均 83.67 张网格、12367.13 个顶点，缓存命中次数不变。四顶点试验为 9.95 ms，最终使用 16 顶点跨行分组和 SSE2 四顶点贝塞尔求值，未改变划分精度。
- 窗口 720/900 与无头 840/1740 帧截图、两轨完整状态和计数对齐。历史区域黄金差异保留。Debug MotionPlayer 81 项、33323 个断言通过，扩展逐位对照覆盖 1、4、15 等划分。未在其他平台验证。

## 2026-12-22 分层绘制和图层复制

- [实测报告](../../../reports/2026-12-22-motion-sla.json)记录 Windows Release Vulkan 隔离游戏回放。以参数绑定优化后的二进制为基线，使用同一游戏副本和输入，交替先后顺序。关闭诊断，窗口预热 720 帧，计时 721–900 帧，三对都改善。每轮均帧耗时的中位数从 40.52 降至 36.43 ms（−10.1%）。
- 单独采集帧统计。每帧仍执行 59 次分层复制，绘制次数和复制字节数一致。GPU 提交均值 146.10 → 36.98 次，分层绘制 13.67 → 10.26 ms，其中复制区间 8.62 → 5.38 ms。计时包含提交开销，不能累加，也不代表 GPU 执行时间。
- `SdlGpu.cpp` 中四边形变形和动态网格复用帧内命令缓冲。共享顶点与传输缓冲仍轮换使用，专用网格缓冲升级独立提交。只有淘汰专用缓冲需要在回池前提交。未跳过图层清空、复制或遮罩。窗口（720、900 帧）与无头（840、1740 帧）截图、各轨完整动画状态和计数与基线一致，历史黄金差异仍保留。
- Debug 下 MotionPlayer 81/81，SDL GPU 单进程 195/196。高斯模糊像素比较在独立还原本轮 GPU 改动的构建中也失败。动态网格专项 20 个断言通过。其他平台未测。

## 2026-12-22 参数绑定与分层绘制

- 按用户要求暂停叶节点跳过和祖先依赖优化。保持 Final 复用规则。新版本与同样带计时的旧版进行跨构建对拍，见[测量报告](../../../reports/2026-12-22-motion-bind.json)。窗口目标帧率限制了公开样本墙钟改善，无头五对计时均下降。
- `NodeTree.cpp` 收集子动画、粒子组的混合顺序索引，`RuntimeSupport.cpp` 随节点树重置清空。`PlayerVariable.cpp` 仍实时取得粒子和子播放器，复用待处理栈空间，避免为每个播放器另建子列表。单测覆盖两类节点交错、粒子动态增删和重建。没有缓存跨帧裸指针。
- 已找到另一份匹配清单的归档。隔离副本进入正篇，窗口第 720、900 帧和无头第 840、1740 帧的跨构建截图及各轨完整状态一致。第 720 帧开场区域黄金期望 `c3856cfc…`，实际 `1e069bec…`，标准运行器退 1。两版同帧 BMP 均与本轮标准运行器输出一致，未改黄金。此前受保护副本的启动失败是另一问题。
- 游戏窗口内 `sla_item_us` 大部分消耗在源获取、图层尺寸调整和复制区间。提交时间包含在绘制里，显式等待未命中，不据此推断 GPU 占用。下一步细分变化项和复制原因，先验证哪些层可以避免重复复制。

## 首批交付与测量协议

1. **冻结对照**。记录源码提交、未提交差异摘要和补丁哈希、二进制哈希、设备、驱动、构建选项及输入序列。在隔离副本固定 Vulkan、1280×720、seed 0。先对同一二进制重复两次，若状态或截图不稳定，定位首个偏差再做 A/B。保留旧二进制用于检查两条新路径共同引入的偏差。
2. **补齐双轨回归**。沿用前案的真实窗口 RPC 900 帧，统计 721–900，第 720、900 帧 BMP 逐字节对照，Debug 另跑实际场景。无头虚拟时钟 1/60 秒推进 840+900 帧，逐帧比状态。先确认补充探针可达 1740 帧，不改黄金步骤。另用公开夹具覆盖静止、单参数、仅父变换、全动曲面、共享资源双角色、遮罩与动态粒子。
3. **建立独立对照**。拟增加 Full（禁用待测优化）、Incremental（启用）、Verify（离线对比两次独立进程回放）。禁止在同一实例重复推进。按帧、根、子路径、遍次和节点报告首差，覆盖参数、时间线、矩阵、固定步物理、子动画、事件及随机数顺序、顶点、边界、命中查询、绘制顺序、混合和像素。沿用已有状态格式，缺项另存诊断流。
4. **拆分热点**。在 `motion.draw.sla` 下分别量绘制项准备、遮罩与目标切换、上传、提交和等待，关联 GPU 时间与队列空闲。区分主线程自身耗时与嵌套区间。每根每遍统计总节点、脏节点、跳过节点、复用子树、同输入重复求值、预遍节点、几何重建与复用、CPU/GPU 顶点、修改的绘制项、上传字节、绘制次数和总耗时。复用现有计数，区分正常多遍和重复工作。
5. **评估收益**。建议 Release 关闭诊断，同机交替运行至少五对，按场景报告整段墙钟、帧时中位数与 P95、峰值内存和缓存占用。用基线重复运行的波动判断收益，结果重叠则加样。另用 RelWithDebInfo + Tracy 归因。仅局部计数改善、整帧无稳定收益时暂停该分支。报告按[模板](../../../reports/template.json)记录基线、候选身份和限制。

## 六阶段工作清单

每行独立提交和回退。第一阶段后按测量选择分支。若等待或提交占主导，提前做第五阶段的绘制项与批次实验。若持续变形占主导，优先做第三阶段。只有可并行的 CPU 工作显著时再启动第四阶段。

| 阶段与技术编号 | 实施步骤 | 专项验收 |
|---|---|---|
| 1 减少重复工作（6–9、19–20） | 按根、遍次、输入版本追踪重复调用。核对锚点及祖先、相机、重名和子 Motion 依赖闭包。先复用纯计算，再按分配采样复用临时数组、将热路径字符串映射为资源内 ID。 | 三种物理与相机预遍组合、零步子动画、换源、隐藏再显示。不可见只裁掉无绘制、遮罩、边界或查询消费者的几何，事件、粒子、眨眼与积分继续推进。 |
| 2a 编译依赖（1–5、16、21） | PSB 加载时扩展现有计划，生成父子范围、静态项和动态列表、参数到消费者的反向索引。只共享不可变资源数据，每实例保留状态。结构、资源、物理规则分别失效。先只记录预测脏集。 | 单变量修改与全量输出逐项比对，不允许漏标。未知表达式保守全量。双实例交错换源、销毁和重入无串扰。记录加载开销与常驻内存。 |
| 2b 增量求值（3–4、8、10–11） | 依次启用叶、子树跳过。版本覆盖时间、参数、父变换、可见性、物理和几何。仅复用依赖未变的 Final，预遍写入后降级，清理时保留求值中新增的脏位。分离局部网格、世界变换及边界，子项变化向上重算边界并集。 | 仅父刚性变换时复用局部网格，祖先曲面变化时失效。覆盖边界收缩、删除、命中、同帧 setter 后查询。全动场景检查维护成本。 |
| 3a CPU 几何（13、15、17–18） | 核对已有网格缓存，按细分规格复用索引与 Bezier 基函数权重。先保留标量对照，再对热点数据试验 SoA 与 SIMD，处理尾部顶点。 | 对照退化、非对称和多级曲面，记录最大顶点误差、重建量与缓存峰值。不得放宽默认像素门槛。 |
| 3b GPU 变形（12、15） | 从单级曲面顶点着色器原型开始，仅上传变更的控制点与变换。多级复用有收益才试计算着色器。保留脚本同步查询的 CPU 几何路径。 | 分开测上传、同步、GPU 时间与整帧。避免逐帧读回。设备能力不足、查询语义不一致或精度未过时回到 CPU 求值，绘制仍走 SDL_GPU。 |
| 4 并行（22–24） | 主线程冻结输入，先试独立角色纯计算，再试大子树或几何块。按依赖调度，主线程按原序提交。跨脚本调用无共同快照时保持串行。 | 工作线程不访问 TJS、共享随机池或 GPU 提交。单线程与多线程反复对拍，覆盖换源、取消、异常和销毁。小任务耗时低于调度成本时串行。 |
| 5a 绘制复用（25–28） | 持久化 RenderItem，按稳定身份和资源代际比较顺序、材质与顶点范围。先只比对指令，再局部上传。仅合并相邻且目标、混合、裁剪、遮罩兼容的项。 | 指令未变仍须重绘已清空目标。覆盖重排、删除、跨帧缓冲在用、目标重建。对照批次、上传量、等待与透明叠加结果。 |
| 5b 合成缓存（29） | 仅缓存可独立合成的稳定组。资源、遮罩、尺寸、变换或背景依赖改变即失效。设显存上限和淘汰策略。 | 背景变化、设备重建与缓存淘汰后逐像素一致。命中节省低于额外合成和驻留成本则撤回。 |
| 6 可选质量策略（14、30–33） | 默认关闭。先单独试屏幕误差驱动的网格 LOD，再试纯动画片段烘焙、视觉采样降频与插值，最后加入带迟滞的帧预算控制。 | 逻辑时间、物理、事件与脚本查询保持原频率。另定各档视觉误差与切换测试，未批准阈值前仅实验。关闭后恢复默认路径并通过严格对照。 |

## 完成与回退

- 每步先用 `ctest --test-dir out/windows/debug -N` 核对实际注册，再运行对应非空用例集并带 `--output-on-failure --no-tests=error`。新增测试登记到 [CMakeLists.txt](../../../../tests/unit/plugins/motionplayer/CMakeLists.txt)。每个默认路径改动均须通过双轨、专项夹具与同机性能对照。
- 首差、崩溃、脚本错误或可重复的长帧回退出现时，关闭本步优化并保留复现输入。按最早出现差异的遍次缩小范围。无收益的实验记录结论后移除。
- 首个里程碑交付可复现基线、前案未过项清单、绘制耗时拆分和下一分支选择依据。后续按实测保留有收益的步骤，列明 Windows、Linux、macOS、Android 的已验范围。同步插件架构、进度与诊断指南后再归档。可选质量策略单独决策，不阻塞默认路径交付。

## 2026-12-22 OpenCL 计算实验（历史，已被 SDL_GPU Compute 迁移取代）

- 以下记录保留为已被替换的 OpenCL 实验。当前实现见[模块架构](../../../../cpp/plugins/motionplayer/docs/MOTIONPLAYER_ARCHITECTURE.md#sdl_gpu-compute-计算动画物理与网格)。
- 当时的 `MotionCompute.cpp` 启用条件为 `KRKR2_MOTION_OPENCL`，不改变 SDL_GPU 渲染后端。
- Windows x64 Debug 开启 `KRKR2_MOTION_OPENCL` 并设置 `KRKR2_REQUIRE_MOTION_GPU=1`。CTest 正则 `motion compute|queued motion` 命中并通过 3 项，`motionplayer_blink_tests` 通过 84 项、33351 个断言。关闭 OpenCL 的独立专项测试通过 3 项、25 个断言。
- 开发中独立对照程序在 300 帧混合步长、移动锚点和风场下比较弹簧、双链输出和一个补间，共 2700 个值，17 个末位差异，最大绝对误差约 3.55e-15。此轮在跳过已结束补间派发、接入队列插值之前完成，不能证明逐帧像素一致。
- 仍需迁移图层和子动画求值、粒子等路径，评估 GPU 常驻状态、批量派发与同步查询边界。尚无整帧收益或跨平台验证，保持选开。

### 常驻物理状态和插值批处理

- Windows x64 Debug 的 `motionplayer_blink_tests` 开启 OpenCL，设置 `KRKR2_REQUIRE_MOTION_GPU=1`，88 项、33373 个断言通过。CTest 正则 `motion compute|queued motion` 命中并通过 7 项。独立关闭 OpenCL 的专项测试通过 7 项、40 个断言。
- `motion_compute_test.cpp` 验证无命名输出时连续 8 次更新（每次 3 步）仅上传一次物理状态，状态读回与输出读回均为零。随后零步查询只读一次输出，复制分离、调试快照和重置另测。有命名输出时仍按次同步读回控制量。
- 常驻积分和风场接入后、动画批处理和外力旋转迁移前的同机 300 帧比较中，2700 个值有 467 个末位差异，最大绝对误差约 7.11e-15。未做真实游戏帧耗时、像素或其他平台验收。
- 后续需让图层、子动画和粒子直接消费设备端控制量，并打通绘制缓冲与查询快照。目前 OpenCL 和 SDL_GPU 分属不同上下文，仍有 CPU 依赖，未达到全帧无同步读回。

### Windows OpenCL 和 SDL_GPU 网格互操作

- `vcpkg/ports/sdl3/krkr-external.patch` 和 `krkr_external.h` 适配仓库 overlay 固定的 SDL release-3.4.8 源码 `src/gpu/vulkan/SDL_gpu_vulkan.c`（Zlib，Copyright 1997–2026 Sam Lantinga，归档校验值见 portfile.cmake）。补丁注册版本化设备属性，保留 SDL 命令缓冲的资源跟踪和清理。升级 SDL 时须复核设备扩展列表、队列提交与命令清理位置。
- Windows x64 Debug、GTX 1650、SDL Vulkan、OpenCL 3.0。独立顶点探针读回 6 个顶点的位置和 UV 正确。开启 `KRKR2_REQUIRE_OPENCL_MESH=1` 和 `KRKR2_REQUIRE_MOTION_GPU=1` 后按构建指南的 CTest 正则通过 9/9。曲面测试比较三层控制网和 CPU 网格的像素，网格缓存测试覆盖同批多次提交。运行时关闭互操作的网格缓存测试通过 20 个断言。
- `motionplayer_blink_tests` 通过 88/88，33373 个断言。`sdlgpu_tests` 通过 196/197，唯一失败为 `GPU light contrast and gaussian blur match the CPU formula` 的高斯模糊字节比较。关闭网格互操作和使用原有基线可执行文件单独运行该例均复现失败。没有修改该断言。
- 共享的是临时顶点缓冲。未覆盖完整游戏、非 Windows 或其他 GPU。曲面网格的绘制无需 CPU 读回生成的顶点，但 CPU 仍维护边界和回退网格，子动画、粒子逻辑和标量写回未消除。下一步需将控制量和绘制放到同一设备计算上下文，处理当帧脚本观察、事件次序、锚点预遍和直接绘制，再验证全帧读回计数及耗时。

### 高斯模糊回归复验

Windows x64 Debug、GTX 1650、Vulkan。原有 12×9、半径 2、σ=1.5 的用例在 (2, 0) 第三个通道首次相差 1（GPU 30，CPU 31）。在 `cpp/core/visual/backend/sdlgpu/shaders/gpu_gauss.frag` 将累加器声明为 `precise vec4`，生成的 SPIR-V 对四通道卷积乘法和加法均标记 `NoContraction`。保留原逐字节断言，网格互操作开关两种状态下均通过 455 个断言。设置 `KRKR2_REQUIRE_OPENCL_MESH=1` 后 `sdlgpu_tests` 全部通过 197/197，共 12733 个断言。未验证其他平台。

### SDL_GPU Compute Shader 迁移（取代 OpenCL 与网格互操作）

- 删除 OpenCL 实验及 Windows Vulkan 外部显存/信号量方案：树内不再有 `KRKR2_MOTION_OPENCL` 选项、
  OpenCL 头文件/加载器依赖、`SdlGpuOpenCl.cpp`、`krkr_external.h` 或
  `vcpkg/ports/sdl3/krkr-external.patch`；SDL3 overlay 恢复为原有 `fix-freebsd.patch`。
- `MotionCompute.cpp` 改为共享 `SDL_GPUDevice` 上的 compute pipeline：`gpu_motion_tween.comp`
  批量插值，`gpu_motion_physics.comp` 常驻物理状态、风场与输出；缓存按共享设备创建代次识别
  `ResetSharedDevice()` 后的重建，旧句柄不再调用 SDL 释放。shader 并入 `gen_shaders.py` /
  `sdlgpu_shaders`（非 macOS 生成 SPIR-V，macOS 生成 MSL）。
- 网格改由 `SdlGpuMeshCompute.cpp::ProduceMesh` 把 `EmoteSurface.h::compileSurface` 的曲面程序或
  普通点网格上传到 storage buffer，在调用方命令缓冲内经 `gpu_motion_mesh.comp` 写入带
  `VERTEX | COMPUTE_STORAGE_WRITE` 的顶点缓冲，同批绘制直接读取，成功路径不读回 CPU。
  `KRKR2_GPU_MESH` 默认开，`=0` 或设备/输入不满足条件时回退 CPU 生成顶点后上传。
- 精度边界：计算着色器使用 GPU float（`precise` 抑制融合收缩），CPU 路径仍是 double。
  单测以容差或逐像素对拍；真实游戏像素闭环、macOS Metal 及其他平台尚未验证。
- 验证（Windows x64 Debug、Vulkan、GTX 1650）：`cmake --build --preset windows-debug` 通过；
  `KRKR2_REQUIRE_MOTION_GPU=1 KRKR2_REQUIRE_GPU_MESH=1 ctest --test-dir out/windows/debug -R "motion surface GPU|mesh geometry cache|motion compute|queued motion" --output-on-failure --no-tests=error`
  通过 10/10；`motionplayer_blink_tests` 通过 89 项、33379 个断言；`sdlgpu_tests` 通过 197 项、
  12733 个断言；`KRKR2_GPU_MESH=0` 时网格缓存用例通过、曲面计算用例按预期跳过。

## 2026-12-23 真实场景黄金与当前树基线

- 匹配清单的归档（`data.xp3` `382fd335…`、`patch.xp3` `da6950f5…`）在当前树 Windows x64 Debug + GPU-only 上可进入正篇；`out/p0/nekopara-match*` 与 `nekopara-verified` 三份独立干净副本的检查点哈希均为 `6958fd36…`，`opening-room` 与 `opening` BMP 逐字节一致（`max_delta=0`），步骤 8/8 通过。`opening-room.hash` 已从 2026-12-06 软件渲染旧值 `c3856cfc…` 更新为当前 GPU-only 值并写回 README。
- 当前帧与迁移 SDL_GPU compute 前的 2026-12-22 帧 `1e069bec…`（`out/geo/adiag/720.bmp`）相比有 72/921600 像素差、`max_delta=85`，其中 7 个在 `opening-room` 区域内（区域 `max_delta=38`），差异集中在立绘边缘，符合 11c20818 的 GPU float 网格/物理精度边界；详细统计见[基线报告](../../../reports/2026-12-23-windows-gpu-p0.json)。尚未做独立视觉审阅，不据此宣称像素闭环。
- 双轨验收已用最终 Release 二进制（`328d7e18…`）执行 `motion_ab.py --profile nekopara-vol0`：真实窗口 720→900 与无头 840→1740 的 full/repeat/incremental 状态逐字节匹配（A/A 与 A/B 一致），720/840/900/1740 帧哈希与 BMP 哈希一致；`skip_candidates` 仅在 incremental 计数但 `skip_layer_hits=0`，与暂停叶节点跳过的现状一致。结果见 `out/p0/motion-track-window/report.json` 与 `out/p0/motion-track-headless/report.json`。
- 未覆盖：其他平台；72 像素差异的独立视觉审阅仍待人工确认。
- **5a 前置拆解（`[motion-stats]` 新增子计时）**：Release 运行 `nekopara-vol0` 500–720 帧（221 帧，`KRKR2_FRAME_STATS=1`）均值：`sla_item_us=9226`、`sla_copy_us=7611`，其中 `sla_fetch_us=236`、`sla_resize_us=2770`、`sla_mesh_build_us=80`、`sla_copy_call_us=4458`、`sla_post_us=49`；其余约 1566us 在 clip/图层解析/状态与 item 区间；`sla_copied_items=57.5`（`sla_copies=57.5`，`sla_affine_items=7.4`、`sla_mesh_items=50.1`）。下一步核对 `resolveRenderLayerNode` 的 `createdOrChanged` 是否每帧对所有项目都为真、哪些层仅位置/透明度变化而无需重建源副本；再决定 5a 持久化绘制项的范围。
- 同一 Release 运行在 `opening-room` 的实际哈希曾为 `1f712a53…`（Debug 黄金 `6958fd36…`），步骤 7 退出。2026-12-23 P1 收尾重建 Release 后，`KRKR2_RENDER_METRICS=1` 无头两次运行（默认 `hash`）均为 `6958fd36…`、步骤 10/10 通过；`1f712a53…` 未再复现，判断为旧 Release 构建的残留差异，跨构建哈希不可共用的旧提示已从游戏 README 更正为按当前构建实测。
- 5a 前置核对：`SeparateLayerAdaptor.cpp::resolveLayerNode` 恒置 `createdOrChanged = true`（按原版二进制“始终返回 1”语义），因此 `sla_copied_items` 每帧对所有精确绘制项都会尝试复制；下一步需在保留该语义的前提下按输入/资源代际判断哪些复制可安全复用，或在验证像素一致后引入持久化 RenderItem。
- **2026-12-23 5a 首段：精确 SLA 图层复制缓存（已落地，未提交）**。`Player::_accurateSlaCopyCache` 以目标图层对象（强引用避免地址复用）为键，保存源 key/blendMode/packedColors、`SourceCache::revision()`、裁剪宽高、meshType/meshDiv/stretch 与传给 `AffineCopy`/`MeshCopy` 的图层局部坐标（`double` 精确比较）；命中时跳过取源/`setSize`/局部点构建/复制调用，但仍执行位置/类型/可见性/透明度写入；图层原点变化时在 `SetPosition` 前补一次 `itemLayer->Update()`（对齐原复制的更新顺序）。遮罩原地改写目标像素后清除该目标缓存项；每轮清理未触及条目。`setLayerSize` 在图层宽高已等于裁剪宽高时跳过（本地 `InternalSetSize` 原本为 no-op）。新增诊断开关 `KRKR2_MOTION_SLA_CACHE=0` 用于同二进制 A/B。
- 验证：Release `nekopara-vol0` 500–720 帧（221 帧）`sla_items` 62.26 不变，`sla_copied_items` 57.49→42.65（每帧少复制 14.85 项，−25.8%，其中 affine 7.4→6.09、mesh 50.1→36.56），`sla_reused_items=14.85`；`sla_fetch_us` 约 199→150，`sla_mesh_build_us` 约 66→49。计时受同机并发进程影响波动大：3 对同二进制 on/off 交替中 2 对 `sla_copy_call_us` −377/−365us、1 对 +542us，不能宣称稳定整帧收益，需干净环境重测。`motion-sla` 夹具（含 5 个姿态、同进程换姿序列与遮罩姿态）缓存 on/off 的逐帧哈希和 12 张 BMP 全部相同；`nekopara-vol0` on/off steps 10/10 通过且截图逐字节一致；`motionplayer_blink_tests` 89/33367、`motionplayer_snapshot_tests` 4/4、`test_motion_ab` 12 项通过。Debug `krkr2` 因本机已有用户进程占用未重链；全量 CTest 未重跑；其他平台未验证。
- 5a 剩余：持久化 RenderItem 的指令级比较/局部上传/相邻兼容项合并未做；未覆盖重排/删除/跨帧缓冲在用等全部 5a 验收；遮罩项目前每帧仍重新复制与重建遮罩，后续可纳入缓存。

## 2026-12-28 图层 ID 复用与遮罩结果缓存实验

- **图层 ID 复用（默认开）**：`ResourceManager` 释放的图层 ID 进入最小号优先的 free 集合；`activateMotion` 的所有调用方补传 `_resourceManagerNative`，修复子动画切换时旧节点 ID 只清节点未释放、导致每次重建树都换新 Layer 对象并使 SLA 复制缓存无法命中的问题。`SeparateLayerAdaptor` 与 `_accurateSlaCopyCache` 因同一序号复用旧 Layer，子动画（如睁眼/口型）的静态层也能复用。
- **遮罩结果缓存（实验开关 `KRKR2_MOTION_SLA_MASK_CACHE=1`，默认关）**：记录遮罩目标/遮罩图层内容代次、相对偏移与宽高；命中时跳过遮罩累加层重建与 `MaskAlpha`，目标被再次遮罩前先恢复干净底图。`[motion-stats]` 新增 `sla_reused_mask_items`。实验版在 nekopara-vol0 500–720 帧把 `sla_mask_us` 从约 2909 降到 1952、`sla_us` 从 8743.6 降到 7988.5，但开启时部分 KAG 场景的脚本时间线推进帧会随机前后偏移（遮罩关闭时固定为金标准哈希），默认关闭，后续需查明脚本时序耦合再决定是否启用。
- 验证（Windows x64 Release，dirty working tree）：`motionplayer_blink_tests` 89 项/33367 断言、`motionplayer_snapshot_tests` 4/4、`test_motion_ab` 12 项通过；`motion_sla_baseline.py` 默认/`KRKR2_MOTION_SLA_CACHE=0` 逐姿态截图与序列一致；`nekopara-vol0` 默认配置 10/10、checkpoint `6958fd36…`（遮罩缓存关闭路径连续 3 次一致）。未验证其他平台。

### 图层 ID 分配开销

- `ResourceManager.cpp` 从 1 连续发号，已发范围内未进入空闲集合的 ID 即为占用。去掉重复的占用哈希集合，释放时检查范围和插入结果，仍按最小号复用。
- Windows x64 MSVC /O2，提取申请与释放函数，连续 2 万轮每轮申请 64 个匿名 ID 再顺序释放，三次中位数 616 → 422 ms，校验和均为 41600000。仅衡量 ID 操作，未测游戏帧耗时。Release 两组测试分别通过 90 和 4 项。

### 5a 单源遮罩与绘制项索引

- `PlayerRenderTargets.cpp`：单个有效遮罩完全覆盖目标且图层不同时，直接按相对位置调用 `MaskAlpha`，沿用 128 阈值。多源、局部覆盖和自引用保留透明临时层。按绘制遍次复用临时向量，仅诊断时记录被遮罩项集合。实验结果缓存仍默认关闭，开启时对同时用作遮罩源的目标先恢复干净像素，避免前向引用读到上次的遮罩。
- `PlayerRenderItems.cpp`：用本地节点下标查找绘制项，逆序建立按可见祖先分组的链表，保留稳定排序后的候选顺序及重名节点首项，避免每个复合层扫描全部绘制项。临时存储随节点和绘制项数线性增长，尚未测稀疏场景内存。
- Windows x64 Release，隔离副本，加入绘制项索引前两对反序 A/B，500–720 帧各 221 帧。关闭/开启直接裁剪的 `sla_mask_us` 均值分别为 3022/1377、3007/1372；第二对全程 3680 次合成中 2587 次改用直接裁剪。四次均通过 10 步且三张 BMP 一致。只说明局部计时，没有五对关闭统计的整帧结论。
- 加入索引后，开启统计的一次回放第 7 步区域哈希为 `328a1b75…`，预期 `6958fd36…`。首个 motion 计数差异在第 621 帧，复制数 59→20，复用数 0→39，尚未归因。关闭统计连续三次默认路径均通过 10 步且三张 BMP 相同，未改黄金。公开夹具旧版与新版 80 个帧哈希、6 张 BMP 相同，但两版均有换姿哈希仅 4 种、遮罩形态仅 3、缺少捕获日志三项失败。Release 单测 91/91、快照 4/4、Python motion_ab 12/12。其他平台未验。
- 仍待完成：持久化绘制指令、局部上传和相邻批次合并。上述索引只在当前准备阶段有效。

### 2026-12-28 语音停止时序与遮罩复用复验

- 隔离副本中相同输入、种子 0、虚拟步长 16 ms。两次脚本探针均在 8560 ms 收到语音开始，`extractDelay("vlstop")` 分别在 9856/9920 ms，下一次 `envupdate` 在 9872/9936 ms，恰好对应 617/621 帧。两次 `updateAction` 仍按相同虚拟时钟推进。差异在绘制前已经出现。
- `WaveImpl.cpp` 的播放线程按墙钟休眠，解码线程还可能在快速推进时来不及填入下一块。静音虚拟路径改由宿主混音前轮询上一帧位置、同步按需解码，末尾没有有效块时只等待队列排空。实体设备路径不变。探针中两条语音均在 9920 ms 停止，9936 ms 触发更新。没有修改黄金。新增 1312.5 ms 静音夹具对照，验证跨首批四个缓冲、分批推进、尾块和停止帧。
- Windows Release 真实场景遮罩缓存开关交替 6 次，均通过 10 步且三张 BMP 与基线相同。开启后全程 3680 项中复用 1080 项。已默认开启，`KRKR2_MOTION_SLA_MASK_CACHE=0` 可关闭。后续关闭统计的五对回放也均通过，最后一对与编译重叠，前四对墙钟区间重叠，不能据此宣称稳定整帧提升。
- 5a：有序表按序号转移节点，局部坐标改用原始点数组交换，不再复制成扁平数组。当前精确 SLA 每项仍对应独立图层和目标，不能直接合并不同目标的提交。局部上传、合批及其他阶段仍需独立测量。
- 参数绑定：批量写入时按当次子实例与粒子生成参数反向索引，合并全名和后缀命中，保留访问次序和失效次数。500–720 帧开启/关闭均通过黄金，`bind_us` 均值 614.6/883.2（单对）。此索引不允许跳过物理或脚本事件。
- 本地 Release 92 项 MotionPlayer、4 项快照、12 项 Python motion_ab、7 项无头确定性检查通过。未跑其他平台本地构建。早期公开夹具的三项结构性失败仍单独跟踪。
