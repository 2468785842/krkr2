# 渲染后端架构与演进路线

> 核对日期：2026-12-19；代码基线：`HEAD a9b7dc64`。评审期间工作树另有并行的 motionplayer
> 扁平化求值与无头观测改动（`FrameDiagnostics`、host、motionplayer；不属于本页范围），
> 本页只把已提交的 `a9b7dc64` 当作可比较基线。2026-12-19 后续改动把 Windows/Linux 的窗口呈现
> 也统一为 SDL_GPU swapchain，并删除了窗口 `SDL_Renderer` 呈现路径与 `KRKR2_GPU_PRESENT` 开关；
> 第 1.3、5、7 节相关现状已同步，平台运行证据仍是待补项。本次工作是静态审查、文档核对和
> `python tools/trace/scene_matrix.py --check`、`ctest -N` 等低成本检查；未构建、未运行
> CTest 或真实游戏，不把 2026-12-17 报告的数字当成当前树的实测通过。
>
> 第 1–4 节是现状（以源码为准），第 5–8 节是评审发现、路线提案与边界。路线提案的完整工作项与
> 验收门见[渲染后端架构路线提案](../../.agents/notes/proposed/architecture/2026-12-19-render-backend-roadmap.md)；
> 逐项实现历史、统计口径和完整拒绝分类见[纹理呈现](render-presentation.md)，
> CPU 图像库的独立边界见 [ImageOps](imageops.md)。

## 一页结论

| 方面 | 结论 |
|---|---|
| 渲染后端 | GPU 唯一：只有 SDL_GPU 的 `hardware` 工厂；软件渲染管理器和 CPU 合成回退已删除。未接管的内置算子显式拒绝并抛 `std::runtime_error`，没有静默软件落笔。 |
| 像素权威 | GPU 是第一权威；RGBA/Gray 图层是双驻留 `HybridTexture`，CPU 镜像按需物化、默认在 GPU 落笔后释放、按矩形重建。`IsSoftware()==true` 现在只是“CPU 读同步可访问”的查询，不再表示存在软件后端。 |
| CPU 职责 | 资源解码/字体光栅化与字形图集、位图容器、GPU 上传/回读、按需像素 API、参数/权重/查表/单应矩阵生成、插件与 motionplayer 的 CPU 像素边界，以及测试 oracle。 |
| CPU 算子 | `imageops` 的整像素 Resize/BoxBlur/Warp 已不在引擎生产链路，仅测试/独立库使用；生产只复用系数表、`CubicWarpTable`、`PerspectiveTransform` 等辅助。`tvpgl`/`blend`、`layerExDraw`、`extrans`/`extNagano`、`layerExImage` 等仍有脚本可达到的 CPU 像素路径，属于需要单独登记和验收的插件/兼容边界。 |
| GPU 算子 | 62 个唯一方法名由 `kGpuMethodSchema` 承认，按 `TryGpu*` 顺序派发到固定管线、复制通道或图形着色器。MotionPlayer 另有独立的直绘与合成管线；目标读取型混合最多、约束最细（41 个 op code、快照/乒乓、SD 跨尺寸、模板）。 |
| 插装 | 评审时 32 个 Tracy zone 调用点/22 个名称，全部是 CPU 侧区间；`KRKR2_GPU_STATS=1` 在进程退出打一份汇总（传输、快照、批处理、缓存、拒绝/族、来源）；`KRKR2_FRAME_STATS=1` 在 HEAD 仅窗口宿主逐帧输出。2026-12-23 P1 已补逐帧 `KRKR2_RENDER_METRICS`、每族成功调用/CPU 耗时、原始纹理/RSS 与帧率日志，仍无 GPU 硬件时间；见 §9。 |
| 验证边界 | 当前树没有全平台复验。最新全量门限是 2026-12-15 的 macOS arm64/Metal 构建；12-17 是四份 dirty working tree 的同机专项 A/B。所有平台代码现已统一为 SDL_GPU 呈现（窗口 `SDL_Renderer` 路径与 `KRKR2_GPU_PRESENT` 开关已删除），但 Windows/Linux/Android 的 GPU-only 当前树与 SDL_GPU 呈现都未取得运行证据。 |
| 路线顺序 | P0 基线真值与平台闭环 → P1 统一观测/性能数据 → P2 算子语义单一真源与覆盖补齐 → P3 CPU 边界与死代码/依赖清理 → P4 拆分布局、统一帧编码与资源生命周期收口。 |

## 1. 架构现状

### 1.1 分层与所有权

```text
platforms/* 入口
      │
      ▼
DesktopLaunch ──► SdlHost / HeadlessHost ──► RenderHost（注册并强制 hardware、RequireGpuBackend）
      │                         │
      │                 HostFrame：engine.frame、DrawBatchScope、AdvanceSharedScratchEpoch
      │                         │
脚本/KAG → Layer / LayerBitmap ─┤
插件 / motionplayer ───────────┤
      │                         ▼
      │           iTVPRenderManager（RenderManager.h）
      │                         │
      │                         ▼
      │           GpuRenderManager（SdlGpuRenderManager.cpp）
      │           schema/参数镜像、TryGpu* 派发、预判、严格拒绝、统计
      │                         │
      │                         ▼
      │           Device / Texture / HybridTexture / CpuTexture2D（SdlGpu.h/.cpp）
      │           共享设备、命令批、管线/采样器/查表/权重/快照/模板
      │                 │                              │
      │                 ▼                              ▼
      │            SDL_GPUDevice（进程唯一）       CPU 镜像、解码、字体、插件
      │                 │                              │
      │                 └──────── upload / readback ───┘
      ▼
SdlHost：PresentGpu（SDL_GPU swapchain；Windows/Linux/Android/Metal 统一）
HeadlessHost：延迟取帧、GPU 快照/Download、帧哈希
```

| 组件 | 位置 | 职责与边界 |
|---|---|---|
| 渲染接口 | `cpp/core/visual/render/RenderManager.h`、`TexturePresentation.h` | `iTVPTexture2D`、`iTVPRenderMethod`、`iTVPRenderManager`、`TextureFrame`/`TextureLease`；注册表只服务 `hardware`。 |
| 后端管理器 | `cpp/core/visual/backend/sdlgpu/SdlGpuRenderManager.h/.cpp` | 实现 `iTVPRenderManager` 与可选 `StencilCapability`，持有 62 行方法 schema、参数原型、派发、预判、拒绝分类和进程级统计。 |
| 设备与资源 | `SdlGpu.h/.cpp`、`CpuTexture2D.h` | `Device` 管理插件的 `DeviceClient` 和命令顺序。GPU `Texture`、双驻留 `HybridTexture`、CPU 镜像 `CpuTexture2D` 负责像素存储与同步，插件可通过 `DeferredContent` 延迟生成图层像素。 |
| 着色器 | `cpp/core/visual/backend/sdlgpu/shaders/`、`cpp/plugins/motionplayer/shaders/`、`gen_shaders.py` | 构建期经宿主 `glslang` 生成 SPIR-V；macOS 再用 `spirv-cross` 生成 MSL。只有 SPIR-V 与 MSL，**没有 DXIL/D3D12**。 |
| 宿主 | `cpp/core/host/app/RenderHost.cpp`、`HostFrame.cpp`、`cpp/core/host/sdl3/SdlHost.cpp`、`headless/HeadlessHost.cpp` | 注册/强制 GPU 后端、建立帧作用域、选择呈现方式、处理窗口/无头帧读写。 |
| CPU 供给与算法 | `cpp/core/visual/image/`、`font/`、`render/blend/`、`render/tvpgl.cpp`、`cpp/core/imageops/`、插件目录 | 解码、字体光栅化/字形图集、CPU 位图、参数表/权重、测试 oracle 与若干 CPU-only 插件。 |

**规模风险（架构事实）**：`SdlGpu.cpp` 8,056 行、`SdlGpuRenderManager.cpp` 4,280 行、
`SdlGpu.h` 1,270 行，`Device` 同时承担传输、算子、缓存、模板、呈现辅助和测试夹具；
`LayerBitmapIntf.cpp` 4,590 行中有 27 个顶层 `#if 0` 块（块内约 3,124 行）。后端两个 `.cpp`
目前与宿主一起编进 `core_environ_module`，还没有独立的 `core_sdlgpu` 目标。详细拆分建议见 §7 和路线提案。

### 1.2 纹理、资源与生命周期

- **对象与所有权**：`CpuTexture2D` 是纯 CPU 位图容器（自持、静态引用或共享 `tTVPBitmap`）；
  `Texture` 持有 `SDL_GPUTexture` 以及惰性 CPU 镜像；`HybridTexture` 持有 `Software*`（CPU 位图）
  与可选的 `Texture`。`Device` 由进程唯一 `SharedDeviceHolder` 持有并活到进程结束，纹理、窗口
  只借裸 `Device*`。设备销毁由 `ResetSharedDevice()`/at-exit 链驱动，要求调用方已没有存活纹理。
- **格式**：RGBA8 与 Gray(R8) 走 GPU 管理器；其他格式（含 RGB、Compressed）在 `CpuTexture2D`
  侧存在，进入 GPU `Try*` 会按 `notHybrid` 拒绝。R8 只有覆盖率语义，不是通用彩色 Gray 呈现。
- **双驻留状态**：`HybridTexture` 以 `cpuNewer`/`gpuNewer` 矩形列表记录哪一边更新（每边最多
  8 块，溢出合并为包围盒；Add/Remove 均为超集安全）；另有 `gpuAuthority`、`cpuMissing`。
  GPU 落笔默认释放所有尺寸的 CPU 镜像，读像素时按矩形下载/重建；`GpuValid`/`CpuValid`
  区分“有 GPU 副本”与“副本内容有效”。
- **资源供给**：`CreateTexture2D` 将 RGBA/Gray 包成 `HybridTexture`；`Update` 写入 CPU 镜像，
  在 GPU 副本有效且没有待上传块时进入供给上传批（共享 staging、一次提交），失败则清掉
  `GpuValid`，下一次 `EnsureGpu` 整层重传。首用/整层上传、脏区上传、显式回读分别有来源归因。
- **按需物化**：`GetScanLineForRead`/`GetPoint`/`mainImageBuffer*`、截图/帧哈希、存档缩略图
  与插件 staging 会触发 `EnsureCpuRect`/`SyncRects`；回读是同步等待。矩形 staging
  `BeginCpuWrite/EndCpuWrite` 让已知矩形写避免整层回读，但括号外直接取写基址仍会整层物化
  并标脏（`Copy9Patch` 的边缘解析、`layerExDraw` 等会落入此路径，见 §2.3）。
- **失去 GPU 即失败**：两个宿主启动期调用 `RequireGpuBackend()`；着色器/设备不可用、
  `KRKR2_GPU_FORCE_UNAVAILABLE=1` 走明确错误并退出 1，不回落 CPU 合成。
