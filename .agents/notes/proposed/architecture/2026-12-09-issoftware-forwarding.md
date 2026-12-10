# IsSoftware() 转发的影响面与文字快速分支去留

Status: proposed

`cpp/core/environ/sdl3/SdlGpuRenderManager.cpp` 的 `SoftwarePassthrough::IsSoftware()` 转发给软件管理器，
于是 `TVPIsSoftwareRenderManager()` 在 `renderer=hardware` 下恒为真。这条语义决定的不只是文字：
全仓 13 处 `IsSoftware()` / `TVPIsSoftwareRenderManager()` 分支都按"软件"走。本记录枚举影响面、给出决策
（保留转发，不翻、不删），并写清技术债与触发条件。

## 影响面

| # | 调用点 | 当前行为（hardware 报自己是软件） | 翻转后行为 | 风险 |
|---|---|---|---|---|
| 1 | `LayerBitmapImpl.cpp` 的 `fastGPURoute` | **已与转发解耦**：判据改为 `IsGpuComposited()`（hardware 报真）&& `KRKR2_GPU_TEXT_FAST`（默认关）；默认仍走慢路径 `ApplyColorMap` 族（GPU 已接管，两后端 0 差） | 不再随转发翻转；显式打开开关才进 `_CharacterTextureRGBA` + `AlphaBlend_a` 快速路径 | 中：两条路径像素不等价（RGB 双预乘，见下文证据），所以默认关闭 |
| 2 | `LayerIntf.cpp` 的 `IsGPU()`（4 处：CopyRect 偏移、`InternalComplete2_GPU`、`tCompleteDrawable_GPU`） | 假 → `InternalComplete2`/`tCompleteDrawable`（当前生产路径） | 真 → `InternalComplete2_GPU` + `Draw_GPU` + `tCompleteDrawable_GPU` | **高**：这条是 OGL 时代的"GPU 持有权威像素"完成路径，与 SDL_GPU 的"CPU 镜像权威"模型相反，会改 `Layer.getPixel`/`saveLayerImage`/存档缩略图看到的内容 |
| 3 | `LayerBitmapIntf.cpp` 9-patch 的 `!IsSoftware()` | 假 → 软件 `BltImage` | 真 → `GetRenderMethod("Copy")` + `GetTextureForRender` 纹理路径 | **高**：假定目标纹理可作 render target、生命周期与同步语义都不同，SDL_GPU 下未验证 |
| 4 | `motionplayer/PrivateMotionGLL.cpp` 的 `selectPrivateMotionGLLRenderMethod` | 软件方法名 | GPU 方法名（`PsScreenBlend_color` 等）+ `alpha_threshold` | 高：插件侧在 SDL_GPU 下未验证 |
| 5 | `PrivateMotionGLL.cpp` 的 stencil 三处 | 跳过 GL | **裸 GL 调用**（`glClear`/`glStencilOp`/`glEnable(GL_STENCIL_TEST)`/`glDepthMask`） | **高（阻断）**：SDL_GPU 后端没有 GL 上下文 |
| 6 | `motionplayer/PlayerRenderTargets.cpp` 的 `selectD3DRenderMethod` | 软件方法名 | GPU 方法名 | 高：同 #4 |
| 7 | `PlayerRenderTargets.cpp` 的 stencil 三处 | 跳过 GL | 裸 GL 调用 | **高（阻断）**：同 #5 |
| 8 | `motionplayer/PlayerRenderInternal.cpp` 的 `isAccurateSlaRenderEnabled` | 软件 → 恒 `true`（精确路径） | 跟随 `IsSoftware()`：hardware 仍报软件，故当前仍为 true；CLI/settings 合并后已不读 `ogl_accurate_render` | 中低：只有 `IsSoftware()` 语义改变时才会翻到非精确路径 |
| 9 | `RenderManager.cpp` 的 `TVPRecycleRenderTexturesOnExit` | 已注册 manager 都报软件 → 不回收 | 调 `iTVPTexture2D::RecycleProcess()` 回收 GPU 纹理 | 中：退出期行为变化，可能暴露生命周期问题 |
| 10 | `RenderManager_ogl.cpp` 的 `IsSoftware() { return false; }` | 该文件已在 CLI/settings 合并时删除，不再存在 | — | 无 |
| 11 | `RenderManager.h` 默认实现、`RenderManager.cpp` 软件管理器实现 | 定义本身 | — | 无 |
| 12 | `SdlGpuRenderManager.cpp` 的转发 | 恒真 | 恒假 | 被评估点 |
| 13 | `layerExPerspective.cpp` 的 `IsSoftware()` | 整段注释掉 | — | 无 |

