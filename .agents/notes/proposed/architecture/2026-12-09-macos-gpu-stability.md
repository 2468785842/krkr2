# macOS SDL_GPU 稳定化：验收口径、现状与剩余工作

Status: proposed

把"在 macOS 上把 SDL_GPU 后端做稳"的口径、已完成项与剩余项集中在一页；实现与操作细节在
[docs/subsystems/render-presentation.md](../../../../docs/subsystems/render-presentation.md)、
[游戏与交互测试](../../../../docs/guides/game-testing.md)。范围只有 macOS arm64；Windows/Linux/
Android 未构建、未验证，vcpkg 基线未动。

## 现状事实

| 项 | 事实 | 位置 |
|---|---|---|
| 后端与开关 | `hardware` 为 SDL_GPU 合成后端，按方法名接管；接管由 `KRKR2_GPU_COPY=1` 打开（`AlphaBlend_d` 例外），默认关闭 | `cpp/core/environ/sdl3/SdlGpuRenderManager.cpp` |
| 设备 | 引擎合成与宿主呈现共用一台 `SDL_GPUDevice`（`AcquireSharedDevice()`），跨进程唯一、at-exit 销毁 | `cpp/core/environ/sdl3/SdlGpu.cpp` |
| 呈现 | macOS + `renderer=hardware` 默认走 SDL_GPU swapchain；`KRKR2_GPU_PRESENT=0/false/off/no` 关闭 | `cpp/core/environ/sdl3/SdlHost.cpp` |
| 开关语义 | 所有布尔开关共用 `EnvSwitch.h`：未设/空/空白取默认，`0|false|off|no` 关，其余非空为开 | `cpp/core/environ/sdl3/EnvSwitch.h` |
| 着色器 | 构建期 GLSL→SPIR-V/MSL；工具链缺失降级为空，`Supported()` 为假、`hardware` 退回软件 | `cpp/core/environ/CMakeLists.txt`、`sdl3/gen_shaders.py` |
| 文字 | 逐字形走 `ApplyColorMap` 族，已接管；字形快速路径因 `IsSoftware()` 恒真仍不可达 | `cpp/core/visual/impl/LayerBitmapImpl.cpp`、`cpp/core/visual/TextComposeRoute.h` |

## 性能基线

旧基线（2026-12-08，`tracy-csvexport -e`）：软件 1.18ms/帧（1038 帧）、hardware 2.93ms/帧
（738 帧），readback 42%、upload 23%、copyrect 6%。两处偏差：硬件那次运行在第 7 步 checkpoint
断言失败后中断、软件到第 11 步；两端 checkpoint 区域哈希当时都已过期。

现状（t8/t19，同会话配对、定步 1040 帧无丢帧）：`engine.frame` inclusive 软件 0.811ms vs
hardware+GPU_COPY 2.241ms（**2.2–2.8 倍**，五种口径交叉一致），self 两侧相同 → 慢在搬运不在计算。
增量里 87% 是每帧整层回读与上传。**因此不翻转 `KRKR2_GPU_COPY` 默认值**，判据、数据与翻转触发
条件见 [GPU 合成转正判定](2026-12-09-gpu-composite-flip-decision.md)。

2026-12-10 复测（Release，墙钟/CPU 斜率，见同上判定的复测节）：软件 0.501ms/帧、
hardware+GPU_COPY=1 0.666ms/帧，差距收敛到 1.33 倍；回读降到 0.05ms/帧，不再是主因。
仍高于软件基线，默认值保持不翻转。

硬门限：任意阶段 `hardware` 不高于同会话软件基线；软件侧劣化 ≤5%；同一后端连跑两次每帧均值
偏差 ≤5%。阶段目标 A 算子补齐 ≤3.10ms、B 文字上 GPU ≤2.50ms、C 呈现转正 ≤1.10ms、D 权威纹理
≤1.10ms 且 upload 均值 ≤100µs——A/B 已达成，C 的端到端门限未达成（见上），D 未开工。

## 正确性口径

- **C1 合成等价**：同场景同 `steps`、步骤集合一致时，引擎软件帧跨后端逐帧 `max_delta<=1` 且超阈
  （>1）像素数为 0（`pixel_diff.py --threshold 1` 退出 0 且 `over=0`）；同一后端连跑两次 `max_delta=0`。