- **线程约定**：当前主要由主线程录制命令；`DrawBatch` 是 `thread_local`，共享设备的互斥只覆盖
  创建/查询/重置/帧纪元。代码注释提到加载线程可能创建纹理，但没有线程契约或压力测试把这一点
  钉死；这是 P4 的待验证项，而不是已证明安全的能力。

### 1.3 帧路径：供给、绘制、批处理、呈现

1. **资源供给/首传**：解码器、字体/字形图集或插件把像素写入 CPU 镜像，经 `HybridTexture::Update`
   或 `EnsureGpu` 上传；首用整层上传归因为 `firstuse`，增量供给归因为 `DataSupply`/`GlyphAtlas`/
   `TextCompose`。`[gpu-stats]` 的 `wholeUploadOrigins` 与 `uploadSources` 用来区分供给与 CPU 改脏重传。
2. **算子派发**：`OperateRect` 依次尝试 Fill → Copy（内部转 SD）→ AlphaD → UnivTrans → Filter →
   ColorMap，接管失败后调用 `RefuseCpuComposition` 打印五要素并抛错。`OperateTriangles` 先试
   轴对齐矩形快路径，再试四边形顶点管线；`OperatePerspective` 直接走顶点管线。`WillTakeOver*`
   通过复用同一套派发并打开查询标记来做预判，不落笔、不改变计数。
3. **命令批与通道**：`HostFrame` 打开唯一的 `DrawBatchScope`。同一线程/设备上连续的填充、
   矩形复制、无模板双采样混合、四边形变形和网格绘制（专用缓冲升级除外）在同一命令缓冲内排队。每批默认最多 32 笔，启用 `KRKR2_GPU_CLIENT_BATCH=1` 后插件网格直绘可请求扩展至 64 笔。
   通用网格变形由 `gpu_motion_mesh.comp` 先写顶点 storage buffer 再绘制。
   精确分层的整图直绘由 MotionPlayer 通过 `DeviceClient` 自行录制，入口见[插件架构](../../cpp/plugins/motionplayer/docs/MOTIONPLAYER_ARCHITECTURE.md)。
   同一目标的连续填充/着色器复制共用 render pass。切换目标、快照、模板、读回、呈现或设备重置
   会结束通道；批外调用立即提交。**并非所有算子都进入批**：`ResampleWeighted/Area`、
   `WarpMeshCopy` 升级专用缓冲、`ColorMap`、`UnivTransBlend`、`Filter`、`BoxBlur`、
   `FillAlphaRect`、`Patch9`、`GaussianBlur` 等仍各自获取/提交命令缓冲；
   `Blend2Draw` 即使使用外部命令也自开自关 pass。这是 P4 统一帧编码的主要边界。
4. **快照与目标读取**：读目标像素的着色器不能边采样边写同一纹理，因此先把目标区域复制到
   按尺寸增长的 `SnapshotScratch`；无模板、整目标、无 `over`、无 alpha threshold 的
   目标读取 blend 可改为渲染到同尺寸 spare 后交换句柄（`pingPongBlends`），省一次整张快照。
   局部 `AlphaBlend`/`AlphaBlend_d` 在 Vulkan 与支持 RGBA8 同时读写存储纹理的 Metal 上改走
   `gpu_alpha.comp` 原地计算；Metal 的 MSL 由 `gen_shaders.py` 生成，并把纹理、sampler、
   buffer 槽位重排为 SDL_GPU Metal 约定（采样纹理→只读存储纹理→读写存储纹理）。
   SD 双源混合先把 `over` 按目标矩形快照，再进入双采样着色器。MotionPlayer 的
   `gpu_motion_surface.comp` 同样生成 MSL，Metal 上可执行曲面/遮罩的原地计算路径。
5. **呈现**：`GetPresentationFrame()` 在 GPU 副本有效时返回 `SdlGpuFrame`，宿主先 `EnsureGpu`
   再校验设备/尺寸；`SdlHost` 在同一台共享设备上用一次 swapchain render pass 完成清屏、主画面
   （letterbox）、视频、虚拟光标与可选 FPS 叠加，并用 fence 保活至下一帧。所有平台都走
   SDL_GPU swapchain（macOS Metal、Windows/Linux/Android Vulkan）；设备创建共用 Properties API，
   仅声明实际构建的着色器格式，统一关闭 2D 后端不用的 clip distance、depth clamp、
   indirect first instance、anisotropy，统一开启管线 depth clip。不为特定系统或设备绕过检查。
   窗口 `SDL_Renderer` 呈现路径与
   `KRKR2_GPU_PRESENT` 开关已删除。`RGBAFrame` 或跨设备/尺寸不符的帧只经 `UploadSoftwareFrame`
   转成 GPU 纹理呈现，不是 CPU 合成。像素/平台边界见[纹理呈现](render-presentation.md)。
6. **无头**：`HeadlessHost` 交帧时冻结 GPU 快照并递增帧序号，帧状态/哈希/截图请求才触发
   `DownloadFrame()`；两次观察间可合并。无头是回归和 CI 的主要入口，但 12-17 的性能数据与
   许多 smoke 证据仍只在窗口或本机临时脚本中产生。

## 2. CPU 侧：供应、语义与剩余算子

### 2.1 CPU 不是渲染后端，但承担五类工作

| 类别 | 内容 | 当前事实 |
|---|---|---|
| 资源供给 | 图片解码（PNG/JPEG/TLG/WebP/BPG/JXR/PVRv3）、TLG 保存、PVRTC/ASTC/ETC 编解码、FreeType 字形光栅化与字形页图集、PSB 调色板/AlphaMovie/YUV 转换 | 全部 CPU；结果是纹理内容来源，经上传批或首传进入 GPU。 |
| 参数与表 | ImageOps 轴系数/`CubicWarpTable`/`PerspectiveTransform`；gamma 表；`UnivTransBlend` 混合表；`Layer.light` 256 项 LUT；高斯核；Area 权重/线性间重采样权重；9-patch 标记解析 | CPU 计算公式/表，GPU 只消费表或按同一公式做逐像素运算。改这些公式会改变 GPU 字节结果。 |
| 显式像素访问 | `GetPoint`/`GetScanLine`/`mainImageBuffer*`、截图、帧哈希、存档缩略图、插件 staging | 只由显式消费触发；会同步等待并按矩形或整层物化 CPU 镜像。 |
| CPU 语义/兼容 | `ImageOps` 整像素算法作为独立库与测试 oracle；`tvpgl`/`blend` 整数公式；`layerExDraw`、`layerExImage`、`shrinkCopy`、`layerExBTOA`、`LayerExAreaAverage`、`LayerExRaster`、`extrans`/`extNagano` 自绘转场 | 不是引擎合成回退，但部分可被脚本/插件加载直接触发，见 §2.3。 |
| 解码/像素供给型辅助 | `SourceCache` 四角 tint、PSB 8bit 调色板→BGRA、`AlphaMovie` YUV/alpha→RGBA、`layerExMovie` 的源准备 | 属于素材准备；`layerExMovie` 的结果已走 GPU `Copy/CopyColor`。 |

### 2.2 CPU 算子/算法清单与 GPU 对应

| 算子族 | CPU 实现与当前生产消费者 | GPU 对等体/结论 |
|---|---|---|
| Resize（Nearest/Area/Linear/Cubic）、BoxBlur、WarpAffine/WarpPerspective | `cpp/core/imageops/ImageOps*.cpp`；整像素 `Resize/BoxBlur/Warp*` 在 `cpp/` 生产代码中无调用，只被 `image_ops_test`、`sdlgpu_test` 等当 oracle；生产只调 `MakeAxisFilter`/`CubicWarpTable`/`PerspectiveTransform`。 | `gpu_resize.frag`、`gpu_area.frag`、`gpu_filter.frag` 的 BoxBlur、`gpu_warp.vert/frag`。CPU 保留为系数来源、语义 oracle 与独立库，**不迁走整像素 API**。 |
| 轴系数、Cubic Warp 表、单应矩阵 | `ImageOps_native.cpp` 的 `MakeAxisFilter`、`CubicWarpTable`、`PerspectiveTransform`；`SdlGpu.cpp` 与 `SdlGpuRenderManager.cpp` 生产调用。 | 直接上传为权重纹理或变换成齐次顶点。这是 CPU/GPU 共享语义的单源点；需持续用 golden/对拍防止两套公式漂移。 |
| 整层混合/色图/滤镜（`tvpgl` 族） | `tvpgl.cpp`（约 1.35 万行、声明约 267 个函数）与 `blend_function.cpp`/`blend_functor_c.h`；引擎合成不再调用这些指针。测试以它们为逐字节 oracle；`extrans` 的 wave/rotate 等仍有直接调用；字体的模糊/上采样及 TLG 解码仍用部分辅助函数。 | `gpu_blend2.frag`、`gpu_filter.frag`、`gpu_colormap.frag`、`gpu_univtrans.frag`、`gpu_patch9.frag` 等。不能直接删除全部 `tvpgl`；应先按调用图把“纯 oracle/混合指针”与“仍有生产调用者”的部分分开。 |
| 9-patch 标记解析 | `LayerBitmapIntf.cpp` 用 `GetScanLine(0)`/`GetScanLine(h-1)` 读源边缘；实际会走 `HybridTexture::GetScanLineForRead` 触发 CPU 镜像物化（可能是整层，而不仅是两条边），再调 `manager->Copy9Patch`。 | `Device::Patch9` + `gpu_patch9.frag` 负责九区拉伸/拷贝；CPU 只解析标记。路线要求把读取改成矩形化或缓存，避免把“边缘读取”当成零成本。 |
| `Layer.light` / `Layer.gaussianBlur` | 内置实现：CPU 生成 256 项亮度/对比度 LUT 与一维高斯核，GPU `ApplyLightContrast`/`ApplyGaussianBlur` 消费；`gpu_filter.frag`/`gpu_gauss.frag`。 | 内置路径在 GPU。**但** `layerExImage` 以同名 `light` 注册到 `Layer` 类，加载后是 CPU CxImage 公式；PackinOne 会加载它。必须明确加载顺序/优先级并补测试（见 §2.3 与 §5）。 |
| 文字合成 | CPU 光栅化字形并写入 Gray/RGBA 图集页，TextCompose/字形图集供给上传；GPU `ApplyColorMap*`/`AlphaBlend*` 合成。`KRKR2_GPU_TEXT_FAST` 默认关（已知会改像素）。 | `gpu_colormap.frag`、`gpu_blend2.frag`、R8 目标 `gpu_filter.frag`。默认路径已经 GPU 合成；剩余证据/收敛问题属于字形图集 A1–A3（见[字形图集提案](../../.agents/notes/proposed/architecture/2026-12-08-glyph-atlas-gpu.md)）。 |
| 翻转、填充、gamma、灰度、alpha 表示转换 | `LayerBitmapIntf.cpp` 的现行入口均转 `iTVPRenderManager`；旧 CPU 循环在 `#if 0`。 | `Copy` 倒置源矩形/flip 路径、`Fill*`、`AdjustGamma*`、`DoGrayScale`、`AlphaToAdditiveAlpha`/`AdditiveAlphaToAlpha` 均在 GPU 接管范围。 |
| 插件 CPU 滤镜 | `layerExImage`（light/colorize/modulate/noise/generateWhiteNoise）、`shrinkCopy`、`layerExBTOA`、`LayerExAreaAverage`、`LayerExRaster` 为 CPU 像素循环/面积加权；`layerExDraw` 是完整 blend2d CPU 光栅器（路径、渐变、字体、记录回放）。 | 无 GPU 对应，属于插件语义边界；`layerExImage` 的 `light` 还会覆盖内置 `Layer.light`。没有统一的逐像素 golden/基准，需按插件优先级补验收。 |
| 自定义转场（`extrans`/`extNagano`） | 多个 handler 在 `Process(tTVPDivisibleData*)` 内逐行写 CPU 像素；`TVPTransGetScanLine*` 直接取扫描线；`wave` 等直接调 `TVPConstAlphaBlend_SD*`/`TVPFillARGB` 等 `tvpgl` 函数。 | 没有 GPU 对应，也不经过 `RefuseCpuComposition`。脚本 `Layer.beginTransition` 可触发，属于“GPU-only 描述之外的 CPU 合成”。应显式登记、补证据，或按产品优先级做 staging/GPU 化。 |
| motionplayer CPU 兜底 | `MaskAlpha` 失败时逐像素 alpha 合并；`D3DAdaptor` 无 GPU 目标时逐行回读/直写；`sourceCache` tint、PSB 调色板转换等供给逻辑。 | 正常 hybrid/RGBA 走 `Device::MaskAlpha` 与 GPU `Copy`；兜底不是默认路径，但会整层物化，需与正常路径一起纳入边界测试。 |

