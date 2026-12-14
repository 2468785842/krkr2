# macOS SDL_GPU 稳定化：验收口径、现状与剩余工作

Status: archived（迁移期历史记录）

> **已落地（2026-12-15）**：GPU-only 迁移完成（t22），软件渲染后端删除、GPU 是唯一像素权威、
> 未接管即显式拒绝，见 [GPU 唯一渲染后端：决定与落地结果](../../implemented/architecture/2026-12-14-gpu-only-renderer-decision.md)。本文的"转正/不翻默认值"、
> "与软件基线配对"与软件侧阴性对照属于双后端期口径，已作废；C1/C3/C5/C6 的像素与自证判据保留
> 为历史参考口径，历史测量保留。

把"在 macOS 上把 SDL_GPU 后端做稳"的口径、已完成项与剩余项集中在一页；实现与操作细节在
[docs/subsystems/render-presentation.md](../../../../docs/subsystems/render-presentation.md)、
[游戏与交互测试](../../../../docs/guides/game-testing.md)。范围只有 macOS arm64；Windows/Linux/Android
未构建、未运行，vcpkg 基线未动。按日期展开的过程在[同名 .log.md](2026-12-09-macos-gpu-stability.log.md)。

## 现状事实

| 项 | 事实 | 位置 |
|---|---|---|
| 后端与开关 | `hardware` 为 SDL_GPU 合成后端，按方法名接管；`KRKR2_GPU_COPY=1` 打开 Fill/Copy 与混合算子的接管，默认关闭。Linear/Cubic 权重重采样、`AlphaBlend_d`、`ApplyColorMap` 族不受该开关限制（不接管就得把整条绘制丢给软件，属一致性能力） | `cpp/core/environ/sdl3/SdlGpuRenderManager.cpp` |
| 设备 | 引擎合成与宿主呈现共用一台 `SDL_GPUDevice`（`AcquireSharedDevice()`），跨进程唯一、at-exit 销毁 | `cpp/core/environ/sdl3/SdlGpu.cpp` |
| 呈现 | macOS + `renderer=hardware` 默认走 SDL_GPU swapchain；`KRKR2_GPU_PRESENT=0/false/off/no` 关闭 | `cpp/core/environ/sdl3/SdlHost.cpp` |
| 着色器 | 构建期 GLSL→SPIR-V/MSL；工具链缺失降级为空，`Supported()` 为假、`hardware` 退回软件 | `cpp/core/environ/CMakeLists.txt`、`sdl3/gen_shaders.py` |
| 缩放 | `stLinear`/`stCubic` 走 GPU 权重重采样（Q11 权重表，与软件同一份生成代码），`stNearest` 走既有最近邻路径，`stFastLinear`（Area）回退软件并单列 `areaScale` 计数 | `SdlGpuRenderManager.cpp`、`sdl3/shaders/gpu_resize.frag`、`cpp/core/imageops/ImageOps_native.cpp` |
| 文字 | 逐字形走 `ApplyColorMap` 族，已接管；快速路径改由能力查询 `IsGpuComposited()` 判定且 `KRKR2_GPU_TEXT_FAST` 默认关闭；`IsSoftware()` 仍如实转发 | `cpp/core/visual/impl/LayerBitmapImpl.cpp`、`cpp/core/visual/RenderManager.h` |

## 性能基线

旧基线（2026-12-08，`tracy-csvexport -e`）：软件 1.18ms/帧（1038 帧）、hardware 2.93ms/帧（738 帧），
readback 42%、upload 23%、copyrect 6%；硬件那次运行中途 checkpoint 断言失败、两端的区域哈希都已过期。

现状（2026-12-11 独立复测，Release，独占机器，引擎 `fd9f9b76…`，按
`tools/game-smoke/games/tslm/steps.json` 驱动，每轮 `--purge-savedata`）：无头 702 帧全程 software
2.31–3.29ms/帧、hardware（`GPU_COPY=0`）3.82、`GPU_COPY=1` 4.49–4.66；窗口 600 帧量测 software
3.231、`GPU_COPY=0` 3.335、`GPU_COPY=1` 6.367（另一轮 3.213，首跑异常、窗口口径方差大）。
GPU 合成仍不优于软件与当前默认，**因此不翻转 `KRKR2_GPU_COPY` 默认值**；判据与触发条件见
[GPU 合成转正判定（archived）](../../archived/architecture/2026-12-09-gpu-composite-flip-decision.md)。