- **C2 呈现等价**：窗口呈现帧（固定像素尺寸、虚拟时钟、同一帧号）允许亚像素采样边界例外，但须
  `max_delta<=32`、超阈（>1）占比 ≤0.1%，差异包围盒落在 1 像素宽边线；视频叠加层另需独立阈值。
- **C3 算子级**：每个 GPU 算子至少一条单元测试对软件公式，逐通道容差 ≤3；读目标像素的算子必须有
  "两种运算结果必须不同"的用例。
- **C4 全量**：`ctest` 全绿；有进程级资源的目标另跑单进程随机顺序（`sdlgpu_single_process`）。
- **C5 GPU 生效自证**：`[gpu] 接管 …` 行、`render.gpu.*` zone、`[gpu] shared SDL_GPUDevice created`
  三者之一出现才说明 GPU 真在跑；软件侧阴性对照必须一条都没有。
- **C6 不静默失效**：未实现算子按"物化→软件→整幅上传"回退且计数可见（`[gpu-fallback] summary`）。

## 已完成（按原计划编号）

| 计划项 | 状态 | 证据 |
|---|---|---|
| 基座：判据可复现 | 完成 | `tools/trace/window_parity.py`、`text_parity.py`、`scene_matrix.py`；`pixel_diff.py` 的 `--max-delta/--max-ratio`；tslm 黄金值已按软件路径重采 |
| 回退计数 | 完成 | 七类分类 + `[gpu] 回退 <方法>：<原因>` + `KRKR2_GPU_STATS` 的 `[gpu-fallback] summary` |
| 算子补齐（两批） | 完成 | 接管方法数 34→37，`scene_matrix --check` 通过；`Add/Darken/Lighten` 的 opa<255、sopa/negativeMul 查表、`ConstAlphaBlend` 接线均在单测与 blend-matrix 上验过 |
| 文字合成上 GPU | 完成（方案 A） | `ApplyColorMap`/`_d`/`_a`、`RemoveOpacity` 接管（text-clip 两后端逐位相等）；快照改为只拷绘制矩形（-99%/-93% 单测、tslm -56%/-55%）；方案 B 字形图集未启动 |
| 呈现转正 | 完成 | macOS 默认 swapchain、失败回退 SDL_Renderer、视频与光标自带实现；窗口对拍 blend-matrix 1/0、tslm 20/198（0.006%） |
| 共享设备（原 B4 阻断项） | 完成 | 单台 `SDL_GPUDevice` + at-exit 销毁，见 [宿主退出路径与共享设备销毁点](../../implemented/architecture/2026-12-09-host-exit-and-shared-device.md) |
| 文案与文档对齐 | 完成 | `RenderHost.cpp` 的"GPU compositing is not implemented yet"已改写；docs 四页同步（t16） |

## 剩余工作与已知缺口

1. **非最近邻插值的缩放仍回退软件**：GPU 采样器固定最近邻，只有 `StretchType==stNearest`
   时接管缩放；bilinear/cubic 等要走权重驱动的两趟重采样着色器，尚未实现。翻转已接管
   （精确），器件层与渲染管理器都接好并有逐像素单测。
2. **`IsSoftware()` 转发保留**：`hardware` 向引擎报告自己是软件，13 处分支按软件走。
   `LayerBitmapImpl.cpp` 的文字快速分支因此不可达（已记技术债），motionplayer 的裸 GL 调用是翻转
   转发前的阻断项。影响面与决策见 [IsSoftware() 转发的影响面](2026-12-09-issoftware-forwarding.md)。