### 2.3 仍可由脚本/插件触发的 CPU 像素路径

这些路径并不否定“引擎合成不再回退 CPU”，但说明“GPU-only”不能解释为“所有脚本可达像素都在 GPU”：

1. **`layerExDraw`（blend2d）**：`needsLayerBuffer()` 取整层 `mainImageBufferForWrite`，括号外
   `GetScanLineForWrite(0)` 触发整层物化/标脏；每次取实例 `reset()` 后可能是一次“整层
   GPU→CPU 回读 + CPU 光栅化 + 整层 CPU→GPU 重传”。文档把它列为显式 CPU 边界，但没有记录
   搬运代价或基准。
2. **`extrans` / `extNagano`**：这些自定义转场通过扫描线提供者直接写 CPU 像素，部分 handler
   还调用 `tvpgl`；没有“未接管即拒绝”语义，也没有逐像素/整层传输测试（现有 smoke 只检查
   像素离开 SRC1）。如果游戏使用它们，GPU-only 的严格性承诺不覆盖该路径。
3. **`layerExImage.light` 与内置 `Layer.light` 同名**：内置方法是 GPU LUT；插件通过
   `NCB_ATTACH_CLASS_WITH_HOOK(layerExImage, Layer)` 往 `Layer` 类注册同名方法，加载顺序会决定
   脚本实际看到的实现。`PackinOne` 会加载 `layerExImage`，所以“`Layer.light` 总是 GPU”不成立；
   其他 `colorize/modulate/noise/generateWhiteNoise` 只有 CPU 实现。
4. **`Copy9Patch` 的标记解析**：源边缘读取走整层 `GetScanLine`，目标/九区绘制虽在 GPU，
   不能按“只读两条边、零回读”记账；需要矩形物化或缓存。
5. **motionplayer 兜底**：`MaskAlpha` 失败后的 CPU alpha 合并、`D3DAdaptor` 的非 GPU 捕获路径，
   仅在纹理/设备不满足 GPU 前置条件时可达；正常路径的 `MaskAlpha`/`Copy` 已在 GPU。

### 2.4 CPU 侧代码与依赖债

- `LayerBitmapIntf.cpp` 4,590 行中 27 个顶层 `#if 0` 块包含约 3,124 行旧 CPU 实现；活跃函数
  多数已变成到 `iTVPRenderManager` 的薄包装。`RenderManager.cpp` 中 `#if 0` 旧位图块约 140 行，
  仍带 `libswscale/swscale.h`、`xxhash.h`、`lz4.h` 等未使用的 include；`core_visual` 的 CMake 也仍
  声明对应的 FFmpeg swscale、xxHash、lz4 依赖。这些是 P3 的清理目标，必须先确认没有隐藏调用者/
  传递消费者。
- `tvpgl`/`blend_function`/`ResampleImage`/`WeightFunctor` 仍完整编入并初始化函数指针表；
  其中一部分只被测试当 oracle，一部分仍被 `extrans`、TLG、字体和 `layerExImage` 使用。不能
  “为了减体积”整块删除，需按调用图拆出“oracle 库”“仍被生产引用”两类。
- 注释与文档的漂移集中在此：`IsSoftware()`/`SoftwareCompositionCount` 等旧命名仍保留；
  `RenderManager.h` 末尾仍写“软件渲染管理器单例”；`SdlGpu.h` 顶部仍说只有 Metal MSL；
  评审发现时 `docs/subsystems/imageops.md` 的消费者表和 `docs/guides/building.md` 的 zone 列表
  仍是旧状态，其中不影响构建的文档项已在本轮修正（见 §9），代码注释随 P3 清理。

## 3. GPU 侧：派发、算子与资源

### 3.1 方法 schema 与派发

- `kGpuMethodSchema` 共 **62 个唯一名字**，配 8 种参数 profile（`NONE`、`OPA0`、`COLOR0`、
  `COLOR_OPA1`、`OPA_COLOR`、`UNIV`、`GAMMA`、`AREA`）和 5 种参数变换（`AdjustGamma`、
  `UnivTransBlend`/`_d`/`_a` 等）。方法对象与参数值由 GPU 管理器自持：`GpuMethodPrototype`
  模拟旧方法类的 `EnumParameterID` 与参数语义，`GpuRenderMethod` 在外层镜像参数并加两个
  GPU 专有可选参数（`color`、`alpha_threshold`）。
- `OperateRect` 的尝试顺序固定为 `TryGpuFill` → `TryGpuCopy`（两纹理调用可转
  `TryGpuSdBlend`）→ `TryGpuAlphaD` → `TryGpuUnivTrans` → `TryGpuFilter` → `TryGpuColorMap`；
  全部失败后记录拒绝类别并抛错。`OperateTriangles`：`TryRectTriangles`（轴对齐→矩形派发）→
  `TryGpuWarpTriangles`（仅恰好 2 个三角形、1 个四边形布局）→ 拒绝；`OperatePerspective`：
  `TryGpuWarpPerspective`（1 个及以上四边形、1 张源纹理）→ 拒绝。
- 直接能力（不是 62 个 schema 名字）：`ApplyLightContrast`、`ApplyGaussianBlur`、`MaskAlpha`、
  `Copy9Patch`、`MeshCopy`、`BeginStencil/EndStencil/SetRenderTarget`。它们按 `HybridTexture`
  指针/格式判断，失败时返回 `false`，由调用方决定后续行为。
- `WillTakeOver*` 复用普通派发（线程局部查询标记）以避免另写一套条件；因此每个 `Try*` 必须
  在预判模式下也在落笔前返回。该机制依赖手工维护，测试里用“预判与下一笔真实绘制一致”校验。
- 方法名到族的分类目前分散在 `GpuMethodSchema`、`LookupDstBlend`、`IsSupportedName`、
  `ClassifyOpFamily`/`ClassifyCompositionFamily`、`BlendOpCode` 和测试/场景矩阵中。**这种多份
  真相源是 P2 统一登记表的直接动机**（见 §7）。

### 3.2 62 个方法名的覆盖矩阵

下表覆盖 `kGpuMethodSchema` 的全部 62 个唯一名字；几何入口复用的方法名在所属组计数一次，几何行只列可用集合，直接能力另行列出。