分类结论：**#1 已解耦（改用独立能力查询，见下节），其余 12 处仍按 `IsSoftware()` 的软件语义走**；
其中 2 处是裸 GL 调用（#5、#7），4 处涉及"GPU 持有权威像素"或未验证的 GPU 方法集（#2、#3、#4/#6）。

## 决策：C（保留转发，不改分支），并加一条选择日志

- **A（翻转转发）否决**：#5、#7 会往没有 GL 上下文的进程里发 `gl*` 调用；#2、#3 会把合成语义从
  "CPU 镜像权威"切到"GPU 权威"，而 SDL_GPU 后端此刻正是靠 CPU 镜像工作（存档缩略图、`getPixel`、
  motionplayer 直写扫描线都依赖它）。要翻转必须先重做引擎合成模型，不是一行改动。
- **B（删掉文字快速分支）暂不选**：该分支不是错代码，只是被 #12 的语义挡住。删了会丢掉唯一的
  `AlphaBlend_a` 预乘色文字路径（比 t12 的逐字形 R8 上传更省），而 `IsSoftware()` 语义本身是独立议题；
  而且在被判定"永不需要"之前，删掉等于提前放弃这个优化。保留 + 标注 + 探针，成本更低、可逆。
- **C 的实施**：`LayerBitmapImpl.cpp` 里在 `fastGPURoute` 求值后加一次性选择日志
  `[text] route=…`（仅 `KRKR2_GPU_STATS` 下打印），并配合 `[text] fast-path glyphs=N` 命中计数，
  让"这条路径可不可达"成为可观测事实。**2026-12-11 追加**：按下面触发条件 3 把 #1 的判据换成
  独立能力查询 `IsGpuComposited()`，并新增默认关闭的 `KRKR2_GPU_TEXT_FAST`；转发的行为零变化
  （#1 之外 12 处判断与 `TVPIsSoftwareRenderManager()` 都未动）。

## 未解决的技术债与触发条件

技术债：`IsSoftware()` 的实际语义是"像素权威在 CPU"，名字却在回答"管理器是不是软件实现"。
hardware 后端把两件事混在一个布尔里，导致除 #1 之外的 #2~#9 仍在按"软件"决策，日志与代码阅读
都会误判；`IsGpuComposited()` 只拆出了文字这一处，不改变其余语义。

触发重新评估的条件（任一成立就回到本文）：
1. `renderer=hardware` 的合成改为 GPU 权威（`Layer.getPixel`/存档缩略图/motionplayer 直写扫描线
   全部改成按需物化）——这是 #2/#3 翻转的前置。
2. SDL_GPU 后端提供 motionplayer 需要的等价能力（模板测试或等价裁剪）——这是 #4~#7 的前置；
   目前 #5/#7 的裸 GL 调用在 SDL_GPU 下无法成立。
3. ~~决定把"是否 GPU 合成"拆成独立能力查询（例如 `IsGpuComposited()`），届时 #1 判据应改用它~~——
   **已部分完成**：`IsGpuComposited()` 已加、#1 已改用它并默认关闭快速路径；#2~#9 的判据仍等
   GPU 权威模型与 motionplayer 方法集。
4. 若长期不满足 1~3，则按 B 删除文字快速分支与 `_CharacterTextureRGBA` 相关代码，并在
   `scene_matrix.json` 里标注 `AlphaBlend_a` 无引擎调用点（现在它只有单测）。

## 2026-12-11 落地：#1 的行为与证据