3. **视频叠加层**：GPU 呈现画 overlay（`DrawVideoGpu`），截帧钩子也已包含它
   （`SdlHost.cpp` 的 `CaptureOverlayEnabled()` 分支，`CaptureGpu` 里同样调 `DrawVideoGpu`），
   所以截帧与呈现是同一条叠加路径。对拍阈值例外（`max_delta=61`、0.6%）见
   [游戏与交互测试](../../../../docs/guides/game-testing.md#窗口呈现对拍有头)
   与[视频覆盖层验证](../../implemented/testing/2026-12-09-video-overlay-verification.md)。
4. **三角形/透视只接管了轴对齐部分**：`OperateTriangles`/`OperatePerspective` 在四边形退化成
   轴对齐矩形时按软件同款换算（截断+裁剪收缩）转成一次矩形算子，能否上 GPU 由矩形路径决定；
   旋转、任意四边形与真正的透视变换仍整条回退软件。要做到通用接管需要 GPU 侧的重采样
   （软件用 double 逐像素映射，GPU 只有 float，逐位对齐不成立），因此暂不实现。

## 完成度判定（2026-12-10）

**没有完成，也不是"完整 GPU 后端"。** 现在能称为 GPU 的是：设备与呈现、按方法名的合成算子
子集、文字覆盖率合成、视频叠加与光标的绘制。引擎仍以软件纹理为权威，未接管的原语一律物化后
回退软件。逐项对照：

| 能力 | 状态 | 依据 |
|---|---|---|
| SDL_GPU 设备 / swapchain 呈现 | 已实现（macOS 默认，其他平台 `KRKR2_GPU_PRESENT=1` 选开） | `SdlHost.cpp` 的 `GpuPresentRequested`、`PresentGpu` |
| 合成算子（混合 37 个名字 + Fill/Copy/ColorMap 族） | 已实现子集，`KRKR2_GPU_COPY=1` 才接管 Fill/Copy | `SdlGpuRenderManager.cpp` 的名字表与 `OperateRect` |
| 文字覆盖率合成 | 已实现（方案 A）；字形图集方案 B 未启动 | [字形图集与算子接管](2026-12-08-glyph-atlas-gpu.md) |
| 视频叠加 / 虚拟光标 | 已实现（`DrawVideoGpu` / `DrawCursorGpu`） | 同上文件 |
| `OperateTriangles` / `OperatePerspective` | 部分实现：轴对齐四边形换算成矩形算子后走 GPU（truncate+裁剪收缩与软件一致）；旋转/任意四边形/透视仍回退软件 | `SdlGpuRenderManager.cpp` 的 `TryRectTriangles`/`TryRectPerspective` |
| 缩放 / 翻转几何 | 已实现：复制与双采样混合（含 `AlphaBlend_d`、SD）在最近邻下接管缩放、翻转总是接管；步长按绘制矩形尺寸算（快照复用不再错位）；文字合成保持 1:1（尺寸差异=裁剪）；其它插值缩放回退软件 | `MakeBlendRegion`、`gpu_blend2.frag`、`TryGpuAlphaD`/`TryGpuCopy`/`TryGpuSdBlend` |
| 局部矩形（`AlphaBlend_d`、`ConstAlphaBlend_SD*`） | 已实现（`BlendRegion` 接管，回退 2834→0） | `SdlGpuRenderManager.cpp` 的 `TryGpuAlphaD`/`TryGpuSdBlend` |
| 呈现引用（不触发写时复制） | 已实现（`AddPresentRef`/`ReleasePresentRef` + 帧首 `RetirePresent`） | `RenderManager.h`、`SdlHost.cpp` |
| `AlphaBlend_SD` | **未接线**（引擎只注册、无调用点） | `RenderManager.cpp:2835` 的注释 |
| 模板（stencil） | **未实现**，`Begin/EndStencil` 转发软件 | 同上 |
| 模板/渲染目标切换 | **未实现**，`SetRenderTarget` 转发软件 | 同上 |
| 权威纹理（D 阶段：GPU 独占、按需物化） | 已实现（`KRKR2_GPU_AUTHORITY`，默认跟随 `GPU_COPY`） | `RenderManager.h` 的 Drop/Alloc、`SdlGpu.cpp` 的 `EnsureCpu` |
| 合成默认走 GPU | **未转正**（2.2–2.8× 软件帧时间） | [GPU 合成转正判定](2026-12-09-gpu-composite-flip-decision.md) |
| Windows / Linux / Android 的 GPU 呈现与合成 | **未验证**（未构建验证） | 本页开头范围声明 |

两个开关必须始终分开写：`renderer=hardware` 默认只表示"软件合成 + GPU 呈现"；
`KRKR2_GPU_COPY=1` 才开 GPU 合成。因此"窗口对拍通过"不等于"合成走 GPU"。

## 2026-12-10 进展（窗口 + RPC 口径）

本轮把 GPU 路径放进"窗口控制模式"（`--rpc=stdio` 无 `--headless`，逐帧 `step`）里测，
顺带修了三处与控制层无关的固定开销（均已提交）：

- `4f31e52`：控制循环先派发再空闲等事件，命令到达时用用户事件唤醒 `SDL_WaitEventTimeout`，
  逐帧 `step 1` 不再每帧多付 16ms。
- `e7e74dc`：`HybridTexture::EnsureGpu` 的上传缓冲按线程复用（原来每次上传新建并清零整幅缓冲，
  1280x960 约 4.9MB）。logo 段 hardware 30.8→19.6ms/帧，游戏内 14.4→8.4ms/帧。
- `e0bb61f`：控制层帧快照复用缓冲，拷贝失败时保留上一帧，逐帧 `step` 不再重复分配 5MB。

本轮落地的 GPU 改动（均已提交）：

1. **呈现引用取代租约，消掉每帧写时复制**（`914d681`）。`TextureLease` 的 `AddRef` 把引擎
   纹理引用计数抬到 2，`Independ()` 每帧判共享并复制整幅纹理（`sample`：logo 段主线程 23% 在
   `CopySelf`，其下 `Independ`/`CreateTexture2D`/`EnsureGpu` 占 21%/13%/7%）。直接松开租约
   会让截帧拿到无效纹理（窗口截图全黑）；改为给 `iTVPTexture2D` 增加只保活、不计入
   `IsIndependent()` 的呈现引用，并在引擎绘制前等上一帧 GPU fence。hardware 逐帧
   19.6→7.1ms（logo）、8.4→2.4ms（游戏内），900 帧基准 61.2→163.0fps、16.62→3.80ms
   CPU/帧，与 software（165.4fps/3.52ms）持平；窗口像素 `max_delta=0`。
2. **子矩形接管**（`28aab87`、`ce4f0c6`）。`ConstAlphaBlend_SD*` 与 `AlphaBlend_d` 改用
   `BlendRegion`（viewport+scissor+源原点），`[gpu-fallback]` 从 2834 降到 0；sd-transition
   与 blend-matrix 的 reference/window 对拍均 `max_delta=0`。成本在呈现引用改造后已中性
   （GPU_COPY=0 3.33→3.26ms/帧，GPU_COPY=1 3.29→3.37ms/帧）。
3. **`SdlGpuFrame` 尺寸核对**（`1d0c1c9`）：帧尺寸与源纹理不符时退回软件帧并记日志。

结论不变：GPU 合成（`KRKR2_GPU_COPY=1`）的端到端帧时间仍高于软件，默认值不翻转。
**GPU 任务未完成**，逐项见"剩余工作与已知缺口"：非最近邻插值的缩放、三角形/透视接管、
Windows/Linux/Android 验证；D 阶段（权威纹理）与缩放/翻转已在 2026-12-09/10 落地。

## 2026-12-10 修正：快照复用时源采样步长算错（标题页 / １.ks:65 画面不一致）

**症状**：`--set=renderer=hardware` 与 `renderer=software` 在同一场景（标题页静止帧、
推进 30 句对话后的 `１.ks:65`）画面不一致：标题页 `max_delta=254`、80.6% 像素不同，人物画被
水平条带切开、右侧按钮区发白；`１.ks:65` 为 `max_delta=188`、83.8%。无头引擎帧与窗口呈现帧
给出同一组差异，说明差异在合成结果本身，不在呈现。

**定位路径**（每步都留下可复现证据）：

1. 逐帧比对引擎帧哈希（`seed=0`，等待可见 `start` 图层后逐帧 `step 1`）：前 591 帧完全一致，
   第一处分歧在 serial 353（标题演出收尾）。
2. 在该帧导出合成调用（`OperateRect` 逐调用：方法名、目标/源矩形、纹理尺寸与指针、走了哪条
   路径）：只有 `AlphaBlend_d` 走 GPU，其余仍在 `KRKR2_GPU_COPY=0` 的软件路径；用
   `KRKR2_GPU_SKIP=AlphaBlend_d` 强制回退，哈希立刻与软件一致 → 锁定 `AlphaBlend_d`。
3. 把该调用的输入/输出落盘（目标矩形 (0,0,446,244)、源矩形 (813,44,1259,288)，两张纹理
   都是 1280x720）后发现：GPU 输出与软件公式在 108824 像素里只有 44612 个一致，且
   `dst(0,0)` 采到的是 `dst(1,1)` 附近的值 → 采样位置整体错位。
4. 根因：`gpu_blend2.frag` 的 `uvSrcOf` 用 `textureSize(uDst)`（目标快照纹理尺寸）当源采样
   步长的分母。快照纹理是"只增不减"复用的（`Device::SnapshotScratch`），画 446x244 的矩形
   时它可能是 1280x720，步长被算成 `446/1280`，源只采到左上角一小块。目标 UV 仍应用纹理
   尺寸（快照内容在纹理左上角），这条原本是对的。

**修复**：`Blend2Draw` 把本次绘制的目标矩形尺寸放进 `Rect2.zw`（`srcExtent[2..3]`），
`uvSrcOf` 只用它算步长；`uvDstOf` 保持按快照纹理尺寸换算。新增单测
"BlendAlphaD keeps a sub-rect aligned when the snapshot is reused"：先用 16x16 整层混合撑大
快照，再画 6x5 局部矩形逐像素对软件公式——在旧着色器上失败、修复后通过。

**验收（Debug，`seed=0`，`KRKR2_GPU_COPY` 保持默认关闭）**：

| 检查 | 结果 |
|---|---|
| 标题页引擎帧（`renderer=software` vs `hardware`） | 哈希相同、BMP 逐字节相同 |
| 标题页窗口呈现帧 | 引擎帧相同；窗口帧 0.06% 像素差异（边界采样，C2 口径内） |
| `１.ks:65`（30 句对话后，serial 1518） | 哈希相同（`4885317157226123633`），BMP 逐字节相同 |
| tslm 13 步黄金检查点（`--engine-arg=--set=renderer=hardware`） | 13/13 通过 |
| `ctest` | 325/325 |

注意：`KRKR2_GPU_COPY` 不是软件/硬件开关，`--set=renderer=software|hardware` 才是；本轮所有
对拍都保持 `KRKR2_GPU_COPY` 关闭，`hardware` 仍然只是"软件合成 + GPU 呈现"，`AlphaBlend_d`
与文字合成两条不受该开关限制的接管路径才是被验证的对象。

## 2026-12-10 复测：steps.json 两后端速度（含 `KRKR2_GPU_COPY=1`）

同一份 `tools/game-smoke/games/tslm/steps.json`、同一私有副本、`seed=0`、每次
`--purge-savedata`，两后端 13/13 检查点全过，帧序列一致（serial 702）。行是端到端
`run_steps.py` 全程（含启动、截图与区域哈希），括号里是只算推进的每帧耗时：

| 构建 | 配置 | 耗时 | 每帧 |
|---|---|---|---|
| Debug | `renderer=software` | 9.82 s（三次均值） | 13.1 ms |
| Debug | `renderer=hardware`，`GPU_COPY` 关 | 12.51 s | 16.9 ms |
| Debug | `renderer=hardware`，`GPU_COPY=1` | 10.83 s | 15.1 ms |
| Release | `renderer=software` | 1.46 s（暖机后） | 2.00 ms |
| Release | `renderer=hardware`，`GPU_COPY` 关 | 2.18 s | 3.01 ms |
| Release | `renderer=hardware`，`GPU_COPY=1` | 2.92 s | 4.11 ms |

读法：

- **Release**：`GPU_COPY=1` 约为软件的 2 倍、比 `GPU_COPY=0` 再慢 37%。这条无头流程每步都要
  截图/区域哈希，GPU 权威纹理时每次都要整层回读；Release 的 CPU 混合本来就快，同步开销摊不掉。
- **Debug**：方向相反，`GPU_COPY=1`（10.83 s）比 `GPU_COPY=0`（12.51 s）快 13%，因为 Debug 的
  软件混合慢，GPU 省下的计算超过同步开销；但仍慢于 software。
- 结论不变：**默认值不翻转**。翻转的前提是窗口内连续渲染场景的端到端帧时间不高于软件，
  见 [GPU 合成转正判定](2026-12-09-gpu-composite-flip-decision.md)。

### 带窗口复测（同一份 steps.json，真实窗口，`--windowed`）

| 构建 | 配置 | 全程耗时 | 600 帧连续推进 |
|---|---|---|---|
| Release | `renderer=software` | 6.07 s | 0.70 ms/帧 |
| Release | `renderer=hardware`，`GPU_COPY` 关 | 6.12 s | 0.73 ms/帧 |
| Release | `renderer=hardware`，`GPU_COPY=1` | 6.05 s | 0.68 ms/帧 |
| Debug | `renderer=software` | 10.57 s | 1.00 ms/帧 |
| Debug | `renderer=hardware`，`GPU_COPY` 关 | 12.94 s | 1.27 ms/帧 |
| Debug | `renderer=hardware`，`GPU_COPY=1` | 12.44 s | 0.77 ms/帧 |

带窗口后 Release 三种配置的每帧耗时几乎相同（0.68–0.73ms），呈现与 RPC 命令开销盖过了
合成差异；全程耗时（6.0–6.1s）主要由控制面决定（`wait_layer` 每帧一次 `state` 快照 +
两次截帧），三配置差异在 1% 内。Debug 下 `GPU_COPY=1` 仍优于 `GPU_COPY=0`（0.77 vs
1.27ms/帧），与无头结论一致。

窗口下最初检查点哈希与无头不一致（`55a6d573e4ea` vs 黄金 `600f7ffe…`），原因不是时钟：
控制通道早已让窗口宿主用虚拟时钟，逐帧哈希与无头完全一致；差异来自 `screenshot` 在窗口
宿主上取的是窗口像素（letterbox 后的 2560×1384）。给控制协议加 `target=frame`（写引擎软件
帧）后，`run_steps.py --windowed` 默认用它，窗口运行的检查点哈希与无头黄金一致，13 步全部
通过；`--screenshot-target window` 仍可取窗口像素。

### 2026-12-10 三角形/透视：轴对齐四边形接管 + 窗口黄金对比

`OperateTriangles`/`OperatePerspective` 原来整条转发软件。现在若四边形退化成轴对齐矩形
（软件自己也有同样的捷径），按软件同款换算——`tTVPRect` 截断、裁剪矩形 `rcclip` 求交、
源矩形按比例收缩——转成一次矩形算子派发，能否上 GPU 交给已有的矩形路径。换算逐行对齐软件，
所以结果不变，只是这条路径也能吃到 GPU 收益。

实现：`SdlGpuRenderManager.cpp` 的 `TryRectTriangles`/`TryRectPerspective` + `DispatchRectQuad`；
`isDoubleEqual`（1e-3）与 `TVPIntersectRect` 与软件同一口径。旋转、任意四边形与真正的透视
变换仍回退软件：软件用 double 逐像素做映射，GPU 只有 float，逐位对齐不成立。

**验证**（Debug，窗口，`seed=0`，`run_steps.py --windowed`，截图取引擎帧）：

| 配置 | 结果 |
|---|---|
| `renderer=software` | 13/13 通过（黄金哈希未变） |
| `renderer=hardware`，`GPU_COPY` 关 | 13/13 |
| `renderer=hardware`，`GPU_COPY=1` | 13/13 |
| 逐帧比对（软件 vs 硬件 `GPU_COPY=1`，标题演出 738 帧） | 738/738 帧哈希相同 |

tslm 的三角形调用全部是轴对齐 `Copy`（源 800×600、目标 800×600 浮点原点如 239.488，软件截断
为 239），因此这条路径在真实游戏里确实被接管；该段耗时被其它算子与呈现盖住，未测出可辨差异。

## 完成条件

C1~C6 全绿；单进程随机顺序与 `ctest` 都通过；两后端无头对拍与窗口呈现对拍各有一条固定命令；
`hardware` 在 macOS 默认可用（呈现默认、合成默认关）并写明未验证平台；docs 已同步。

2026-12-10 逐项核对（Debug，macOS arm64）：

| 条件 | 结果 | 证据 |
|---|---|---|
| C1 合成等价 | 通过 | 标题页与 `１.ks:65`：引擎帧哈希相同、BMP 逐字节相同；blend-matrix 对拍 `max_delta=0` |
| C2 呈现等价 | 通过 | blend-matrix 窗口 `max_delta=0`；tslm 标题页窗口 0.06% 像素边界差异 |
| C3 算子级 | 通过 | `sdlgpu_tests` 63 条（含新增快照复用与不透明源两条） |
| C4 全量 | 通过 | `ctest` 325/325；`sdlgpu_single_process` 通过 |
| C5 GPU 生效自证 | 通过 | `[gpu] 接管 …`、`render.gpu.*`、`shared SDL_GPUDevice created` 均出现 |
| C6 不静默失效 | 通过 | `[gpu-fallback]` 分类计数；子矩形改造后几何类回退为 0 |
| 未验证平台 | 未完成 | Windows / Linux / Android 未构建、未运行 |

## 风险与回退

- 着色器工具链缺失会让 GPU 静默禁用：GPU 验收先过 C5。
- 浮点混合与定点查表不可能逐像素相同，C1/C2 容差是唯一防线；超出就修公式，不放宽口径。
- `KRKR2_GPU_COPY` 默认关闭期间，`hardware` = 软件合成 + GPU 呈现；文档必须始终写清两个开关独立，
  否则"对拍通过"会被误读成"合成走 GPU"。
- 软件后端始终保留：基准与低端回退，`"software"` 注册不得移除。