| 组 | 方法名 | GPU 路径/着色器 | 关键约束 |
|---|---|---|---|
| 填充与常量色（6） | `FillARGB`、`FillColor`、`FillMask`、`ConstColorAlphaBlend`、`ConstColorAlphaBlend_d`、`ConstColorAlphaBlend_a` | `TryGpuFill` → `FillRect`/`FillAlphaRect`/`FillWithDstBlend`；`gpu_fill.frag`、`gpu_blend2.frag`、R8 目标走 `gpu_filter.frag` | RGBA/R8；无缩放/翻转；整张 RGBA 填充走 clear；带模板时 `FillWhole` 不可用。 |
| 拷贝与固定混合（13） | `Copy`、`CopyColor`、`CopyMask`、`CopyOpaqueImage`、`AddBlend`、`SubBlend`、`MulBlend`、`MulBlend_HDA`、`ColorDodgeBlend`、`DarkenBlend`、`LightenBlend`、`ScreenBlend`、`AdditiveAlphaBlend` | `TryGpuCopy` → `CopyRect` 固定管线（`gpu_rect.vert`+`gpu_texture.frag`）或 `gpu_blend2.frag` | `Copy` 的 1:1 快速路径可用 copy pass；`AdditiveAlphaBlend` 的 opa=255 可固定混合，其余会落到目标读取着色器；`CopyColor` 只写 RGB、保留目标 alpha，等等。 |
| Alpha/常量混合与 Ps（24） | `AlphaBlend`、`ConstAlphaBlend`、`ConstAlphaBlend_d`、`ConstAlphaBlend_a`、`AlphaBlend_d`、`AlphaBlend_a`、`PerspectiveAlphaBlend_a`、`AdditiveAlphaBlend_a`、`PsAlphaBlend`、`PsAddBlend`、`PsSubBlend`、`PsMulBlend`、`PsScreenBlend`、`PsOverlayBlend`、`PsHardLightBlend`、`PsSoftLightBlend`、`PsColorDodgeBlend`、`PsColorDodge5Blend`、`PsColorBurnBlend`、`PsLightenBlend`、`PsDarkenBlend`、`PsDiffBlend`、`PsDiff5Blend`、`PsExclusionBlend` | `TryGpuCopy`/`TryGpuAlphaD` → `BlendWithDst`/`BlendAlphaD` → `gpu_blend2.frag`（41 个 op code）；`AlphaBlend_d` 单趟整数公式；`Ps*` 读目标，通常先快照或整目标乒乓 | 目标读取型需要快照或 spare；AlphaBlend 的软件 `>>8` 舍入与固定管线 `/255` 不同，因此不走固定混合；`opacity`、`sourceColor`、`alphaThreshold` 会影响源 alpha/RGB 语义。 |
| SD 双源（4） | `ConstAlphaBlend_SD`、`ConstAlphaBlend_SD_a`、`ConstAlphaBlend_SD_d`、`AlphaBlend_SD` | `TryGpuSdBlend` → `BlendWithOverRect` → `gpu_blend2.frag`；`AlphaBlend_SD` 为单源 dstBlend 分支 | 3 张 RGBA、各矩形同尺寸、不缩放/翻转、`dst!=src1`；`over` 先按目标矩形快照；`dst==src2`/`src1==src2` 支持。`AlphaBlend_SD` 目前没有引擎调用点，仅有算子级证据。 |
| 单纹理滤镜（8） | `DoGrayScale`、`AdjustGamma`、`AdjustGamma_a`、`AlphaToAdditiveAlpha`、`AdditiveAlphaToAlpha`、`RemoveConstOpacity`、`BoxBlur`、`BoxBlurAlpha` | `TryGpuFilter` → 可选 `CopyRect` 后 `Filter`/`BoxBlur`；`gpu_filter.frag`（灰度/伽马/alpha 转换/移除透明度/模糊/R8 常量色/light 查表） | RGBA；同尺寸、不翻转/缩放；BoxBlur 为可分离两趟，area=1 退化为拷贝；gamma 表从 CPU 原表上传。 |
| 色图/文字（4） | `ApplyColorMap`、`ApplyColorMap_a`、`ApplyColorMap_d`、`RemoveOpacity` | `TryGpuColorMap` → `ColorMap`；`gpu_colormap.frag` | 恰好 1 张 Gray mask 与 1 张 RGBA 目标；同尺寸、不翻转/缩放、`dst!=mask`；`ApplyColorMap*` 需要 color，`RemoveOpacity` 不需要。 |
| 通用转场（3） | `UnivTransBlend`、`UnivTransBlend_d`、`UnivTransBlend_a` | `TryGpuUnivTrans` → `UnivTransBlend`；`gpu_univtrans.frag` | RGBA 目标/src1/src2 + Gray rule；3 张输入、无别名、矩形同尺寸；同时支持 `vague>=512` 的 lerp 与 `vague<512` 的 switch；BlendTable 来自 CPU 生成。 |
| 几何入口复用的方法名（不重复计数） | `OperateTriangles`/`OperatePerspective` 的顶点路径支持 `Copy`、`CopyColor`、`AlphaBlend_a`、`PerspectiveAlphaBlend_a`、`AlphaBlend`、`AlphaBlend_d`（轴对齐时先走矩形快路径） | `gpu_warp.vert`+`gpu_warp.frag`；`TryGpuWarpTriangles`/`TryGpuWarpPerspective`；非预乘 `AlphaBlend`/`_d` 走两趟 warp→暂存→`gpu_blend2` | 只接受 1 张源纹理、匹配的四边形布局（三角形恰好 2 个）；Area 在 warp 中按 Linear；`KRKR2_GPU_WARP_ALPHA=0` 仅作诊断。warp 路径没有显式的 `dst==src` 别名拒绝（见 §5 与 §7）。 |
| 直接能力（不在 62 名 schema 内） | `ApplyLightContrast`、`ApplyGaussianBlur`、`MaskAlpha`、`Copy9Patch`、`MeshCopy`、`BeginStencil/EndStencil` | `gpu_filter.frag` 11 号运算、`gpu_gauss.frag`、`gpu_motionmask.frag`、`gpu_patch9.frag`、`gpu_warp.*` 与 `gpu_motion_mesh.comp` 网格路径；`Device::*` 直接调用 | 分别要求 RGBA/格式匹配，详见 `SdlGpuRenderManager.cpp:2028-2181` 与 `SdlGpu.h`；`MaskAlpha` 仅改目标 alpha。 |

### 3.3 着色器清单

- **插件直绘**。所有 `gpu_motion*` 文件集中在 [MotionPlayer 着色器目录](../../cpp/plugins/motionplayer/shaders/)。
  `gpu_motion_grid.vert`、`gpu_motion_grid.frag` 直接采样整图网格，
  `gpu_motion_quad.vert` 提供仿射四角，`gpu_motion_surface.comp` 处理遮罩和矩形混合，
  `gpu_motion_batch.comp` 按窗口层序合成独立纹理。兼容路径复用同一份遮罩和网格着色器。
- **通用/几何**：`gpu.vert`（全屏三角形）、`gpu_rect.vert`（矩形视图+UV 缩放/翻转）、
  `gpu_warp.vert`（裁剪矩形四角+齐次源坐标）、`gpu_present.vert`（呈现方向/抓帧一致）、
  `gpu_texture.frag`、`gpu_fill.frag`、`gpu_solid.frag`（设备自检）。
- **目标读取与混合**：`gpu_blend2.frag`（41 个 op code、目标快照/`over`、可选源色乘与 alpha
  阈值）；`gpu_univtrans.frag`（3 种变体、switch/lerp、R8 BlendTable）；`gpu_colormap.frag`
  （4 种色图运算）；`gpu_motionmask.frag`（motion 遮罩 alpha）。
- **重采样与几何采样**：`gpu_resize.frag`（Nearest/Linear/Cubic/Area 放大退化，CPU 权重表）、
  `gpu_area.frag`（双方向缩小 Area，两趟 F32 权重）、`gpu_warp.frag`（手动 1/32 双线性/
  最近邻/三次采样、Copy/CopyRgb/预乘 alpha）、`gpu_patch9.frag`（9-patch 拉伸+纵向重采样）、
  `gpu_filter.frag`（单纹理整数算子+可分离 BoxBlur+light 查表）、`gpu_gauss.frag`
  （可分离高斯，F32 权重）。
- **计算**：`gpu_alpha.comp`（原地混合）、`gpu_motion_mesh.comp`（曲面控制网/普通网格展开并写入顶点 storage buffer）、
  `gpu_motion_tween.comp`（补间任务批处理）、`gpu_motion_physics.comp`（物理固定步积分、
  风场和输出通道）。计算资源按 SDL_GPU 约定绑定：只读 storage buffer 为 set 0，读写
  storage buffer 为 set 1，uniform 为 set 2；MSL 索引由 `gen_shaders.py` 按 uniform、
  只读 storage、读写 storage 的顺序重排。

构建期由 `gen_shaders.py` 生成 SPIR-V，macOS 再生成 MSL。片元采样器使用 set 2，uniform 使用 set 3，
`binding` 编号须与 C++ 的 `SDL_BindGPUFragmentSamplers` 和 `SDL_PushGPUFragmentUniformData` 一致。
生成片元 MSL 时给 `spirv-cross` 传入 `--msl-decoration-binding`，保留 GLSL 声明的槽位，
避免按首次使用顺序重新编号。C++ 和 GLSL 之间仍需手工核对。平台不生成 DXIL，D3D12 不在支持范围。

### 3.4 几何、目标读取、模板与拒绝

- **缩放**：`StretchType` 的 Nearest/Area/Linear/Cubic 四类都在 GPU 重采样范围内；Linear/Cubic
  用 CPU 生成的 Q11 权重再交给既有混合；Area 双方向缩小用 F32 权重，放大退化为 Linear。
  warp 的 Area 按 Linear 处理。权重/系数生成与 CPU `ImageOps` 公式保持同源，但部分路径
  （Nearest/Area 的索引/舍入分支）仍是本地复刻，需要继续用 golden/对拍防漂移。
- **目标读取与别名**：`BlendWithDst`/`BlendWithOverRect`/`FillWithDstBlend`/`Filter`/`WarpQuad`
  （预乘 alpha）依赖快照；整目标 RGBA、无 `over`/threshold/模板的 blend 走 ping-pong。
  SD 的 `dst==src1` 明确拒绝为 `alias`；UnivTrans/ColorMap 拒绝与目标别名；CopyRect 自翻转
  先拍快照；warp 顶点路径（`PrepareWarpQuad`）自 2026-12-23 P2 起也显式拒绝 `dst==src`
  （`alias`，目标像素不变），见 §9。
- **模板**：`Device::StencilCapable()` 用 NEVER 测试小画布做设备自检；Metal 用 D32S8，
  其余 D24S8；附件按尺寸复用并清 0；模板激活时绕过设备级缓存、临时建管线，并在提交后释放。
  motionplayer 模板路径默认关（`KRKR2_GPU_MOTION_STENCIL`），因带遮罩姿态与精确路径不等价；
  仅作为对拍入口，不应当成默认能力承诺。
- **拒绝分类**：`FallbackKind` 登记 17 类（`scale`、`notHybrid`、`missingOver`、`geometry`、
  `noColor`、`noOpacity`、`flip`、`areaScale`、`transSwitch`、`transVariant`、`transParam`、
  `freeGeom`、`warpAlpha`、`blendColorDropped`、`stencilUnavailable`、`device`、`alias`）。
  其中 `transSwitch`/`transVariant` 当前没有发射点（`TryGpuUnivTrans` 已接管 switch 与
  `_d`/`_a`），实际可达 15 类；枚举保留给历史统计兼容。拒绝原因字符串仍有“按软件路径/
  交回软件”等旧措辞，且 `compose` 统计的是被拒绝的 CPU 合成请求而非 CPU 工作量，需在
  P2 统一清理。`docs/subsystems/render-presentation.md` 的旧分类表已在本轮同步标注为历史
  枚举；本页与路线为准。

### 3.5 覆盖缺口（现状）

- 评审时 `scene_matrix.json` 只登记 51 个方法、9 个无 live scene（2026-12-23 P2 已扩到 62 名，
  见 §9；以下为评审时缺口记录）：
  `AlphaBlend_a`、`ApplyColorMap`、`ApplyColorMap_d`、`ApplyColorMap_a`、`RemoveOpacity`、
  `AlphaBlend_SD`、`ConstColorAlphaBlend`、`FillMask`、`CopyMask`。这些多数有算子级/单测证据，
  但“没有 live scene”说明画面级回归未能覆盖它们。
- 评审时 62 个 schema 名字中还有 11 个根本不在 `scene_matrix.json`：`FillARGB`、`FillColor`、
  `RemoveConstOpacity`、`AdjustGamma`、`AdjustGamma_a`、`PerspectiveAlphaBlend_a`、
  `AlphaToAdditiveAlpha`、`AdditiveAlphaToAlpha`、`DoGrayScale`、`BoxBlur`、`BoxBlurAlpha`。
- `AlphaBlend_SD` 没有引擎调用点；评审时 `scene_matrix` 的 51 个名字是历史覆盖集合，不等价于
  “62 个全覆盖”。P2 已开始把 schema、场景矩阵、单测和 shader/op code 对齐到一张可检查的
  登记表（§9）；62 名虽已入矩阵，仍有 20 名无 live scene 解释缺口待补。
- 设备失败路径没有自然的故障设备单测（只有注入/模拟入口）；`notHybrid Copy` 曾在一次
  资源生命周期试跑中出现两次未复现拒绝，作为待调查风险保留。

## 4. 插装、统计与验证

### 4.1 现有工具面