硬门限：任意阶段 `hardware` 不高于同会话软件基线；软件侧劣化 ≤5%；同一后端连跑两次每帧均值
偏差 ≤5%。阶段目标 A 算子补齐 ≤3.10ms、B 文字上 GPU ≤2.50ms、C 呈现转正 ≤1.10ms、D 权威纹理
≤1.10ms 且 upload 均值 ≤100µs——A/B 已达成，C 的端到端门限未达成（见上），D 未开工。

## 正确性口径

- **C1 合成等价**：同场景同 `steps`、步骤集合一致时，引擎软件帧跨后端逐帧 `max_delta<=1` 且超阈
  （>1）像素数为 0（`pixel_diff.py --threshold 1` 退出 0 且 `over=0`）；同一后端连跑两次 `max_delta=0`。
- **C2 呈现等价**：窗口呈现帧（固定像素尺寸、虚拟时钟、同一帧号）允许亚像素采样边界例外，但须
  `max_delta<=32`、超阈（>1）占比 ≤0.1%，差异包围盒落在 1 像素宽边线；视频叠加层另需独立阈值。
- **C3 算子级**：每个 GPU 算子至少一条单元测试对软件公式，逐通道容差 ≤3；读目标像素的算子必须有
  "两种运算结果必须不同"的用例，并断言 `TakenOverOnGpu`/`WeightedResampleDrawCount` 之类正证据，
  否则像素一致可能只是"两边都走软件"。
- **C4 全量**：`ctest` 全绿；有进程级资源的目标另跑单进程随机顺序（`sdlgpu_single_process`）。
- **C5 GPU 生效自证**：`[gpu] 接管 …` 行、`render.gpu.*` zone、`[gpu] shared SDL_GPUDevice created`
  三者之一出现才说明 GPU 真在跑；软件侧阴性对照必须一条都没有。
- **C6 不静默失效**：未实现算子按"物化→软件→整幅上传"回退且计数可见（`[gpu-fallback] summary`）。

## 已完成（按原计划编号）

| 计划项 | 状态 | 证据 |
|---|---|---|
| 基座：判据可复现 | 完成 | `tools/trace/window_parity.py`、`text_parity.py`、`scene_matrix.py`；`pixel_diff.py` 的 `--max-delta/--max-ratio`；tslm 黄金值已按软件路径重采 |
| 回退计数 | 完成 | 八类分类（新增 `areaScale`，让"Area 变长权重未接管"与几何拒绝分开可见）+ `[gpu] 回退 <方法>：<原因>` + `KRKR2_GPU_STATS` 的 `[gpu-fallback] summary` |
| 算子补齐（两批） | 完成 | 接管方法数 34→37，`scene_matrix --check` 通过；`Add/Darken/Lighten` 的 opa<255、sopa/negativeMul 查表、`ConstAlphaBlend` 接线均在单测与 blend-matrix 上验过 |
| GPU 权重重采样（Linear/Cubic） | 完成 | 单测以 `TVPImageOps::Resize` 为 oracle，11 组几何逐通道实测 0；管理器级 Copy/AlphaBlend 缩放 0 差并断言重采样计数 +1；stretch-matrix 两后端 C1/C2 `max_delta=0` |
| `AlphaBlend_SD` 接线 | 完成（仅算子级） | 单源语义：走 `LookupDstBlend`→目标快照的 dstBlend 分支；单测对 tvpgl oracle 实测差 0；引擎无调用点，见"剩余工作" |
| 文字快速路径能力查询 | 完成（默认关闭） | `IsGpuComposited()` 只回答"这一笔能否交给 GPU 合成"；默认配置两后端 0 差，开关打开记录 40 灰阶/2.762% |
| 文字合成上 GPU | 完成（方案 A） | `ApplyColorMap`/`_d`/`_a`、`RemoveOpacity` 接管（text-clip 两后端逐位相等）；快照改为只拷绘制矩形；方案 B 字形图集未启动 |
| 呈现转正 | 完成 | macOS 默认 swapchain、失败回退 SDL_Renderer、视频与光标自带实现；窗口对拍 blend-matrix 1/0、tslm 20/198（0.006%） |
| 共享设备（原 B4 阻断项） | 完成 | 单台 `SDL_GPUDevice` + at-exit 销毁，见 [宿主退出路径与共享设备销毁点](../../implemented/architecture/2026-12-09-host-exit-and-shared-device.md) |
| 文案与文档对齐 | 完成 | `RenderHost.cpp` 的"GPU compositing is not implemented yet"已改写；docs 四页同步 |

