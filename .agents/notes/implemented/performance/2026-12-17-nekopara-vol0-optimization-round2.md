# nekopara-vol0 第二轮优化：几何缓存、整目标 ping-pong 与参数绑定

Status: implemented

## 范围与构建

承接[优化后原生调用栈复采](2026-12-17-nekopara-vol0-optimized-runtime-profile.md)
列出的三个热点继续实施。基线为上一轮最终 Release 快照 `87a2fcbd12c8…`；本轮最终 Release 为
`8df7cbb3f5da…`（最终加入并发日志改动后构建，xctrace 用同一二进制）。macOS 26.5.1 arm64、无头 seed 0、
标题到 `start.ks:18` 首场景、额外 300 或 900 稳定帧。原始日志/轨迹在
`out/macos/opt-profile-20261217/round2/`（忽略）。工作树同时有他人日志改动，故墙钟含其影响；
函数级栈、Motion 内置计时与 GPU 计数直接归因本轮代码。

## Motion：仿射早退实测不适用，改为完整输入签名几何缓存

- 先实现并单测了“单个最内层 Bezier 且控制网近似仿射时跳过网格”的误差上界方案；真实首场景插桩统计
  `[motion-geom] meshes=62560 oneBezier=0 singleBackBezier=0 affineSkipped=0`：所有含 mesh 的祖先链
  至少有两个 Bezier 层，嵌套双线性复合不是双线性，该捷径命中为零，已删除，未作为收益。
- [Sdl3Surface.h](../../../../cpp/plugins/motionplayer/Sdl3Surface.h)：求值器点存储改为复用线程缓冲上的
  原始 `SurfacePoint[]` 索引，不再每次 clear/push_back/边界增长；数学顺序不变，随机链/网格逐位单测仍过。
- [PlayerUpdateGeometry.cpp](../../../../cpp/plugins/motionplayer/PlayerUpdateGeometry.cpp) 与
  [MotionNode.h](../../../../cpp/plugins/motionplayer/MotionNode.h)：对 owned-icon mesh 的全部输入
  （链拓扑、每层类型/宽高/原点/坐标/角度/缩放/斜切/偏移/继承 mask/transformOrder、所有 Bezier 32 控制点、
  grid div）做 FNV-1a 位模式签名；未命中才展开/求值/扫描变形，命中直接恢复缓存的 vertices、meshDiv、
  Active 与变形网格点。缓存拥有独立副本，因为 Phase3 前置阶段每帧会重写节点的
  `meshControlPoints/vertices`；非变形缓存不保留网格点。nested motion 若任一输入变化签名必变。
- 实测（同 `KRKR2_MOTION_PROFILE=1`、额外 300 帧，12 个 120-frame 窗口）：上一轮均值
  `avg_progress=6.41 ms`，最终版单测运行 4.84–5.02 ms（约 **-22% 到 -24%**），稳态尾段 6.36→5.22 ms
  （-17.9%）；`avg_draw` 3.56→3.55 ms 基本不变，收益只在几何计算。
- 最终原生栈：`SurfaceChainEvaluator::evaluate` self 12.113→8.684 s（**-28.3%**），inclusive
  13.363→9.260 s；`buildSubdivMesh` inclusive 13.130→8.786 s（**-33.1%**）；
  `updateEmoteSurfaceGeometry` inclusive 14.417→10.605 s（-26.4%）。签名/恢复自身占回约 0.65 s
  self，净收益仍为正。总采样 CPU 55.393→52.155 s（-5.85%），主线程 37.740→34.131 s（-9.56%）。

## GPU：整目标 destination-reading blend 的 ping-pong，局部快照仍需保留

- 临时按方法计数（已移除）：`AlphaBlend calls=167936`，覆盖 4,513,350,069 像素、均值约 26,886 像素/次，
  其中仅 74 次覆盖整个目标。主导成本是小/局部矩形；带 alpha 阈值时 shader 会 `discard`，未写像素必须保留
  旧目标，所以不能把任意局部绘制直接换到未初始化 spare；全目标 ping-pong 对 AlphaBlend 只覆盖极小部分。