| 机制 | 位置/开关 | 能回答的问题 | 口径与限制 |
|---|---|---|---|
| Tracy zone | `cpp/core/common/Krkr2Profile.h`，`KRKR2_ENABLE_TRACY=ON`，`windows-tracy`/`macos-tracy` 预设 | 每帧/算子分支在**调用线程**上花了多少 CPU 时间；36 个名称、49 个调用点（P1 增 `render.gpu.fill`/`pipeline`/`supply_upload`） | 仅 CPU 区间；`engine.frame`/`FrameMark` 不含 `Present()`；没有 GPU 时间戳；预设只覆盖 Windows/macOS，CI 不构建 Tracy。 |
| `[gpu-stats]` 汇总 | `KRKR2_GPU_STATS=1`，`SdlGpu.cpp` 的 `FormatGpuStats`，退出时 `atexit` | 原有传输/快照/批处理/管线/族/fallback 字段，加上 P1 末尾追加的每族 `opCalls`/`opUs`、`uploadUs`/`readbackUs`/`pipelineBuildUs`、纹理/镜像/图集/原始暂存与权重/进程 RSS 当前与峰值 KB（`rawTextureKB`/`rssKB` 等） | 进程级累计，只在正常退出打印；失败/被杀进程丢汇总；快照计数/字节已改无条件累加，耗时类仅在计时开关打开时累加；`bytes` 以整数 MiB 打印；常驻原始 SDL 暂存/权重纹理计入 `textureKB` 并在 `rawTextureKB` 给出子集，进程 RSS 在打印/逐帧采样时更新。 |
| `[gpu-fallback]` / `[gpu] 接管` / `[gpu-mirror]` | 同一统计开关；拒绝/首次接管/镜像日志 | 哪些方法/类别被拒；哪些名字实际接管过；镜像释放/重建 | 拒绝是异常路径；接管只是一次性名字集合；没有成功次数、覆盖像素面积或耗时。 |
| `[frame-stats]` / `[motion-stats]` / `[render-metrics]` | `KRKR2_FRAME_STATS=1`、`KRKR2_RENDER_METRICS=1`；窗口与无头宿主逐帧输出 | `update_us/present_us/...`、motion 阶段、submit/wait/acquire；render-metrics 输出带 schema/运行头的 JSONL（算子族/耗时/内存/present） | 嵌套计时不能相加；`submit_us`/`wait_us` 等为 CPU 调用时间，不是 GPU 执行时间；不覆盖字体/解码/TJS 的独立分解。 |
| `FrameRates` / FPS overlay | `showFps` 与 `KRKR2_FRAME_STATS` 设置 | `showFps` 绘制叠加层；开启 `KRKR2_FRAME_STATS` 时每次 0.5s 采样另写 `[frame-rates] fps/ups/update_ms` | 采样只在窗口有更新/呈现时推进；仍不是基准工具。 |
| 场景/算子探针 | `tools/trace/scene_matrix.py`、`gpu_authority_probe.py`、`window_perf.py`、`window_parity.py`、`text_parity.py`、`imageops_repro.py` 等 | 覆盖率静态校验、GPU 搬运计数、窗口/无头对拍、同后端重复性、性能粗测 | `scene_matrix` 是静态解析并核对 `GpuOperatorRegistry.cpp` 的 62 名全集；20 个方法无 live scene 或为直接/阻塞项（见矩阵 note）；`gpu_authority_probe` 三档均按产品默认显式钉 `KRKR2_GPU_RESIZE_COPY=1` 并移除已作废开关，`hardware-copy1`/`hardware-copy1-resize` 仅为历史别名；`window_perf` 只给进程墙钟/CPU 粗测；`window_parity` 杀进程所以拿不到 atexit 汇总；`text_parity` 默认不强制接管证据；`scene_matrix` 的说明仍引用已删除的 `IsSoftware()` 翻转风险。 |
| 报告与备注 | `.agents/reports/2026-12-17-*.json`、`notes/implemented/performance/` | 同机 A/B 的原始数据、构建指纹与限制 | 四份 12-17 报告都是 `fa6feb0d` 上方 dirty working tree、非严格交错、依赖忽略目录 `out/pair` 的临时脚本/临时插装/xctrace；不是 HEAD 的干净基线，也不是全平台证据。 |

当前共有 **49 个 `KRKR2_ZONE` 调用点/36 个名称**（另有 `KRKR2_FRAME_END` 一处）：
`engine.frame`、`engine.present.gpu`、`render.gpu.{blend2×5, warp×2, filter×3, copyrect×3,
upload×2, colormap, univtrans, readback, resample, snapshot, fill×4, pipeline, supply_upload}`、
`tvp.AffineBlt`、`motion.progress/draw`、`motion.draw.{dispatch,canvas,sla,sla.prepare,
sla.commands,sla.update}`、`motion.{logic,plan,prepass,final,finish,find,bind,selection,geometry}`、
`render.items.prepare`、`render.cmd.{build,execute}`。2026-12-23 P1 已补 fill/管线构建/供给上传和
对应命名表；`render.gpu.upload` 仍只覆盖两个特定分支，不是所有 `EnsureGpu`。

### 4.2 测量盲区（2026-12-23 P1 已缓解部分见 §9）