实现：`cpp/core/visual/RenderManager.h` 的 `IsSoftware()` 默认实现不动，新增
`IsGpuComposited()`（默认 `!IsSoftware()`，注释写明"报真不代表像素权威搬去 GPU"）；
`SdlGpuRenderManager.cpp` 的 `IsSoftware()` 仍转发软件管理器、`IsGpuComposited()` 显式覆写为真；
`LayerBitmapImpl.cpp` 的 `fastGPURoute = KRKR2_GPU_TEXT_FAST && IsGpuComposited()`，
开关走 `environ/sdl3/EnvSwitch.h`（默认关）。单测断言 hardware 上 `IsSoftware()==true` 且
`IsGpuComposited()==true`、software 两者皆假。

默认配置（text-clip-alpha 夹具，逐字形走引擎文字）：两后端 reference/window `max_delta=0`、
超阈 0，repeat 0；hardware 日志 `[text] route=slow(ApplyColorMap family)
reason=text-fast-path-disabled(KRKR2_GPU_TEXT_FAST)`，同时仍有 `[gpu] 接管 ApplyColorMap_d`。

`KRKR2_GPU_TEXT_FAST=1`（只记录、不作门限）：hardware `route=fast(additive-alpha texture)`、
`fast-path glyphs=1`，software 仍 slow；像素 `max_delta=40`、3447/124800=2.762%、
bbox `[53,44,180,199]`，repeat 0。

根因是 **RGB 双预乘**，不是"目标 alpha 语义"：快速路径先 `TVPConvertAlphaToAdditiveAlpha`，
`AlphaBlend_a` 内部又做一次 `alpha_to_premulalpha`（`cpp/core/visual/tvpgl.cpp:708-728` →
`TVPAddAlphaBlend_a_d/_a`，`cpp/core/visual/tvpgl.h:115-179`），RGB 被乘两遍覆盖率；两条路径**都**改写目标
alpha、只是公式不同（慢路径 `ApplyColorMap_d` 走 sopa 表，`cpp/core/visual/tvpgl.cpp:5722`），实测差异全在 RGB。
另：`AlphaBlend_a` 与 `PerspectiveAlphaBlend_a` 在引擎里注册成同一个方法实例（名字被后者覆盖，
`RenderManager.cpp:2972-2977`），所以快速路径的绘制在管理器中显示为 `PerspectiveAlphaBlend_a`；
本轮**没有**把这个名字从 `KRKR2_GPU_COPY` 放开——那会同时改 layerExPerspective 的默认路径。

## 证据

- 枚举命令：`grep -rn "TVPIsSoftwareRenderManager\|IsSoftware" --include=*.cpp --include=*.h cpp/`，
  命中 3 处 `TVPIsSoftwareRenderManager()` 引用（含定义）、11 处 `IsSoftware()` 使用（含各后端 override）。
- 默认轮实测：hardware `[text] route=slow(…) reason=text-fast-path-disabled(KRKR2_GPU_TEXT_FAST)`，
  同时有 `[gpu] 接管 ApplyColorMap_d（8bit 覆盖率查表合成）`；software 同样 slow（同一 reason，
  开关未开）、且无任何 `[gpu]` 行。对照轮（开关打开）hardware 转 `route=fast`，software 仍 slow
  但 reason 变成 `render-manager-not-gpu-composited`——这正是两条分支判据不同的直接证据。
- `SdlGpuRenderManager.h` 顶部注释已写明"在合成仍然完全由 CPU 完成之前，不能让 LayerIntf 的 IsGPU
  分支切到 GPU 语义"，与本文 #2 的判断一致。
- 13 处影响面逐项核对（dirty working tree）：只有 `LayerBitmapImpl.cpp` 的 `fastGPURoute` 改用新查询；
  `LayerIntf.cpp` 的 4 处 `IsGPU()`、9-patch、motionplayer 四个文件、`RenderManager.cpp` 的
  `TVPIsSoftwareRenderManager()`、`layerExPerspective.cpp` 的 `git diff` 为空；`RenderManager_ogl.cpp` 已在 CLI/settings 合并时删除。
- `KRKR2_GPU_TEXT_FAST=1` 轮的同配置两次运行都稳定在 40/2.762%（`repeat 0`）；开关打开时的快速路径
  还顺带修掉一处悬垂纹理（`CreateTexture2D(tmp->GetBits(), …)` 是引用调用方缓冲，改成先建空纹理再
  `Update`），修前同一配置会出现 40/238 两种结果、repeat 失败。
