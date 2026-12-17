# SDL_GPU 渲染后端：兼容性评估与实施计划

Status: archived（实施期历史记录，已由 GPU 唯一渲染后端决定取代）

> **已落地（2026-12-15）**：本文作为实施期历史记录移入 `archived/architecture/`，仍供源码注释引用。
> 开头的"现状事实"与"软件后端必须始终可用、对拍基准"等前提是
> 2026-12-07 的实现前/双后端期快照，已作废；GPU 是唯一渲染后端、软件管理器已删除。当前架构以
> [纹理呈现](../../../../docs/subsystems/render-presentation.md#架构决定gpu-唯一渲染后端) 与
> [GPU 唯一渲染后端：决定与落地结果](../../implemented/architecture/2026-12-14-gpu-only-renderer-decision.md) 为准；本文保留着色器/绑定等实施期排错记录。

## 结论

技术上可行，四平台一套 API 是真实收益。但这不是"再接一个后端"：现有软件后端把纹理当
CPU 内存用，脚本和插件直接读写扫描线；而 SDL_GPU 只接受各平台预编译的着色器字节码，
不接受 GLSL 源码。最大成本在这两处契约改造，不在画三角形。

建议先做 spike 验证渲染正确性，再决定是否投入完整实现。

## 现状事实

| 项 | 事实 | 证据 |
|---|---|---|
| 当前后端 | 只注册 `"software"`，`"opengl"` 配置被静默改写成 software | `cpp/core/visual/render/RenderManager.cpp`、`cpp/core/host/app/RenderHost.cpp` |
| 旧 GL 后端 | 4855 行源码在树但不参与编译 | `cpp/core/visual/ogl/RenderManager_ogl.cpp` 不在 `visual/CMakeLists.txt` 源码表 |
| 后端接口 | `iTVPRenderManager` 纯虚，但混入 GL 语义（GL 混合枚举、`SetBlendFuncSeparate`、`CompileRenderMethod(..., glsl_script, ...)`） | `cpp/core/visual/render/RenderManager.h` |
| 绘制原语 | `OperateRect` / `OperateTriangles` / `OperatePerspective` | 同上 |
| 混合/插值 | 32 种混合、20 种插值，其中 14 种是 Photoshop 风格 | `cpp/core/visual/layer/LayerBitmapIntf.h` |
| 模板 | `BeginStencil` / `EndStencil` | `RenderManager.h` |
| 像素访问 | `GetScanLineForRead` 默认返回 nullptr；软件纹理返回 CPU 指针 | `RenderManager.h`、`RenderManager.cpp` |
| 呈现 | `TextureFrame = variant<RGBAFrame, OpenGLFrame>`，SDL 宿主只接受 `RGBAFrame`，否则抛异常 | `cpp/core/visual/render/TexturePresentation.h`、`cpp/core/host/sdl3/SdlHost.cpp` |
| 插件 | motionplayer 直接 `GetScanLineForWrite` 写像素 | `cpp/plugins/motionplayer/SourceCache.cpp` |
| SDL 版本 | 3.4.8，`SDL_gpu.h` 181KB | vcpkg |

## SDL_GPU 能力对照

| 引擎需要 | SDL_GPU 提供 | 判定 |
|---|---|---|
| 四边形/三角形/透视绘制 | graphics pipeline + 顶点缓冲 | 满足 |
| 离屏渲染到纹理 | `TEXTUREUSAGE_COLOR_TARGET` | 满足 |
| 模板测试 | `DEPTH_STENCIL_TARGET` + 完整 stencil op | 满足 |
| 基础混合（copy/alpha/add/sub） | 混合因子 + ADD/SUBTRACT/REVERSE_SUBTRACT/MIN/MAX | 固定管线可覆盖 |
| Photoshop 混合（overlay/hard-light/soft-light/color-dodge/exclusion…） | 固定管线做不到 | 需要着色器 |
| 20 种插值（Lanczos3/Spline36/Gaussian/BlackmanSinc…） | 采样器只有 NEAREST / LINEAR | 需要多抽样着色器 |
| 读回像素 | `SDL_DownloadFromGPUTexture` + fence，异步 | 满足，但有延迟 |
| 纹理格式 | RGBA8/BGRA8/BC1-7/R16F 等 | 满足 |
| 四平台 | driver：`vulkan`（Win/Linux/Android）、`direct3d12`（Win）、`metal`（macOS） | 满足 |

## 好的点

- 一套 API 覆盖 D3D12 / Vulkan / Metal，macOS 不需要单独打包 MoltenVK，Windows 不需要另写 D3D 后端。
- SDL3 已是宿主，设备创建、窗口绑定、swapchain 复用现有窗口生命周期。
- 模板、离屏渲染、异步读回这些硬需求都有对应能力，没有发现结构性缺口。
- `TextureFrame` 已经是 variant 设计，加一个 GPU 帧分支是自然扩展，不需要推翻呈现层。
- 不引入新图形库依赖，SDL_GPU 就在已链接的 SDL3 里。
- 固定管线混合能覆盖 32 种里的大部分，剩余 Photoshop 模式本来就是旧 GL 后端用着色器实现的，有参考。

## 坏的点

- **着色器交付方式必须改。** SDL_GPU 只收 SPIR-V / DXBC / DXIL / MSL / METALLIB，不收 GLSL 源码；
  现有 `CompileRenderMethod` 传的是 GLSL 字符串，运行时编译这条路直接消失。
- **没有运行时着色器编译能力。** 每个 render method 必须构建期确定或随包分发字节码，
  32 种混合 × 2 种目标 alpha 变体是一个需要收敛的矩阵。
- **采样器只有 NEAREST/LINEAR。** 20 种插值里只有 `stNearest`/`stLinear` 能映射到硬件，
  其余要么写多抽样着色器（结果与 CPU 版本不完全一致，截图对比会失败），要么退回 CPU（等于放弃 GPU 化）。
- **CPU 像素访问是硬契约。** 脚本 `Layer.getPixel`、存档缩略图、motionplayer、layerExDraw/psbfile
  都直接拿扫描线指针。GPU-only 纹理会让这些功能静默失效。
- **呈现契约要改。** SDL 宿主现在对非 `RGBAFrame` 直接抛异常，需要新增 GPU 帧路径和 swapchain 管理
  （尺寸变化、vsync、失焦重建）。
- **线程模型要审。** SDL_GPU 命令缓冲不是自由多线程的，现有图像加载线程与渲染线程的交互需要重新核对。
- **API 稳定性。** SDL_GPU 比 SDL3 其余部分新，跨 SDL 小版本升级存在 API 变动风险。
- **构建依赖。** vcpkg 的 sdl3 port 未开 vulkan feature；仓库也没有 shadercross / glslang / dxc 依赖。

## 着色器工具链的实测结论

`sdl3-shadercross` 在 vcpkg 中存在（3.0.0-preview2，Zlib），但它依赖 `directx-dxc`，
而该 port 的 `supports` 只有 `(windows & !arm32 & !uwp & !xbox) | (linux & x64)`。
在 macOS 上 `vcpkg install` 直接失败：

```
directx-dxc is only supported on '(windows & !arm32 & !uwp & !xbox) | (linux & x64)',
which does not match arm64-osx.
```

所以"用 shadercross 一份源码编到所有后端"这条路在 macOS 上走不通。可行的替代：

- `glslang` 与 `spirv-cross` 的 port 支持全平台。离线管线为 GLSL → SPIR-V（glslang）
  → MSL/HLSL（spirv-cross），Windows 上再用 dxc 出 DXIL。
- Metal 后端接受 MSL 源码，因此 macOS 可以直接内嵌 MSL，无需任何工具链。

当前实现采用**构建期生成**：GLSL → glslang → SPIR-V → spirv-cross → MSL，
两者都内嵌成字节数组，运行时不依赖任何着色器工具链。`glslang[tools]` 与
`spirv-cross` 以 host 依赖参与构建。D3D12 需要 DXIL（只能由 dxc 产出，
macOS 无 dxc），因此 Windows 上走 Vulkan 而非 D3D12 才是当前可用路径。

`sdl3-shadercross` 通过 overlay port `vcpkg/ports/sdl3-shadercross` 安装：
在缺少 dxc 的平台传 `-DSDLSHADERCROSS_DXC=OFF`（上游 CMake 有此开关），
只保留 SPIR-V → MSL/HLSL 的能力。vcpkg 基线保持 `aa40adda53` 未更新，
因为更新基线的收益为零（最新 master 里 dxc 的支持范围没有变化）且会带来
ffmpeg 8→9 的大版本升级。

## bmCopy 上 GPU 的首次尝试（未成立）

尝试过把"整张同尺寸拷贝"接到 GPU：`CreateTexture2D` 返回双驻留纹理，
`OperateRect` 命中该形态时走 EnsureGpu → Blit → SyncToSoftware，其余转发软件。
用 `KRKR2_GPU_COPY=1` 开关控制。

结论是不正确，已回退：tslm 无头 11 步里前 4 步帧哈希与软件一致，第 5 步起
偏离（5808765315596139332 → 10544772240059648372），第 7 步直接中断。

已排除的前提：设备确实创建成功（无头需要先 `SDL_InitSubSystem(SDL_INIT_VIDEO)`，
否则 `SDL_CreateGPUDevice` 报 "Video subsystem not initialized"），GPU 路径确实
被执行（1280x720 全屏拷贝）。

根因已定位：`bmCopy` 在软件侧按 opa/hda 选择不同实现，语义并不统一：

| 方法名 | 实现 | 语义 |
|---|---|---|
| `Copy` | `tTVPRenderMethod_DirectCopy` | 裸 memcpy，**连 alpha 一起覆写** |
| `CopyColor` | `TVPCopyColor_c` | `dest = (dest & 0xFF000000) \| (src & 0x00FFFFFF)`，**只拷 RGB，保留目标 alpha** |
| `ConstAlphaBlend` | 混合 | opa < 255 时走这里 |

第一次尝试用 alpha 混合去实现 `bmCopy`，与 `Copy` 的覆写语义不符，第 5 步起
帧哈希偏离。加入不混合的 `CopyPixels` 并只接受方法名 `"Copy"` 后，tslm 上
该条件从未命中（引擎的整屏拷贝用的是 hda 变体 `CopyColor`），所以那一次
"帧哈希一致"是路径未触发的假象，不能算通过。

`CopyColor` 已用"只写 RGB 的 `color_write_mask`"实现（`Device::CopyRgb`），
无需新着色器，tslm 对拍通过。

部分矩形拷贝需要注意 SDL_GPU 的一个事实：**它没有 uniform buffer 绑定**
（没有 `SDL_BindGPU*UniformBuffers`，也没有 uniform buffer usage）。每阶段有
4 个 uniform 槽，用 `SDL_PushGPUVertexUniformData(cmd, slot, data, size)` 推送，
在同一命令缓冲内保持到下次推送。所以按次绘制的 UV 变换不需要建缓冲，push
16 字节即可，比预想的更省。

矩形拷贝的形态是：顶点用全屏三角形，把视口与裁剪区设为目标矩形，着色器里
用 push 的 `vec4 uv_scale_offset` 把 [0,1] 的 UV 映射到源矩形。SPIR-V 侧声明
为 `layout(set = 1, binding = 0) uniform`，并在 `SDL_GPUShaderCreateInfo` 里把
`num_uniform_buffers` 设为 1。

## 已接管的操作（当前）

`hardware` 后端在 `KRKR2_GPU_COPY=1` 下按方法名接管，其余转发软件管理器：

| 方法名 | 语义 | 验证方式 |
|---|---|---|
| `Copy` | 覆写全部 RGBA | 游戏对拍（帧哈希一致） |
| `CopyColor` | 覆写 RGB，保留目标 alpha | 游戏对拍（帧哈希一致） |
| `AlphaBlend` | `dst += (src-dst)*srcA`，目标 alpha 不变 | 游戏对拍（max_delta=1） |
| `AddBlend` | 逐通道饱和相加 | 单元测试 |
| `AdditiveAlphaBlend` | `src + dst*(1-srcA)`，输出 alpha 取源 | 单元测试 |
| `DarkenBlend` / `LightenBlend` | 逐通道 MIN / MAX | 单元测试 |

| `ScreenBlend` / `MulBlend` | 双采样着色器（下条） | 单元测试 |
| `PsAdd/PsMul/PsScreen/PsLighten/PsDarken/PsDiff` | 双采样 + 源 alpha 合成 | 单元测试 |

仍未接管：`PsOverlay/PsHardLight/PsSoftLight/PsColorDodge/PsColorDodge5/`
`PsColorBurn/PsDiff5`、`ConstAlphaBlend` 系列（opa<255）、`AlphaBlend_d/_a`、
`SubBlend`、`ColorDodgeBlend`。

Ps 系列的实现细节：`gl/blend_functor_c.h` 里每个算子先算出混合色，再经
`ps_alpha_blend_func`（`((s-d)*a>>8)+d`）按源 alpha 合成，且不动 alpha 位。
所以 GPU 侧只要着色器输出 `vec4(混合色, 源alpha)` 并开启
SRC_ALPHA/ONE_MINUS_SRC_ALPHA 即可，不需要额外的合成逻辑。

### 读取目标像素的基础设施

`BlendWithDst` 用三个事实拼出来：不能边采样边写同一张纹理，所以先把目标拍
成临时 `Texture`；片元着色器声明两个 sampler（binding 0 源、binding 1 目标
快照）；运算类型由**片元** uniform 槽 0 传入。

踩到的坑：SDL_GPU 没有 push constant，`layout(push_constant)` 在 SPIR-V→MSL
后拿不到数据，且 uniform 必须推给实际使用它的阶段。最初用
`SDL_PushGPUVertexUniformData` 推送、着色器里却是 `push_constant`，结果 op
恒为 0，Screen 与 Multiply 输出完全一样（都是 222）；改成片元 uniform 槽 +
`SDL_PushGPUFragmentUniformData` 后才分别得到 222 与 78。这个错误只有靠
"两种运算结果必须不同"的用例才能抓到。

游戏序列只覆盖前三种；其余靠单元测试逐模式比对期望值，因为 tslm 的 11 步
里根本不会触发它们。

## 性能实测（Tracy，2026-12-08）

`macos-tracy` 构建 + 无头跑 tslm，两个后端各采一次 trace，`tracy-csvexport`
取 self time：

| zone | software | hardware(GPU) |
|---|---|---|
| `engine.frame` 合计 | 1124.6ms / 1019 帧 | 2288.5ms / 738 帧 |
| 每帧均值 | **1.10ms** | **3.10ms**（2.8 倍） |
| `render.gpu.readback` | — | 1029.3ms（38.5%），854 次，均值 1205µs |
| `render.gpu.upload` | — | 603.5ms（22.6%），1113 次，均值 542µs |
| `render.gpu.copyrect` | — | 120.2ms（4.5%），1502 次，均值 80µs |

结论：**GPU 绘制本身很便宜（80µs/次），代价全在搬运**。上传 + 回读合计
1633ms，占 GPU 路径 engine.frame 的 71%。逐次全幅 1280×720（3.7MB）传输：
回读累计约 3.1GB、上传约 4.1GB。

这解释了为什么"接了 GPU 反而更慢"：软件路径一次操作是一次 memcpy（微秒级），
而当前实现在每次操作前后各做一次全幅 DMA。所以下一阶段的优先级不是继续加
混合覆盖率，而是让纹理常驻 GPU、只在真正读像素时回读。

### 脏区域传输的尝试（未成立，已回退）

按区域上传/下载（`UploadRegion` / `DownloadRegion` + 脏矩形追踪）做过一版，
encounter 两个问题：区域上传把目标区域写成了 0（单元测试 `UploadRegion` 后
整幅回读，该区域读到 0 而非 200），以及 tslm 对拍从 max_delta=1 退化为
99% 像素不同。整批改动已回退，仓库保持在 HEAD 状态。

期间测到的"engine.frame 2288→1529ms"来自这版**产出错误画面**的构建，不能作为
优化收益，仅记录为无效数据。

后续用只操作 `Texture` 的最小用例验证了传输原语本身：`UploadRegion` 与
`DownloadRegion` 各自都能正确只更新目标矩形（分别 67 与 70 条断言通过）。
所以问题不在 SDL_GPU 的区域拷贝写法。

真正的障碍是**上传时机**。当前 `EnsureGpu()` 的语义是"只上传一次"：GPU 纹理
存在且未标脏时直接返回，`Texture::Upload()` 又会在 `GpuValid` 为真时提前返回，
因此在 HEAD 上，CPU 侧后续对软件副本的写入**不会**重新上传。一旦把上传改成
"按 CpuDirty 区域重新上传"，画面立刻大面积错误（tslm 上 70%~99% 像素不同）。

这说明引擎依赖的是"GPU 纹理是某个时刻的快照"，而不是"跟随软件副本"。要让纹理
常驻 GPU 并增量同步，必须先确定软件副本在什么时机是权威的（图层独立性、
`Independ()`/COW、压缩格式的惰性解码都会影响），这是一次语义层面的改造，
不是加一个脏矩形就能完成。

结论：在明确上传时机语义之前，不做区域化传输；保持"按需整幅上传 + 按需整幅
回读"的现状。性能上界受此限制（每帧至少一次全幅上传或回读）。

## 关键决策点

1. **着色器怎么来**：SDL_shadercross 运行时交叉编译（开发快，多一个不在 vcpkg 的依赖，运行时开销）
   对比离线预编译（构建期生成 SPIR-V/DXIL/MSL，CI 需 glslang+dxc+spirv-cross）。
   建议 spike 用前者快速验证，正式实现走后者。
2. **纹理是否保留 CPU 影子**：GPU 纹理 + 常驻 CPU 副本（内存翻倍，脚本/插件零改动）
   对比 GPU-only + 按需读回（省内存，但同步停顿且插件仍需改）。
   建议先做前者，把"GPU 化"与"改插件契约"拆成两件事。
3. **插值怎么办**：先只支持 NEAREST/LINEAR 并把其余标记为不支持（行为差异可见）
   对比实现多抽样着色器（工作量大，结果与 CPU 不一致）。建议第一版只做硬件可映射的两种。

## 分阶段计划

| 阶段 | 内容 | 验收 | 估算 |
|---|---|---|---|
| P0 spike | 建 SDL_GPU 设备、单 pipeline、用 `OperateRect` 画一张纹理并读回 | 与软件后端逐像素一致的最小场景截图 | 2–3 天 |
| P1 接口去 GL 化 | 移除 `RenderManager.h` 的 GL 枚举；`CompileRenderMethod` 改为接收着色器标识而非 GLSL 源码 | 软件后端行为不变，全测试通过 | 1 周 |
| P2 纹理族 | GPU 纹理 + CPU 影子策略；`iTVPTexture2D` 族落地 | 现有插件无需修改即可跑 | 1–1.5 周 |
| P3 着色器集 | 基础混合走固定管线；Photoshop 模式与插值写着色器 | 32 种混合逐项截图对比 | 1.5–2 周 |
| P4 呈现与平台 | GPU 帧路径、swapchain、四平台设备创建 | 四平台窗口正常呈现 | 1 周 |
| P5 读回与兼容 | `GetScanLineForRead` 异步读回、存档/缩略图路径 | 存档与截图功能正常 | 1 周 |
| P6 验收 | 真实游戏帧哈希对比、性能基线 | 见完成条件 | 1 周 |

单人估算 6–8 周；P0 结束应有明确的 go/no-go 判断。

## 风险与回退

- 若 P0 发现读回延迟或混合精度导致截图无法对齐，退回软件后端并保留接口去 GL 化的成果（P1 独立有价值）。
- 若插值差异不可接受，允许 GPU 后端只处理不需要缩放的绘制，缩放路径继续走 CPU。
- 软件后端必须始终可用，作为对拍基准和低端设备回退；`"software"` 注册不能移除。

## 完成条件

- 四平台构建通过，`ctest` 全绿。
- 至少一个真实游戏的帧哈希与软件后端一致（容差需先定义并记录）。
- 存档、缩略图、motionplayer、layerExDraw 功能不回退。
- 性能对比基线记录在同一台机器上，含启动耗时与每帧耗时。

## 实现陷阱（2026-12-08/09 混合算子落地时实测）

四条都是"编译通过、运行不报错、结果静默变错"的类型，只能靠对比或看生成的代码抓：

1. **spirv-cross 按入口函数的首次使用顺序分配 MSL 资源索引**。`uSrc`/`uDst` 两个
   sampler 的 `[[texture(N)]]` 与 `[[sampler(N)]]` 不是按 GLSL 的 `binding` 来的：
   谁在 `main` 里先被用到谁拿 0。C++ 侧 `SDL_BindGPUFragmentSamplers` 按
   `bindings[0]=源、[1]=目标快照` 绑定，着色器里就得让 `uSrc` 先出现——把
   `textureSize(uDst, 0)` 挪到前面一次就整体对调，表现为 15 条既有用例全红。
   改完着色器务必打开构建目录的 `GpuShaders.h` 看 `main0` 签名确认。
2. **push uniform 单槽只可靠送达 16 字节**。把 7 个 int（28 字节）塞进一个片元槽，
   前 12 字节（op/opa/color）正常、后 16 字节全读成 0，症状是"局部矩形变成整张"。
   需要更多参数就开第二个槽（`num_uniform_buffers = 2` + `slot_index = 1`），
   每槽 ≤16 字节。改用顶点槽同样会撞上（顶点槽有 16 字节先例 `gpu_rect.vert`）。
3. **uniform buffer 的槽序同样按首次使用分配**。两个块的 GLSL `binding` 号不作数：
   `RectParams` 用了 `buffer(0)`、`Params` 变成 `buffer(1)`，与 C++ 的 push 顺序
   相反时参数整体错位。同样靠看 `GpuShaders.h` 的签名对齐。
4. **`flat` 插值限定符两侧必须一致**。GLSL 里给顶点输出加 `flat`，spirv-cross
   只在片元侧生成 `[[flat]]`，顶点侧丢掉；不一致时 Metal 读回来是 0。全三角形
   携带同一个值时干脆不要 `flat`，插值结果就是该值本身。

工程侧还有一条：**共享构建目录 + 多人并行编辑会污染验收数字**。同一半小时内
增量重建后同一场景的跨后端差值曾从 11.458% 变成 2.778%，也出现过 15 项 GPU 用例
因陈旧对象/并行改动失败、重建即恢复的情况。做法：每人一个构建目录（如
`out/macos/team-blend`），复用同一份 `-DVCPKG_INSTALLED_DIR`，验收前完整重建并记录
二进制 sha256。

## 混合/文字路径的取舍与代价（2026-12-09，t13/t12 实测）

**AlphaBlend 全档走双采样、AdditiveAlphaBlend 只在 opa<255 走双采样。**
软件 `alpha_blend_func` 恒用 `>>8`（等于因子 a/256），固定管线因子却是 a/255，
连"源完全不透明"都对不上（a=255 时软件结果是 `d+(s-d)*255/256`，不是 s）。
所以 AlphaBlend 在 opa==255 也必须走着色器；实测 tslm `dialog` 步就是这条差
（max_delta=2、超阈 440/921600），切过去后归零。AdditiveAlphaBlend 之所以
可以在 opa==255 继续用 CopyRect：它的软件算式是 `d*(255-sA)/256 + s`，源完全
不透明时 sopa=0、结果就是 s，两支等价；源带 alpha 时与固定管线最多差 1 级，
在 C1 的 max_delta≤1 内。**这不是漏做**，是为了保住最常见的整层叠加快路径。

**双采样绘制现在多一次目标快照**（`SnapshotTexture` → GPU 侧 `CopyPixels`，
不再整幅 CPU 回读）。涉及：AlphaBlend（全档）、AdditiveAlphaBlend（opa<255）、
AlphaBlend_d（全档）、全部 Ps*/Sub/Mul/Dodge/Copy 族、ConstAlphaBlend 族、
ConstColorAlphaBlend 族与字体的 ApplyColorMap 族。做性能基线时这些绘制的
readback/upload 构成与 2026-12-08 的旧基线不可比，必须重新配对采集。

**文字合成（t12）**：`ApplyColorMap/_d/_a` 与 `RemoveOpacity` 的源是 8bpp
Gray 覆盖率纹理，走独立着色器 `gpu_colormap.frag`；两张 256x256 定点表
（`TVPOpacityOnOpacityTable` / `TVPNegativeMulTable`）由 `Device` 原样上传成
常驻 R8 纹理并查表，**不在 shader 里重算**——重算会引入浮点差，文字要求 0 差。
`HybridTexture` 的状态位拆成 GpuValid/CpuValid 后，回读一次不再触发下一次
整层上传：tslm 13 步全程 uploads 1529→904、bytes 4851MB→2688MB（同一构建、
`KRKR2_GPU_STATS=1`，退出时有 `[gpu-stats] summary` 汇总行）。engine 级对拍
用 `tests/smoke/repros/fixtures/text-clip`（`root.drawText` 打在 ltOpaque
根层 → bmAlpha → ApplyColorMap）：软硬两后端导出的图层 BMP `max_delta=0`。
`ApplyColorMap_d/_a` 与 `RemoveOpacity` 目前只有单测证据——需要"文字画在带
alpha 的图层上 / opa==0"的夹具才能做引擎级验证。

## “静默回退”的两个真实根因（2026-12-09，t21/t24）

接管日志里某方法一行都没有时，先分清是“名字分支不可达”还是“参数取不到”，
不要先怀疑纹理类型：

- **t21：守卫把分支挡住了。** `TryGpuFill` 的早退守卫只放行 FillARGB/FillColor/
  ConstAlphaBlend/FillMask，而 `ConstColorAlphaBlend*` 的分支写在守卫之后 →
  永远不可达（着色器与单测都对，引擎调不到）。修法是把判定前移并纳入守卫。
- **t24：方法类没实现参数查询。** `FillColor` 一直静默回退，实测（临时打点）
  显示目标 `AsHybrid` 成功、格式是 RGBA——即“blend target 不是 HybridTexture”
  的猜测不成立；真正原因是 `tTVPRenderMethod_FillWithColor` 没实现
  `QueryParameterColor4B`，`TryGpuFill` 取不到颜色只能回退。补上该查询后
  `[gpu] 接管 FillColor` 出现，blend-matrix 整张夹具逐格 max_delta≤1、超阈 0。
  教训：给 GPU 后端补 `Query*` 查询时要确认**每个**会被接管的方法类都实现了
  对应的查询（FillARGB/FillWithColorOpa 有，FillWithColor 之前没有）。

另外：`AlphaBlend_SD` 是只注册、无调用点的死名字（转场走 `ConstAlphaBlend_SD*`），
GPU 侧已从接管表移除并注释；注册与着色器保留，避免动脚本可观察面。

## 绘制快照只覆盖绘制矩形（2026-12-09，t26）

双采样算子的"目标快照"原来整层拷贝。文字路径一帧上百个字形，每个字形都拷整层，
这是比 AlphaBlend 的 per-draw 快照大得多的开销。现在 `MakeSnapshot(Device&, src,
region, err)` 只拷 `region.w/h`（0 时才是整张），快照纹理本身就是区域大小，
着色器把目标 UV 改成 `(gl_FragCoord - rect.xy) / sizeDst`，越界靠采样器的
CLAMP_TO_EDGE 夹到区域边界（所有算子都是逐像素运算，不读远处目标像素，所以
区域外内容不会被引用）。快照源仍是绘制前的目标内容（调用发生在绘制提交之前）。

实测（同一条命令、同一构建，仅切快照范围；`KRKR2_GPU_STATS=1` 的 summary 行）：

| 场景 | 快照次数 | 拷贝字节 | CPU 提交耗时 |
|---|---|---|---|
| tslm 13 步（整层） | 1616 | 5.13GB | 17.7s |
| tslm 13 步（裁到矩形） | 1616 | 2.25GB | 7.9s（-56%） |
| text-clip（整层） | 8 | 3.0MB | 13.4ms |
| text-clip（裁到矩形） | 8 | 29KB | 1.0ms（-93%） |

tslm 里仍有 558 次（2.0GB）是"区域=整张"的快照——那些是整层 AlphaBlend/Ps 合成，
本来就要读整个目标，无法裁剪；裁掉的 1058 次主要是字形与小矩形。uploads 不变
（904 次 / 2688MB），说明这条优化没有再引发额外上传。zone 名 `render.gpu.snapshot`，
summary 行里 `snapshots/snapshotKB/snapshotUs/fullSnapshots/fullSnapshotKB` 可直接复核。

## 快照纹理复用（2026-12-09，t25）

t26 之后快照只拷绘制矩形，但仍是**每次新建一张纹理**。改成跨绘制复用同一张
"只增不减"的快照纹理（`SnapshotScratch`：按设备句柄持有，尺寸不够才扩容）：

- 复用安全性：每次使用前都把矩形整块 `CopyRect` 到**左上角 (0,0)**，着色器只采样
  `[0,rect.w)×[0,rect.h)`（`uv=(frag-rect)/size`，frag 被 scissor 限制在矩形内），
  旧内容不会被读到；纹理比矩形大不影响 UV，因为 UV 是按 textureSize 归一化的。
- 生命周期：池结构故意**不析构**（`static SnapshotScratch *` 永久持有）。若让静态
  对象在退出时析构，`Texture::~Texture` 会去碰已销毁的 Device —— 实测在
  ctest 的逐用例进程里表现为 **34 项 SIGBUS**；设备句柄变化时旧纹理只丢指针，
  由 `SDL_DestroyGPUDevice` 回收，绝不拿旧句柄 release 新设备。
- 量化（同一 tracy 构建、只切复用开关，tslm 13 步、1038 帧）：

| zone（inclusive） | 不复用 | 复用 |
|---|---|---|
| engine.frame | 3051.9ms | 2664.5ms |
| render.gpu.readback | 1258.9ms | 1093.2ms |
| render.gpu.upload | 273.9ms | 203.8ms |
| render.gpu.copyrect | 83.9ms | 79.2ms |
| render.gpu.blend2 | 420.1ms | 334.6ms |
| render.gpu.snapshot | 267.1ms | 113.6ms（-57%） |

self 口径同样一致（engine.frame self 999.2→939.6ms、snapshot self 267.1→113.6ms；
blend2 self 在该构建里噪声大，std≈2.2ms/帧，不作为结论）。更直接的是分配次数：
`[gpu-stats] summary` 的 `snapshotAllocs` 从 **1616 → 2**，debug 构建里快照 zone 的
CPU 提交耗时从 9337ms → 160ms（-98%），说明"每次新建 3.7MB 纹理"就是那 183µs/次
里的大头。uploads 保持 904 次 / 2688MB 不回升。

## 回退可观测性：分类统计与 `[gpu-fallback]` 汇总（2026-12-09，t29）

以前只有片段式的一次性日志（color/opacity/flip 三类），几何/缩放类回退完全没有
插桩，导致覆盖率报告只能写"不可观测"。现在统一成七类：

| 类别 | 含义 |
|---|---|
| `scale` | 源与目标尺寸不匹配（需要缩放） |
| `notHybrid` | 目标或源纹理不是 HybridTexture（含格式不符） |
| `missingOver` | SD 方法没拿到 over 纹理（textures.size() 不对） |
| `geometry` | 其它几何拒绝（目标非整张、源矩形不从 0 起等） |
| `noColor` / `noOpacity` | 方法类没实现对应的 Query 参数 |
| `flip` | 倒置 rect（翻转）交给软件 |

**只有"我们本来打算接管"的方法名才计入**（`IsSupportedName`），完全没实现的算子
（`RemoveConstOpacity`、`UnivTransBlend` 等）不算回退——否则会把真正的阻断点淹掉。

日志与汇总：首次命中（同类同方法）打一行 `[gpu] 回退 <方法名>：<原因>`；设了
`KRKR2_GPU_STATS=1` 时进程退出打印

```
[gpu-fallback] summary total=1142 scale=1 geometry=1141
[gpu-fallback] scale methods: Copy=1
[gpu-fallback] geometry methods: ConstAlphaBlend_SD=124 ConstAlphaBlend_SD_d=124 AlphaBlend_d=893
```

即：第一行按类别给条数（只列非零类），后面每类一行给"方法名=条数"。记账用
方法名指针做 key（名字地址稳定），热路径（成功接管）完全不碰这套代码。

实测（硬件后端）：tslm 13 步 total=1142（`AlphaBlend_d`=893、`ConstAlphaBlend_SD`=124、
`ConstAlphaBlend_SD_d`=124、`Copy`=1）；blend-matrix 与 sd-transition 均 total=0；
软件后端根本不构造 GPU 管理器，因此一行都不打印（等价于全 0）。

结论：几何条件不是当前覆盖率的普遍瓶颈，但**集中**在两个地方——
`AlphaBlend_d` 与 `ConstAlphaBlend_SD*` 都要求"目标整张 + 源矩形从 (0,0) 起"，
把这几个算子改成走 `BlendRegion`（子矩形 + 视图/scissor）就能吃下这批。

`[gpu-stats] summary` 字段说明（顺带补齐）：`uploads`/`bytes`/`static` 是全层上传
次数/字节/静态内容次数；`snapshots`/`snapshotKB`/`snapshotUs` 是目标快照次数/
拷贝字节/CPU 提交耗时；`fullSnapshots`/`fullSnapshotKB` 区分"区域=整张"的那部分；
`snapshotAllocs` 是快照纹理真正被分配的（扩容）次数，复用后应远小于 `snapshots`。

## 评审 R1/R4/R8 的修法与教训（2026-12-09，t31）

**R1（静默错画）AddBlend/DarkenBlend/LightenBlend 忽略 opacity。** 这三个在
opa==255 时软件用的是 `add/darken/lighten_blend_functor`（纯算子 + HDA），固定
管线的 ADD/MIN/MAX 正好等价——但 opa<255 时软件换成 `*_blend_func(d, s, opa)`：
**先把算子结果按 opa 从目标插值过去**，固定管线表达不了，于是以前按满强度画。
现在按 opa 分支：255 继续走 CopyRect（快），<255 走新的着色器 op 40/41/42
（`addBlendOpa`/`darkenBlendOpa`/`lightenBlendOpa`，逐位照抄 functor 的掩码写法）。
blend-matrix 加了 `ltAdditive/ltDarken/ltLighten` 各一格 opa=160 做回归；
日志可见 `接管 AddBlend opa=160` 等三行。

**R4 sopa 表精度。** `gpu_blend2.frag` 原来用 float 现算 `opacityOnOpacity`，与
tvpgl.cpp 里用 `float` 生成的表在 4/65536 格差 1。现在 blend2 也采样
`Device::EnsureLookupTables()` 的两张常驻 R8 表（与 colormap 路径同一份数据）。
**坑**：加了两个采样器之后，spirv-cross 生成的 MSL 顺序变成
`uOpacityOnOpacity=0, uNegativeMul=1, uSrc=2, uDst=3`（查表 helper 在 main 之前），
而 `SDL_BindGPUFragmentSamplers` 的计数还留着 2 → uSrc/uDst 未绑定 → 所有双采样
算子输出 0（一次 32 项 ctest 失败）。改完必须同时看 `GpuShaders.h` 的 main0 签名
与绑定计数。新增单测用一张 256x256 的 dst/src（alpha 分别按列/行铺满 0..255）
一次绘制覆盖全部 65536 组 (srcA,dstA)，与表逐项比对 **0 差**。

**R8 ConstAlphaBlend。** 它是 bmCopy 带不透明度时的 **blt** 方法
（`tTVPRenderMethod_BltWithOpa<59, TVPConstAlphaBlend>`，opa==255 走 Copy/CopyColor），
以前既不在 `LookupDstBlend` 里、又被 `TryGpuFill` 当成填充分支抢先匹配（只会记一条
"取不到 color 参数"的假回退）。现在接进 `LookupDstBlend`（op 43
`constAlphaBlend`，掩码照抄 functor，结果 alpha 为 0 与软件一致），并从 TryGpuFill
的守卫里移除。

**测试手法上的两个坑**（都会造成"看起来没画"）：①`LocalTexture` 是**拷贝**输入，
回读写的是它内部的缓冲——想保留原始目标内容做期望值必须先另存一份；②绘制后
`HybridTexture` 的 `CpuValid` 仍为真，`SyncToSoftware()` 会直接返回，读回前必须
`MarkGpuModified()`。

## 设备重建、跨设备校验与绘制混合（2026-12-09，t32 / R2R3R7）

**R2 快照池悬垂。** t25 的快照池是 `Device` 成员，`Reset()` 却只释放了常驻表与
present 缓存就去 `DestroyGPUDevice`。`Create→Reset→Create` 之后池里还留着**旧
设备**的纹理，而 `Owner` 是同一个 `Device` 对象，现有自检看不出来；下一次双采样
绘制会拿它去拷贝。修法：`Reset()` 里 `snapshotScratch.reset()` 并把宽高归零（与
其它资源一起，在销毁设备之前）。单测“BlendWithDst survives a device create /
reset / create cycle”同时钉两件事：Reset 后 `HasSnapshotScratch()` 必须为假（修复
前这条 REQUIRE 直接失败），重建设备后同一笔 `AlphaBlend_d` 仍得到相同像素。

**R3 跨设备呈现校验。** `SdlGpuFrame` 自带 `device` 却从不校验；默认路径已共享
同一设备，所以历史上没暴露，但传了别家设备就是 SDL 未定义行为（Metal 上常常
“能跑”）。现在宿主消费帧时比对共享设备句柄，不一致就打一条
`[gpu] 回退 present：SdlGpuFrame 的 device 不是共享设备，改用软件帧`（只打一次）
并退回软件帧。正常路径实测 0 次误报（tslm 两后端 headless + 窗口对拍）。

**R7 DrawOverlay 的混合被覆盖。** `ApplyBlend(blend, …)` 之后又无条件按 alpha
配方重写了一整组因子，等于把传入的 BlendMode 抹掉（当前调用者只有 Alpha/None，
所以恰好没暴露）。现在删掉那段覆盖，混合状态全部交给 `ApplyBlend`（它与 CopyRect
的 pipeline(rect) 路径同一套写法）。行为不变：Alpha 分支的因子原本就与那段覆盖
逐字段相同，None 时 `enable_blend=false` 因子本就被忽略；而 Add/Darken/Lighten
将来插入时不会再被静默改回 alpha。