1. **没有 GPU 硬件时间**：SDL_GPU 3.4.8 头文件没有 timestamp query API，仓库也未使用；所有
   `snapshotUs`、`submit_us`、`wait_us`、`acquire_us`、`present_us` 都是 CPU 墙钟。CPU 与
   GPU/驱动工作的比例只能靠外部捕获或系统采样推断；外部捕获配方见
   [游戏与交互测试 §外部 GPU 捕获](../../guides/game-testing.md#外部-gpu-捕获)。
2. **逐算子归因是失败加权且不完整**：`families=` 只保留拒绝、回退触发的回读、CPU 改脏重传；
   正常路径没有每族调用次数/覆盖面积/耗时，`[gpu] 接管` 只记一次性名字。`SetFallbackFamily`
   没有生产调用者，很多回读/重传落入 `unknown`。
3. **生命周期与内存不可见（P1 已补进程级快照）**：`GetRenderStat` 返回 false，`GetTextureStat`
   只是 CPU 字节；P1 新增的 `render-metrics`/`[gpu-stats]` 给出 `Texture` 类纹理、常驻原始
   SDL 暂存/权重纹理、CPU 镜像、字形图集、网格缓存与进程 RSS 的当前/峰值字节（不区分预算
   归属，一次性临时纹理仍不计）。本机高内存压力下 RSS 本身有 1.6–2.2 GiB 波动，绝对值需同机
   同时段对比。
4. **呈现路径最弱**：有 swapchain/window 的像素对拍，但没有呈现延迟、交换链等待、丢帧、
   frame pacing、resize/recreate 分布；`FrameRates` 只给 overlay。评审提交时 Windows/Linux 默认
   路径的整帧回读与 SDL_Renderer 上传没有被当作正式性能路径测量；后续虽已统一 SDL_GPU 呈现，
   新路径的 Windows/Linux/Android 性能与延迟也还没有测量证据。
5. **证据受平台与工具链限制**：当前树只有 macOS arm64/Metal 的落点；Windows 是 12-13 迁移期
   历史，Linux 是 lavapipe 设备级正确性，Android 未跑；Tracy 不跑 CI；`windows-gpu` 是可选
   self-hosted；`KRKR2_ENABLE_HEADLESS_SMOKE` 没有在 workflow 打开；`gpu_authority_probe` /
   `window_perf` 不在 CI；黄金值绑定平台/字体栈，motionplayer 全帧 hash 不稳定。
6. **工具语义与文档漂移**：`gpu_authority_probe` 的旧配置标签、`window_parity` 的
   “software vs hardware” 文案、CI 仍设置的 `KRKR2_GPU_COPY=1`、`run_game.py` 缺少 `--hash-set`
   等会让“跑过了”与“验证了什么”脱节（2026-12-23 P0 已修，见 §9）。
   评审发现时 `docs/guides/building.md` zone 列表缺 `render.gpu.*`/`engine.present.*` 且含
   不存在的 `tvp.OperateTriangles`、`docs/subsystems/imageops.md` 还宣传已删除的 OpenCV 参考
   构建，这些不影响构建的文档项已在本轮修正（§9）；工具/CI 项在 P0 跟踪。

### 4.3 建议的目标观测模型（提案；2026-12-23 P1 已落地部分见 §9）

- **保持 `[gpu-stats] summary` 兼容**：已有字段/顺序/含义不改，新增字段追加在末尾并在单测中
  锁定；缺字段的旧日志在探针里保持 `null` 而非 0。快照等计数要么无条件累加，要么在文档和
  工具里明确写出条件，不能一边说“无条件”一边只在 env 下增加。
- **新的可选逐帧通道**：例如 `KRKR2_RENDER_METRICS=1` 输出带 schema 版本的 JSONL（运行头：
  commit、dirty 路径、二进制 SHA-256、构建类型、OS/GPU/驱动、场景/seed、开关；逐帧：
  CPU 阶段、每族调用/耗时、传输/回读/等待、内存、呈现），配套 `tools/trace/render_metrics.py`
  做基线保存、p50/p95 和 warmup 排除。旧文本汇总继续给现有脚本用。
- **最小新增计数**：`OperateRect`/`OperateTriangles` 入口的每族调用数与 CPU 时间（跳过预判）；
  `EnsureGpu`/上传/回读/快照/submit/fence wait/管线构建的累计时间；`opCalls`/`opUs`；
  纹理/临时池/暂存/CPU 镜像/图集/网格的当前与峰值字节；present 的 acquire/present/丢帧/
  帧间隔；无头与窗口统一的指标入口。
- **GPU 时间**：先文档化外部捕获流程（macOS Metal GPU capture/System Trace；Vulkan 用
  RenderDoc 等），并可选在平台 hooks 上接 Metal command-buffer GPU start/end 或 Vulkan
  timestamp queries；在未接之前，只把“提交→fence 完成”的显式诊断值称为延迟，不标成 GPU 用时。
- **Tracy 补齐与约束**：补 fill、普通 copy、供给上传、管线构建、整帧 present 等 zone，统一
  命名表并由文档/测试校验；同一场景帧哈希必须不变。Tracy 仍保持选开，不把 zone 当生产统计。
- **基准规则**：固定场景/seed/分辨率/虚拟时钟，私有副本 + purge savedata，完整
  `[gpu-stats]`/`[gpu-fallback]` summary 与零拒绝，左/右同后端像素一致；性能报告写 commit、
  dirty 状态、构建/二进制 SHA-256、预设、命令、环境、warmup 与全部重复；同机交错 A/B、至少
  3 次重复，报告 median/p95 和内存峰值；不跨平台/跨字体栈/跨 Debug 比较。原始 trace/CSV/PDB
  只留在 `out/`，结论与取舍留在 note，原始汇总 JSON 入 `.agents/reports/`。

## 5. 评审发现

级别说明：**阻断**=在做出对外声明或开始下一轮优化前必须先解决；**应修**=会让后续判断/维护
失真或已有明确行为风险；**建议**=结构/命名/长期清理。所有发现均基于 `a9b7dc64` 的静态事实，
除特别说明外没有运行期复现。

| 级别 | 发现 | 证据与影响 |
|---|---|---|
| 阻断 | **当前树没有跨平台 GPU-only 复验；Windows/Linux/Android 的 SDL_GPU 呈现未验证** | macOS 仅 12-15 构建全量门限；Windows 12-13 迁移期历史、Linux 仅 lavapipe 设备级、Android 代码路径未跑（`render-presentation.md` 阶段表）。评审提交时 Windows/Linux 默认还是 `SDL_Renderer` 贴帧；2026-12-19 后续已改为全平台固定 SDL_GPU swapchain 并删除 `KRKR2_GPU_PRESENT` 与窗口 `SDL_Renderer` 路径，但尚未在这些平台复跑。不得写成四平台 GPU 呈现已完成，也不得把代码统一当作运行证据。 |
| 阻断 | **性能基线不是 HEAD 的干净基线，且报告依赖未入库脚本** | 四份 12-17 报告均是 `fa6feb0d` 上方 dirty tree、非严格交错；bench/ps 采样/临时插装在 `out/pair`，不在仓库；motionplayer 全帧 hash 自身有进程间波动，`notHybrid Copy` 曾瞬态拒绝未复现。用这些数字证明“新优化有效”不满足项目“先同机基线”的前提。 |
| 应修 | **`[gpu-stats]` 的“无条件计数”不成立，`families=`/`compose` 的语义已滞后** | `SdlGpu.cpp:3519-3541` 快照计数只在 `KRKR2_GPU_STATS` 内递增，`pingPongBlends` 却无条件；`SdlGpu.h:209-215` 的族统计只有拒绝路径在写，生产 `SetFallbackFamily` 无调用者；`compose` 统计算被拒绝的 CPU 合成请求，不是 CPU 工作量；`SoftwareCompositionCount` 名字会误导后续分析。 |
| 应修 | **没有 GPU 硬件时间、逐算子成功计数/时间或内存遥测；现有 zone 不足以支撑下一轮性能决策** | §4；32 个 zone/22 名称均为 CPU 区间，缺 fill/copy/供给/管线/呈现；`[gpu-stats]` 退出时打印、被杀即丢；12-17 优化只能通过外部采样和临时计时定位成本。 |
| 应修 | **后端是两个巨石且与宿主耦合，手写契约多，下一轮功能/性能改动风险高** | `SdlGpu.cpp` 8,056 行、`SdlGpuRenderManager.cpp` 4,280 行、`SdlGpu.h` 1,270 行；两者编入 `core_environ_module`，`SdlGpu.cpp` 还 include 字体/启动/atexit；schema、`LookupDstBlend`、`IsSupportedName`、`BlendOpCode`、两组族分类各自维护；着色器/UNORM/绑定顺序与 MSL 首次使用手动同步。 |
| 应修 | **算子覆盖不能被“62 个 schema 名 / 17 类拒绝”的表面完整度代表** | 评审时 `scene_matrix` 只有 51 名、9 个无 live scene，且 11 个 schema 名不在矩阵；`AlphaBlend_SD` 无引擎调用；warp 无 `dst==src` 显式守卫；`TryGpuFilter` 源零尺寸分类、`TryGpuSdBlend` 非 SD 两纹理调用等低优先缺口仍在；设备故障只有注入/代码审查，没有自然失败单测。2026-12-23 P2 已补登记表、62 名矩阵全集与 warp alias 守卫（§9），其余仍待办。 |
| 应修 | **CPU-only 插件/自定义转场绕过 GPU-only 严格性且文档未完整登记** | `layerExDraw` 整层取写基址（`LayerExDraw.hpp:1054`、`layerExBase.hpp:173-188`）；`extrans`/`extNagano` 扫描线 CPU 写（`TransScanLine.h:26-53`）；`Copy9Patch` 用 `GetScanLine(0/h-1)` 触发整层物化；`layerExImage` 的 `light` 覆盖内置 `Layer.light` 取决于加载顺序（`LayerExImage.cpp:467-471,558-565`、`packinone.cpp:17-18`、`LayerIntf.cpp:8178-8214`）。文档只称“插件走矩形 staging/内置 light 走 GPU”，与这些路径不符。 |
| 应修 | **评审发现时文档/测试工具存在多处“当前”漂移，会把读者和 CI 带错方向** | 修复前 `imageops.md` 消费者表仍列 `RenderManager.cpp`/`layerExDraw`；`building.md` zone 列表过期；`render-presentation.md` 仍写 141 个 golden、716 行、`kKinds` 缺 `device`/`alias` 并称“GPU 文字路径”待做，`transSwitch`/`transVariant` 表与已接管实现矛盾；`gpu_authority_probe` 旧配置与 `resize=0` 固定、`window_parity` 旧标签、`run_game.py` 默认历史 hash、CI `KRKR2_GPU_COPY=1` 均过期。本轮已修可安全同步的文档项（§9）；工具/CI/代码注释及其余文档在 P0/P3 跟踪。 |
| 应修 | **CPU 侧大量死代码与残留依赖扩大维护面，也掩盖当前真实路由** | `LayerBitmapIntf.cpp` 27 个顶层 `#if 0` 块约 3,124 行；`RenderManager.cpp` 旧位图块/死宏/未使用 include 约 140 行；`core_visual` 仍声明 FFmpeg swscale/xxHash/lz4 却无活跃引用（需先验证传递消费者）；`tvpgl`/`ResampleImage`/`blend` 整块编入并初始化，但其中部分只剩 oracle 角色；`SdlGpu.h` 顶部、`RenderManager.h` 末尾等注释仍写软件/旧平台。 |
| 应修 | **资源生命周期与线程契约未被机械保证** | `Device` 不登记存活纹理，`Reset()` 依赖外部保证无 live 纹理；批内 `FinishDraw` 只排队时模板临时管线/权重/临时纹理已释放，依赖 SDL 延迟销毁的语义需验证；`DrawBatch` 线程局部、缓存/方法对象无锁，加载线程可能创建纹理但无线程契约/压力测试；已见一次未复现 `notHybrid Copy`。 |
| 建议 | **`IsSoftware()`、`SoftwareCompositionCount`、`GetRenderStat` 等旧命名/空实现仍在接口层，增加理解成本** | 唯一后端恒报 `IsSoftware()==true`/`IsGpuComposited()==true`；`GetRenderStat` 恒 false，`GetTextureStat` 仅 CPU 字节；`PresentScaled`/`RenderTexture`/`SelfTest` 等公开 API 只用于测试；应在保持脚本/测试行为的前提下改名/收口。 |
| 建议 | **实验开关与未接线方法应做去留决定** | `KRKR2_GPU_TEXT_FAST` 默认关且已知改像素（40 灰阶/2.762% 超阈）；`KRKR2_GPU_MOTION_STENCIL` 默认关且带遮罩姿态与精确路径不等价；`AlphaBlend_SD` 无引擎调用；`--software-texture`/`--software-draw-thread` 及其设置字段已删除（破坏性更新，无兼容保留）；`TextureStorage` 压缩模式已不改变布局。 |

## 6. 路线原则与非目标

- **保持已锁定决定**：GPU 唯一合成与像素权威、CPU 只做供给/参数/显式读回、未接管即拒绝、
  每进程一台共享 `SDL_GPUDevice`、宿主呈现独立、启动失败即非零退出。不得复活软件后端、
  CPU 合成回退、`--renderer`、CPU 权威开关或把 `IsSoftware()` 翻回 false 来“优化”。
- **先证据后优化**：任何性能/架构收益必须绑定同机干净基线、固定场景/seed、逐字节或明确
  容差的像素判据、完整统计汇总与构建身份；不使用旧 G 阶段编号或已过期计数决策。
- **不为假想平台造抽象**：SDL_GPU 已是当前唯一后端；在没有明确平台/驱动需求前，不新增
  Vulkan/Metal/D3D12 原生后端抽象。D3D12 需要 DXIL，明确不在当前范围。
- **不把 CPU 语义 API 全量 GPU 化**：`ImageOps` 整像素库、`tvpgl` oracle、脚本/插件 CPU 像素
  语义、解码与字体光栅化继续留在 CPU；只对“脚本可达且未登记的 CPU 合成”做显式登记、测试
  或有产品理由的迁移。
- **不重做 motionplayer 求值**：其扁平化/缓存/物理预遍是独立提案
  [MotionPlayer 扁平化求值与变化跳过](../../.agents/notes/proposed/architecture/2026-12-19-motionplayer-flat-evaluation.md)，
  本路线只在 P4 消费其帧路径计数，不把渲染后端与求值语义混为一个工程。

## 7. 演进路线

阶段目标与依赖如下；完整工作项、逐条验收门和风险/替代方案以
[路线提案](../../.agents/notes/proposed/architecture/2026-12-19-render-backend-roadmap.md) 为准。

### P0 — 基线真值与平台闭环

**目标**：让“当前树是否真的 GPU-only、是否真的在目标平台可用、与哪个基线比较”成立。

- 等并行 motionplayer 改动落盘或明确记录其 dirty 状态后，冻结本路线起点；重跑并记录全量
  门限（CTest、`sdlgpu` 无跳过、运行时集成、steps/tslm 当前 hash set、`scene_matrix --check`）。
- 平台矩阵：macOS arm64/Metal（重验当前树）、Windows 硬件 Vulkan、Linux 硬件 Vulkan 与
  lavapipe 分级、Android 真机固定 GPU 呈现。把“代码存在”和“运行验证”分列，未跑就写未跑。
- Windows/Linux 已与 macOS/Android 统一为固定 SDL_GPU swapchain，窗口 `SDL_Renderer` 呈现路径与
  `KRKR2_GPU_PRESENT` 开关已删除；本轮仍需在 Windows/Linux/Android 目标硬件上验证该呈现路径的
  像素、失败硬退出与性能，并记录证据。
- 修工具/黄金值/CI 真值：`gpu_authority_probe` 默认配置与产品默认一致（`resize` 复制不钉 0）、
  清理旧 `hardware`/`hardware-copy1` 或明确历史别名；`window_parity` 文案与忽略开关；
  `run_game.py` 的 hash-set 选择或黄金重采；`windows-gpu`/headless smoke/`scene_matrix --check`
  的 CI 定位与证据级别；`.github/workflows/tests.yml` 不再设置已忽略的 `KRKR2_GPU_COPY=1`。
- 把本页/概述/docs 中“当前基线/当前验证”标注为日期或指向路线；清理本轮发现的高优先级
  文档矛盾（ImageOps 消费者表、building zone 列表、fallback 可达类别、旧计数/链接）。

**验收**：一张带 commit、构建类型、二进制 SHA-256、GPU/驱动、命令、退出码、是否跳过/回退的
平台证据表；所有标准场景 `[gpu-fallback] total=0 compose=0` 且无 `refusing CPU composition`；
门限完整汇总；至少一个干净提交的完整性能基线；未验证平台/模式在文档中保持未验证标注。

### P1 — 统一观测与性能数据

**目标**：下一次优化前，能用仓库内工具回答“谁在花时间、传多少、占多少内存、是哪类算子”。

- 修正计数口径与无条件性（快照/族/拒绝/`compose` 命名），保留 `[gpu-stats]` 旧字段兼容；
  清理已失效的 `families=` 维度或重建为真实拒绝/提交/回读统计。
- 在 `OperateRect`/`OperateTriangles` 入口加每族调用/CPU 时间；在 `EnsureGpu`/上传/回读/快照/
  submit/fence wait/管线构建加累计时间；在 `Device` 资源池加纹理/暂存/权重/网格/CPU 镜像的
  当前与峰值字节；可选宿主 RSS。输出按 §4.3 的 JSONL/旧汇总双轨，附 `render_metrics.py`
  基线/比较与 warmup/p50/p95。
- 呈现指标：swapchain acquire/present、丢帧、帧间隔、resize/recreate、呈现模式；把
  `FrameRates` 的采样接到 `KRKR2_FRAME_STATS=1` 日志，窗口与无头共用可比的字段。
- GPU 时间：先给 Metal/Vulkan 外部捕获的可复现配方；再评估平台 hooks（Metal GPU
  start/end、Vulkan timestamp queries）或显式 submit→fence 诊断。SDL_GPU 3.4.8 当前无
  timestamp API，不能在文档里把 CPU 提交时间写成 GPU 用时。
- 补齐 Tracy zone（fill、plain copy、供给上传、管线构建、整帧 present 等）并让文档中的
  zone 清单与代码一致；以同场景帧哈希不变验证插装无副作用；保持 Tracy 选开。

**验收**：同场景重复运行统计可复现（计数在确定性范围；时间有分布与背景限制）；插装默认零
开销/选开可测；新增字段有解析/缺省单测；旧 `[gpu-stats]` 解析与测试保持通过；性能报告命令
能在仓库内重跑，原始 trace 留 `out/`，汇总数据按模板入库。

### P2 — 算子语义单一真源、覆盖与拒绝收口（2026-12-23 开始落地）

**目标**：让 62 个方法名、shader/op code、支持的几何/格式、拒绝类别、测试/场景证据由一份
可检查登记表连接，而不是靠人手同步多处字符串。

- 引入算子登记表/描述符：名字、族、参数 profile/transform、支持的入口/形状、GPU handler/
  `BlendOpCode`、拒绝类别、CPU oracle/测试标签、scene 覆盖。先用于统计/文档/测试校验，再
  逐步替换 `IsSupportedName`/`LookupDstBlend`/族分类等重复映射，避免一次性重写派发。
- 用登记表生成或断言：62 个 schema 名、41 个 blend op code 的 shader case、`scene_matrix`
  的 62 名全集（无 live scene 的要显式标 `unit-only` 理由）；shader 采样器/uniform 槽位用
  反射或构建期检查替代纯手写注释。
- 补覆盖：9 个无 live scene 的方法按产品价值补夹具或正式标为单测覆盖；`AlphaBlend_SD` 决定
  是否保留/补场景；为每族加至少一组跨格式/边界（RGBA/R8、alpha 0/1/254/255、裁剪、flip、
  缩放、别名、纹理数/参数缺失）的差分/属性测试；给设备失败注入方式并验证拒绝而非崩溃。
- 修边界：warp `dst==src` 守卫或快照；`TryGpuFilter` 源零尺寸分类；`TryGpuSdBlend` 非 SD
  两纹理 guard；stencil+批处理、Reset 有 live 纹理、线程/设备创建失败等缝隙测试；调查
  `notHybrid Copy` 瞬态拒绝。
- 明确失败策略：继续默认抛错还是改为可被脚本捕获的明确错误；无论哪种，未分类/未知拒绝不得
  静默；`KRKR2_GPU_TEXT_FAST`/`KRKR2_GPU_MOTION_STENCIL` 给出修复或删除决定。

**验收**：登记表与 schema/shader/scene/测试一致（`--check`/单测在 CI 可跑）；62 个名字每个
至少有正向与至少一个拒绝/边界证据；9 个无 live scene 不再是无解释空白；`scene_matrix` 覆盖
扩展有记录；全部既有 189 个左右 `sdlgpu` 用例、golden、运行时集成与标准场景像素结果不退步；
没有未分类拒绝可进入正式 GPU 路径。

### P3 — CPU 边界登记与死代码/依赖清理

**目标**：把“CPU 只做供给/显式读回/插件语义”从口号变成可检查清单，并删除会误导后续工作的
死代码和依赖。

- 建立脚本可达 CPU 像素路径清单与验收：`layerExDraw`、`extrans`/`extNagano`、`layerExImage`、
  `shrinkCopy`、`layerExBTOA`、`LayerExAreaAverage`、`LayerExRaster`、`Layer.light` 同名优先级、
  `Copy9Patch` 边缘读取、motionplayer 兜底；每项写输入/加载前置、当前搬运代价（整层回读/
  重传计数）、是否属于支持的兼容语义、需要补的像素/性能夹具。至少为 `GdiPlus` 字符串/路径、
  wave、imagewipe、带/不带 `layerExImage` 的 `Layer.light` 建固定夹具。
- 解决明确问题：`Layer.light` 的加载顺序语义（在 TJS 方法层决定优先级/转调并加夹具）；
  `Copy9Patch` 改矩形读取或缓存边缘 alpha；`layerExDraw` 改用矩形 staging/有界 CPU 权威，
  避免每次 `reset()` 整层回读重传；自定义转场要么给扫描线 staging/GPU 路径，要么在文档与
  日志中明确标为 CPU 合成边界。
- 清理：删除 `LayerBitmapIntf.cpp` 的旧 `#if 0` CPU 循环块、`RenderManager.cpp` 旧位图块/空
  include/死宏（保留 git 历史）；核实后移除 `core_visual` 不再需要的 FFmpeg swscale/xxHash/lz4
  依赖和 `TextureStorage`/`--software-*` 空转分支（先确认无传递消费者）；把只服务测试的
  `tvpgl`/`ResampleImage`/`blend` 部分与仍有生产调用者的部分拆开，不破坏 extrans/TLG/字体。
- 更新 `docs/subsystems/imageops.md` 为“GPU 系数/矩阵来源 + 测试 oracle + 独立 CPU 库”的现状；
  同步 `render-presentation.md` 的 CPU 保留清单、`plugin-parity.md` 的行号/定位和旧注释。

**验收**：CPU 边界清单每项有测试或明确“不验证/仅兼容”标注，数量/搬运计数能作为优化前后
基线；`Copy9Patch` 的回归断言只回读边缘矩形（或给出缓存等价证据）；删代码/依赖后目标平台
构建闭包与全部黄金/像素测试一致；没有脚本可达的 CPU 合成处于“文档未提及且无测试”状态。

### P4 — 后端结构、统一帧编码与资源生命周期

**目标**：在不改变像素与 API 行为的前提下，把大文件/手写表/分散提交收口为可维护、可测量、
有界的后端。

- **结构拆分**：先给后端独立目标（如 `core_sdlgpu`，仅依赖 render/imageops 与必要的底层），
  把 `SdlGpu.cpp` 拆成设备/纹理与传输/各算子族/呈现，把 `GpuRenderManager` 拆成 schema/参数、
  派发/probe/诊断适配；`Device` 只保留资源与命令核心，测试专用入口移到诊断头。拆分为增量
  小步，每步跑同一套像素/黄金/单测。
- **统一帧编码**：所有热路径算子（含 Resample、Warp、ColorMap、Filter、BoxBlur、Patch9、
  Gaussian、MaskAlpha）优先进入 `DrawBatchScope` 的一支命令缓冲，按依赖合并兼容 pass；
  建立临时资源与管线引用的 retire/依赖跟踪，明确批内释放策略并加 stencil+blend+upload+
  readback 同批测试；避免每算子独立 acquire/submit。
- **资源与生命周期**：为纹理/临时池/权重/网格/暂存建立预算与峰值统计（接 P1 遥测），
  不合理增长时淘汰/回收；验证并固化 `Reset` 与 live handle、`notHybrid`、创建失败重试、
  加载线程与主线程的契约；必要时加资源注册表/线程枚举或显式拒绝，而不是依赖注释。
- **性能收口**：以 P1 数据决定优先级；当前已知候选包括减少目标快照/整帧回读、跨调用命令
  缓冲、改善快照/副本复用与管线首次构建、减少 CPU 镜像/CPU 插件整层搬运。所有改动用干净
  基线、同机交错 A/B、像素一致与内存峰值报告；不预设未经测量的收益百分比。

**验收**：单测/黄金/运行时/标准场景像素全部一致；热路径每帧命令缓冲数量与 pass 复用有可
比较的基线；同场景长跑 VRAM/RSS 有界（含回收），资源和 fence 测试无早释放/悬垂；线程与
Reset 契约有测试或明确报错；干净 A/B 证明墙钟/CPU/内存中至少目标指标改善且无回退。

### 顺序、依赖与完成定义

```text
P0 平台/基线/工具真值 ──► P1 观测与性能数据 ──► P2 算子登记/覆盖/拒绝 ──► P4 结构/帧编码/生命周期
                                      └────────► P3 CPU 边界/死代码/依赖 ──────┘
```

- P0 不完成，P1/P4 的“改善”没有可比基线；P1 的逐算子/传输/内存字段是 P2 覆盖优先级和 P4
  性能取舍的输入。
- P2 的登记表/gap 测试先于后端大拆分，保证拆分不用重新解释行为；P3 的死代码清理可在 P2
  测试基础上做，不阻塞 P4，但 P4 拆分前先清掉大块 `#if 0` 能显著降低阅读负担。
- 每个阶段结束更新本页、`render-presentation.md` 对应小节、`docs/README.md`/`building.md`
  和 `.agents/README.md` 的活动状态；路线提案按实际完成情况迁移到 `implemented/` 或归档，
  不留下不准确的“当前”计数。
- 若某平台硬件/真机始终不可得，验收结论写成“代码存在但未验证”，不拿 lavapipe/CI 自建
  结果替代真实驱动；若性能收益不稳定，保留数据与结论“不实施”，不用改变默认行为掩盖。

## 8. 明确不做/暂不做

- 不恢复软件渲染管理器、CPU 合成回退、`--renderer`、`Renderer::Software`、CPU 权威开关或
  同帧回读批；不把 `IsSoftware()` 翻成 false 来绕过现有能力查询（它当前是纯查询语义）。
- 不新增 Vulkan/Metal/D3D12 原生后端抽象，不为了“多后端”重写 `iTVPRenderManager`；SDL_GPU
  下的 Metal/Vulkan 差异用平台矩阵和明确的拒绝处理。
- 不迁移 `ImageOps` 整像素 API、脚本 `Bitmap`/`Layer` CPU 语义或所有插件像素路径到 GPU；只对
  有产品理由的 CPU 合成边界做登记、staging 或迁移。
- 不把 motionplayer 求值/物理/树结构优化并入渲染后端路线；其计划按独立 note 推进。
- 不在没有当前树干净基线与跨平台证据时承诺帧率、RSS 或“四平台完成”。
- 不把试验开关（`KRKR2_GPU_TEXT_FAST`、`KRKR2_GPU_MOTION_STENCIL`）默认打开来“顺便验证”。

## 9. 本轮同步的文档

### 2026-12-23 P0 工具与 Windows 证据同步

- `gpu_authority_probe.py`：三档按产品默认显式钉 `KRKR2_GPU_RESIZE_COPY=1`，已作废的
  `KRKR2_GPU_COPY`/`AUTHORITY`/`DROP_CPU` 从环境移除；`hardware-copy1*` 标为历史别名。
- `window_parity.py` 清理 software/hardware 旧文案；`run_game.py` 新增 `--hash-set`（同时
  透传给 `--diff` 右侧引擎）；`.github/workflows/tests.yml` 删除已忽略的 `KRKR2_GPU_COPY=1`，
  Linux 与 `windows-gpu` 作业加入 `scene_matrix.py --check`，Windows 两个 Release 作业启用
  `KRKR2_ENABLE_HEADLESS_SMOKE=ON`。
- tslm Windows 黄金按当前 GPU-only 构建重采（opening `eca6239c…`、dialog `dbc8d74d…`）；
  nekopara-vol0 `opening-room` 重采为 `6958fd36…`；MotionPlayer 真实游戏双轨（窗口 900 /
  无头 1740）通过；Debug 转场 provider 测试退出期双重 Release 已修；证据与差异统计见
  [2026-12-23 Windows P0 报告](../../.agents/reports/2026-12-23-windows-gpu-p0.json)，
  平台证据表同步更新于 [纹理呈现 §阶段与平台证据](render-presentation.md#阶段与平台证据)。

- 新增本页并加入 [开发文档索引](../README.md)；[当前架构](../architecture.md) 增加本页入口。
- 修正 [纹理呈现](render-presentation.md) 的 2026-12-19 说明：旧“当前实测基线/当前验证”标注为
  2026-12-15 构建的历史门限；回退类别表标注 `transSwitch`/`transVariant` 已无发射点；修正旧
  `kKinds` 缺口、golden 数量、行数与“GPU 文字路径仍是后续任务”的过期表述。
- 更新 [ImageOps](imageops.md) 消费者表和“可选 OpenCV 参考构建”现状（该参考构建已删除）；
  更新 [构建与验证](../guides/building.md) 的 Tracy zone 清单与 Android/探针措辞；
  修正顶层英文 README 与 CONTRIBUTING 的软件呈现/软件渲染器旧句。
- 新增路线提案记录，并在 `.agents/README.md` 的活动清单登记；本页不承载逐项测量原始数据。

### 2026-12-23 P1 统一观测落地

- 逐帧通道：`KRKR2_RENDER_METRICS=1` 在无头与 SDL3 宿主输出 `[render-metrics-run]` 运行头
  （schema、宿主与 BuildInfo）和 `[render-metrics]` JSONL（`schema=render-metrics/1`）。在既有
  GPU/批处理/提交/fence/传输/图层计数基础上新增：
  `ops`（fill/copy/alphablend/sd/filter/colormap/ps/warp/unknown 的入口调用数与 CPU 耗时）、
  `timing`（快照/管线构建/上传/回读 CPU 耗时与管线构建次数）、
  `present`（attempts/presented/dropped、acquire、帧间隔均值/最大值；无头为 0）、
  `memory`（纹理/CPU 镜像/字形图集/网格缓存当前与峰值字节）。
- `[gpu-stats] summary` 末尾追加 `opCalls=`/`opUs=`/`uploadUs=`/`readbackUs=`/`pipelineBuildUs=`/
  `textureKB=`/`texturePeakKB=`/`cpuMirrorKB=`/`cpuMirrorPeakKB=`/`glyphAtlasKB=`/`glyphAtlasPeakKB=`；
  既有字段与顺序不变。快照次数/字节改为无条件累加（耗时仍受计时开关控制）；新增计时仅在
  `KRKR2_GPU_STATS` 或 `KRKR2_RENDER_METRICS` 打开时读取时钟。
- 新增 `tools/trace/render_metrics.py`（`summarize` 保存 warmup 排除后的 mean/min/max/p50/p95
  基线 JSON；`compare` 输出共同指标相对变化表）与 Python 单测；窗口 `KRKR2_FRAME_STATS=1`
  输出 `[frame-rates]` 采样行。Tracy 补 `render.gpu.fill`、`render.gpu.pipeline`、
  `render.gpu.supply_upload`（47 个调用点/34 个名称，文档清单同步）。
- 2026-12-23 收尾：`memory` 与 `[gpu-stats]` 追加 `raw_texture_*`/`rawTextureKB`（常驻原始
  SDL 暂存/权重纹理，作为 `texture_*` 的子集）与 `rss_*`/`rssKB`（进程驻留内存，宿主每帧在
  观测开启时采样；Windows 用 `GetProcessMemoryInfo`，Linux/Android 读 `/proc/self/statm`，
  macOS 用 `task_info`）。新增字段在 sdlgpu 单测与 `test_render_metrics` 有解析/断言；外部
  GPU 捕获（Vulkan RenderDoc / Metal Xcode Frame Capture）配方写入
  [游戏与交互测试](../../guides/game-testing.md)。无头 `KRKR2_RENDER_METRICS=1` 实测已出现
  `raw_texture_bytes`/`rss_bytes`，Release `nekopara-vol0` 840 帧基线汇总见
  [2026-12-23 render metrics P1 Release 基线](../../../reports/2026-12-23-render-metrics-p1-baseline-release.json)
  （dirty 树，warmup 60；不是干净提交基线）。
- 仍存在：`present.dropped` 为尝试减成功数（含换链失败，不等于掉帧策略计数）；提交→fence
  只给 CPU 墙钟，无 GPU 硬件时间；一次性临时原始纹理（自检/探针/Patch9 临时表）与 SDL 内部
  缓冲不计入内存项；其他平台实测与干净提交基线待补（Release/Debug 的 `opening-room` 重建后
  同为 `6958fd36…`，此前 Release 的 `1f712a53…` 未能复现，不再作为构建差异依据）。

### 2026-12-23 P2 登记表与场景矩阵全集（首段）

- 新增 `cpp/core/visual/backend/sdlgpu/GpuOperatorRegistry.h/.cpp` 作为 62 个渲染方法名的唯一
  登记表：每行含族、参数 `GpuParamProfile`/`GpuParamTransform`、`gpuSupported`、
  `hasDstBlend`/`DstBlendOp`。`SdlGpuRenderManager.cpp` 的 `kGpuMethodSchema`、`LookupDstBlend`、
  `IsSupportedName` 和两份重复族分类改为调用登记表；`SdlGpu.cpp` 的 41 项 `BlendOpCode` 映射
  移入登记表（`GpuDstBlendOpCode`）：59 个可接管名字、33 个 DstBlend 名、35 个需要
  color/alpha_threshold 参数的名字、41 个 OP 编码，均由单测断言。
- `tools/trace/scene_matrix.json` 补齐 11 个此前未入矩阵的 schema 名（`FillARGB`/`FillColor`、
  `RemoveConstOpacity`、`AdjustGamma*`、`PerspectiveAlphaBlend_a`、`AlphaToAdditiveAlpha`/
  `AdditiveAlphaToAlpha`、`DoGrayScale`、`BoxBlur*`），共 62 名；均为 `dispatch:false` 并写明
  直接调用者与未覆盖原因。仍有 20 名无 live scene（6 blank、3 blocked、11 直接调用）。
  `scene_matrix.py --check` 同时解析 `GpuOperatorRegistry.cpp` 并断言矩阵与登记表 62 名一致。
- 新增 `tests/unit/core/visual/backend/sdlgpu/operator_registry_test.cpp`（3 用例、856 断言）
  与矩阵解析单测；`sdlgpu_tests` 全量 202 用例、17751 断言通过，`scene_matrix.py --check`
  通过；Debug 全量 CTest 587/587（282.44s），Release `krkr2` 重建通过。另补 warp `dst==src`
  别名守卫（`FallbackKind::Alias`），断言拒绝且目标像素不变。
- 仍待 P2 后续：20 个无 live scene 的夹具或正式 `unit-only` 理由；每名至少正向+拒绝/边界
  证据；`TryGpuFilter` 源零尺寸与 `TryGpuSdBlend` 非 SD 两纹理明细；stencil+批/Reset/设备失败
  注入；`notHybrid Copy` 调查；`KRKR2_GPU_TEXT_FAST`/`KRKR2_GPU_MOTION_STENCIL`/`AlphaBlend_SD`
  去留；shader 采样器/uniform 反射或构建期校验。

## 10. 参考与入口

- 当前实现与详细口径：[纹理呈现](render-presentation.md)、[ImageOps](imageops.md)、
  [当前架构](../architecture.md)、[构建与验证](../guides/building.md)、
  [游戏与交互测试](../guides/game-testing.md)。
- 锁定决定：[GPU 唯一渲染后端：决定与落地结果](../../.agents/notes/implemented/architecture/2026-12-14-gpu-only-renderer-decision.md)。
- 正在推进的相邻工作：[字形图集方案](../../.agents/notes/proposed/architecture/2026-12-08-glyph-atlas-gpu.md)、
  [MotionPlayer 扁平化求值与变化跳过](../../.agents/notes/proposed/architecture/2026-12-19-motionplayer-flat-evaluation.md)。
- 性能/测量记录（历史或 dirty-tree 专项，引用前先看限制）：
  [draw batch](../../.agents/notes/implemented/performance/2026-12-17-gpu-draw-batch.md)、
  [render pass](../../.agents/notes/implemented/performance/2026-12-17-gpu-render-pass.md)、
  [direct transfer](../../.agents/notes/implemented/performance/2026-12-17-gpu-direct-transfer.md)、
  [resource lifecycle](../../.agents/notes/implemented/performance/2026-12-17-gpu-resource-lifecycle.md)、
  [nekopara 运行期调查](../../.agents/notes/implemented/performance/2026-12-17-nekopara-vol0-profiling-optimization.md)。
- 探针说明：[tools/trace/README.md](../../tools/trace/README.md)。
- 本路线提案：[渲染后端架构路线提案](../../.agents/notes/proposed/architecture/2026-12-19-render-backend-roadmap.md)。
