# 纹理呈现与宿主截图边界

> 2026-11-27 状态：当前构建 Windows/Linux/macOS/Android SDL3。Cocos 宿主及其专属测试属历史记录。
> 下文中的 Cocos 适配过程和验收属于历史记录；当前运行入口见[桌面运行时](native-runtime.md)。

`visual/RenderManager.h` 的 `iTVPTexture2D::GetPresentationFrame()` 返回
`visual/TexturePresentation.h` 中不依赖 Cocos/TJS 的画面描述。
CPU 渲染器不创建 Cocos 纹理；历史的 Cocos 宿主曾通过 `environ/cocos2d/CocosTexturePresentation.*`
消费该描述（该目录已随 Cocos 删除）。

## 画面描述与所有权

- `RGBAFrame` 借用 RGBA 字节、物理宽高与带符号行距；可提供行读取回调，供半高去重行直接上传。
  数据只在同步上传期间有效，不允许保留行指针。连续布局整块上传，非连续布局逐行上传。
- `OpenGLFrame` 借用当前共享 context 中的 GL 名字与物理宽高，禁止宿主删除该 GL 名字。
  当时的 Cocos 包装器持有源 `iTVPTexture2D` 引用，同尺寸换源时先保留新源，再释放旧源；
  销毁包装器先清空其 GL 名字，随后释放源引用，实际 GL 删除继续由渲染器承担。
