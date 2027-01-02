# 纹理呈现与宿主截图边界

> 2026-12-15 状态：当前构建 Windows/Linux/macOS/Android SDL3；渲染后端只剩 SDL_GPU（`hardware`）。
> Cocos 宿主及其专属测试属历史记录；当前运行入口见[桌面运行时](native-runtime.md)。
>
> 2026-12-19 核对：架构分层、CPU/GPU 算子清单、插装现状与演进路线见
> [渲染后端架构与演进路线](render-backend-architecture.md)。本页的“2026-12-15 当前实测基线”“当前验证”
> 均指 2026-12-15 迁移收尾构建（`5b5b8e11…`），不是 HEAD 或 2026-12-17 优化后的全量基线；
> 2026-12-17 的专项测量见 `.agents/notes/implemented/performance/` 与 `.agents/reports/2026-12-17-*.json`。

## 架构决定：GPU 唯一渲染后端

2026-12-14 用户确认、2026-12-15 迁移完成（最终树 t29 PASS 7/7、t31 review pass；完整门限复验见
[当前实测基线](#2026-12-15-当前实测基线默认配置macos-arm64)）：

- **渲染后端只有 GPU**：`cpp/core/visual/backend/sdlgpu/SdlGpuRenderManager.cpp` 只注册 `hardware`；
  `settings::Renderer` 与 `--renderer` 已删除（传 `--renderer=...` 按未知参数退出 2）；
  `tTVPSoftwareRenderManager`、`TVPGetSoftwareRenderManager`、`TVPIsSoftwareRenderManager`、
  `IsSoftwareBackend` 与 `SoftwarePassthrough` 已删除。`cpp/core/visual/render/RenderManager.cpp`
  保留纹理/渲染管理器基类、方法缓存与注册表；旧软件实现主体已删除，仍有 `#if 0` 与待清理 include
  （见[渲染后端架构与演进路线](render-backend-architecture.md)）。
- **CPU 只做命令提交与资源供给**：解码/字体光栅化输出、上传数据、渲染方法与参数（`GpuMethodPrototype`
  自持）、目标/源与矩形、位图存储（`tTVPBitmap`/`CpuTexture2D`）；混合、重采样、滤镜等算子运算
  在 GPU 管线完成。CPU 不执行合成，未接管算子显式拒绝（见[回退类别](#回退类别gpu-fallback)）。
- **GPU 是唯一像素权威**：RGBA/Gray 图层与位图纹理是 `HybridTexture`（GPU 副本 + 按需物化的 CPU
  镜像）；GPU 落笔后**所有尺寸**的 CPU 镜像默认释放（不再有 1MB 阈值），CPU 读时按需下载/按矩形
  重建。读像素只由显式消费触发：`getPixel`/`mainImageBuffer*` 等脚本 API、截图/帧哈希、
  存档缩略图、插件 CPU 算法边界与直写扫描线的物化；`copy9Patch` 的九区绘制已在 GPU 上完成，
  但标记解析仍用 CPU 读源位图边缘，当前经 `GetScanLine(0)`/`GetScanLine(h-1)` 会触发 CPU 镜像
  物化（不保证只搬两条边），详见[渲染后端架构与演进路线](render-backend-architecture.md)。
- **传输归因**：`TransferSource`（`Engine`/`DataSupply`/`GlyphAtlas`/`TextCompose`/`CpuPixelAccess`/
  `FrameCapture`/`Present`）随批量上传与回读记录到 `[gpu-stats]` 的 `uploadSources=`/
  `readbackSources=`，供给上传默认为 `DataSupply`，外层显式归因不会被内层默认值覆盖。
- **引擎 CPU 算子继续 GPU 化**：`Copy9Patch`（`gpu_patch9.frag`，逐位复刻横向
  `TVPInterpStretchCopy` 与纵向 `BilinearWeight` 重采样）、`UDFlip`/`LRFlip`（自拷贝翻转先拍 GPU
  快照）、`Layer.light`（内置实现：CPU 按原 double 公式生成 256 项表，GPU 查表保留 alpha；
  但 `layerExImage` 的同名注册可把它覆盖成 CPU 公式，见架构路线 §2.3）、
  `Layer.gaussianBlur`（`gpu_gauss.frag` 可分离两趟，权重 CPU 生成）；未实现的旧半成品 CPU 支路
  不再保留。
- **插件与 motionplayer staging（部分路径）**：插件/motionplayer 在已知矩形上的 CPU 读写可走
  `tTVPMainImageWriteScope`（`BeginMainImagePixelBufferWrite`/`EndMainImagePixelBufferWrite`）与
  `GetMainImagePixelBufferRect` 等矩形级 staging 接口（按矩形物化、按矩形标脏）；纯覆写路径
  （解码帧、PSB 载入、motionplayer 捕获/调试方块、AlphaMovie、shrinkCopy 目标等）用
  `materialize=false` 跳过旧内容回读。`layerExMovie` 不再为只读几何信息整层回读，
  `D3DAdaptor::captureCanvas` 走 GPU→GPU 拷贝；`layerExDraw` 的 blend2d 仍需要 CPU 面，作为显式
  边界。并非所有插件都已矩形 staging：`layerExDraw`（整层写基址）、`extrans`/`extNagano`
  （逐行扫描线 CPU 转场）与 `Copy9Patch` 边缘解析仍会整层/扫描线物化，清单与路线见
  [渲染后端架构与演进路线](render-backend-architecture.md)。
- **文字/字形上传收敛**：Gray 与 RGBA（`FullColored`）字形各有一份页式图集，按
  `tTVPCharacterData::Identity` 缓存，重复字形不再逐帧上传；页重打包走 staging 缓冲 + 分块
  `Update`（归因 `GlyphAtlas`），不整页回读/重传。
- **GPU 不可用即失败**：两个宿主在启动期调用 `krkr::render::RequireGpuBackend()`
  （`cpp/core/host/app/RenderHost.cpp`）；设备/着色器不可用打印错误并以退出码 1 结束，不回落 CPU
  合成。`KRKR2_GPU_FORCE_UNAVAILABLE=1` 是走同一条错误路径的模拟入口。
- **落地记录**见 [GPU 唯一渲染后端：决定与落地结果](../../.agents/notes/implemented/architecture/2026-12-14-gpu-only-renderer-decision.md)，
  过程与审计记录见[同名过程记录](../../.agents/notes/implemented/architecture/2026-12-14-gpu-only-renderer-decision.log.md)；
  迁移前盘点在 [archived](../../.agents/notes/archived/architecture/2026-12-14-sdlgpu-primary-backend-inventory.md)。
  本页写当前实现与操作口径；历史测量单独标注。

## 画面描述与所有权

`visual/render/RenderManager.h` 的 `iTVPTexture2D::GetPresentationFrame()` 返回
`visual/render/TexturePresentation.h` 中不依赖 Cocos/TJS 的画面描述（`TextureFrame` 只有 `RGBAFrame` 与
`SdlGpuFrame` 两种）：

- `RGBAFrame` 借用 RGBA 字节、物理宽高与带符号行距；可提供行读取回调，供半高去重行直接上传。
  数据只在同步上传期间有效，不允许保留行指针。连续布局整块上传，非连续布局逐行上传。
- `SdlGpuFrame` 借用 `SDL_GPUTexture*` 与创建它的 `SDL_GPUDevice*`，宽高为物理尺寸，宿主不得释放
  该纹理。SDL_GPU 的纹理属于创建它的设备，所以真正的零拷贝要求源纹理与宿主命令缓冲同设备；
  全进程只有一台 `SDL_GPUDevice`，见[共享设备与多窗口](#共享设备与多窗口)。
- `CpuTexture2D`（`cpp/core/visual/backend/sdlgpu/CpuTexture2D.h`，header-only）是 GPU 管理器自持的 CPU
  镜像纹理（RGBA/Gray、静态像素引用 vs 自持位图、写时复制/裁剪、`DropCpuPixels`/`AllocCpuPixels`）；
  它不实现渲染管理器、不注册为后端。`CreateTexture2D` 把 RGBA/Gray 的 `CpuTexture2D` 用
  `HybridTexture` 包装（GPU 可用时），失去设备时退回纯 CPU 纹理。
- 描述中的宽高是物理存储范围；可见裁剪与缩放仍由
  `GetWidth/GetHeight/GetInternalWidth/GetInternalHeight/GetScale` 和窗口呈现处理。宿主每次交帧
  重新核对逻辑裁剪和缩放，不能以包装纹理地址未变为由跳过。本接口延续 RGBA 呈现，不新增 Gray/RGB
  呈现或颜色空间转换。

这些操作继续在主线程上执行；这里没有新增跨线程上传队列。

## 窗口更新区域

脚本缩小主层时，`LayerIntf.cpp` 的 `InternalSetSize` 会使新旧边界失效。
`LayerManager.cpp` 在 `onPaint` 后的最外层窗口合成按主层尺寸收缩 `DrawBuffer`，
避免把旧画幅的右侧或底部像素一起送入新视口。扩容为奇数宽度保留的对齐列仍然允许存在。
只调整 SDL 窗口、系统栏或安全区时不改变主层尺寸。

一次窗口更新可能包含许多相邻的矩形。[LayerManager.cpp](../../cpp/core/visual/layer/LayerManager.cpp)
在 `NotifyUpdateRegionFixed` 中检查最终更新区域。没有图层处于转场时，
[WindowUpdateRegion.h](../../cpp/core/visual/layer/WindowUpdateRegion.h) 沿矩形的左右边界划分竖条，
在条内连接纵向相邻的区间，再向右合并上下边相同的区间。仅在矩形数减少时使用结果。
这样可以减少 `InternalComplete2` 重复遍历图层和提交混合命令的次数，保持覆盖的像素集合与孔洞，
每个像素仍只属于一个更新矩形。缓存重算区域和图层混合顺序不变。

空区域、单个矩形和超过 512 个矩形的区域保留原分块。转场期间也保留原分块，
以免改变转场处理器收到的矩形和调用顺序。开启 `KRKR2_RENDER_METRICS=1` 后，
`layers.completed_regions` 和 `layers.completed_area` 记录需要写回窗口的矩形数和总面积。

### 密集更新区的窗口合成

若竖条合并后仍有 6 至 64 个矩形，且覆盖包围盒至少 75% 的面积，
`TryDrawDenseWindow` 可在窗口管理器保留的同尺寸临时纹理中对包围盒执行一次 `Draw`。
合成前按四通道复制窗口原值，整面复制分为两段，避免 `CopyRect` 直接共享纹理。
绘制时沿用窗口的 `HoldAlpha` 和原始父子混合顺序。完成后只将原更新矩形的四通道写回窗口，
间隙内的计算结果丢弃。这样减少图层树遍历、混合和目标快照，代价是每个命中的窗口
保留一张临时纹理，增加两次区域搬运并绘制少量间隙。可用 `KRKR2_WINDOW_DENSE=0` 关闭。

此路径限 GPU 合成、关闭扫描线拆分、原点处全不透明的主层和单层窗口完成调用。
存在图层缓存、转场、其他图层正在完成绘制或包围盒越界时仍分块处理。
观察工作量用 `layers.draws`、`ops.alphablend.calls` 和 `gpu.snapshots`，
其中 `layers.draw_area` 包括临时目标上实际遍历的间隙。逐像素检查见
[窗口合成测试](../../tests/unit/core/semantics/pixel_authority_test.cpp)。

## 渲染命令快照

当前快照在 GPU 所属线程内同步消费。它固定两类绘制参数，未覆盖完整帧的所有算子。

- `cpp/core/host/sdl3/SdlHost.cpp` 的 `RecordPresent` 在开始呈现通道前确定主画面、视频、
  虚拟光标、FPS 的顺序。离屏截图只复用其中的视频和光标叠加。`PresentSnapshot.h` 按值存储
  目标格式、纹理句柄、目标矩形、裁剪、采样和混合方式，前四条使用内联存储。回放不访问窗口或图层。
- `cpp/core/visual/backend/sdlgpu/SdlGpu.cpp` 的矩形混合按值捕获源范围、翻转、混合参数、
  模板引用和采样绑定。实例化路径先把源区域复制到图集，结束复制通道后用 `BlendCommands`
  固定整批参数，再由 `ReplayBlend` 编码。

快照借用 GPU 句柄，不持有脚本对象。纹理内容、设备的模板附件、管线和图集仍依赖原有的提交顺序
和资源寿命。不能跨帧缓存或直接交给其他线程。计时见[逐帧统计](../guides/game-testing.md#gpu-命令与传输)。

## 渲染器注册与启动

- 唯一后端工厂是 `hardware`：`cpp/core/visual/backend/sdlgpu/SdlGpuRenderManager.cpp` 的
  `RegisterRenderManager()` 调用 `TVPRegisterRenderManager("hardware", Create)`；
  `cpp/core/host/app/RenderHost.cpp` 在窗口/脚本引擎启动前注册并固定返回 `"hardware"`。
- `TVPGetRenderManager()`（`cpp/core/visual/render/RenderManager.cpp`）不再按名字选后端，只走
  `krkr::render::RendererName()`；名字注册表 API 保留给测试/内部使用。
- `RendererName()` 在 `!Supported()`（无着色器二进制/平台）、`KRKR2_GPU_FORCE_UNAVAILABLE=1`、
  或视频已初始化但 `AcquireSharedDevice()` 失败时打印
  `renderer=hardware: GPU device is not available: … refusing to fall back to CPU composition.`
  并抛 `std::runtime_error`；`RequireGpuBackend()` 由 `HeadlessHost.cpp` 与 `SdlHost.cpp` 的启动
  路径调用，退出码 1。桌面入口另有 `renderer-error-runtime`（`KRKR2_ENABLE_SCRIPT_SMOKE=ON`）验证
  `--renderer=...` 在创建窗口前按未知参数退出 2。
- `IsSoftware()` 保留为纯语义查询（"CPU 读是否同步且权威"），唯一 GPU 管理器恒返回 true；
  `IsGpuComposited()` 恒返回 true；`CanAccessLayerPixels()` 恒返回 true（CPU 镜像按需物化）。
  `IsSoftwareBackend()` 已从接口删除。
- 颜色/格式能力：RGBA 与 Gray（8bpp 覆盖率）都走 GPU 管理器；Gray 目标支持 R8 管线：
  `FillARGB`/`FillColor` 写覆盖率，`FillMask` 把覆盖率写成 opacity，`ConstColorAlphaBlend*`
  按 alpha 语义改覆盖率（`_c` 保持、`_d` 向 255 混合、`_a` 饱和加算）。彩色字形
  （`numcolor>256`，RGBA 源）按 DrawFace 走 `AlphaBlend_d`/`AlphaBlend_a`/`AlphaBlend`。

## SDL_GPU 呈现（Windows/Linux/macOS/Android 统一）

所有平台固定走 SDL_GPU swapchain（`cpp/core/host/sdl3/SdlHost.cpp` 在窗口创建时调用
`AcquireSharedDevice()` + `SDL_ClaimWindowForGPUDevice()`）；没有窗口 `SDL_Renderer` 呈现路径，
也没有平台选择开关。引擎合成仍由启动期 `RequireGpuBackend()` 强制 GPU-only：

- **macOS（Cocoa 视频驱动）**：SDL_GPU `metal` swapchain，着色器为构建期生成的 MSL。
- **Android（android 视频驱动）**：SDL_GPU Vulkan swapchain，窗口带 `SDL_WINDOW_VULKAN`；
  只生成 SPIR-V，不依赖 `spirv-cross`。
- **Windows/Linux**：SDL_GPU Vulkan swapchain（SPIR-V；Windows 不启用 D3D12）。**GPU-only 当前树
  尚未在 Windows/Linux 硬件重新验证**（已有 Windows 证据是 2026-12-13 迁移期历史，Linux 只有
  lavapipe 设备级正确性）；代码已统一，但不得据此写成平台验收通过。
- **SDL_GPU 呈现初始化失败 = 硬失败**：`AcquireSharedDevice()` 或 `SDL_ClaimWindowForGPUDevice()`
  失败（含诊断注入 `KRKR2_GPU_PRESENT_FORCE_FAIL=1`）→ 日志 `sdlgpu present unavailable: …`、
  stderr `GPU presentation unavailable: …`，并直接 `std::exit(1)`；没有回退路径（窗口在启动脚本里
  创建，抛异常会被脚本管理器捕获并继续，所以必须直接以非零码退出）。

| 情况 | 呈现路径 |
|---|---|
| macOS | SDL_GPU Metal swapchain（唯一） |
| Android | SDL_GPU Vulkan swapchain（唯一） |
| Windows/Linux | SDL_GPU Vulkan swapchain（唯一；当前树未重新验证） |
| SDL_GPU 呈现初始化失败 | error 日志 + stderr + exit 1（无回退） |

- 窗口呈现没有 `SDL_Renderer`，依赖它的能力由宿主自带实现：等比留边（`Device::PresentIntoPass`，
  缩放居中规则与 `SDL_LOGICAL_PRESENTATION_LETTERBOX` 一致；`PresentInto` 保留为带
  Begin/End pass 的兼容包装）、窗口↔图层坐标换算
  （`LayerPoint`/`WindowPoint` 自行换算；**输入映射用逻辑坐标 `SDL_GetWindowSize`**——SDL 鼠标/
  触摸事件是 points，Retina 2x 下与 `SDL_GetWindowSizeInPixels` 差一倍，混用会让点击偏移；
  纯函数与单测在 `cpp/core/host/sdl3/WindowMapping.h`、`window_mapping_test.cpp`）、视频叠加层
  与虚拟光标（视频帧先经 `SDL_ConvertPixelsAndColorspace` 按 BT.601 limited → sRGB 转 RGBA 再上传；
  光标预生成带透明边缘的小 RGBA 纹理按 alpha 叠加）。窗口主呈现只开一个 render pass：清屏、主画面、
  视频、虚拟光标与 FPS 叠加都在同一个 pass 内完成，结束时提交一次命令缓冲。主画面与视频叠加层
  用线性过滤缩放（对应原版默认开启的窗口缩放插值，窗口像素尺寸与图层尺寸不同时不再出现最近邻
  锯齿），虚拟光标与 FPS 叠加层保持最近邻。
- Android 的 `SDL_EVENT_WINDOW_SAFE_AREA_CHANGED` 触发重绘。宿主将 `SDL_GetWindowSafeArea`
  返回的逻辑矩形向内取整到本次取得的交换链像素，在其中等比居中。窗口截帧沿用相同规则。
  视频、虚拟光标与主画面共用整数视口；鼠标、触摸和输入法候选位置按已提交的视口反算回逻辑坐标。
  尺寸或安全区变化时可比对 `[SafeArea]` 日志里的窗口、交换链、安全区、视口与输入映射。
  [四角测试场景](../../tests/smoke/repros/README.md#android-安全区与画幅切换)包含手工验收步骤。
- `--show-fps`（presence-only 布尔开关，`settings.render.showFps` 默认关）的窗口叠加层：由
  离屏 RGBA32 surface 和 `SDL_CreateSoftwareRenderer` 画同一份
  调试字体，`SDL_FlushRenderer` 后用 copy pass 上传独立纹理，再在呈现 pass 中用现有 alpha 混合
  present 管线画一个位于窗口左上角（Android 为安全区左上角）的 2 倍尺寸（16×16 字体）
  最近邻 quad，不进入 letterbox 裁剪。数值约每
  0.5 秒按宿主单调时钟统计成功呈现率、引擎更新率与平均更新耗时
  （见 [桌面命令行](desktop-cli.md) 和 `cpp/core/host/sdl3/FrameRates.h`）。
  只有显示文字变化才重画并重传叠加层、触发窗口重绘；窗口截帧与引擎软件帧不包含该叠加层。
- 引擎交来的帧有两种：同一共享设备上的 `SdlGpuFrame` 时**不复制**——呈现前先对双驻留源纹理
  `EnsureGpu()` 把脏矩形 flush 上去，直接采样它的 `SDL_GPUTexture*`（`SdlHost::UpdateDrawBuffer`
  的 `SdlGpuFrame` 分支）；`RGBAFrame`、跨设备或尺寸不符的帧改取软件帧（打可见日志
  `[gpu] 回退 present：…`，只影响呈现像素，不是 CPU 合成），再经 `UploadSoftwareFrame` 上传到
  GPU 纹理并计入 `presentUploads`。所有平台的窗口都走同一套 GPU 呈现路径。
- 每帧提交用 `SDL_SubmitGPUCommandBufferAndAcquireFence` 取 fence 但不当场等待，帧首由
  `RetireGpuFrame()` 查询完成状态。默认等上一帧完成再更新。实验开关
  [双帧呈现](../guides/game-testing.md#双帧呈现)允许同设备 HybridTexture 依提交顺序复用，
  每个在途槽各持一个呈现引用，完成后按提交顺序释放，不改变引擎写时复制判断。
  窗口销毁按「排空在途 fence → 释放本窗口纹理 → `SDL_ReleaseWindowFromGPUDevice` 解绑窗口」顺序回收；
  设备本身归全进程所有，不在关窗时销毁。
- 自证与诊断：第一次拿到 swapchain 时记一行
  `sdlgpu present: swapchain format=<枚举> size=WxH`；窗口创建记
  `SDL3 video=…, presenter=sdlgpu(<driver>), device=<handle>`；`KRKR2_GPU_DEBUG=1` 打开 SDL_GPU
  验证层；`KRKR2_GPU_PRESENT_FORCE_FAIL=1` 是呈现失败的诊断注入（验证 error + stderr + exit 1）。
  窗口呈现对拍的判据、命令与视频叠加层例外见
  [游戏与交互测试](../guides/game-testing.md#窗口呈现对拍有头)。

所有布尔开关共用同一套取值语义（`cpp/core/common/EnvSwitch.h`，单测在
`tests/unit/core/visual/backend/sdlgpu/sdlgpu_test.cpp`）：

| 取值 | 含义 |
|---|---|
| 未设置、空串、纯空白 | 按该开关的默认值 |
| `0` / `false` / `off` / `no` | 关闭（大小写不敏感，允许首尾空白） |
| 其他任何非空值（含 `1`/`true`/`on`） | 开启 |

## 超分与视频补帧（默认关闭）

`settings::RenderSettings` 提供 `superResolution`（`off|fsr1|lanczos`）、
`srSharpness`、`frameInterpolation`（`off|blend|flow`）与 `fiTarget`，对应
`--sr-mode`、`--sr-sharpness`、`--fi-mode`、`--fi-target`（见[桌面命令行](desktop-cli.md)）。
默认全部关闭；关闭时 `SdlHost::PresentGpu` / `CaptureGpu` 不申请离屏目标、不添加 pass，
视频仍走原来的单纹理上传与叠加路径。

- **超分**：窗口内容区同时大于源纹理宽高时，在 `PresentGpu` 的主画面阶段前，
  用同一命令缓冲把 `gpuSourceTexture` 离屏放大到 letterbox 盒尺寸，再用结果纹理按 1:1
  绘制；视频、虚拟光标、FPS 叠加顺序不变。FSR1 采用 `gpu_sr_easu.frag`（12-tap
  边缘自适应放大）与可选的 `gpu_sr_rcas.frag`（`--sr-sharpness=0` 时跳过 RCAS），
  Lanczos 采用可分离两趟 `gpu_sr_lanczos.frag`（水平写到 scratch，再垂直写到输出）。
  等尺寸/缩小仍走原线性路径。实现为 `SdlGpu.cpp` 的 `Device::SuperResolution` 与
  `SdlHost.cpp` 的 `ApplySuperResolution`，需要两张 RGBA8 临时纹理。
- **视频补帧**：`VideoPresentation` 在 `FrameTiming` 中传入当前/下一帧 PTS、播放时钟与
  插值相位，只有 `VideoOverlay` 模式接入；`vomLayer`、`layerExMovie`、`AlphaMovie`
  不参与。宿主保留前后两帧 RGBA 纹理，`blend` 由 `gpu_fi_blend.frag` 按相位混合；
  `flow` 先用 `gpu_fi_flow_field.frag` 生成 16×16 块的运动场（RGBA8 编码，误差 ≤0.25px），
  再由 `gpu_fi_flow_warp.frag` 运动补偿混合。Metal 片元着色器由 `gen_shaders.py`
  保留声明的纹理和采样器槽位，前帧、后帧和运动场依次绑定到 0、1、2。
  `tests/smoke/repros/render_postprocess_repro.py` 同时检查补帧后变化和不变的颜色通道。
  硬切通过 8×8 亮度签名
  （`RenderPostProcess.h`）检测并回退当前帧。暂停/停止不推进相位，seek/循环丢弃旧历史帧，
  队列欠载时显示当前帧。`flow` 是轻量块匹配近似，不是 RIFE/深度学习光流。
  关闭补帧时，首帧时间戳为零也从首帧开始计时。窗口叠加视频读到文件末尾后，
  `VideoPlayer.cpp` 等待 `MoviePlayerOverlay` 消费已解码的图像和补帧预读帧，再发送结束事件。
  `VideoPlayerVideo.cpp` 收到 EOF 后不再因等待超时重复填入最后一帧。
- **截图与观测**：`CaptureGpu` 在只截主画面时也走同一条超分路径；带
  `KRKR2_CAPTURE_OVERLAY=1` 时叠加层使用同一补帧结果。`KRKR2_RENDER_METRICS=1` 的
  `present` 对象追加 `sr_passes`、`sr_cpu_us`、`sr_texture_bytes`、`fi_frames`、
  `fi_passes`、`fi_cpu_us`、`fi_texture_bytes`（CPU 提交耗时，不是 GPU 时间）。
- **性能与寿命**：启用超分会禁用双帧呈现重叠；有视频轨道时原本也不允许重叠。
  SR/补帧纹理随窗口/视频轨道的尺寸变化重建，重建前先等待在途呈现；窗口关闭或视频
  轨道销毁时释放。FSR1 代码源自 AMD FidelityFX FSR 1.0（MIT），见
  `licenses/FidelityFX-FSR.txt`。

## 开关与默认值

GPU-only 落地后只保留渲染/诊断相关的活开关；已删除或作废的旧开关见下表第二部分。

| 开关 | 默认 | 当前行为 |
|---|---|---|
| `KRKR2_GPU_PRESENT_FORCE_FAIL` | 关 | 诊断注入：强制 SDL_GPU 呈现初始化失败，验证 error + stderr + exit 1 路径 |
| `KRKR2_GPU_STATS` | 关 | 打印 `[gpu]`/`[gpu-stats]`/`[gpu-fallback]`/`[gpu-mirror]`/`[glyph-atlas]`/`[motion-stencil]` 等自证与汇总行；计数无条件累加，耗时类字段仅在计时开关下累加。汇总末尾追加每族 `opCalls=`/`opUs=`、传输/管线耗时、`textureKB`/`cpuMirrorKB`/`glyphAtlasKB` 及峰值、`rawTextureKB`（原始 SDL 暂存/权重纹理）与 `rssKB` 及峰值 |
| `KRKR2_WINDOW_FRAME_PACING` | 开 | 桌面前台同一窗口连续两轮有实时动画请求且成功提交新图层帧后（当前由 MotionPlayer 绘制请求），从 60 Hz 帧预算扣除本轮更新和呈现耗时，余量向上取整等待至多 16 毫秒。超时仍泵事件，不追帧。失焦、暂停、模态、虚拟时钟、控制模式和 Android 沿用各自原有节拍 |
| `KRKR2_FRAME_STATS` | 关 | 无头与窗口宿主输出 `[frame-stats]`/`[motion-stats]`；窗口另输出 `[frame-rates]` 采样行 |
| `KRKR2_RENDER_METRICS` | 关 | 输出 `[render-metrics-run]` 运行头与 `[render-metrics]` 逐帧 JSONL（算子族调用/耗时、传输/快照/管线耗时、present/丢帧/帧间隔/超分与补帧 pass 计数、纹理/原始纹理/CPU 镜像/图集/网格/RSS 当前/峰值），配合 `tools/trace/render_metrics.py` |
| `KRKR2_GPU_DEBUG` | 关 | SDL_GPU 验证层 |
| `KRKR2_GPU_FORCE_UNAVAILABLE` | 关 | 模拟 GPU 不可用，走与真实失败相同的错误路径（退出 1） |
| `KRKR2_GPU_TEXT_FAST` | 关 | 文字快速路径（RGB 双预乘）对照开关，见[文字快速路径与能力查询](#文字快速路径与能力查询) |
| `KRKR2_GLYPH_ATLAS` | **开**（`=0` 是逃生口） | 页式字形图集，见下 |
| `KRKR2_GLYPH_ATLAS_MB` | 4 | 图集预算；Gray/RGBA 页分别按实际页字节（R8 1B/px、RGBA 4B/px）计预算 |
| `KRKR2_GLYPH_SINGLE_TEXTURE` | 关 | 强制跳过图集页解析，用于单纹理回退对拍 |
| `KRKR2_GPU_WARP_ALPHA` | **开** | 非预乘 `AlphaBlend` 和 `AlphaBlend_d` 的任意几何两趟路径默认放开，后者同时更新目标透明度，供 Motion 透明画布使用；`=0` 仅作诊断退回（退回时记 `warpAlpha` 拒绝） |
| `KRKR2_GPU_RESIZE_COPY` | **开**（`=0` 仅作诊断） | `SetSize` 的 keepimage 写时复制在 GPU 上做重叠区 1:1 拷贝；默认等尺寸/改尺寸都走 GPU，`=0` 退回 CPU `CpuTexture2D` 行拷贝做对照 |
| `KRKR2_GPU_MESH` | **开**（`=0` 仅作诊断） | MotionPlayer 曲面/网格由 `gpu_motion_mesh.comp` 直接写入顶点缓冲；`=0` 退回 CPU 生成顶点再上传 |
| `KRKR2_GPU_MESH_UNIFORM` | **开** | Vulkan 小网格在 `gpu_motion_mesh.comp` 使用 uniform 输入；Metal 的 MotionPlayer 精确网格直绘在 4 KiB 内使用顶点 uniform，超限回退计算网格；`=0` 关闭相应 uniform 输入 |
| `KRKR2_GPU_ALPHA_COMPUTE` | **开** | Vulkan/Metal 局部 `AlphaBlend`/`AlphaBlend_d` 用 `gpu_alpha.comp` 原地读写目标，省去目标快照和双采样绘制；`=0` 对照 |
| `KRKR2_MOTION_BATCH` | **开** | 在 Vulkan/Metal 上直接采样子层纹理，跨角色按窗口实际层序合成，要求开启原地混合 |
| `KRKR2_GPU_CLIENT_BATCH` | 关 | 插件网格直绘可在当前设备和当前绘制作用域内使用最多 64 笔的命令缓冲 |
| `KRKR2_WINDOW_COALESCE` | **开** | 同轮窗口更新时，跳过符合条件的第二次空合成 |
| `KRKR2_MOTION_SLA_GRID` | **开** | 在 Vulkan/Metal 上使用插件的精确分层整图网格直绘，要求开启 GPU 网格、紧凑输入和合并清屏 |
| `KRKR2_GPU_MOTION_STENCIL` | 关 | 允许 motionplayer 在自检通过时试用模板路径；默认保留精确图层合成（模板路径与精确路径不等价，见下） |
| `KRKR2_CAPTURE_OVERLAY` | 关 | 截图包含宿主叠加层（视频/光标；不含 FPS） |
| `KRKR2_CAPTURE`、`KRKR2_CAPTURE_REFERENCE`、`KRKR2_CAPTURE_FRAMES`、`KRKR2_CAPTURE_SIZE`、`KRKR2_AUTOKEY`、`KRKR2_AUTOCLICK` | 未设置 | 值型变量，不做布尔归一化；仅截帧/合成输入钩子使用 |

已删除或作废的旧开关（**不要写成当前可用**）：

- `--renderer` / `settings::Renderer` / `Renderer::Software`：已删除；旧值按未知参数退出 2。
  对应地 `host/settings/RenderSettings.h` 没有后端或软件纹理选择；超分/补帧开关是独立的
  后处理设置，不恢复软件渲染后端。
- `KRKR2_GPU_COPY`、`KRKR2_GPU_AUTHORITY`：读取即忽略并打印一行 obsolete 提示；GPU 合成与
  GPU 像素权威是唯一行为，不存在"把权威放回 CPU"的模式。
- `KRKR2_GPU_DROP_CPU`：读取即忽略并打印 obsolete 提示；CPU 镜像释放/按需重建是默认行为（t20）。
- `KRKR2_GPU_STRICT`：不再读取；严格语义（未接管即拒绝）是唯一行为，`GpuStrictModeEnabled()`
  恒 true（保留查询供诊断/单测）。
- `KRKR2_GPU_SCALED_RECT`：已删除；最近邻缩放接管默认开启（t12）。
- `KRKR2_GPU_PRESENT`：已删除，不再读取；所有平台固定 SDL_GPU 呈现，没有 SDL_Renderer 呈现模式。
- `KRKR2_DBG_UP`：上传调试探针已删除（t23/F3）；`[dbg-present]` 等临时探针不在树内。
- `--software-draw-thread`、`--software-texture`：已从 CLI schema 与 `--list-settings` 输出中删除，
  传入按未知参数退出 2（对应字段、`SoftwareStorage()` 消费者与测试均已删除）。

`KRKR2_GPU_MOTION_STENCIL` 说明：默认环境 `capability=0 route=accurate`，走真实子图层遮罩；
`=1` 且设备模板自检通过时走模板路径，探针显示带遮罩姿态 4/5 与精确合成不同（只作对拍入口，
不改变默认路径）。`HAS`/设备自检见[模板（stencil）与插件选择](#模板stencil与插件选择)。

## 算子覆盖与 GPU 方法 schema

软件管理器删除后，方法对象、参数 id 与参数值由 GPU 管理器自持（t18）：

- `cpp/core/visual/backend/sdlgpu/SdlGpuRenderManager.cpp` 的 `kGpuMethodSchema` 覆盖 **62 个唯一名字**
  （原 `RenderManager.cpp` 的 42 处 `RegisterRenderMethod` + 25 处 `REGISER_BLEND_4` 注册项
  归并为 62 个名字）；`GpuMethodPrototype` 按 profile 返回与旧软件方法类逐名一致的参数 id，并按
  软件语义保存参数值（`opa`/`color`、`AdjustGamma` 定点表、`UnivTransBlend` 的 phase/vague/
  blendTable、`BoxBlur` 四个 area 字段等）。
- `GetRenderMethod` 只查本管理器的缓存/schema；未注册名字返回 `nullptr` 并调用
  `ReportUnsupportedOperation(name, "hardware")`。`GpuRenderMethod` 包一层参数镜像（`color`/
  `alpha_threshold` 为 GPU 专有双采样参数）；源码中 `soft->` 调用为零。
- 派发入口：`TryGpuFill`、`TryGpuCopy`（含 `LookupDstBlend` 双采样分支与权重重采样）、
  `TryGpuAlphaD`、`TryGpuUnivTrans`、`TryGpuFilter`、`TryGpuColorMap`、`TryGpuWarpTriangles`、
  `TryGpuWarpPerspective`、`TryGpuSdBlend`；三个出口 `OperateRect`/`OperateTriangles`/
  `OperatePerspective` 统一先尝试接管，接管失败即拒绝（不再回落 CPU）。
- 通用转场的 `vague < 512` switch 分支、`_d`/`_a` 变体、任意几何顶点管线（含 `gpu_warp.frag`
  逐位复刻预乘 `AlphaBlend_a`/`PerspectiveAlphaBlend_a`）与非预乘 `AlphaBlend` 两趟路径均已接管。
- SD 混合（`TryGpuSdBlend`）支持三张纹理尺寸互不相同的 `ConstAlphaBlend_SD*`（t27/t30），
  跨尺寸 over 与别名规则见[双源 SD 混合](#双源-sd-混合constalphablend_sd与跨尺寸-overt27t30)。
- 拒绝分类自 t27/t30 起覆盖 `device`/`alias`（`FallbackKind` 17 类），各 `Try*` 的几何/参数/格式/
  设备失败不再落到 `unspecified`（见[回退类别](#回退类别gpu-fallback)）。
- 单纹理整数算子（`DoGrayScale`/`AdjustGamma`/`AdjustGamma_a`/`AlphaToAdditiveAlpha`/
  `AdditiveAlphaToAlpha`）同时接受引擎的零纹理 ApplySelf 调用形态：
  `OperateRect(method, tar, reftar, rctar, tRenderTexRectArray())` 时源取 `reftar` + `rctar`
  （与旧软件 `OperateRect` 的 0 纹理分支一致），`TryGpuCopy` 对这类零纹理调用不记几何回退。
  回归用例：`sdlgpu_tests` 的 “Filter self-apply ops accept the zero-texture engine form”。
- Gray（8bpp）目标的 `FillMask`/`ConstColorAlphaBlend*` 由 GPU 接管（`TryGpuFill` +
  `FilterOp::GrayConstColorAlphaBlend*`，`gpu_filter.frag` 的 R8 分支，目标快照按格式复用）。
  多色字形（`FullColored`）是 RGBA 源，`InternalBlendText` 按 `bltmode` 选择
  `AlphaBlend_d`/`AlphaBlend_a`/`AlphaBlend`；`DrawGlyph` 不再让 `glyph[8]` 的 numcolor
  覆盖 `glyph[7]` 的位图 variant。`AlphaBlend_d` 的 `opa==255` 早退（源 alpha 0/255、目标 alpha 0）
  与 `tvpgl.cpp` 的 `TVPAlphaBlend_d` 逐条对齐。
- `tools/trace/scene_matrix.py --check` 通过；评审时矩阵列 51 个方法、9 个无 live scene（2026-12-23 P2 已扩到 62 名，见架构文档 §9）
  （`AlphaBlend_SD`/`AlphaBlend_a`/`ApplyColorMap`/`ApplyColorMap_a`/`ApplyColorMap_d`/
  `ConstColorAlphaBlend`/`CopyMask`/`FillMask`/`RemoveOpacity`）。矩阵标 `blank` 是场景覆盖缺口，
  不等于没有单测（`ApplyColorMap` 族在算子级有大量 golden 断言）。
- `copy9Patch` 的九区标记解析仍由 CPU 读取源位图边缘像素（小图/显式脚本消费），九区拉伸与拷贝
  全部由 `Device::Patch9` 在 GPU 上执行（`gpu_patch9.frag`：横向 `TVPInterpStretchCopy` +
  纵向 `BilinearWeight` 两趟截断）；早先的 CPU 九区实现已删除。
- `Layer.light(brightness, contrast)` 与 `Layer.gaussianBlur(radius, sigma)` 经
  `iTVPRenderManager::ApplyLightContrast`/`ApplyGaussianBlur` 走 GPU；前者用 CPU 精确 double 查表，
  后者用 CPU 生成一维高斯核。`IsGpuComposited()` 用于能力查询（文字快速路径、motionplayer 等）。

### 缩放（StretchType）的接管范围

`Layer.stretchCopy` 的 `StretchType`（`Nearest=0, Area=1, Linear=2, Cubic=3`）四条路径都在 GPU 上
重采样（`TryGpuWeightedResample`，`cpp/core/visual/backend/sdlgpu/shaders/gpu_resize.frag`）：

| 类型 | GPU 行为 |
|---|---|
| `stNearest`(0) | **接管**（t12）：轴系数用与 `ImageOps.cpp:resizeNearest` 同一份 double 算式生成（`inverse=1/(dw/sw)`、`index=min(int(x*inverse), sw-1)` 的 Q11 单抽头）；此前选开的 warp 四边形方案与 `KRKR2_GPU_SCALED_RECT` 已删除 |
| `stFastLinear`(1，Area) | **接管**（G3）：两方向都不放大时走面积平均（变长权重表/整数累加逐位复刻）；只要有一个方向放大就按软件语义退化为 Linear；只有 GPU 重采样失败才记 `areaScale` |
| `stLinear`(2) / `stCubic`(3) | **接管**：先按与软件同源的 Q11 权重表重采样到独立暂存纹理，再把它当 1:1 源交给既有混合算子，与软件"先 Resize 再 DoRender"同序；包含 `dst==src` 自拷贝 |

权重与偏移在 CPU 侧用与 `cpp/core/imageops/ImageOps_native.cpp` 同一份生成代码算成 Q11 定点，
`gpu_resize.frag` 只做加权求和（cubic 的浮点前缀与整数尾部分支按行内字节下标逐位复刻）。
单测以 golden 字节与 `krkr::imageops::Resize` 为参照，11 组几何逐通道差 0；管理器级用
`TakenOverOnGpu`/`WeightedResampleDrawCount` 正证据避免"两边都走软件"的假通过。

## 回退类别（`[gpu-fallback]`）

GPU-only 下"回退"只有一种结果：**未接管即拒绝**（`[gpu] refusing CPU composition: method=… kind=…
rect=(…) site=… reason=…` + `std::runtime_error`），没有 CPU 合成落笔。枚举登记 **17 个类别**
（t27 加 `device`、t30 加 `alias`）；其中 `transSwitch`/`transVariant` 已无发射点
（`TryGpuUnivTrans` 已接管 switch 路径与 `_d`/`_a`，见 §算子覆盖），当前实际可达 15 类，
保留枚举只为历史统计兼容：

- 每个 `Try*` 拒绝时调用 `NoteFallback(kind, name)`：`[gpu-fallback] summary total=… compose=…`
  的 `total` 是类别计数之和，首次命中打一行 `[gpu] 回退 <方法>：<原因>`，`[gpu-fallback] <类别> methods:`
  列出方法级计数；设备失败走 `ReportDeviceFallback(name, detail)`：记 `device` 类别并首次打印
  `[gpu] 设备失败 <name>：<lastError>`（`[gpu] 回退` 行只带类别原因）。
- 三个 CPU 合成出口再调用 `RefuseCpuComposition`：`compose` 统计**被拒绝的 CPU 合成请求数**
  （真实请求与单测都计入，预判不计），同时按族记 `families=…` 的 `fallbackHits`；预判
  （`WillTakeOver*` 的 `Query().active`）只记类别，不计数、不打印、不抛错、不落笔；
- 标准场景（steps/motion/window_parity/runtime/tslm/imageops）当前 `total=0 compose=0`；未接管场景
  会直接抛错并在日志给出方法/类别/矩形/原因。`KRKR2_GPU_STRICT` 已无读取（严格是唯一语义）。
- t27/t30 把"支持方法返回 false 却无 `NoteFallback`"的路径补齐：`TryGpuCopy` 自拷贝 dstBlend →
  `notHybrid`；`TryGpuSdBlend` 非 RGBA/尺寸不等/越界/零尺寸/翻转/别名/缺 opacity 逐项分类；
  `TryGpuFill` colorBlend 拆分 `noColor`/`noOpacity`，矩形零尺寸 `geometry`/倒置 `flip`；
  `TryGpuFilter` 目标零尺寸 `geometry`/倒置 `flip`；`TryGpuColorMap` 错误纹理数 `geometry`；
  `TryGpuAlphaD`/`TryGpuUnivTrans`/各 `Try*` 与顶点绘制的设备失败统一 `device`。

| 触发条件 | 类别 |
|---|---|
| 尺寸不匹配且未被重采样接管（非法 StretchType、设备重采样失败等；SD 目标与源矩形尺寸不同） | `scale` |
| `StretchType=Area` 的 GPU 重采样失败 | `areaScale` |
| 目标或源不是 `HybridTexture`（或格式不符，如 SD 的非 RGBA 纹理、自拷贝 dstBlend） | `notHybrid` |
| SD 方法拿不到两个纹理（缺 over） | `missingOver` |
| 几何条件不满足（`MakeBlendRegion` 拒绝、SD 零尺寸/尺寸不等/越界/错误纹理数等） | `geometry` |
| 取不到 `color` / `opacity` 参数（含 Fill colorBlend 分开判定） | `noColor` / `noOpacity` |
| 倒置矩形（翻转）不支持组合（含 SD/Filter 的倒置矩形） | `flip` |
| 历史枚举：通用转场的 `vague < 512` switch 路径（已由 `TryGpuUnivTrans` 接管，无发射点） | `transSwitch`（历史） |
| 历史枚举：通用转场 `_d`/`_a` 变体（已由 `TryGpuUnivTrans` 接管，无发射点） | `transVariant`（历史） |
| 取不到通用转场的 `vague`/`BlendTable` 参数 | `transParam` |
| 任意几何的 GPU 顶点绘制拒绝（如奇异透视矩阵） | `freeGeom` |
| 任意几何上的非预乘 `AlphaBlend`，且 `KRKR2_GPU_WARP_ALPHA=0` 关闭两趟路径 | `warpAlpha` |
| 带 `color`/`alpha_threshold` 的一笔未能接管 | `blendColorDropped` |
| `BeginStencil` 拿不到模板附件（或尺寸未知） | `stencilUnavailable` |
| GPU 设备操作失败（上传/快照/提交，`ReportDeviceFallback`） | `device` |
| SD 混合的 `dst==src1`（读写同一张纹理，需要额外源快照，暂不支持） | `alias` |

`Opacity`/`color` 取不到**不能**按 255 处理；一律拒绝并记账。已知的极少数低优缺口（如非 SD 2 纹理
调用路径、Filter 源零尺寸）见[已知限制](#cpu-保留清单与已知限制t19t20)。

## 模板（stencil）与插件选择

`Device::StencilCapable()` 用 NEVER 测试绘制绿色，直接读回同一张已清为不透明黑色的目标。
探针与绘制管线均设置 `has_depth_stencil_target` 和附件格式。Metal 使用 D32S8，其余使用
D24S8。macOS M3 上模板自检通过；其他平台需复跑。

`StencilCompare::LessEqual` 的含义是 ref ≤ 模板值。两趟合成只在最终目标使用模板。
`HasStencil` 报告设备能力，motionplayer 另由 `KRKR2_GPU_MOTION_STENCIL` 控制（默认关，见
[开关与默认值](#开关与默认值)）。设备不可用时记 `stencilUnavailable` 并拒绝带模板绘制。

## 需要显式物化像素的路径

脚本读像素、扫描线、保存图层和插件直写通过 `EnsureCpuRect`/`SyncToSoftware`/`GetScanLineForWrite`
同步；整层只在首传、括号外写扫描线（插件直写安全网）、矩形失效/镜像已释放兜底时发生。当前实现：

- **按需物化与回读**：`HybridTexture::EnsureCpuRect` 按矩形下载；回读走 `SyncRects` 的逐块/同纹理
  多矩形路径（`Texture::DownloadRows`），失败退回逐块重试。插件 staging 接口
  `BeginCpuWriteBase`/`EndCpuWriteBase`/`MaterializeCpuReadRect`/`CpuReadBase` 让整层基址写只按
  矩形物化/标脏，纯覆写（`materialize=false`）不读旧像素；`GetMainImagePixelBufferRect` 只物化
  调用方声明的源矩形。**同帧回读批已删除**（t23/F4）：
  t14 关闭 CPU 合成出口后没有调用方打开它，`BeginReadbackBatch`/`EndReadbackBatch`/
  `FlushReadbackBatch`/`QueueHybridReadback`/`CommitBatchedReadback` 与
  `readbackBatches`/`readbackBatchRects`/`readbackBatchFences` 计数都已移除。
- **供给上传批**（保留）：`HybridTexture::Update` 的增量供给（解码输出、插件位图、字形图集）入队到
  线程本地 staging，每批使用一个 transfer buffer（`DrainPendingUploads`，
  `supplyUploadBatches/Items/KB/MaxItems`）；顺序保持"上传先于使用它的绘制"。默认场景平均批量≈1
  （最大的首传尚未批量）。上传批失败后 `Texture::GpuUploadValid()` 为假，下一次 `EnsureGpu` 会整层
  重传（t23/F5 有失败注入单测，13 assertions），不会误用陈旧 GPU 内容。
- **图层上传与读回**：`SdlGpu.cpp` 中 `HybridTexture::EnsureGpu` 的整层首传和
  `UploadRectFromSoftware` 的脏区改写共用 `Texture::UploadRows`。按软件纹理逐行读接口与矩形左偏移，
  直接写入紧凑映射的 SDL 上传缓冲，不再保留线程整图中转区。图层首传后交 SDL 安全回收，
  仅在后续脏区更新时为该纹理保留可轮换的上传缓冲，避免动画反复分配。
  资源供给入批时直接按输入 pitch 拷到共享 staging，不能入批时才走镜像回退。原生纹理（如视频）
  自身的上传缓冲仍保留并轮换。`HybridTexture::SyncRects` 经 `DownloadRows` 把下载结果直接写到
  软件纹理对应行，不覆盖矩形外的 CPU 新像素。显式下载帧或直接读取 GPU 纹理仍可按需建立镜像。
  这些改动减少 CPU 复制与常驻分配，传输计数仍按实际 GPU 上传、读回的矩形面积统计。
- **帧内绘制合批**：`cpp/core/host/app/HostFrame.cpp` 在 `Application->Run()` 外建立
  `DrawBatchScope`。`SdlGpu.cpp` 在同一线程、同一设备上按原顺序将连续的填充、矩形复制和无模板
  双采样混合、Vulkan/Metal 局部透明混合计算、`ColorMap`、`WarpQuad` 录入同一个命令缓冲，每批最多 32 次操作。同一目标上的连续无模板填充和着色器矩形复制
  可沿用同一个 render pass，每次重新设置视口、裁剪和绘制参数。全屏清除另起通道，后续绘制可沿用。
  切换目标、原样拷贝、快照、模板操作、目标销毁或提交批次时结束通道。
  如果下一笔绘制前有供给上传且同设备已有绘制批，先结束颜色通道，再按顺序追加 copy pass。
  每个绘制批最多记录 64 块上传，超出剩余容量时先提交绘制再单独上传。纹理销毁会撤销其提交回调，
  已编码的资源由 SDL 跟踪。显式刷新、换设备、独立上传、其它独立提交（含读回、呈现）、设备重置及最外层作用域退出时
  提交已完成的批次。帧外调用仍立即提交。延迟提交失败会记录 SDL 错误，先前已返回的绘制调用
  无法同步报告该失败。
- **绘制管线缓存**：设备按灰度目标、混合开关与 alpha 写入缓存填充管线，按混合模式与 alpha
  写入缓存矩形复制管线；色彩映射、motion 遮罩、权重重采样、RGBA/R8 滤镜（无模板）、高斯模糊
  和 BoxBlur 的 F32/R8 管线也按设备缓存。动态模板状态绕过这些缓存并在提交后释放临时管线。
  Area 水平和垂直管线成对创建成功后保留。最近邻采样器在设备内共享，重置设备时释放全部缓存资源。
  重采样权重表按源/目标尺寸与模式缓存，键不变时跳过 CPU 建表与上传；高斯权重表按半径重建、
  内容不变时跳过上传，其两趟中间纹理按尺寸复用。
- **临时纹理回收**：`cpp/core/host/app/HostFrame.cpp` 在每个引擎帧结束后调用
  `AdvanceSharedScratchEpoch`。`Device::AdvanceScratchEpoch` 每 30 帧检查一次，释放连续
  180 帧未使用的快照、重采样、整目标 ping-pong、Area、BoxBlur、模板和高斯暂存纹理；
  SDL 延迟销毁在途资源，不需要等待 GPU。`scratchReaps` 记录释放次数，下一次需求按需重建。
- **网格复制与整层清屏**。在普通窗口的 MotionPlayer 网格绘制中，`LayerIntf.cpp` 的 `MeshCopy`
  可在同一渲染通道内先清空整个 RGBA 目标再绘制网格。目标先按写时复制规则分离，
  无需上传即将覆盖的旧像素。`WarpMeshCopy` 使用与 `FillRect` 相同的颜色解包和
  `SDL_GPU_LOADOP_CLEAR`，即使命中顶点缓存且目标不变也要重新开始通道。仍保留两次图层更新通知，避免改变窗口派发时的排队次数。
  局部裁剪、保留不透明面的 Alpha、源目标相同、模板生效、转场和可能同步读图的位图图层树
  仍先调用 `FillRect`。合并被拒绝时也走原顺序，重试普通网格绘制，必要时回退到逐格仿射。
  `KRKR2_MOTION_MESH_CLEAR=0` 可关闭合并，计时字段见[游戏与交互测试](../guides/game-testing.md)。
- **精确分层网格直绘**。`PlayerRenderTargets.cpp` 的 `drawSlaGrid` 负责目标检查与写时复制。
  [MotionGpuRenderer.cpp](../../cpp/plugins/motionplayer/MotionGpuRenderer.cpp) 在共享设备上自建管线和采样器。
  顶点着色器从每轴最多 24 点、总计不超过 512 个局部点按原三角形顺序计算 UV，无需网格缓存查找、计算派发和中间顶点。
  专用片元着色器只绑定一个源和一组参数，保留零逆矩阵时靠近半格的双轴取偶规则。
  超出容量或传入曲面程序时，[MotionGpuGeometry.cpp](../../cpp/plugins/motionplayer/MotionGpuGeometry.cpp)
  将网格或控制点上传到设备，在计算着色器中展开顶点。仿射贴图用四角参数。裁剪后的矩形、遮罩和混合由
  [MotionGpuSurface.cpp](../../cpp/plugins/motionplayer/MotionGpuSurface.cpp) 处理。
  模板、部分面积滤波、局部上传及不兼容目标保留原接口。
- **命令和资源寿命**。`DeviceClient` 在渲染线程借用按序提交的命令缓冲。进入插件前先处理上传，
  在切换绘制方、目标、读回、批次提交及目标销毁前调用 `EndPass`。插件在这段时间内自行录制 SDL 命令，
  禁止嵌套引擎绘制。每台设备独立持有插件对象，随空闲资源回收或在设备重置前释放。
  默认每 32 笔提交。显式开启长批次后，插件网格在本设备和最外层作用域内可让命令缓冲容纳 64 笔。
  实例、脏矩形和上传队列各自检查容量。连续同源、同目标、互不重叠的矩形拷贝可共用复制通道。
- **跨角色按序合成**。每层先用原点为零的局部视口绘制到自身纹理，避免图集视口偏移改变光栅覆盖和插值。
  `HybridTexture::DeferredContent` 记录后续窗口合成所需的引用。连续的 1:1 Copy、AlphaBlend、
  AlphaBlend_d 在 Vulkan 和 Metal 上通过 `gpu_motion_batch.comp` 一次读取最多 15 个源和一张 RG8 混合表，
  按分块位集筛选图层，每个像素按原层序逐笔取整。切换目标、达到容量、释放相关纹理或穿插其他绘制时结束当前批。
  窗口合成不再搬运或重复绘制这些子层。脚本改图和遮罩能直接使用已有像素。
  开关和计数见[逐帧统计](../guides/game-testing.md#motionplayer-逐帧统计)。
- **重复窗口请求**。窗口事件队列保留同轮的第二次派发和原有 Show 顺序。只在单管理器窗口已有绘制缓冲、
  更新区为空、没有待发 `onPaint`、转场或嵌套完成时，跳过重复的图层树遍历和合成。
  回归探针见 [window_update_coalescing.py](../../tests/smoke/repros/window_update_coalescing.py)。
- **网格几何顶点缓存** `WarpMeshCopy` 按生成方式、源矩形、网格尺寸与实际生成输入查找设备级 LRU
  （最多 1024 项，专用顶点缓冲上限 16 MiB）。哈希索引只筛选候选，逐项核对几何、生成方式和曲面参数。
  命中后将节点移到链表尾端，淘汰时从表头移除，无需搬移其余网格。
  曲面计算路径核对着色器实际读取的曲面和投影参数，省去另一份 CPU 网格的复制和哈希。
  普通网格仍核对转换后的点坐标。未命中时 `SdlGpuMeshCompute.cpp` 在 Vulkan 上把不超过
  3072 字节的输入按 16 字节补齐，与 32 字节参数头一起写入 uniform，省去独立上传通道。
  输入更大、Metal 超过 4 KiB 顶点 uniform 推送上限、其他后端、管线创建失败或设置
  `KRKR2_GPU_MESH_UNIFORM=0` 时沿用 storage buffer。
  两种路径都在同一命令缓冲内运行 `gpu_motion_mesh.comp`，直接向
  `VERTEX | COMPUTE_STORAGE_WRITE` 顶点缓冲输出三角形顶点；不回读 CPU。设备属性
  `krkr.mesh.compute` 未启用或输入不满足条件时回退 CPU 生成顶点后上传。首次绘制与四边形变形都在批内轮换共享缓冲，
  先完成顶点写入再绘制。第二次出现时独立提交，成功后升级为专用 GPU 顶点缓冲；之后命中时跳过顶点生成和上传，
  并把绘制编入当前命令缓冲批次。逐帧变化的网格不会创建专用 GPU 缓冲。淘汰的专用缓冲进入空闲池按容量复用，
  先按在用容量和条目数淘汰，再按在用与空闲的合计容量释放空闲缓冲。专用缓冲回池或设备重置前
  先提交已引用旧缓冲的绘制。淘汰仅含 CPU 数据的条目无需提交。
- **Area 权重缓存**：`Device::GetAreaWeight` 按轴各保留 8 张不可变纹理，键为源长度、目标长度和
  两轴共同决定的整数倍模式。裁剪原点由着色器处理。命中跳过 CPU 建表与上传，未命中在上传成功后
  轮换替换，由 SDL 延迟回收旧纹理。换表无需等待全设备空闲。
- **Area 中间纹理**：`Device::AreaScratchHandle` 按目标宽、源高复用 RGBA32F 容量。
  不足的轴取需求值与旧容量的 9/8（向下取整）中较大者，足够的轴保留原容量。
  若新面积超过请求面积两倍，改按实际尺寸分配。预留容量分配失败时也按实际尺寸重试。
  两次都失败则保留原缓存并报错。成功后将旧纹理交给 `SDL_ReleaseGPUTexture` 延迟销毁，
  扩容不等设备空闲。`ResampleArea` 每次调用内提交两趟命令，水平趟的视口和裁剪保持实际尺寸，
  垂直趟按纹理容量归一化有效像素中心，见 `shaders/gpu_area.frag`。
- **CPU 镜像按需释放**：`dropCpuPixels=true` 默认（`KRKR2_GPU_DROP_CPU` 已作废）；GPU 落笔后
  普通独占纹理不分尺寸释放镜像，CPU 读时按需下载/按矩形重建（`[gpu-mirror]
  dropped/rebuilt`，`KRKR2_GPU_STATS=1` 时打印）。镜像不是权威，只是读缓存；`Update` 供给路径
  仍按矩形（整层或局部）写入并走供给上传批，不整层重传。
- **整层清屏后的读像素**：`HybridTexture::FillWhole` 成功后保留清屏值。写入区间外的
  `GetPoint` 查询界内坐标时直接返回该值（Gray 取低字节），无需分配 CPU 镜像或提交下载。
  `SyncRects` 按行恢复 Gray 或 RGBA 请求范围，保留行尾填充。CPU 和 GPU 标脏或 `Update` 使值失效，
  后续读取仍走脏矩形同步，不推测局部绘制的结果。实际 GPU 清屏命令和提交顺序不变。
- **字形图集页**：`cpp/core/visual/font/GlyphAtlas.cpp` 的 Gray 与 RGBA 页工厂传入
  `RENDER_CREATE_TEXTURE_FLAG_KEEP_CPU`。SDL_GPU 保留图集页的 CPU 像素，让增量供给和
  重排复用本地数据，避免上传后下次 `Update` 又下载整页。每个存活页多保留一份像素，
  逻辑大小为页面积乘每像素 1 或 4 字节，实际分配还包含行对齐。页预算仍按单份逻辑字节计算。
- **无头延迟下载**（t2）：`HeadlessHost.cpp` 在交帧时只冻结 GPU 快照并递增 `frame.serial`，请求帧
  状态/哈希/截图时才 `DownloadFrame()`；两次观察之间合并（coalesced），观察粒度不改变
  `(serial, hash)` 序列。`presentUploads` 只统计窗口软件帧上传（GPU 呈现路径为 0）。
- `KRKR2_GPU_RESIZE_COPY` 默认开启：等尺寸与改尺寸的 keepimage 写时复制都在 GPU 上做重叠区拷贝；`=0` 仅保留作 CPU 重建的诊断对照。`gpu_authority_probe.py` 三档现在都按产品默认显式钉 `RESIZE=1`，`hardware-copy1`/`hardware-copy1-resize` 仅作历史别名；要复现关闭对照用 `--switch KRKR2_GPU_RESIZE_COPY=0`。
- `KRKR2_RENDER_METRICS=1` 的逐帧 JSONL 与 `[frame-stats]`、`[gpu-stats]` 是互补口径：前者带 schema/运行头、按算子族/内存/呈现分解，后两者给既有脚本与退出汇总；`[render-metrics]` 的 `memory` 覆盖 Texture 的 GPU 纹理（含常驻原始 SDL 暂存/权重纹理子集 `raw_texture_*`）与 CPU 镜像、混合纹理软件镜像、字形图集、网格缓存和进程 RSS（`rss_*`）。一次性临时纹理不计。
- `fenceWaits`/`cpuSyncRequests` 统计等待与同步请求；`fallbackSyncRequests=0`（无回退括号上下文）。

### `[gpu-stats]` 的计数口径

`KRKR2_GPU_STATS=1` 时进程退出打一行 `[gpu-stats] summary`（字段见 `FormatGpuStats`）：

| 字段 | 含义 |
|---|---|
| `uploads` / `bytes` | 全部上传调用与字节（整层 + 子矩形；`bytes` 按 MB；`static` 为静态纹理上传数） |
| `rectUploads` / `rectUploadKB` | 其中"只搬子矩形"的次数与字节 |
| `readbacks` / `readbackKB` | 全部回读调用与字节 |
| `rectReadbacks` / `rectReadbackKB` | 其中"只搬子矩形"的次数与字节 |
| `uploadSizes` / `readbackSizes` | 按尺寸分档：<16KB、16–64KB、64–256KB、256KB–1MB、1–4MB、≥4MB |
| `areaHits` / `areaMisses` | Area 按轴查表命中与未命中次数，每次成功重采样查两轴；独立权重纹理上传不计入图层上传量 |
| `passStarts` / `passReuses` | 无模板清屏、填充和着色器矩形复制新开与沿用渲染通道的次数，仅统计上述路径 |
| `pipelineHits` / `pipelineBuilds` | 填充、矩形复制、Area（每对计两次）、色彩映射、motion 遮罩、权重重采样、滤镜、高斯模糊与 BoxBlur 的管线缓存命中和构建数；不含模板和双采样混合 |
| `batchDraws` / `batchSubmits` | 进入绘制批的操作数与这些批次的提交尝试数，不含独立命令缓冲 |
| `snapshots` / `snapshotKB` / `snapshotUs` / `fullSnapshots` / `fullSnapshotKB` / `snapshotAllocs` | 目标快照次数、字节、`MakeSnapshot` 内 CPU 计时（独立路径含自身提交，合批路径只计拷贝编码、提交计入共享批次）、整张快照数/字节、快照纹理分配次数 |
| `pingPongBlends` | 整目标 destination-reading blend 直接渲染到同尺寸 spare 并交换 GPU 句柄、因而未调用 `MakeSnapshot` 的次数 |
| `meshCacheHits` / `meshCacheMisses` / `meshCachePromotions` / `meshCacheEvictions` | 网格几何重复出现次数、首次出现次数、升级为专用顶点缓冲的次数与被 LRU 淘汰的条目数 |
| `meshCacheKB` / `meshCachePeakKB` / `meshLastVertexKB` | 当前与峰值专用顶点缓冲占用、最近一次未命中/升级生成的顶点字节数（诊断） |
| `scratchReaps` | 空闲临时/快照纹理池释放次数 |
| `localUploads` / `localKB` | 字形图集等局部 `Update` 的增量上传；与整层/矩形两类不可相加 |
| `uploadSources` / `readbackSources` | 按 `TransferSource` 归因的上传/回读次数与字节（`name:count/KB,...`） |
| `presentUploads` | 窗口软件帧上传次数（GPU 呈现路径应为 0） |
| `fenceWaits` / `cpuSyncRequests` / `fallbackSyncRequests` | fence 等待、CPU 同步请求、回退上下文内同步（后者已无回退上下文，应为 0） |
| `wholeUploadOrigins` | 整层上传来源：`firstuse`/`cpuauthority`/`snapshot`/`draw`/`rendertarget`，各记 次数/字节 |
| `supplyUploadBatches` / `supplyUploadItems` / `supplyUploadKB` / `supplyUploadMaxItems` | 资源供给上传批数（含并入绘制的批次）、块数、字节与单批最大块数 |
| `families` | 8 族 + `unknown` 桶的三类指标：`族:fallbackHits,substitutionReadbacks,substitutionReadbackBytes,cpuMutationReuploads,cpuMutationReuploadBytes` |

**口径**：整层上传次数 = `uploads − rectUploads`，整层回读次数 = `readbacks − rectReadbacks`；
判传输是否退步看 `bytes`/`readbackKB` 与整层次数，**不看** `uploads`/`readbacks` 原始调用次数
（矩形拆分后调用次数会上升，字节与整层次数才反映搬运量）。旧引擎缺 `rect*` 字段时探针记
`null` 并在汇总表备注，**不当 0**。

### 2026-12-15 当前实测基线（默认配置，macOS arm64）

构建/树：最终树 `krkr2` sha256 `5b5b8e11…`（44536952 字节，mtime 2026-12-15 05:47:04；Release、
full scope、macOS 26.5.1、SDL3 3.4.8、Mac15,12 / Apple M3）；HEAD `7a0775e4` + 316 行 dirty 工作树
（staged 192 / unstaged 138 / untracked 0）；t29 最终字节验收 **PASS 7/7**（t26 的 tslm 阻断项已消除），
t31 review pass（t27 修 SD 跨尺寸、t30 修拒绝分类 F1–F6）。默认配置 = 不传 `--renderer`、不设任何
`KRKR2_GPU_*`（统计档只额外设 `KRKR2_GPU_STATS=1`）：

| 项 | 当前结果 |
|---|---|
| 启动 | `renderer=hardware: GPU compositing and GPU pixel authority are the only mode (device is created by the composition path; CPU only decodes/supplies resources and reads pixels on demand).`；单一共享设备 |
| `ctest` | 498/498 passed、0 failed、**SKIP 0**（35.96 s）；`-R sdlgpu` 6/6（聚合 170 cases/9004 assertions × 6 seed） |
| integration runtime | 9/9（`pixel-authority-runtime`、`windowex-lifetime-runtime`、`glyph-clip-runtime`、`fillcolor-opa-runtime`、`sd-transition-runtime`、`universal-transition-runtime`、`extrans-trans-runtime`、`video-overlay-runtime`、`text-clip-alpha-runtime`） |
| steps 默认档 | 10/10（t29 共 2 默认 + 1 stats 三次）；检查点 `opening-room` `hash_mac = ebeef6aa…` 断言命中；三次截帧 BMP sha 与 t1 基线逐字节相同（`shot-5`/`checkpoint-7`=`ad08089d…`，`shot-9`=`00e614a0…`）；`pixel_diff --threshold 0` 三张全 `max_delta=0`/超阈 0。**历史 t29 值**：2026-12-15 `AlphaBlend_d` 早退修正后 nekopara 的 `ebeef6aa…` 与 t1 截图不再命中；nekopara 使用 motionplayer 动画，画面 hash 非权威，当前回归基准以 tslm（`eca6239c…`/`d81f12a1…`，2026-12-17 系统字体栈）为准 |
| motion | 默认档与带已作废 `KRKR2_GPU_STRICT=1` 环境的一次运行（开关不再读取，结果与默认相同）各 `--repeat 2` 均 PASS；5 姿态 pose sha 与 t8 基线相同；`[gpu-fallback] summary total=0 compose=0`；`refusing CPU composition` 0 行 |
| window_parity | blend-matrix/stretch-matrix/nekopara-vol0 三场景 reference 与 window 均 `max_delta=0`/超阈 0 PASS（同 GPU 后端两次运行对比） |
| `[gpu-stats]` 默认档 | `uploads=136596`、`bytes=12626MB`、`readbacks=69396`、`rectReadbacks=67824`、整层回读 1572、`readbackKB=2006109`、`snapshots=228805`、`snapshotAllocs=1`、`presentUploads=0`、`fenceWaits=69395`、`cpuSyncRequests=69395`、`fallbackSyncRequests=0`、`localUploads=33`、`rectUploads=0`、`supplyUploadBatches=33/items=33/KB=9`、`[gpu-fallback] summary total=0 compose=0`、`families` 各族全 0（含 `sd:0,0,0,0,0`） |
| 整层上传来源 | `firstuse:136596/12929413KB,cpuauthority:0/0KB,snapshot:0/0KB,draw:5/192KB,rendertarget:0/0KB`：全部资源供给首传，无 CPU 权威重传/快照重传/渲染目标重传 |
| 镜像 | `[gpu-mirror]` dropped 7 / rebuilt 5（`KRKR2_GPU_STATS=1` steps） |
| 真实游戏 tslm | `text_parity.py` 默认参数 exit 0（6 样本 `max_delta=0`/超阈 0、`serial_a==serial_b`、`tier=gpu`、takeover 含 `ConstAlphaBlend_SD`/`_SD_d`）；`run_steps tslm --hash-set hash_mac` 13/13（2026-12-15 因 `AlphaBlend_d` 早退修正重采 opening `eca6239c…`、dialog `03e7058d…`；2026-12-17 移除内置 Noto 后 macOS 系统字体栈重采 dialog `d81f12a1…`，opening 不变；`600f7ffe…`/`8608802e…` 是更早的 GPU 管线差 1 旧值）；`refusing=0`、`total=0 compose=0`、`families sd:0,0,0,0,0`；另跑 stats：`uploads=253/272MB`、`wholeUploadOrigins=firstuse:244/276465KB,cpuauthority:0/0KB,snapshot:0/0KB,draw:4/192KB,rendertarget:0/0KB`（不带 `--hash-set` 时 `dialog` 因 macOS 字体栈 golden 失败，属既有事实） |
| 其他场景 | `imageops_repro.py` 非 capture 单配置 exit 0、passed=true；`window_perf.py` 单 `gpu` 档 exit 0（120 帧 wall_min 2.912s/cpu_min 0.880s，240 帧 5.125s/1.190s，slope 18.44ms/帧 wall、2.58 cpu；仅记录） |
| 耗时（仅记录） | 默认档 `durationS` 74.02/74.15（中位 74.09、min 74.02；stats 73.45；loadavg 4.61–7.09） |
| 错误路径 | `KRKR2_GPU_FORCE_UNAVAILABLE=1` 无头与桌面宿主均退出 1 + 明确错误（不建 CPU 合成、不建设备）；传 `--renderer=software` 或 `--renderer=hardware` 退出 2（`Unknown argument`）；`KRKR2_GPU_PRESENT_FORCE_FAIL=1` 窗口启动 stderr `GPU presentation unavailable: forced by KRKR2_GPU_PRESENT_FORCE_FAIL` + 退出 1，正常窗口 `presenter=sdlgpu(metal)` 退出 0（t23/F8）；`scene_matrix.py --check` exit 0 |

**回归护栏基线口径（t21 书面修正，t22 复验、t29 复测一致）**：GPU-only 默认的对照基线是
**t1 的 GPU 权威档**（t1 `hardware-copy1`：`uploads=136596`、`uploadBytes=12626MB`、`readbacks=69337`、
整层 1434、`readbackKB=1833969`、`durationS=82.26s`）。当前默认与之相比：uploads/bytes 持平、
readbacks +59（+0.09%，t15 归因）、整层回读 +138（t15 +59 + t20 +79）、矩形回读 −79（t20）、
readbackKB +172140（+9.4%，t15 +30499 + t20 +141641）、`fenceWaits` +59、snapshots 持平、
duration 中位约 74s < 82.26s。这些增量已被 t21 书面接受；**本轮是改造重构、无优化目标，
传输/耗时只作回归护栏记录，不写成优化收益**。t27/t30 只改 SD 接管与拒绝分类，`[gpu-stats]` 与
t20/t23/t26 逐项相同。t1 的"旧默认档"（`hardware` + `KRKR2_GPU_COPY=0`：18576/901MB/46937/549300KB/28.815s 中位）
是已删除的 CPU 权威模式，只作历史记录，不再作为护栏基线。

`136596` 次整层上传按纹理形状归因为对象为文字尺寸位图（172x32×10514、174x32×8454、
174x164×8224、172x141×8042、66x32×7144、66x70×7080、127x32×4057…）：CPU 字体光栅化每帧生成的
文字尺寸位图的资源供给首传（`firstuse`、`cpuauthority=0`），不是 CPU 镜像权威重传。消除它们需要
**GPU 文字路径**（字形图集 + GPU 文字合成），留作独立后续任务，本轮不为它设性能目标。
（2026-12-15 后续补齐已把 Gray 与 RGBA 字形图集默认开启；剩余是统计/真实游戏采样/收敛估计，
见[字形图集提案](../../.agents/notes/proposed/architecture/2026-12-08-glyph-atlas-gpu.md)。）

### 历史测量（2026-12-13/14 传输收敛）

矩形同步（`cpuNewer`/`gpuNewer` + 子矩形上传/回读）落地时的 t19 测量（构建 sha `5c6c6641…`、
`ctest -N=481`）：默认档 `uploads=18576`、整层上传 627、`uploadBytes=901MB`、`readbacks=46988`、
整层回读 14756、`readbackKB=549917`、`snapshots=9971`；`hardware-copy1` 为 225699/136701/30447MB/
69497/201/3395350/228805；`hardware-copy1-resize` 为 89316/311/17880MB/1563/180/2223611/228805。
这些数字属于已删除的"软件合成为主"默认档与 copy1 档，**不再作为当前构建的基线**；当时的结论
（字节大幅下降、耗时因矩形拆分后的回读/fence 等待而上升、`window_parity` window 组旧失败、
NSAlert 旧挂起）只作历史。原始判据与过程见
[GPU 权威契约（archived）](../../.agents/notes/archived/architecture/2026-12-13-gpu-authority-contract.md)
与同名 `.log.md`。

### 阶段与平台证据

G1–G8 阶段历史：G1 单纹理算子（8 个名字）、G2 通用转场（`UnivTransBlend{,_d,_a}`）、G3 Area 缩放、
G4 任意几何（顶点管线 + `gpu_warp.frag`）、G5 文字（`ApplyColorMap` 族 + 字形图集）、G6 传输收敛、
G7 语义拆分、G7b 模板、G8 motionplayer。t8/t12 补齐 motion 场景接管与最近邻缩放/两趟非预乘
路径（t14 把 CPU 合成出口改为显式失败后，严格语义成为唯一行为），t15/t19 把 RGBA/Gray 位图/图层
统一为 GPU 管理器的常驻纹理，
t18 建立 GPU 方法 schema，t20 落地默认 CPU 镜像释放，t23 收口呈现硬失败、删回读批并清理工具/隐私，
t27/t30 修复 tslm crossfade 的跨尺寸 SD 混合并补齐拒绝分类（`device`/`alias` 等）。历史提交入口见
[完全 GPU 后端计划（archived）](../../.agents/notes/archived/architecture/2026-12-11-full-gpu-backend-plan.md)。

| 平台 | 合成/呈现证据 | 状态 |
|---|---|---|
| macOS（arm64） | 2026-12-15 最终树（t29 PASS 7/7、t31 review pass）：ctest 498/498、sdlgpu 6/6、9 条 runtime、默认档 steps 10/10 + 检查点 + 3 BMP sha、tslm `text_parity` 默认 exit 0 + `run_steps --hash-set hash_mac` 13/13、`window_parity` 三场景 0/0、motion 两档、GPU 不可用/呈现失败错误路径、`--renderer` 退出 2 | **已取得（本轮唯一验证平台；t29 最终字节 5b5b8e11…）** |
| Windows 10 + GTX 1650 Vulkan | 2026-12-23 当前树（`cb7aee2a` 上方 P0 dirty 工作树，Debug + Release，Vulkan 1.4.341）：`window_parity` 4 夹具 30 帧 × repeat 2 全部 `max_delta=0`；`tslm` Release 无头 13/13（Windows 黄金重采 opening `eca6239c…`/dialog `dbc8d74d…`）；`nekopara-vol0` Debug 8/8（`opening-room` 重采 `6958fd36…`，三份副本一致）；`gpu_authority_probe --config hardware` `[gpu-fallback] total=0 compose=0`；headless 三个探针通过；MotionPlayer 真实游戏双轨（窗口 720→900、无头 840→1740）全量与跳过状态/帧哈希一致；Debug 全量 CTest 582/582（转场 provider 注册测试的双重 Release 已修）。证据见 [报告](../../.agents/reports/2026-12-23-windows-gpu-p0.json) | **已取得当前树硬件 Vulkan 证据（dirty；其他平台待补）** |
| Windows（迁移期） | 2026-12-13 历史证据：Vulkan 合成与 GPU swapchain 呈现、`window_parity` 9/10 次 `max_delta=0`、C1/C2/C5/C6 | 历史 |
| Linux（WSL + llvmpipe） | 只有设备级软件 Vulkan 正确性证据（`device type=4`、`--require-hardware` 以 4 拒绝）；引擎级对拍未取得 | 未验证当前树 |
| Android | 未跑 | 未验证 |

**跨平台呈现验证缺口**：代码已统一为所有平台走 SDL_GPU swapchain，并删除窗口 `SDL_Renderer`
呈现路径与 `KRKR2_GPU_PRESENT` 开关；Windows 已取得 2026-12-23 当前树证据，Linux/Android 与
macOS 当前树仍未复跑。平台验收前不得写成"四平台都已 GPU 呈现"。

CI 门禁：`.github/workflows/tests.yml` 的 `windows-gpu` 作业与 Linux lavapipe 步骤（t23/F2 已把
`imageops_repro.py` 移入 lavapipe GPU 步骤并去掉 `--renderer software`）仍未有本轮 CI 复跑记录；
`scene_matrix.py --check` 已加入 Linux 与 `windows-gpu` 作业，`KRKR2_GPU_COPY=1` 已移除；
不要把单机结果外推到其他平台。

## 共享设备与多窗口

引擎合成与宿主呈现共用**同一台** `SDL_GPUDevice`，跨设备采样（SDL 定义为未定义行为）只剩
CPU 帧上传这种同一设备内的传输：

| 用途 | 设备来源 | 位置 |
|---|---|---|
| 引擎合成（纹理、命令缓冲、混合） | `AcquireSharedDevice()` 借用的共享设备 | `cpp/core/visual/backend/sdlgpu/SdlGpuRenderManager.cpp` |
| 窗口呈现（swapchain、视频、光标） | 同一台共享设备 | `cpp/core/host/sdl3/SdlHost.cpp` |
| 启动探测 | 同一台共享设备（不再另建） | `cpp/core/host/app/RenderHost.cpp` |

所有权与寿命：

- 设备由**首次使用者**通过 `AcquireSharedDevice()` 创建（`krkr::sdl::gpu::Device`），对象由 GPU 模块
  持有并活到进程结束，纹理与窗口只借 `Device*`；首次创建用互斥量串行化，创建失败后不再重试。
- SDL 句柄由 `ResetSharedDevice()` 销毁，内部先 `SDL_WaitForGPUIdle` 再释放缓存管线与设备，
  因此调用前必须保证已没有窗口或纹理在用它。
- 引擎退出可能直接结束进程（`System.exit()` 与关掉最后一个窗口都会走
  `tTVPApplication::Run → TVPSystemUninit → TVPExitApplication → exit()`），宿主 `Run()` 的尾部
  不一定执行；释放挂在引擎的 at-exit 链上（`TVP_ATEXIT_PRI_CLEANUP`）。退出路径证据见
  [宿主退出路径与共享设备销毁点](../../.agents/notes/implemented/architecture/2026-12-09-host-exit-and-shared-device.md)。

多窗口行为：全进程共用一台设备，每个窗口各自 `SDL_ClaimWindowForGPUDevice` 自己的 swapchain。
提交序列化到同一队列（SDL_GPU 设备一次只有一个队列），引擎合成与呈现都在主线程，未引入新的
线程竞争；共享设备的首次创建由互斥量保护。双窗口夹具验证过：同一句柄、两窗口各一条
`presenter=sdlgpu(...)` 日志、按窗口 id 抓帧分别是红/绿，`MTL_DEBUG_LAYER=1` 下无校验错误。

自证手段：

- `[gpu] shared SDL_GPUDevice created: driver=metal handle=0x… (count=1)` 与
  `[gpu] shared SDL_GPUDevice destroyed (created=1)` 按创建/销毁配对；窗口日志与合成日志里的
  `device=0x…` / `handle=0x…` 与创建那行相同，证明是同一台设备。
- `SharedDeviceCreateCount()` 返回已创建次数（同一时刻最多一台）。
- 引擎合成开始后共享设备计数为 1（引擎合成和所有平台的窗口呈现都使用该设备；启动即失败或
  尚未开始合成的进程不建设备）；旧的双后端"software 配置 = 0 台设备"已随软件后端删除失效。

## 合成覆盖率与能力查询

GPU-only 下"覆盖率"指标改为：标准场景 `[gpu-fallback] summary total=0 compose=0`、
`families` 各族 `fallbackHits=0`、`unknown` 桶只含无回退上下文的显式读回（如无头截图/帧比对的
整层回读）。未接管场景直接抛错并给出五要素日志，不再有"静默 CPU 合成"路径。`scene_matrix.py --check`
核对 62 个方法：20 个无 live scene（含 11 个直接调用/阻塞项与 6 个 blank），其余由 blend-matrix/sd-transition 等夹具与单测覆盖。

### 双源 SD 混合（`ConstAlphaBlend_SD*`）与跨尺寸 over（t27/t30）

`TryGpuSdBlend` 走 `Device::BlendWithOverRect`：三张纹理（dst/src1/over=src2）尺寸可以互不相同，
src1 按 rc1、over 按 rc2 各自取源；over 先按 `(rc2.left, rc2.top, w, h)` 快照成与绘制矩形同尺寸的
纹理，再交既有双采样着色器（uSrc=src1、uDst=over 快照）写 dst 的 rctar。约束与软件 `TransBlt`
一致：目标矩形非零、rc1/rc2 正向（不支持翻转）、`|rctar| == |rc1| == |rc2|`（不缩放）、各 rect
在各自纹理内。同尺寸形状（既有 golden 的 SD 用例）快照/采样坐标与旧路径相同，像素与 golden
逐字节不变。tslm 标题 crossfade 的 `ConstAlphaBlend_SD`（dst 1280x720、src1/src2 1280x960、
rc1=rc2=rctar=(0,0,1280,720)）自 t27 起接管，t26 的显式拒绝阻断项消除。

- 三张纹理必须都是 RGBA：非 RGBA（如 Gray）在进入设备前按 `notHybrid` 拒绝；`BlendWithOverRect`
  另有防御性 RGBA 检查。
- 别名：`dst==src2` 与 `src1==src2` 支持（over 已快照为独立纹理，逐像素对拍通过）；`dst==src1`
  需要额外源快照，按 `alias` 显式拒绝并记入已知边界。
- 零尺寸矩形记 `geometry`、仅倒置记 `flip`、两源矩形尺寸不等记 `geometry`、目标与源尺寸不同记
  `scale`、缺 opacity 记 `noOpacity`、设备失败记 `device`（均不再 `unspecified`）。
- 用例（`tests/unit/core/visual/backend/sdlgpu/sdlgpu_test.cpp`，t27 +2、t30 +7）：跨尺寸接管、非零
  偏移 + 不同 rc1/rc2 原点、`_a`/`_d` 大 over、over 别名与 `dst==src1` 拒绝、非 RGBA 拒绝、
  零尺寸/翻转/尺寸不等/错误纹理数/NoColor/NoOpacity/自拷贝分类；对拍基准为 tvpgl oracle
  （`TVPConstAlphaBlend_SD*`），不新增 golden 文件。

### 单源 SD 混合：`AlphaBlend_SD` 已接线但引擎无调用点

`AlphaBlend_SD` 在 GPU 侧接到读目标快照的单源 dstBlend（`LookupDstBlend` →
`SdlGpuRenderManager.cpp` 的 `TryGpuCopy` dstBlend 分支 → `gpu_blend2.frag` case 30）：
`d + (s-d)*opa>>8`、alpha 位按掩码丢弃。单测以 golden 字节固定（原 tvpgl oracle 已迁移），
并有 `[gpu] 接管 AlphaBlend_SD` 日志取证；引擎当前不产生这条调用（转场只用 `ConstAlphaBlend_SD*`），
所以只有算子级证据，`tools/trace/scene_matrix.json` 仍标 blocked。

### 文字快速路径与能力查询

`iTVPRenderManager::IsGpuComposited()`（`cpp/core/visual/render/RenderManager.h`）回答"这一笔能否交给
GPU 合成"；唯一 GPU 管理器恒为 true；`IsSoftware()` 也恒为 true（CPU 读同步且权威的语义查询，
不代表存在软件后端，见 [IsSoftware() 转发的影响面](../../.agents/notes/archived/architecture/2026-12-09-issoftware-forwarding.md)
的最终说明）。`LayerBitmapImpl.cpp` 的 `fastGPURoute` 使用 `IsGpuComposited()` 并要求
`KRKR2_GPU_TEXT_FAST=1`（默认关）。

默认关闭的原因：快速路径先 `TVPConvertAlphaToAdditiveAlpha`，`AlphaBlend_a` 内部再做一次
`alpha_to_premulalpha`，RGB 被乘两遍覆盖率；两条路径都改写目标 alpha、只是公式不同，实测差异
全在 RGB。text-clip-alpha 夹具上默认配置 `max_delta=0`，打开开关后为 40 灰阶/2.762% 超阈，
因此只作对照、不开默认。另注：`AlphaBlend_a` 与 `PerspectiveAlphaBlend_a` 在引擎里是同一方法
实例（名字被后者覆盖），快速路径的绘制在管理器中显示为 `PerspectiveAlphaBlend_a`。

矩形尺寸必须显式传给着色器：双采样算子的目标快照纹理是"只增不减"复用的
（`Device::SnapshotScratch`），绘制矩形可能只是它左上角的一小块。`Blend2Draw` 把矩形尺寸放进
`Rect2.zw`，`gpu_blend2.frag` 用 `abs(srcExtent)/dstExt` 算源采样步长；目标 UV 仍按快照纹理
尺寸换算。用 `textureSize(uDst)` 代替矩形尺寸会把源采到左上角一小块——历史定位见
[macOS SDL_GPU 稳定化过程记录（archived）](../../.agents/notes/archived/architecture/2026-12-09-macos-gpu-stability.log.md)。

`BlendWithDst`、`BlendWithOverRect` 与 `FillWithDstBlend` 在无模板时把目标区域快照的 GPU copy pass
和随后双采样混合的 render pass 编进同一个 command buffer，帧内可继续追加后续操作；排队的供给上传先编码。
`ColorMap` 逐笔复制目标再绘制，重叠字形能读取上一笔的结果。模板激活的路径仍分开提交（临时模板管线要等提交后才能释放）。
普通合批只减少提交。`BlendWithDst` 还可在批内共享目标快照与颜色通道，减少复制和通道切换。
首笔须从 RGBA 目标左上角开始，覆盖整宽或整高，且只写局部。为控制预取成本，
整目标快照上限为 384 KiB，面积最多为首笔的 32 倍。若后续没有可融合的操作，实际复制量会增加。

共享限同目标、无模板、无独立 `over`、非自采样、无翻转的 1:1 混合。每笔检查与当前通道内
所有已写矩形是否相交。相交、其他绘制、上传、换目标或结束批次都会中断复用。
`Blend2Draw` 对共享快照使用目标绝对坐标，等量平移源采样原点，仍为每笔保留独立的源区域。
同批开头使用相同混合参数、源在 RGBA 纹理范围内的连续矩形，与快照共用复制通道，
按目标坐标复制到设备临时图集。通道关闭时 `gpu_blend_instances.vert` 以每实例六个顶点绘制
最多 32 个矩形，片元仍用 `gpu_blend2.frag`。参数变化或源不兼容时先绘制已收集实例，
剩余矩形走逐笔路径。图集参与临时纹理空闲回收。图集每次重新复制，减少绘制次数可能增加复制成本。

当 `BlendWithDst`（无 `over`、无 alpha 阈值丢弃）或 `FillWithDstBlend` 覆盖**整个** RGBA 目标且无模板时，
改为渲染到同尺寸 ping-pong spare（按精确尺寸保留最多 4 个），绘制入批成功（帧外则提交成功）后交换两张纹理的 GPU 句柄：
`dst` 保留原逻辑尺寸/CPU 镜像状态，spare 持有旧目标供下一次整目标重写复用。这样省掉一次整目标快照
拷贝，`pingPongBlends` 计数增加，`snapshots`/`snapshotKB` 不增加。

### Vulkan / Metal 局部透明混合

支持 RGBA8 纹理同时采样、作为颜色目标和计算存储读写的 Vulkan 设备以及支持同格式
同时读写存储纹理的 Metal 设备（Apple Silicon 实测）上，`BlendWithDst` 在帧内批次中
优先保留上述共享快照和实例化路径。其他局部 `AlphaBlend` 和 `AlphaBlend_d` 可用
[gpu_alpha.comp](../../cpp/core/visual/backend/sdlgpu/shaders/gpu_alpha.comp) 原地读写目标像素，
每笔独立一个计算通道，保证下一笔重叠绘制读到更新后的颜色。颜色使用与 `gpu_blend2.frag`
相同的整数运算，更新 alpha 时沿用透明度表和负片相乘表。计算派发仍在当前绘制批内，
减少的图形绘制次数不等于同等数量的提交或 GPU 工作消失；它把逐层目标快照复制与双采样绘制
换成计算派发，七人场景实测复制 pass 与帧时显著下降。

Metal 上 compute 管线使用 MSL 入口 `main0`。SDL_GPU 的 Metal 资源槽顺序是：采样纹理、只读
存储纹理、读写存储纹理，随后按 GLSL 声明顺序绑定 sampler；SPIRV-Cross 会按首次使用重新编号，
因此 [gen_shaders.py](../../cpp/core/visual/backend/sdlgpu/gen_shaders.py) 会重排 MSL 的
buffer、texture 和 sampler 索引。顺序不对时混合结果会静默读错纹理。

此路径要求源和目标为不同的 RGBA 纹理，源和目标矩形均在界内、无翻转、1:1 对齐，
面积至少 64 像素，不使用模板、独立 `over`、源颜色参数或 alpha 阈值。
设备、管线或纹理不支持时保留原路径。设置 `KRKR2_GPU_ALPHA_COMPUTE=0` 可对照验证。

其它已知边界（不修，但不沉默）：

- **`SdlGpuFrame` 的尺寸已核对**：`SdlHost.cpp` 消费帧时除 `device` 外还比较 `width/height` 与源
  纹理，不一致就退回软件帧并记日志（`1d0c1c9`）。
- **`gpu_warp.frag`** 在接近半格的采样点使用定点逆矩阵校正，双三次插值与软件共用
  `krkr::imageops::CubicWarpTable()` 的 32×32 相位、4×4 Q15 权重；非预乘透明混合两趟路径默认开启
  （`KRKR2_GPU_WARP_ALPHA=0` 可诊断退回）。
- **字形图集默认开启**（Gray 与 RGBA `FullColored` 各一份页式图集，小页起步 + 按需整合、增量上传；
  `KRKR2_GLYPH_ATLAS=0` 退回每字形一张纹理），方案与淘汰策略见
  [字形图集方案](../../.agents/notes/proposed/architecture/2026-12-08-glyph-atlas-gpu.md)。
- **`RemoveConstOpacity`** 的无源矩形调用由单纹理滤镜处理，跳过复制路径的几何拒绝计数。
- **motionplayer/emoteplayer 遮罩**。支持紧凑网格的 Vulkan 设备上，插件的 `CutMask`
  可接续同一目标的网格通道。插件使用 `gpu_motion_surface.comp` 处理其他受支持的遮罩，重叠自遮罩先在 GPU 上复制源区域。
  兼容路径由 `Device::MaskAlpha` 把遮罩录入当前绘制批次。
  源、目标不同且无硬件模板时，复合遮罩（`flags & 4`）用 `gpu_motion_cut.frag` 只写 alpha，
  源 alpha 小于 128 时清零，其余片元丢弃。无需目标快照，可接续同一目标的渲染通道。
  自遮罩从整图快照分别读取源与目标，其余公式用 `gpu_motionmask.frag` 读取目标区域快照。
  普通快照和绘制在同一命令缓冲内按顺序执行，开启硬件模板时保留单独的快照路径。仅渲染管理器路径计入
  `MotionAlphaMask` 接管。resize 默认 GPU 拷贝回归在 `sdlgpu_tests`：
  “texture resize keeps the overlap on the GPU by default”与“GPU motion mask matches CPU alpha composition”。
- **9-patch**：`copy9Patch` 的九区绘制在 GPU（`Device::Patch9` + `gpu_patch9.frag`），标记边框解析
  仍读源位图边缘；9 个无 live scene 方法见上。
- **本轮只在 macOS arm64 Metal 验证**；其他平台见[阶段与平台证据](#阶段与平台证据)。

## 着色器生成与 descriptor set 约定

所有 `gpu_motion*` 源文件位于 [MotionPlayer 着色器目录](../../cpp/plugins/motionplayer/shaders/)。
引擎和插件的着色器在构建期由 `cpp/core/visual/backend/sdlgpu/gen_shaders.py` 编成 SPIR-V，macOS 另编 MSL 后内嵌，
运行时不依赖 glslang/spirv-cross。宿主 `glslang` 来自 vcpkg，macOS 另需宿主 `spirv-cross`；查找在
`cpp/core/host/CMakeLists.txt`：优先宿主三元组目录；manifest 模式未导出宿主三元组时枚举
`vcpkg_installed/*/tools`，`glslang` 作为 host 依赖只出现在宿主三元组目录。Windows、Linux、
Android 传 `--spirv-only`，不查找也不执行 `spirv-cross`，因此不会跨编译误用目标架构的
Android `spirv-cross`；只有 macOS 才查找并运行 `spirv-cross`。工具缺失、命令失败或 SPIR-V
校验失败直接中止构建，不再生成空桩头文件；运行期 `KRKR2_SDLGPU_SHADERS_AVAILABLE` 必须为 1。

生成的 MSL 按 8000 字节分块写成相邻字符串字面量：MSVC 单个字面量上限 16380 字节（C2026），
整段写会编译失败。

**片元阶段的资源必须落在 set 2/3**：SDL_GPU 的 Vulkan 后端按 `descriptorSetLayouts[0..3]` 依次装
顶点采样器、顶点 uniform、片元采样器、片元 uniform，SPIR-V 里写错 set 在 Metal 上照常工作
（MSL 只有 texture/buffer 索引），在 Vulkan 上则绑不上、采样读到 0。`binding` 编号必须与 C++ 侧
`SDL_BindGPUFragmentSamplers` / `SDL_PushGPUFragmentUniformData` 的顺序一致——那套顺序同时决定
spirv-cross 给 MSL 分配的索引，两边改动要一起看。当前对应关系：

| 着色器 | 采样器 binding | uniform binding |
|---|---|---|
| `gpu_texture.frag` | `uTexture` = 0 | — |
| `gpu_blend2.frag` | 表 `uOpacityOnOpacity`=0、`uNegativeMul`=1，`uSrc`=2、`uDst`=3 | `RectParams`=0、`Params`=1 |
| `gpu_colormap.frag` | 两张表 = 0/1，`uMask`=2、`uDst`=3 | `RectParams`=0、`Params`=1 |
| `gpu_resize.frag` | 权重表 `uWeights`=0、源 `uSrc`=1 | `ResizeParams`=0、`ResizeExtent`=1 |
| `gpu_fill.frag` / `gpu_rect.vert` | — | 片元 `Fill`=0 / 顶点 `Transform`=0（顶点在 set 1） |
| `gpu_filter.frag` | 查表 = 0/1、`uAux`=2、`uDst`=3、`uSrc`=4 | `BlurParams`=0、`Params`=1、`RectParams`=2、`SrcParams`=3 |
| `gpu_patch9.frag` | `uSrc`=0、`uWX`=1、`uWY`=2 | `Slot0`=0、`Slot1`=1、`Slot2`=2 |
| `gpu_gauss.frag` | `uSrc`=0、`uWeights`=1 | `Params`=0 |
| `gpu_motionmask.frag` | `uSrc`=0（蒙版层）、`uDst`=1（目标快照） | `Slot0`=0（`dstX/dstY/srcX/srcY`）、`Slot1`=1（`dstBaseX/dstBaseY/threshold/flags\|stencilType<<8`） |
| `gpu_motion_cut.frag` | `uSrc`=0（蒙版层） | `Origins`=0（目标与源矩形原点） |
| `gpu_motion_grid.frag` | `uSrc`=0 | `GridParams`=0（源宽高与双线性开关） |
| `gpu_motion_quad.vert` | 无 | `Quad`=0（目标尺寸、裁剪与齐次坐标） |
| `gpu_motion_grid.vert` | 无 | `Grid`=0（网格规格、目标和源尺寸、两点一组的坐标） |

计算着色器的 storage binding 按 SDL_GPU 约定编号：只读 storage buffer 从 set 0 起，读写
storage buffer 从 set 1 起，uniform 在 set 2。`gen_shaders.py` 对计算着色器生成的 MSL 按
uniform、只读 storage、读写 storage 顺序重排 buffer 索引，按采样纹理、只读存储纹理、
读写存储纹理顺序重排 texture 索引，并按 GLSL 声明顺序重排 sampler 索引，再与
`SDL_CreateGPUComputePipeline` 声明的数量核对。`gpu_alpha.comp`、`gpu_motion_batch.comp`、
`gpu_motion_surface.comp` 均生成 Metal MSL 并在 macOS 上以 `main0` 创建管线。

| 计算着色器 | 只读 storage（set 0） | 读写 storage（set 1） | uniform（set 2） |
|---|---|---|---|
| `gpu_motion_mesh.comp` | `InputData` | `OutputData` | `MotionMeshParams` |
| `gpu_motion_tween.comp` | `Jobs` | `Values` | `Meta` |
| `gpu_motion_physics.comp` | `Inputs` | `State`、`Wind`、`Outputs` | `Meta` |
| `gpu_motion_batch.comp`（Vulkan/Metal） | 采样器 `src0` 至 `src14`、`blendTable` | 图像 `dst` | `Batch` |
| `gpu_motion_surface.comp`（Vulkan/Metal） | 采样器 `source`、`blendTable` | 图像 `target` | `Surface` |

Windows（Vulkan）上历史实测通过；GPU-only 当前树只在 macOS 复跑。2026-12-22 新增的三个 MotionPlayer
计算着色器在 Windows x64 Debug、Vulkan（GTX 1650）通过单测。2026-12-30 在 macOS arm64 Metal
上为 `gpu_alpha.comp`、`gpu_motion_batch.comp`、`gpu_motion_surface.comp` 补齐 MSL 与
texture/sampler/buffer 槽位重排，`sdlgpu_tests` 241 项中 239 通过、2 跳过，
`motionplayer_blink_tests` 182/182 通过；Vulkan 路径本次未重跑。

## 验证与剩余边界

当前验证（2026-12-15 后续补齐，macOS arm64 Release）：`ctest` 502/502、SKIP 0；`-R sdlgpu` 6/6
（171 cases/9136 assertions）；10 条 integration runtime（新增 `colored-glyph-runtime` 与 Gray R8
单测）；Python `tests/python/smoke` 228/228；Windows 托管 CI 的 golden 换行、UTF-8 解码与
lavapipe 时延问题已修复（`colored-glyph-runtime` 与 Gray R8 用例随 macOS 本地复跑，Windows 待本轮
CI 复验）。此前基线（最终引擎 `5b5b8e11…`，macOS arm64 Release）的 `ctest` 498/498、`-R sdlgpu`
6/6（170 cases/9004 assertions）、9 条 integration runtime、steps 10/10 + 检查点 + 3 BMP sha、
motion 两档、window_parity 三场景 0/0、tslm `text_parity` 默认 exit 0、`run_steps tslm
--hash-set hash_mac` 13/13、`KRKR2_GPU_FORCE_UNAVAILABLE` 两宿主退出 1、`--renderer` 退出 2、
`KRKR2_GPU_PRESENT_FORCE_FAIL=1` 呈现失败退出 1 且正常窗口 `presenter=sdlgpu(metal)` 退出 0；
t29 最终字节验收 PASS 7/7、t31 review 通过。本轮未重跑真实游戏 steps/tslm 门限（无游戏副本），
代码路径以单测与 `colored-glyph-runtime` 覆盖。

- **golden 固化**（t16/t17）：原先以软件渲染管理器为 CPU oracle 的测试参考值存入
  `tests/unit/golden/`（142 个 `.bin`，约 1.64MB；t27/t30 未新增 golden 文件）；测试机制为
  `tests/unit/support/golden.h` 的 `golden::Bytes(AutoName(tag), …)`（`KRKR2_GOLDEN_RECORD=1`
  仅测试内录制，目录由 `KRKR2_GOLDEN_DIR` 指定）与 `support/cpu_texture.{h,cpp}`（测试专用纯 CPU
  纹理，替代软件管理器的非双驻留纹理）。sdlgpu 测试的 golden 覆盖 takeover_triangle、
  warp_snapshot_reuse、f1_coverage、sdlgpu_test、pixel_authority 等；t27/t30 新增的 SD 用例以
  tvpgl oracle 逐像素对拍和拒绝分类断言为主（不依赖 golden 文件）。
- **测试与工具迁移**（t9/t23）：`tests/` 与 `tools/` 中 `--renderer=software` 已归零；runtime 用例
  改为同 GPU 后端重复运行对比 + 脚本内 golden 常量；`gpu_authority_probe.py` 只剩
  `hardware`/`hardware-copy1`/`hardware-copy1-resize` 三个同后端档；`window_parity.py` 不再有
  `--renderer-left/right`，两侧都跑 GPU（跨运行确定性门限）；`text_parity.py` 两次运行标签为
  `gpu-a`/`gpu-b`（同一 GPU 后端）；`window_perf.py` 只有单一 `gpu` 档（删除了 `software`/
  `hardware_gpu_copy_*` 假标签）；`imageops_repro.py` 只有单一 `hardware` 配置，删除
  `--renderer`/`--profiles`/`--software-texture`（`--capture` 仍需 `KRKR2_ENABLE_UI_TEST_DRIVER=ON`）；
  `window_parity.py`/`cli_smoke.py` 对夹具先复制到临时目录再跑（`fixtures/blend-matrix` 与
  `fixtures/sd-transition` 带 `.gitignore` 兜底 `savedata/`），并断言夹具目录不被污染；`KRKR2_DBG_UP`
  上传调试探针与同帧回读批 API/计数已删除（t23/F3/F4）；新增供给上传失败重传单测（t23/F5）。
- **t27/t30 测试与采样时序**：sdlgpu_test 新增 9 条用例（SD 跨尺寸/偏移/_a/_d/别名/非 RGBA/拒绝
  分类、Fill NoColor/NoOpacity、错误纹理数、自拷贝分类），sdlgpu 聚合 161→170 cases（8831→9004
  assertions），全量 ctest 489→498。`text_parity.py` 默认 `--lead` 由 60 改 180（t27/t30）：tslm
  标题 crossfade 后对话文本约 150 帧才出现，60 帧时前 3 个采样区域仍空白、会被 `min_text_pixels`
  判据直接判失败；`--lead` 仍可覆盖，C1 判据/阈值未改；`tools/trace/README.md` 记录了该默认值及理由。
- **2026-12-15 Phase 0/2–6（本地验证，未推送 CI）**：传输归因（`uploadSources`/`readbackSources`）、
  惰性 GPU-only `Texture` CPU 镜像与全尺寸镜像释放、`Copy9Patch`/翻转/`Layer.light`/
  `Layer.gaussianBlur` GPU 化、插件与 motionplayer 矩形 staging、Gray/RGBA 字形图集与重打包
  staging 已落地。本地 macOS arm64 Release：`ctest` **508/508**、0 failed、SKIP 0；Python
  `game-smoke` 单测 228/228（Python 3.13）。`colored-glyph-runtime`、`pixel-authority-runtime`
  等 10 条 integration runtime 均通过；新增单测 `Copy9Patch stretches a gradient patch byte-exactly`
  （CPU 录制的 golden 逐字节对比）、`GPU light contrast and gaussian blur match the CPU formula`、
  `Layer bitmap flips stay on the GPU and match the scanline swap`、staging 基址/读矩形、RGBA 字形
  图集。tslm 基准（`gpu_authority_probe.py --config hardware --hash-set hash_mac`）13/13 通过，
  `uploads=253`/`272MB`、`readbacks=437`/`1129875KB`、`rectUploads=9`、`rectReadbacks=4`、
  `snapshots=2758`、`fallback total=0`、`compose=0`、`takeover=9`；与 t29 基线
  （`uploads=253`/`272MB`、`readbacks=431`/`1144373KB`、`rectReadbacks=107`）相比上传不变、
  矩形回读 107→4，未知桶的 9 次 CPU 修改重传为历史已有（t29 同值）。tslm golden 的 macOS
  `hash_mac` 因 `4951486` 的 `AlphaBlend_d` 早退修正而重采（旧 golden 是修正前 GPU 管线差 1
  的产物）；Windows `hash` 字段尚未重采。未重跑 nekopara（motionplayer 动画问题导致画面 hash
  非权威）、Windows/Linux CI。
- **独立 `platform` 范围**：`texture_presentation_tests` 覆盖带 padding/负 pitch 的行访问、压缩行
  回调、替换源所有权与析构释放；与输入、帧推进、帧钩子、主线程消息及渲染配置同属 `platform`
  独立范围（具体注册数用 `ctest -N -L platform` 查看）。
- **历史验证记录**（Cocos 时代，仅追溯）：`docs/subsystems/render-presentation.md` 早期文本、
  [render-presentation-boundary](../../.agents/notes/implemented/simplification/2026-11-20-render-presentation-boundary.md)、
  [gl-host-boundary](../../.agents/notes/implemented/simplification/2026-11-20-gl-host-boundary.md)
  等；当前画面描述只有 RGBA/SDL_GPU，Cocos 适配已删除。

### CPU 保留清单与已知限制（t19/t20）

CPU 侧只保留以下辅助职责（**不是渲染后端**）：

- **位图存储**：`tTVPBitmap`、`CpuTexture2D`（`HybridTexture` 的 CPU 镜像、按需物化）；
- **资源供给**：纹理上传/下载、`CreateTexture2D` 的静态像素/位图引用；
- **解码**：`GraphicsLoader`/图片解码/字体光栅化（含字形图集页的 CPU 写入）；
- **脚本回读**：`GetPoint`/扫描线/`mainImageBuffer*`/存档缩略图；
- **CPU 图像算法**：`ImageOps`（整像素实现是独立 CPU 库/测试 oracle；GPU 后端只复用轴系数、
  Cubic 表与单应求解）、tvpgl 的 CPU 函数（多数混合函数只作测试 oracle；部分仍被 `extrans`、
  TLG、字体、`layerExImage` 使用）、插件 `layerExImage`/`shrinkCopy`/`layerExBTOA` 等 CPU 滤镜、
  `layerExDraw` 的 blend2d 渲染——均为既有的位图存储/显式像素边界，不新增引擎 CPU 合成路径。
  不是所有插件都走矩形 staging：`layerExDraw`、`extrans`/`extNagano` 与 `Copy9Patch` 边缘解析
  仍会整层/扫描线物化，见[渲染后端架构与演进路线](render-backend-architecture.md)；
- **纯语义查询**：`IsSoftware()`（true）、`IsGpuComposited()`（true）、`CanAccessLayerPixels()`（true）。

已知限制与遗留：

1. **`SoftwareTexture` 压缩存储**（`halfline`/`lz4`/`lz4+tlg5`）随软件纹理家族删除而失效：相关 CLI
   选项与设置字段已删除，内存布局统一为普通位图。
2. **文字资源供给上传**：历史基线中文字尺寸位图首传占最大头；2026-12-15 后续补齐已把 Gray 与
   彩色（RGBA）字形都接入页式图集（按 `Identity` 缓存），重复字形不再上传。图集关闭、放不下或
   走 `KRKR2_GPU_TEXT_FAST` 对照路径时仍回退每字形单纹理上传（`TextCompose` 归因）。
3. **CPU 镜像释放无尺寸阈值**：GPU 落笔后所有尺寸都释放并按需物化；旧 1MB sweep 只作历史记录。
4. `scene_matrix` 有 9 个方法无 live scene（见上），是既有覆盖缺口；`AlphaBlend_SD` 只有算子级
   证据。
5. **低优先遗留（t31 review 低优，不影响通过）**：`TryGpuSdBlend` 对非 SD 的 2 纹理调用 guard
   仍无分类（`TryGpuCopy` 直接转发，属非标准调用形状）；`TryGpuFilter` 源矩形零尺寸仍记 `scale`
   （可改 `geometry`）。`device` 类别无自然故障设备单测，通过代码审查 + `[gpu] 设备失败` 日志路径
   核对；几何/翻转分类有单测覆盖。`takeover_probe_test.cpp` 的 `kKinds` 汇总数组现已含全部类别。
6. **未验证平台 / 跨平台呈现验证缺口**：Windows/Linux/Android 未在 GPU-only 当前树复跑，SDL_GPU
   swapchain 未验证；所有平台代码现已统一走 SDL_GPU swapchain，窗口 `SDL_Renderer` 呈现路径与
   `KRKR2_GPU_PRESENT` 开关已删除（失败即硬退出）。平台验收前不得声明四平台 GPU 呈现完成。
   真实 GPU 设备故障只通过
   `KRKR2_GPU_FORCE_UNAVAILABLE=1` 模拟入口验证；`KRKR2_GPU_PRESENT_FORCE_FAIL=1` 为呈现失败诊断
   注入。
7. **工具限制**：`imageops_repro.py --capture` 需 `KRKR2_ENABLE_UI_TEST_DRIVER=ON` 测试构建（t29
   按 captain 口径记工具限制，Release 以非 capture 单配置 exit 0 为证据）；`run_steps tslm` 不带
   `--hash-set hash_mac` 会因 macOS 字体栈 golden 在 `dialog` 检查点失败（既有事实，非回归）。
8. 残留清理：`cpp/core/visual/RenderManager_software.h` 已删除；无消费者的
   `--software-draw-thread`/`--software-texture` 设置及其字段已删除；`cpp/plugins/layerExBase.hpp`
   与 `SdlGpu*.{h,cpp}` 的过期"回退软件/像素权威仍在 CPU 镜像"注释已同步为现状。

## 最终窗口截图

`host/app/FrameCapture.h` 提供 `TVPCaptureHostFrame(path, completion)`，头文件仅使用标准 C++。
历史实现中，Cocos 宿主在 `environ/cocos2d/CocosFrameCapture.cpp` 沿用后端原有帧边界和异步保存
完成通知（该目录已删除）。自制场景驱动必须等待本轮唯一序号的保存回执，截图包含窗口/UI，不能以
Layer BMP 代替。模态呈现当时由 `environ/cocos2d/CocosModalFrame.cpp` 接入 Cocos，帧钩子、绘制和
交换缓冲的次序由 `event/FrameStep.cpp` 驱动。

## 渲染配置与宿主服务

`visual/render/TextureStorageSettings.h` 定义标准 C++ 配置读取接口、纹理存储枚举与旧纹理上限策略；
`visual/render/RenderHost.h` 声明配置、内存压力、日志、提示框与本地化服务。
具体适配在 `host/app/RenderHost.cpp`，渲染器不再直接包含配置管理器、Platform 或 WindowImpl。

配置管理器读取缺省值时会写回配置，因此各键仍在原调用时机按需读取，不生成全量快照。
`--software-texture` 已随设置字段删除，GPU-only 下统一使用普通位图存储（见已知限制 1）；
存储工厂继续在管理器构造时选定，没有新增热更新。纹理上限保留设备值小于 1024 时允许配置覆盖的
旧规则，MSVC 仍读取但忽略 GL 扩展开关。11 个扩展名改用有序数组遍历，避免跨结构体成员作指针迭代。

显式测试驱动记录实际管理器、选中存储工厂、纹理上限与 copy_image 能力，不额外读取配置。
GPU-only 下 `imageops_repro.py` 只有单一 `hardware` 配置（t23/F2 删除了 `--renderer`/`--profiles`/
`--software-texture` 与 `imageops-renderer-*.txt` 标记）：默认路径先从 BMP 重载静态源检查像素，再执行
算法与正常退出；`--capture` 仍需 `KRKR2_ENABLE_UI_TEST_DRIVER=ON` 的测试构建（需要实际窗口，会
检查实际管理器为 hardware、capture 回执与画面色块）。Linux CI 在 Mesa lavapipe 下运行该探针。
诊断表示选中的工厂，不能证明每张纹理均采用某种内部编码；ETC2/PVRTC 未作设备运行验收。

历史（双后端期）八配置矩阵在 Windows/Linux 均通过，各含 15 项 Cocos 契约；三平台独立范围各 42 项
通过，Android ARM64 完整 APK 编译/打包及 ABI/依赖核验通过。具体源码、早期编译失败与修正、产物
哈希见 [实施记录](../../.agents/notes/implemented/simplification/2026-11-20-render-host-services.md)
和[报告](../../.agents/reports/render-host-services-2026-11-20.json)。

## Visual 构建依赖

`core_visual_module` 直接声明 FreeType、PNG、WebP、JXR、libjpeg-turbo、lz4 等依赖；Cocos 的直接
引用已移除。GPU-only 收尾已完成 GL 清理（t3/前序批次）：`cpp/core/visual/CMakeLists.txt` 不再
链接 GLEW/OpenGL 与 GLES/EGL，`visual/gl/` 与 `visual/ogl/` 已改名为 `visual/render/blend/` 与
`visual/image/texturecodec/` 并同步 CMake/包含；全树无 `gl*` 调用与 `SDL_GL_*`。`vcpkg.json` 已剔除
GLEW/OpenGL 清单项。默认字体由 `visual/font/SystemFonts_*` 发现系统字体，不再读取随包资源。
PVRv3 加载继续使用引擎已有的文件头，CPU 的 PVRTC 解码通过宿主调用原有解码器。
TJS 的虚拟屏幕继续报告 2048×2048，桌面原点为 (0, 0)。

软件半行纹理使用独立 xxHash 的 `XXH32`，原输入字节范围、种子及去重行为保持一致（字体的半高
去重行回调仍保留）。运行验证与构建产物见
[实施记录](../../.agents/notes/implemented/simplification/2026-11-21-visual-build-boundary.md)。

## 视频覆盖层

`visual/video/VideoPresentation.h` 定义同步借用的紧密排列 YUV420P 三平面和以左上为原点的目标矩形。
FFmpeg 播放器负责帧队列、PTS、跳帧与脚本回调。当前 SDL3 宿主负责视频叠加层呈现：这条路径是
「CPU 转 RGBA → GPU 纹理 → 单 pass 内 `PresentIntoPass` 叠加」，与主画面共用 letterbox 变换。
播放和停止控制画面 Sprite 的显隐，脚本 `visible` 控制其根节点。

游戏内 `VideoOverlay` 的 overlay、mixer 和 MFEVR 路径共用窗口呈现工厂。

Linux 测试构建可用 FFmpeg 生成 YUV420P 双彩图，驱动 TJS 覆盖层播放、关闭、重开和退出。
探针通过显式启用的宿主截图驱动等待每次保存回执，核对左右颜色及覆盖区外的背景像素。

```sh
LIBGL_ALWAYS_SOFTWARE=1 ALSOFT_DRIVERS=null xvfb-run -a \
  python tests/smoke/repros/video_repro.py out/linux/release/bin/krkr2/krkr2 out/linux/video-runtime
```

跨平台构建、截图采样和复测结果见[视频呈现实施记录](../../.agents/notes/implemented/simplification/2026-11-22-video-presentation-boundary.md)。