## 剩余工作与已知缺口

1. **Area（`stFastLinear`）缩放仍回退软件**：每个目标像素可能覆盖任意多条源列/行，权重表变长，整数倍缩小还走另一套整数累加；本轮只保证自拷贝与普通缩放都正确回退并计入 `areaScale`。
2. **`AlphaBlend_SD` 已接线但引擎无调用点**：软件侧它是 `tTVPRenderMethod_BltWithOpa_SD`
   （`FuncWithOpa(dst, dst, src, w, opa)`）——单纹理 Blt、目标行自己当 src1；`ConstAlphaBlend_SD*`
   才是双纹理 TransBlt ABI。引擎当前不产生这条调用（转场只用 `ConstAlphaBlend_SD*`），
   所以只有算子级证据，场景级覆盖要等真实调用路径。
3. **文字快速路径默认关闭，根因是 RGB 双预乘**：快速路径先 `TVPConvertAlphaToAdditiveAlpha`，
   `AlphaBlend_a` 内部再做一次 `alpha_to_premulalpha`（`cpp/core/visual/tvpgl.cpp:708-728` →
   `TVPAddAlphaBlend_a_d/_a`，`cpp/core/visual/tvpgl.h:115-179`），RGB 被乘两遍覆盖率；两条路径**都**会改写
   目标 alpha、只是公式不同（慢路径 `ApplyColorMap_d` 走 sopa 表，`cpp/core/visual/tvpgl.cpp:5722`），实测差异
   全在 RGB。`AlphaBlend_a` 与 `PerspectiveAlphaBlend_a` 在引擎里是同一方法实例（名字被后者覆盖），
   因此快速路径绘制在管理器中显示为 `PerspectiveAlphaBlend_a`，未从 `KRKR2_GPU_COPY` 放开
   （会同时改 layerExPerspective 的默认路径）。另一条已知盲区：tslm 副本的对白文字是图像、
   不经过 `InternalBlendText`，两端 `[text]` 行都是 0，所以 `text_parity.py --require-takeover`
   在该副本上必然 exit 1；要闭这条门得换真走引擎文字合成的夹具或改工具（本轮门限用
   text-clip-alpha）。
4. **`IsSoftware()` 转发保留**：`hardware` 向引擎报告自己是软件，13 处分支里 12 处仍按软件走
   （只有文字快速路径改用 `IsGpuComposited()`）。motionplayer 的裸 GL 调用与
   `InternalComplete2_GPU`/9-patch 的"GPU 持有权威像素"语义是翻转转发前的阻断项，
   影响面与决策见 [IsSoftware() 转发的影响面](../../proposed/architecture/2026-12-09-issoftware-forwarding.md)。
5. **模板/渲染目标切换未实现**：`Begin/EndStencil`、`SetRenderTarget` 转发软件；要接管需先重做
   GPU 权威模型与 motionplayer 的方法集，本轮明确不做。