- `SdlGpuFrame` 借用 `SDL_GPUTexture*` 与创建它的 `SDL_GPUDevice*`，宽高为物理尺寸，宿主不得释放
  该纹理。SDL_GPU 的纹理属于创建它的设备，所以真正的零拷贝要求源纹理与宿主命令缓冲同设备；
  现在全进程只有一台 `SDL_GPUDevice`，见[共享设备与多窗口](#共享设备与多窗口)。
- CPU 上传纹理与借用 GL 纹理用不同类型识别，不能把借用的 GL 名字当作 CPU 上传目标。
  CPU 纹理按实际上传尺寸复用，避免原先比较逻辑宽度、分配 pitch/4 宽度导致的反复分配。
- 描述中的宽高是物理存储范围；可见裁剪与缩放仍由 `GetWidth/GetHeight/GetInternalWidth/GetInternalHeight/GetScale`
  和现有窗口 Sprite 处理。宿主每次交帧重新核对逻辑裁剪和缩放，不能以包装纹理地址未变为由跳过。静态 CPU 路径保留 pitch/4 的物理宽度；半高路径保留实际压缩行数。
  本接口延续已有 RGBA 呈现，不新增 Gray/RGB 呈现或颜色空间转换。

这些操作继续在原渲染线程/context 上执行；这里没有新增跨线程上传队列。

## 内建渲染器注册

`RenderManager.cpp` 的内建注册器同时引用软件和 OpenGL 工厂；OpenGL 工厂实现在
`ogl/RenderManager_ogl.cpp`。显式函数引用保证普通静态库链接保留该对象，
不能仅依赖 OpenGL 翻译单元内的静态构造器，或依赖测试驱动的诊断函数引用。
注册阶段只保存工厂地址；创建管理器及 GL 初始化仍在首次实际请求时执行。
位图持有的纹理指针从空值开始，构造期间的渲染器异常可安全展开。

`RenderCleanup.h` 的 `TVPRecycleRenderTexturesOnExit()` 只检查工厂中已经成功初始化的管理器，
不通过默认管理器查询触发创建。Windows/Android 的退出回收调用该入口；未知渲染器配置不能在退出时被再次初始化。
可选 `KRKR2_ENABLE_SCRIPT_SMOKE=ON` 注册 `renderer-error-runtime`，由自制脚本捕获未知渲染器错误，
再从 `AfterStartup.tjs` 请求退出，要求无强停且退出码为 0。脚本启动执行期间的 `System.exit` 原本不会退出，
因此不能将启动脚本里的即时退出当作这条清理路径的验收。

## SDL_GPU 呈现转正（macOS 默认开启）

行为变化：此前窗口只能用 `KRKR2_GPU_PRESENT=1` 试开 SDL_GPU 呈现，默认始终是 SDL_Renderer；
现在 macOS（Cocoa 视频驱动）上 `renderer=hardware` 直接走 SDL_GPU swapchain，不需要环境变量，
`renderer=software` 与其余平台仍走 SDL_Renderer：

| 情况 | 呈现路径 |
|---|---|
| macOS + `renderer=hardware`，未设 `KRKR2_GPU_PRESENT` | SDL_GPU swapchain（默认） |
| 任意平台设 `KRKR2_GPU_PRESENT=1` | SDL_GPU swapchain（其他平台按此选开） |
| `KRKR2_GPU_PRESENT` 为 `0`/`false`/`off`/`no` | 退回 SDL_Renderer，与转正前一致 |
| 设备创建或 `SDL_ClaimWindowForGPUDevice` 失败 | 记 warn 日志后退回 SDL_Renderer，配置不改写 |

判定与回退在 `cpp/core/environ/sdl3/SdlHost.cpp` 的 `GpuPresentRequested()`；GPU 模式与全进程
唯一的一台 `SDL_GPUDevice` 绑定（多窗口共用，见[共享设备与多窗口](#共享设备与多窗口)），
同一个窗口不能同时挂 SDL_Renderer 和 swapchain。

所有布尔开关共用同一套取值语义（`cpp/core/environ/sdl3/EnvSwitch.h`，单测在
`tests/unit-tests/core/environ/sdlgpu/sdlgpu_test.cpp`）：

| 取值 | 含义 |
|---|---|
| 未设置、空串、纯空白 | 按该开关的默认值 |
| `0` / `false` / `off` / `no` | 关闭（大小写不敏感，允许首尾空白） |
| 其他任何非空值（含 `1`/`true`/`on`） | 开启 |

默认值：`KRKR2_GPU_COPY`、`KRKR2_GPU_TEXT_FAST`、`KRKR2_GPU_DEBUG`、`KRKR2_GPU_STATS`、
`KRKR2_CAPTURE_OVERLAY` 默认关闭；`KRKR2_GPU_AUTHORITY` 默认跟随 `KRKR2_GPU_COPY`（GPU 合成为权威时开，
显式 `0` 可关）；`KRKR2_GPU_PRESENT` 在 macOS + `renderer=hardware` 时默认开启，其余情况默认关闭。
`KRKR2_GPU_TEXT_FAST` 是文字快速路径的对照开关，默认关闭 = 走 `ApplyColorMap` 族慢路径
（原因与数据见[文字快速路径与能力查询](#文字快速路径与能力查询)）。
`KRKR2_CAPTURE`、`KRKR2_CAPTURE_REFERENCE`（输出路径）、`KRKR2_CAPTURE_FRAMES`、
`KRKR2_CAPTURE_SIZE`、`KRKR2_AUTOKEY`、`KRKR2_AUTOCLICK` 是**值型**变量，不做布尔归一化，
设置了才有对应行为。

合成侧另有一个开关：`KRKR2_GPU_COPY=1` 打开 Fill/Copy 与混合算子的按名接管，未打开时
`hardware` 是"软件合成 + GPU 呈现"，引擎软件帧与软件后端一致。三类绘制**不受**该开关限制：
`AlphaBlend_d`、Linear/Cubic 权重重采样、`ApplyColorMap` 族文字合成——它们不接管就得把整条绘制
丢给软件，属后端一致性能力而不是可选加速。两个开关互相独立——关呈现不影响合成接管，反之亦然。

GPU 合成为权威时还有一层纹理生命周期（`KRKR2_GPU_AUTHORITY`，默认跟随合成开关）：
上传或 GPU 绘制之后，引擎的 CPU 镜像可以释放，只有真正需要 CPU 像素时（脚本
`getPixel`/插件写扫描线/截图/无头帧哈希）才重新分配并整幅下载；共享位图与静态图像缓存
纹理不参与释放。不做局部同步——同一张纹理只有一个权威副本。关掉该开关会退回"CPU 镜像
常驻"，用于排查插件兼容问题。

**默认值仍是关闭**：在 macOS 上 GPU 合成的端到端每帧时间仍高于软件合成（2026-12-11 复测：
无头 `steps.json` 全程 1.4–2.0 倍、窗口 600 帧不优于软件；此前版本的 2.2–2.5 倍主要来自整层回读
与上传，已被上传缓冲复用、子矩形接管与权威纹理消除大半），没达到"端到端不明显劣于软件"的翻转门限。判定数据、口径与翻转触发条件见
[GPU 合成转正判定](../../.agents/notes/proposed/architecture/2026-12-09-gpu-composite-flip-decision.md)。
关闭语义与其他布尔开关一致（`0`/`false`/`off`/`no` 都能关），见上面的取值表。

GPU 模式下 `renderer` 为空，依赖它的三处能力改为自带实现：等比留边（`Device::PresentInto`，
缩放居中规则与 `SDL_LOGICAL_PRESENTATION_LETTERBOX` 一致）、窗口↔图层坐标换算
（`LayerPoint`/`WindowPoint` 自行换算，不再调用 `SDL_RenderCoordinatesToWindow`；
**输入映射用逻辑坐标 `SDL_GetWindowSize`**——SDL 鼠标/触摸事件是 points，
Retina 2x 下与 `SDL_GetWindowSizeInPixels` 差一倍，混用会让点击落到左上方向约一半的位置；
纯函数与单测在 `cpp/core/environ/sdl3/WindowMapping.h`、`window_mapping_test.cpp`）、
视频叠加层与虚拟光标（视频帧先经 `SDL_ConvertPixelsAndColorspace` 转 RGBA 再上传，BT.601
limited 系数与 SDL_Renderer 的 YUV 着色器相同；光标预生成带透明边缘的小 RGBA 纹理按 alpha
叠加，几何与 `SDL_RenderLines` 一致）。引擎交来 CPU 帧（软件合成，或 `renderer=software` 却显式
开启 GPU 呈现）时，宿主先把整幅帧上传成 GPU 纹理，`RGBAFrame` 的行读取器与负 pitch 都支持。

每帧提交用 `SDL_SubmitGPUCommandBufferAndAcquireFence` 取 fence 但不当场等待，下一帧开头由
`RetireGpuFrame()` 回收；覆盖或释放纹理、放开引擎源纹理之前必须先等它完成。窗口销毁按
「等上一帧 fence → 释放本窗口纹理 → `SDL_ReleaseWindowFromGPUDevice` 解绑窗口」顺序回收；
设备本身归全进程所有，不在关窗时销毁。

自证与诊断：第一次拿到 swapchain 时记一行 `sdlgpu present: swapchain format=<枚举> size=WxH`；
`KRKR2_GPU_DEBUG=1` 打开 SDL_GPU 验证层。窗口呈现对拍的判据、命令与视频叠加层例外见
[游戏与交互测试](../guides/game-testing.md#窗口呈现对拍有头)。

## 着色器生成与 descriptor set 约定

着色器在构建期由 `cpp/core/environ/sdl3/gen_shaders.py` 编成 SPIR-V 与 MSL 后内嵌，运行时不依赖
glslang/spirv-cross。工具来自 vcpkg 的 `glslang`（host + `tools`）与 `spirv-cross`，查找在
`cpp/core/environ/CMakeLists.txt`：manifest 模式不设置 `VCPKG_HOST_TRIPLET`，宿主工具仍落在默认宿主
三元组目录，所以提示路径除了 host/target 三元组还按 `vcpkg_installed/*/tools` 补齐；缺工具时生成空桩，
`Supported()` 为假，`hardware` 整体退回软件。

生成的 MSL 按 8000 字节分块写成相邻字符串字面量：MSVC 单个字面量上限 16380 字节（C2026），
整段写会编译失败。

**片元阶段的资源必须落在 set 2/3**：SDL_GPU 的 Vulkan 后端按 `descriptorSetLayouts[0..3]` 依次装
顶点采样器、顶点 uniform、片元采样器、片元 uniform，SPIR-V 里写错 set 在 Metal 上照常工作
（MSL 只有 texture/buffer 索引），在 Vulkan 上则绑不上、采样读到 0。另外 `binding` 编号必须与 C++ 侧
`SDL_BindGPUFragmentSamplers` / `SDL_PushGPUFragmentUniformData` 的顺序一致——那套顺序同时决定
spirv-cross 给 MSL 分配的索引，两边改动要一起看。当前对应关系：

| 着色器 | 采样器 binding | uniform binding |
|---|---|---|
| `gpu_texture.frag` | `uTexture` = 0 | — |
| `gpu_blend2.frag` | 表 `uOpacityOnOpacity`=0、`uNegativeMul`=1，`uSrc`=2、`uDst`=3 | `RectParams`=0、`Params`=1 |
| `gpu_colormap.frag` | 两张表 = 0/1，`uMask`=2、`uDst`=3 | `RectParams`=0、`Params`=1 |
| `gpu_resize.frag` | 权重表 `uWeights`=0、源 `uSrc`=1 | `ResizeParams`=0、`ResizeExtent`=1 |
| `gpu_fill.frag` / `gpu_rect.vert` | — | 片元 `Fill`=0 / 顶点 `Transform`=0（顶点在 set 1） |

Windows（Vulkan）上这 59 个 `sdlgpu_tests` 用例已实测通过，Intel UHD 630 与 GTX 1650 两种驱动结果一致。

## 共享设备与多窗口

引擎合成与宿主呈现现在共用**同一台** `SDL_GPUDevice`，跨设备采样（SDL 定义为未定义行为）只剩
CPU 帧上传这种同一设备内的传输：

| 用途 | 设备来源 | 位置 |
|---|---|---|
| 引擎合成（纹理、命令缓冲、混合） | `AcquireSharedDevice()` 借用的共享设备 | `cpp/core/environ/sdl3/SdlGpuRenderManager.cpp` |
| 窗口呈现（swapchain、视频、光标） | 同一台共享设备 | `cpp/core/environ/sdl3/SdlHost.cpp` |
| `renderer=hardware` 的启动探测 | 同一台共享设备（不再另建） | `cpp/core/environ/RenderHost.cpp` |

所有权与寿命：

- 设备由**首次使用者**通过 `AcquireSharedDevice()` 创建（`krkr::sdl::gpu::Device`），对象由 GPU 模块
  持有并活到进程结束，纹理与窗口只借 `Device*`；首次创建用互斥量串行化，创建失败后不再重试。
- SDL 句柄由 `ResetSharedDevice()` 销毁，内部先 `SDL_WaitForGPUIdle` 再释放缓存管线与设备，
  因此调用前必须保证已没有窗口或纹理在用它。
- 引擎退出可能直接结束进程（`System.exit()` 与关掉最后一个窗口都会走
  `tTVPApplication::Run → TVPSystemUninit → TVPExitApplication → exit()`），宿主 `Run()` 的尾部
  不一定执行；所以释放挂在引擎的 at-exit 链上（`TVP_ATEXIT_PRI_CLEANUP`，排在其他清理之后），
  headless 与窗口两条路径因此对称。窗口宿主的 `Run()` 尾部与 headless 的 `Run()` 尾部也各调用
  一次 `ResetSharedDevice()`，重复调用是空操作。退出路径的证据与 at-exit 位置的理由见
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
- 三种配置的设备计数：`renderer=hardware`（合成，必要时加呈现）=1；`renderer=software`=0；
  `renderer=hardware` + `KRKR2_GPU_PRESENT=0`=1（只有合成设备，无 presenter 行）。

共享设备不改变呈现可观察行为：窗口对拍仍是超阈 198/3543040（0.006%）、引擎软件帧逐像素一致
（判据与命令见[游戏与交互测试](../guides/game-testing.md#窗口呈现对拍有头)）。

## 合成覆盖率与已知缺口

回退不是静默的：`cpp/core/environ/sdl3/SdlGpuRenderManager.cpp` 在"决定回退软件"的路径上按八类记账
（`scale`/`areaScale`/`notHybrid`/`missingOver`/`geometry`/`noColor`/`noOpacity`/`flip`），首次命中打一行
`[gpu] 回退 <方法>：<原因>`，`KRKR2_GPU_STATS=1` 退出时再打
`[gpu-fallback] summary total=… scale=… areaScale=…` 与逐类方法名列。`areaScale` 单列是为了让
"Area 的变长权重表还没接管"在汇总里直接可见，不与几何拒绝混算。未实现的算子不计入回退
（那是"未支持"，由 `tools/trace/scene_matrix.py` 如实标注），避免掩盖真正的阻断点。

`AlphaBlend_d` 与 `ConstAlphaBlend_SD*` 曾经只接受整张绘制（tslm 13 步里合计 1141 次几何类
回退）。现在两条都改用 `MakeBlendRegion`（viewport＋scissor＋源原点＋矩形尺寸），局部矩形直接
接管，回退降到 0；剩下的是尺寸不一致但不满足接管条件的 `Copy`（缩放交给软件）。

### 缩放（StretchType）的接管范围

`Layer.stretchCopy` 的 `StretchType` 在软件侧按 `TVPImageOps::Interpolation` 解释
（`Nearest=0, Area=1, Linear=2, Cubic=3`，见 `cpp/core/visual/RenderManager.cpp` 的 `OperateRect`）：

| 类型 | GPU 行为 |
|---|---|
| `stNearest`(0) | 既有路径不变：1:1 复制/翻转接管；源与目标尺寸不等时按 `scale` 回退软件（`KRKR2_GPU_COPY=1` 才进这条派发） |
| `stFastLinear`(1，Area) | **回退软件**并记 `areaScale`：每个目标像素可能覆盖任意多条源列/行，权重表变长，整数倍缩小还走另一套整数累加 |
| `stLinear`(2) / `stCubic`(3) | **接管**：先按与软件同源的 Q11 权重表重采样到独立暂存纹理，再把它当 1:1 源交给既有混合算子，与软件"先 Resize 再 DoRender"同序；包含 `dst==src` 自拷贝（不再被"无操作"短路吞掉） |

权重与偏移在 CPU 侧用与 `cpp/core/imageops/ImageOps_native.cpp` 同一份生成代码算成 Q11 定点，
`shaders/gpu_resize.frag` 只做加权求和（cubic 的浮点前缀与整数尾部分支按行内字节下标逐位复刻）。
单测以 `TVPImageOps::Resize` 为 oracle，11 组几何逐通道差 0；管理器级用 `TakenOverOnGpu` 与
`WeightedResampleDrawCount` 正证据，避免"两边都走软件"时像素对比假通过。接管不受
`KRKR2_GPU_COPY` 限制（与 `AlphaBlend_d`、文字合成同类）；每次缩放绘制多一次权重表上传 submit，
本轮未做权重表缓存。

### 单源 SD 混合：`AlphaBlend_SD` 已接线但引擎无调用点

软件侧 `AlphaBlend_SD` 是 `tTVPRenderMethod_BltWithOpa_SD`（`cpp/core/visual/RenderManager.cpp`），
`PartialFill` 调 `FuncWithOpa(dst, dst, src, w, opa)`——**单纹理 Blt，目标行自己当 src1**，与
`ConstAlphaBlend_SD*` 的双纹理 TransBlt 不是一套 ABI。GPU 侧因此把它接到读目标快照的单源
dstBlend（`LookupDstBlend` → `SdlGpuRenderManager.cpp` 的 TryGpuCopy dstBlend 分支 →
`gpu_blend2.frag` case 30）：`d + (s-d)*opa>>8`、alpha 位按掩码丢弃，与软件 `TVPConstAlphaBlend_SD_c`
同式。算子级单测对 tvpgl oracle 实测逐通道差 0，并有 `[gpu] 接管 AlphaBlend_SD` 日志取证；
但引擎当前不产生这条调用（转场只用 `ConstAlphaBlend_SD*`），所以只有算子级证据，
`tools/trace/scene_matrix.json` 仍标 blocked。

### 文字快速路径与能力查询

`iTVPRenderManager::IsGpuComposited()`（`cpp/core/visual/RenderManager.h`）只回答"这一笔能否交给
GPU 合成"，默认 `!IsSoftware()`，注释写明"报真不代表像素权威搬去 GPU"；`hardware` 覆写为真，
`IsSoftware()` 仍如实转发软件管理器（见 [IsSoftware() 转发的影响面](../../.agents/notes/proposed/architecture/2026-12-09-issoftware-forwarding.md)）。
`LayerBitmapImpl.cpp` 的 `fastGPURoute` 改用该查询，并要求 `KRKR2_GPU_TEXT_FAST=1`（默认关）与
`ogl_accurate_render` 关闭。

默认关闭的原因：快速路径先 `TVPConvertAlphaToAdditiveAlpha`，`AlphaBlend_a` 内部再做一次
`alpha_to_premulalpha`（`cpp/core/visual/tvpgl.cpp:708-728` → `TVPAddAlphaBlend_a_d/_a`），RGB 被乘两遍
覆盖率；慢路径 `ApplyColorMap_d` 走 sopa 表，两条路径**都**改写目标 alpha、只是公式不同，实测差异
全在 RGB。text-clip-alpha 夹具上默认配置两后端 `max_delta=0`，打开开关后为 40 灰阶、2.762% 像素
超 C1 阈值，因此只作对照、不开默认。另注：`AlphaBlend_a` 与 `PerspectiveAlphaBlend_a` 在引擎里是
同一方法实例（名字被后者覆盖），快速路径的绘制在管理器中显示为 `PerspectiveAlphaBlend_a`，
该名字未从 `KRKR2_GPU_COPY` 放开，以免同时改到 layerExPerspective 的默认路径。

矩形尺寸必须显式传给着色器：双采样算子的目标快照纹理是"只增不减"复用的
（`Device::SnapshotScratch`），绘制矩形可能只是它左上角的一小块。`Blend2Draw` 把矩形尺寸放进
`Rect2.zw`，`gpu_blend2.frag` 用 `abs(srcExtent)/dstExt` 算源采样步长；目标 UV 仍按快照纹理
尺寸换算（快照内容位于纹理左上角）。用 `textureSize(uDst)` 代替矩形尺寸会把源采到左上角一小块
——标题页按钮高光就是这样画错的，逐像素回归用例与定位过程见
[macOS SDL_GPU 稳定化过程记录](../../.agents/notes/proposed/architecture/2026-12-09-macos-gpu-stability.log.md)。

其它已知边界（不修，但不沉默）：

- **`SdlGpuFrame` 的尺寸已核对**：`cpp/core/environ/sdl3/SdlHost.cpp` 消费帧时除 `device` 外还比较
  `width/height` 与源纹理，不一致就退回软件帧并记一行日志（`1d0c1c9`）。呈现的 viewport 由图层
  尺寸与 letterbox 算出，`gpu_texture.frag` 不读尺寸字段。
- **Area 缩放的变长权重表**未接管，见上面 `stFastLinear` 行；`areaScale` 计数让它保持可见。
- **模板（stencil）与渲染目标切换**未实现：`Begin/EndStencil`、`SetRenderTarget` 转发软件；
  要接管需先重做 GPU 权威模型与 motionplayer 的方法集。
- **旋转 / 任意四边形 / 透视**未接管：软件用 double 逐像素映射，GPU 只有 float，逐位对齐不成立；
  只有退化成轴对齐矩形的四边形走 GPU（`TryRectTriangles`/`TryRectPerspective`）。
- **字形图集（方案 B）**未启动；`KRKR2_GPU_COPY` 默认值未翻转，判据见
  [GPU 合成转正判定](../../.agents/notes/proposed/architecture/2026-12-09-gpu-composite-flip-decision.md)。
- **Windows / Linux / Android** 的 GPU 呈现与合成未在本轮运行验证（macOS arm64 是本轮唯一实测平台）。

变更说明的位置：仓库没有 CHANGELOG 一类文件，本轮（GPU 合成、呈现转正、两开关语义）的变更说明
就落在本页与 [macOS 桌面宿主](macos-sdl3.md)；不新造独立的变更文件约定。若将来需要按版本发布
说明，应单独决定格式与位置，不要在这里临时建一个。

## 最终窗口截图

`environ/FrameCapture.h` 提供 `TVPCaptureHostFrame(path, completion)`，头文件仅使用标准 C++。
历史实现中，Cocos 宿主在 `environ/cocos2d/CocosFrameCapture.cpp` 沿用后端原有帧边界和异步保存完成通知（该目录已删除）。
自制场景驱动必须等待本轮唯一序号的保存回执，截图包含窗口/UI，不能以 Layer BMP 代替。
模态呈现当时由 `environ/cocos2d/CocosModalFrame.cpp` 接入 Cocos，帧钩子、绘制和交换缓冲的次序由 `event/FrameStep.cpp` 驱动。

## 验证与剩余边界

独立 `platform` 测试范围新增 `texture_presentation_tests`，覆盖带 padding/负 pitch 的行访问、
压缩行回调、先保留替换源后释放原源、相同源复用与析构释放。与输入、帧推进、帧钩子、主线程消息及渲染配置共 52 项，仅依赖 Catch2 和系统线程库。
真实 Window/Layer 验证使用[自制图像场景](../../tools/game-smoke/repros/fixtures/imageops/README.md)，
同时检查算法图与五轮换图的实际管理器、像素、窗口截图及正常退出。

通用呈现接口和 `visual` 源码不直接引用 Cocos，完整引擎仍通过宿主实现窗口、呈现和资源读取。
OpenGL 后端通过 `visual/GLHost.h` 访问宿主状态缓存、视口和 context 重建订阅；
历史的 Cocos 调用集中在 `environ/cocos2d/CocosGLHost.cpp`（已删除），公共头仅使用标准 C++。
28处缓存调用的顺序不变；GL错误检查同样经宿主，保留Debug查询/消费错误、Release不查询的既有行为。绘制后恢复仍为 unpack 行长 → blend cache → framebuffer → viewport。
manager 以 unique_ptr 持有重建订阅；当时的 Cocos 订阅同时保留 dispatcher 与 listener，析构只注销自己的监听，
宿主主动清理该事件后也可安全销毁。重建回调继续只清 shader 缓存并 Rebuild，未新增纹理/FBO 恢复。
当时视频、窗口节点、输入和管理 UI 也仍使用 Cocos。
Cocos port 与 SDL3 切换已于 2026-11 完成；真正 context 丢失时的资源恢复顺序仍待定义。

纹理呈现首批的三平台独立测试、Windows/Linux完整应用与双后端自制场景、Android ARM64完整APK均通过。
测量、早期失败/对照与具体范围见[实施记录](../../.agents/notes/implemented/simplification/2026-11-20-render-presentation-boundary.md)
及[验证报告](../../.agents/reports/render-presentation-boundary-2026-11-20.json)。
macOS未构建完整应用，Android未在设备运行，真实游戏按用户要求暂不使用。

原生 `ogl_common.h` 直接包含各平台系统GL头；Apple TargetConditionals/扩展头与 GLES packed-depth-stencil
枚举不再依赖 Cocos 头的传递定义。macOS CI 单独编译原生头，不代表完整应用已验证。
Cocos context 订阅的四项真实 EventDispatcher 用例与原窗口/输入契约共15项；
事件分发测试不创建或销毁真实GPU context，不能作为设备丢失恢复证明。

GL宿主边界的最终验证见[实施记录](../../.agents/notes/implemented/simplification/2026-11-20-gl-host-boundary.md)
与[报告](../../.agents/reports/gl-host-boundary-2026-11-20.json)：Windows/Linux各15项Cocos契约与双后端场景通过，
Android ARM64完整APK、三平台独立测试和macOS原生GL头编译通过；真实context丢失恢复仍未验证。

## 渲染配置与宿主服务

`visual/RenderSettings.h` 定义标准 C++ 配置读取接口、纹理存储枚举与旧纹理上限策略；
`visual/RenderHost.h` 声明配置、内存压力、日志、提示框与本地化服务。
具体适配在 `environ/RenderHost.cpp`，软件与 GL 渲染器不再直接包含配置管理器、Platform 或 WindowImpl。
`RenderCapabilities.h` 单独声明 GL 能力查询，查询信息仍要求原渲染线程和有效 context。

配置管理器读取缺省值时会写回配置，因此各键仍在原调用时机按需读取，不生成全量快照。
renderer 的任意注册名称、游戏/全局配置回退、未知压缩值的普通纹理回退均保留；
存储工厂继续在管理器构造时选定，没有新增热更新。
纹理上限保留设备值小于 1024 时允许配置覆盖的旧规则，MSVC 仍读取但忽略 GL 扩展开关。
11 个扩展名改用有序数组遍历，避免跨结构体成员作指针迭代。

显式测试驱动记录实际管理器、选中存储工厂、纹理上限与 copy_image 能力，不额外读取配置。
`imageops_repro.py --capture --profiles` 为八组配置启动全新进程，先从 BMP 重载静态源检查像素，
再执行原算法与五轮呈现；GL half 还检查 512 上限和 Linux 禁用 copy_image 的回退。
诊断表示选中的工厂，不能证明每张纹理均采用某种内部编码；ETC2/PVRTC 未作设备运行验收。

存储探针同时重载 64×64 和 128×128 非纯色图；后者越过 GL half 的 64 阈值，实际执行 128→64 缩减，并检查四个象限内点。

本批八配置矩阵在 Windows/Linux 均通过，各含 15 项 Cocos 契约；三平台独立范围各 42 项通过，
Android ARM64 完整 APK 编译/打包及 ABI/依赖核验通过。
具体源码、早期编译失败与修正、产物哈希见[实施记录](../../.agents/notes/implemented/simplification/2026-11-20-render-host-services.md)
和[报告](../../.agents/reports/render-host-services-2026-11-20.json)。

## Visual 构建依赖

`core_visual_module` 直接声明 FreeType、PNG、WebP、原生 GL 等依赖，源码和目标配置均移除了
Cocos 的直接引用。内置字体通过 `environ/PackagedAsset.h` 同步访问宿主资源。
Cocos 适配继续使用原有搜索路径，字体枚举在回调内借用字节，后续字体读取复制到独立内存流。
PVRv3 加载继续使用引擎已有的文件头，CPU 的 PVRTC 解码通过宿主调用原有解码器。
TJS 的虚拟屏幕继续报告 2048×2048，桌面原点为 (0, 0)。

软件半行纹理使用独立 xxHash 的 `XXH32`，原输入字节范围、种子及去重行为保持一致。
Cocos 自带的旧头文件现在安装到自己的子目录，独立 xxHash 的 BSD 许可随应用资源打包。

运行验证与构建产物见[实施记录](../../.agents/notes/implemented/simplification/2026-11-21-visual-build-boundary.md)。

## 视频覆盖层

`movie/VideoPresentation.h` 定义同步借用的紧密排列 YUV420P 三平面和以左上为原点的目标矩形。
FFmpeg 播放器负责帧队列、PTS、跳帧与脚本回调。Cocos 适配负责视频节点、帧回调注册、
YUV 纹理上传、缩放、坐标换算和显隐。播放和停止控制画面 Sprite 的显隐，脚本 `visible`
控制其根节点。销毁呈现对象时解绑节点并注销帧回调，已从父节点拆除的节点也会清理回调。

游戏内 `VideoOverlay` 的 overlay、mixer 和 MFEVR 路径共用窗口呈现工厂。
管理界面媒体预览使用同一个 Cocos 适配器，由预览自身的更新循环主动交帧。

Linux SDL3 游戏宿主在每个窗口的事件循环中推进视频帧，将 YUV420P 上传到 SDL 纹理，
并在游戏 RGBA 画布之后按图层坐标绘制。关闭视频或窗口会移除对应纹理和帧回调。
SDL_GPU 呈现模式下这条路径换成「CPU 转 RGBA → GPU 纹理 → PresentInto 叠加」，与主画面共用
letterbox 变换，见 [SDL_GPU 呈现转正](#sdl_gpu-呈现转正macos-默认开启)；它的对拍阈值是例外，
见[游戏与交互测试](../guides/game-testing.md#窗口呈现对拍有头)。
KAG 音视频回归读取实际窗口像素，并从 OpenAL 的文件输出测量背景音乐、音效和电影声轨。
该场景验证播放结束和点击跳过后剧情继续，以及播放后以 0 退出。
Layer 模式继续把画面送往引擎位图。依赖守卫检查 `core_movie_module` 中的源码和构建描述。

Linux 测试构建可用 FFmpeg 生成 YUV420P 双彩图，驱动 TJS 覆盖层播放、关闭、重开和退出。
探针通过显式启用的宿主截图驱动等待每次保存回执，核对左右颜色及覆盖区外的背景像素。

```sh
LIBGL_ALWAYS_SOFTWARE=1 ALSOFT_DRIVERS=null xvfb-run -a \
  python tools/game-smoke/repros/video_repro.py out/linux/release/bin/krkr2/krkr2 out/linux/video-runtime
```

跨平台构建、截图采样和复测结果见[视频呈现实施记录](../../.agents/notes/implemented/simplification/2026-11-22-video-presentation-boundary.md)。