- [SdlGpu.cpp](../../../../cpp/core/visual/backend/sdlgpu/SdlGpu.cpp)、
  [SdlGpu.h](../../../../cpp/core/visual/backend/sdlgpu/SdlGpu.h)：`BlendWithDst`（无 `over`、无 alpha
  阈值丢弃）和 `FillWithDstBlend` 覆盖整个 RGBA 目标且无模板时，取精确尺寸 spare（最多保留 4 个），
  直接以当前 dst 作为 uDst、渲染到 spare，一次提交成功后交换两纹理的 GPU 句柄并保持逻辑尺寸/CPU 失效
  状态。整目标 shader 必写所有像素，故无需拷贝旧目标；局部矩形、阈值 discard、模板、Gray 仍走旧路径。
  新增 `pingPongBlends` 统计并更新 [纹理呈现](../../../../docs/subsystems/render-presentation.md)。
- 实测最终 `KRKR2_GPU_STATS=1`：`pingPongBlends=4481`；`snapshots` 198762→**194281（-4481，-2.25%）**，
  `snapshotKB` 18,578,015→**18,272,563（少 305,452 KiB≈298 MiB，-1.64%）**，
  `fullSnapshots` 7662→**3189（-58.4%）**，`fullSnapshotKB` 839405→**541450**。
  `snapshotAllocs=1`、`snapshotUs=1,311,638 µs`（与上一轮1.29–1.31 s同量级；计时边界未变，收益是少拷贝）。
  上传/回读/同步保持：`uploads=375/58MB`、`readbacks=83/50755KB`、`fenceWaits=83`、
  `fallbackSyncRequests=0`、`gpu-fallback total=0`。xctrace 中 `BlendWithDst` inclusive
  5.006→4.912 s、`Blend2Draw`2.322→2.341 s，驱动线程仍约18 s；整目标优化对总 CPU 是可测但小的改善。
- 仍未消除的约 17.43 GiB/1140 帧快照拷贝主要是局部 AlphaBlend；真要消除需跨 draw 批处理/目标权属
  重设计或 GPU framebuffer-fetch/read-write compute 等非 SDL_GPU 可移植路径，本轮未走捷径。

## 参数绑定：改用 string_view 无分配匹配，保留原扫描语义

- 先试过为每个 PlayerRuntime 建 id→indices + label 缓存的两层 unordered_map；原生采样显示 inclusive
  0.558→0.660 s，反而更慢（小表的哈希/缓存占用高于线性比较），已完整回退，不保留该实现。
- [PlayerVariable.cpp](../../../../cpp/plugins/motionplayer/PlayerVariable.cpp)：最终仅把 label/后缀改为
  `std::string_view`，去掉每层递归的 full/suffix 字符串复制；一次递归 lambda 复用同一对视图，保留
  完整 label 与最后 `::`（否则 `/`）后缀都更新的双匹配和重复 id 全更新语义。无新持久映射/内存。
- 最终原生栈 `bindParameterValueLike` inclusive 0.558→**0.464 s（-16.8%）**；它在总采样只约0.9%，
  self 因递归 lambda 内联位置变化在0.32–0.37 s间，属小幅、接近采样噪声的收益，不能夸大。

## 验收与边界

- 最终构建 exit0；`timer_wheel_tests`16断言/2用例、`motionplayer_blink_tests`6519断言/63用例、
  `sdlgpu_tests`12154断言/180用例全部通过。GPU 测试曾抓出 ping-pong 用于带 alpha 阈值 discard 时未写
  spare 的回归；改为阈值路径继续快照后全过。随机链/div=2/5/8 网格逐位相等测试仍通过。
- 最终正常推进墙钟（无诊断 env、额外300帧）：上一轮34.052/34.082 s 均值34.067，本轮32.679 s
  （**-4.07%**）；带 GPU+MOTION_PROFILE 的最终运行32.45 s、user20.62 s、sys9.93 s。
  官方 `run_steps.py nekopara-vol0 --hash-set hash_gpu --purge-savedata`：10/10、exit0、19.65 s，
  首场景双立绘与对话框正常。
- 未做：局部 AlphaBlend 快照消除、跨调用 command buffer 持久合批、GPU 硬件时间；未复测真实窗口/音频、
  完整剧情、Windows/Linux/Android、长时 RSS/泄漏。既有进程间动画/哈希非确定性仍在，验收未用绝对帧哈希。