6. **三角形/透视只接管了轴对齐部分**：旋转、任意四边形与真正的透视变换仍整条回退软件（软件用 double 逐像素映射，GPU 只有 float，逐位对齐不成立）。
7. **字形图集（方案 B）未启动**：GPU 合成未转正，收益不可测。
8. **视频叠加层**：截帧与呈现走同一条 `DrawVideoGpu` 路径，对拍阈值例外（`max_delta=61`、0.6%）见[游戏与交互测试](../../../../docs/guides/game-testing.md#窗口呈现对拍有头)。
9. **Windows / Linux / Android**：未构建、未运行；Vulkan 的着色器槽序与共享设备行为需实机复核。

## 完成度判定（2026-12-11）

**没有完成，也不是"完整 GPU 后端"。** 能称为 GPU 的是：设备与呈现、按方法名的合成算子子集、文字覆盖率合成、非最近邻缩放的重采样、视频叠加与光标；引擎仍以软件纹理为权威，未接管的原语一律物化后回退软件。逐项对照：

| 能力 | 状态 | 依据 |
|---|---|---|
| SDL_GPU 设备 / swapchain 呈现 | 已实现（macOS 默认，其他平台 `KRKR2_GPU_PRESENT=1` 选开） | `SdlHost.cpp` 的 `GpuPresentRequested`、`PresentGpu` |
| 合成算子（混合 37 个名字 + Fill/Copy/ColorMap 族） | 已实现子集，`KRKR2_GPU_COPY=1` 才接管 Fill/Copy | `SdlGpuRenderManager.cpp` 的名字表与 `OperateRect` |
| 文字覆盖率合成 | 已实现（方案 A）；字形图集方案 B 未启动（后已落地，见 [字形图集与算子接管](../../proposed/architecture/2026-12-08-glyph-atlas-gpu.md)） | `GlyphAtlas.cpp` |
| 视频叠加 / 虚拟光标 | 已实现（`DrawVideoGpu` / `DrawCursorGpu`） | 同上文件 |
| `OperateTriangles` / `OperatePerspective` | 部分实现：轴对齐四边形换算成矩形算子后走 GPU；旋转/任意四边形/透视仍回退软件 | `SdlGpuRenderManager.cpp` 的 `TryRectTriangles`/`TryRectPerspective` |
| 缩放几何 | Linear/Cubic 重采样已接管（含自拷贝 dst==src：先重采样到独立暂存纹理再 1:1 合成）；Nearest 行为不变；Area 回退并记 `areaScale`；翻转总是接管；文字合成保持 1:1（尺寸差异=裁剪） | `TryGpuWeightedResample`、`gpu_resize.frag`、`TryGpuCopy` |
| 局部矩形（`AlphaBlend_d`、`ConstAlphaBlend_SD*`） | 已实现（`BlendRegion` 接管，回退 2834→0） | `SdlGpuRenderManager.cpp` 的 `TryGpuAlphaD`/`TryGpuSdBlend` |
| 呈现引用（不触发写时复制） | 已实现（`AddPresentRef`/`ReleasePresentRef` + 帧首 `RetirePresent`） | `RenderManager.h`、`SdlHost.cpp` |
| `AlphaBlend_SD` | 已接线（单源 dstBlend），**引擎无调用点** | `LookupDstBlend`、`tools/trace/scene_matrix.json` |
| 模板（stencil）/渲染目标切换 | **未实现**，`Begin/EndStencil`、`SetRenderTarget` 转发软件 | `SdlGpuRenderManager.cpp` |
| 权威纹理（D 阶段：GPU 独占、按需物化） | 已实现（`KRKR2_GPU_AUTHORITY`，默认跟随 `GPU_COPY`） | `RenderManager.h` 的 Drop/Alloc、`SdlGpu.cpp` 的 `EnsureCpu` |
| 合成默认走 GPU | **未转正**（当时无头 1.4–2.0×、窗口不优于软件）；2026-12-15 GPU-only 后成为唯一行为 | [GPU 合成转正判定（archived）](2026-12-09-gpu-composite-flip-decision.md) |
| Windows / Linux / Android 的 GPU 呈现与合成 | **未验证**（未构建验证） | 本页开头范围声明 |

两个开关必须始终分开写：`renderer=hardware` 默认只表示"软件合成 + GPU 呈现"；
`KRKR2_GPU_COPY=1` 才让 Fill/Copy 与混合走 GPU 合成。因此"窗口对拍通过"不等于"合成走 GPU"。

## 2026-12-11 独立验证（Debug，macOS arm64，引擎 `b053367e…`）

命令都从仓库根执行；产物在 `out/gpu-gaps/verify-t8/`。只有本表列出的项被验过。

| 项 | 结果 |
|---|---|
| C1/C2 `window_parity --game tools/game-smoke/repros/fixtures/stretch-matrix --frames 30 --repeat 2`（`GPU_COPY=0` 与 `=1` 各一轮） | reference 608×600 `max_delta=0`、超阈 0/364800；window 1216×1200 `max_delta=0`、0/1459200；repeat 两后端全 0；软件参考帧 sha256=`52474583…` 与旧基线逐字节一致 |
| C1/C2 `--game tools/game-smoke/repros/fixtures/text-clip-alpha`（默认） | reference 480×260 `max_delta=0`、0/124800；window 960×520 0、0/499200；repeat 0；两侧 `route=slow(…) reason=text-fast-path-disabled(KRKR2_GPU_TEXT_FAST)` |
| 对照（非门限）`KRKR2_GPU_TEXT_FAST=1` | 两后端 reference/window `max_delta=40`、3447/124800=2.762%、bbox `[53,44,180,199]`、repeat 0；gate 按设计 FAIL |
| C5/C6 stretch-matrix（`GPU_COPY=0` / `=1`） | 默认 `[gpu-fallback] summary total=5 areaScale=5`，`=1` 时 `total=10 scale=5 areaScale=5`（scale 只剩 nearest 列）；两轮都有 `[gpu] 接管 Copy（权重重采样 Linear/Cubic 64x48→128x96）`，software `[gpu]` 行 0 |
| C5/C6 tslm `steps.json` hardware | `total=41 areaScale=41`，含 `[gpu] 接管 Copy（权重重采样 Linear 1280x720→128x72）`；software 0 条 |
| C4 `ctest --test-dir out/macos/debug --output-on-failure --no-tests=error`；`scene_matrix.py --check` | 340/340 通过、`#79 sdlgpu_single_process` Passed；`sdlgpu_tests --order rand --rng-seed 20261209` 78 用例（77 通过/1 聚合跳过）、2369 断言；`image_ops_tests` 7 用例/25403 断言；`--check` exit 0 |
| tslm 13 步黄金（software / `GPU_COPY=0` / `=1`）与标题逐帧 | 各 13/13，检查点区域哈希 `600f7ffe…`/`8608802e…` 命中、三配置最终帧哈希均 `4897082180839023005`、`data.xp3` match；标题演出 800 帧（seed=0，software vs `GPU_COPY=1`）serial+hash 800/800 相同 |
| 性能（Release，独占） | 见"性能基线"；GPU 合成仍慢，默认值不翻 |

**未覆盖**：Windows/Linux/Android 运行验证；Tracy `render.gpu.*` zone（本轮未开 Tracy，C5 用共享设备行与接管行满足）；tslm 窗口黄金与窗口 C2（只做了无头）；`AlphaBlend_SD` 场景级（引擎无调用点）；性能为单机单会话（窗口 `GPU_COPY=1` 首跑 9.53s 为一次性异常，重跑 6.28s）。两处非阻断观察：Linear/Cubic 重采样不受 `KRKR2_GPU_COPY` 限制，写开关范围时要注明；`text_parity.py` 解析 `[gpu] 接管` 名字时会把 `Copy（权重重采样…` 截断，属展示层问题。

## 完成条件

C1~C6 全绿；单进程随机顺序与 `ctest` 都通过；两后端无头对拍与窗口呈现对拍各有一条固定命令；
`hardware` 在 macOS 默认可用（呈现默认、合成默认关）并写明未验证平台；docs 已同步。

2026-12-11 逐项核对（Debug，macOS arm64）：C1/C2 通过（stretch-matrix 与 text-clip-alpha 各 0/0、repeat 0）；
C3 通过（78 用例，缩放与 `AlphaBlend_SD` 都有 oracle 与正证据断言）；C4 通过（340/340 + 单进程随机序）；
C5 通过（共享设备行 + 重采样接管行，software 侧 0 条）；C6 通过（八类计数可见，默认只剩 Area 的 5 次）；未验证平台未完成。

## 风险与回退

- 着色器工具链缺失会让 GPU 静默禁用：GPU 验收先过 C5。
- 浮点混合与定点查表不可能逐像素相同，C1/C2 容差是唯一防线；超出就修公式，不放宽口径。
- 权重表是精确整数（Q11），但 cubic 的垂直合成按行内字节下标分成浮点前缀与整数尾部两段，GPU 逐分支复刻，改着色器时必须保持这个分界。
- `KRKR2_GPU_COPY` 默认关闭期间，`hardware` = 软件合成 + GPU 呈现；文档必须始终写清两个开关独立，
  否则"对拍通过"会被误读成"合成走 GPU"。
- 软件后端始终保留：基准与低端回退，`"software"` 注册不得移除。
