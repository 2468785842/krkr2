# IsSoftware() 转发的影响面与文字快速分支去留

Status: archived（历史记录，已由 GPU 唯一渲染后端决定收口）

> **最终结果（2026-12-15，t19 落地）**：本文移入 `archived/architecture/` 保留，仍供源码/工具注释引用。
> 软件渲染管理器已删除，`IsSoftwareBackend()`、
> `TVPIsSoftwareRenderManager`、`TVPGetSoftwareRenderManager`、`SoftwarePassthrough` 随之删除；
> **`IsSoftware()` 保留为纯语义查询**（唯一 GPU 管理器恒 true："CPU 读是否同步且权威"），
> `IsGpuComposited()`/`CanAccessLayerPixels()` 也恒 true。2026-12-15 Phase 3 起 9-patch 绘制改为
> GPU `Device::Patch9`（标记解析仍读源位图边缘），不再走 `IsSoftware()` 的 CPU 九区分支；S4
> 退出期回收与 S6 9-patch 均已收口。本页的 G7 事实与影响面清单保留为历史依据；决定与落地见
> [GPU 唯一渲染后端：决定与落地结果](../../implemented/architecture/2026-12-14-gpu-only-renderer-decision.md)。

> **历史快照（2026-12-13，已被顶部最终结果取代）**：G7 已落地且**值未翻转**——`IsSoftware()` 仍如实报 true，拆的是
> `IsSoftwareBackend()` / `IsGpuComposited()` / `IsSoftware()` / `CanAccessLayerPixels()` 四问
> （S1–S3、S7）。读行 **16 → 13**；G8 落地后插件侧只剩 `PlayerRenderInternal.cpp` 的
> `[motion-stencil] isSoftware=` 日志字段一处，引擎侧 4 处不变。**仍未做**：S4 退出期回收
> （唯一会改变行为的一步）、S6 9-patch（判据未定，见下）、`IsSoftware()` 系三方法非 const
> 的不对称（已知瑕疵，本轮保留现状）。因此本页留在 `proposed/`：决定已实施，技术债与
> 两个未做的步骤仍是当时的活动项，随后已随软件后端删除一并收口。

`cpp/core/visual/backend/sdlgpu/SdlGpuRenderManager.cpp` 的 `SoftwarePassthrough::IsSoftware()` 转发给软件管理器，
于是 `TVPIsSoftwareRenderManager()` 在 `renderer=hardware` 下恒为真。这条语义决定的不只是文字：
全仓的 `IsSoftware()` / `TVPIsSoftwareRenderManager()` 分支都按"软件"走。本记录枚举影响面、给出决策
（保留转发，不翻、不删），并写清技术债与触发条件。

> **计数以 [2026-12-12 全量复核](#2026-12-12-全量复核g7-前置只读) 为准**：下面是 2026-12-09 的 13 **行**
> 影响面表（合并行 + 定义行 + 死码行混在一起），不是调用点数。实测为 20 行非注释生产代码、
> 16 个读行、17 个分支决策点；差异来源与逐处复核表见文末一节。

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

实现：`cpp/core/visual/render/RenderManager.h` 的 `IsSoftware()` 默认实现不动，新增
`IsGpuComposited()`（默认 `!IsSoftware()`，注释写明"报真不代表像素权威搬去 GPU"）；
`SdlGpuRenderManager.cpp` 的 `IsSoftware()` 仍转发软件管理器、`IsGpuComposited()` 显式覆写为真；
`LayerBitmapImpl.cpp` 的 `fastGPURoute = KRKR2_GPU_TEXT_FAST && IsGpuComposited()`，
开关走 `common/EnvSwitch.h`（默认关）。单测断言 hardware 上 `IsSoftware()==true` 且
`IsGpuComposited()==true`、software 两者皆假。

默认配置（text-clip-alpha 夹具，逐字形走引擎文字）：两后端 reference/window `max_delta=0`、
超阈 0，repeat 0；hardware 日志 `[text] route=slow(ApplyColorMap family)
reason=text-fast-path-disabled(KRKR2_GPU_TEXT_FAST)`，同时仍有 `[gpu] 接管 ApplyColorMap_d`。

`KRKR2_GPU_TEXT_FAST=1`（只记录、不作门限）：hardware `route=fast(additive-alpha texture)`、
`fast-path glyphs=1`，software 仍 slow；像素 `max_delta=40`、3447/124800=2.762%、
bbox `[53,44,180,199]`，repeat 0。

根因是 **RGB 双预乘**，不是"目标 alpha 语义"：快速路径先 `TVPConvertAlphaToAdditiveAlpha`，
`AlphaBlend_a` 内部又做一次 `alpha_to_premulalpha`（`cpp/core/visual/render/tvpgl.cpp:708-728` →
`TVPAddAlphaBlend_a_d/_a`，`cpp/core/visual/render/tvpgl.h:115-179`），RGB 被乘两遍覆盖率；两条路径**都**改写目标
alpha、只是公式不同（慢路径 `ApplyColorMap_d` 走 sopa 表，`cpp/core/visual/render/tvpgl.cpp:5722`），实测差异全在 RGB。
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

## 2026-12-12 全量复核（G7 前置，只读）

本节是 G7（语义拆分）开工前的唯一依据：把定义、转发与**全部**读点对齐到今天的代码
（`full-gpu-backend` @ `25adad16`，clean tree），并核清"8 处 / 13 处"两个旧计数的差异来源。
本节不改生产代码；改后的实施步骤见文末「G7 最小改动清单与顺序」。

### 复核命令

```sh
git grep -n -i "issoftware" -- .                    # 全仓，含 .hpp/.h/.cpp/tests/tools/docs
git grep -n "IsGPU()" -- cpp/                       # 经封装的派生判据
git grep -n "IsGpuComposited\|TVPGetSoftwareRenderManager()" -- cpp/ tests/
git grep -n "Copy9Patch" -- cpp/ tests/ tools/      # 9-patch 的调用面
```

旧枚举命令 `grep -rn "TVPIsSoftwareRenderManager\|IsSoftware" --include=*.cpp --include=*.h cpp/`
有两个盲区，是旧数字对不上的主因：

1. `--include=*.h` 不匹配 `.hpp`，漏掉 `cpp/plugins/layerExBase.hpp:167`——那是
   `layerExDraw` / `layerExRaster` / `layerExMovie` 取像素缓冲的唯一判据。
2. 逐行匹配把注释算了进去：`RenderManager.h:266/267/270`、`SdlGpuRenderManager.cpp:312/314`、
   `SdlGpuRenderManager.h:10`、`LayerBitmapImpl.cpp:816/818/820`，共 8 行是注释。

下表所有 `文件:行` 引用用一次性脚本按行内容核对过（54 条，行号均落在目标代码/注释上；
脚本只放本地忽略的构建目录，不入库）。

### 计数：以本次扫描为准

| 口径 | 数字 | 组成 |
|---|---|---|
| 非注释生产代码行（`cpp/`） | **20** | 3 处纯定义 + 1 处声明 + 16 读行 |
| `IsSoftware()` 读行（真正取值的位置） | **16** | 14 行直接决定分支 + 2 行只传值（`SdlGpuRenderManager.cpp:310` 的 `soft->IsSoftware()`、`RenderManager.cpp:5069` 封装体内） |
| 会改变行为的分支决策点 | **17** | 16 读行中 `LayerIntf.cpp:64` 被 4 个分支共用（+3），再减去 2 行纯传值（−2） |
| 定义 / 转发 / 封装 | **4** | `RenderManager.h:263`（基类默认）、`RenderManager.cpp:3198`（软件实现）、`SdlGpuRenderManager.cpp:310`（转发）、`RenderManager.cpp:5068`（`TVPIsSoftwareRenderManager()` 函数头） |
| 声明 | 1 | `RenderManager.h:343` |
| 注释死码 | 1 | `layerExPerspective.cpp:256`（`InitPlugin_Perspective` 整段注释） |
| 单测断言行 | 4 | `sdlgpu_test.cpp:3715/3716/3720/3723` |
| 文档 / 夹具引用 | 不计数 | `docs/subsystems/render-presentation.md:225-226`、`tools/trace/scene_matrix.json:121-123`、本目录 12-08/12-11/12-12 各 note |

**8 处的来源**（[motionplayer 迁移记录](../../implemented/architecture/2026-12-12-motionplayer-render-manager-migration.md)）：
`PrivateMotionGLL.cpp:172/212/231/259`（4 行）+ `PlayerRenderTargets.cpp:463/543/562/592`（4 行）= 8，
**不含** `PlayerRenderInternal.cpp:571`。同一行文字写的"6 处 + 1 处封装"与它自己列的 9 行不一致：

- "6 处" = 2×`select*`（`:172`/`:463`）+ 2×`begin*`（`:212`/`:543`）+ 2×`apply*`（`:231`/`:562`），
  漏了 2×`end*`（`:259`/`:592`，只做 `glDepthMask(GL_TRUE)` 恢复）；
- "+1 处封装" = `isAccurateSlaRenderEnabled`（`PlayerRenderInternal.cpp:569-572`）。

所以 motionplayer 内实际是 **9 个读点**（8 + 1）；"6+1"、"8 处"、"9 行清单"三个说法并存，
只有 8↔9 能靠"+1"对上，6 是漏了 `end*` 的旧数。

**13 处的来源**（本文 2026-12-09 的影响面表）：13 是**表的行数**，不是调用点数。

- 4 行不是调用点：#10（已删的 `RenderManager_ogl.cpp`）、#11（定义本身）、#12（转发本身）、
  #13（注释死码）；
- 1 行已解耦：#1（`fastGPURoute` 自 2026-12-11 改读 `IsGpuComposited()`，今天不读 `IsSoftware()`）；
- 8 行是分支行，其中 3 行是合并行：#2 合并 4 个 `IsGPU()` 派生点，#5/#7 各合并 3 个 stencil 点。

展开合并行 = **15 个分支点**（当时口径），与今天相差 2：

```
15  (2026-12-09 表展开)
+1  RenderManager.h:271 —— 2026-12-11 新增的 IsGpuComposited() 默认实现 `return !IsSoftware();`
+1  layerExBase.hpp:167 —— 旧枚举命令 --include=*.h 漏掉 .hpp
=17 分支决策点（本次）
   再加 2 行纯传值（SdlGpuRenderManager.cpp:310、RenderManager.cpp:5069）      = 16 读行
   再加 3 行纯定义 + 1 行声明                                                  = 20 行非注释生产代码
```

**因此 G7 的验收口径应从"13 处调用点"改写为**：17 个分支决策点 + 16 个读行，
另有 4 处定义/转发/封装与 1 处声明；旧清单缺的是 `RenderManager.h:271` 与
`layerExBase.hpp:167`（下表 #2、#10），漏掉它们会正好跳过"插件侧像素缓冲"和"能力查询默认值"两类风险。

### 逐处复核表

"今天"一列的口径：`renderer=software` 与 `renderer=hardware` **都返回 `true`**
（hardware 的 `SoftwarePassthrough::IsSoftware()` 转发软件管理器，`SdlGpuRenderManager.cpp:310`），
所以下表所有分支今天都走"软件侧"。

| # | 文件:行 / 所在函数 | 今天决定什么 | G7 后期望语义 | 切换风险 | 验证证据 |
|---|---|---|---|---|---|
| 1 | `RenderManager.h:263` / `iTVPRenderManager::IsSoftware`（基类默认） | 定义，默认 `false`；两个实现都覆写，今天不生效 | 保留为"CPU 读同步且正确"的默认回答；名字要与此一致 | 低（无调用者） | 单测 t4 已用 Software 样本验默认 `IsGpuComposited()==!IsSoftware()`（`sdlgpu_test.cpp:3723`） |
| 2 | `RenderManager.h:271` / `IsGpuComposited` 默认实现 | **读**：默认 `!IsSoftware()` | 改成显式默认 `false`（能力必须各后端自报，不能从 `IsSoftware()` 反推），software 后端显式覆写 false | 中：不拆干净的话，`IsSoftware()` 一改语义，所有未覆写后端的"能否 GPU 合成"跟着变 | `sdlgpu_test.cpp:3718-3723` + 新增"未覆写后端 `IsGpuComposited()==false`"用例 |
| 3 | `RenderManager.h:343` | 声明，无行为 | 保留 | 无 | 编译期 |
| 4 | `RenderManager.cpp:3198` / `tTVPSoftwareRenderManager::IsSoftware` | 定义 `true` | 保持 `true`——这才是"后端是软件光栅器" | 无 | 现有 t4 |
| 5 | `RenderManager.cpp:5061` / `TVPRecycleRenderTexturesOnExit` | 只有存在非软件 manager 时才 `RecycleProcess()`（清延迟删除队列）；hardware 报软件 → 不回收。唯一调用点在 `Platform_windows.cpp:265`（Windows 退出） | 换成"后端持有 GPU 资源"的查询（如 `HoldsGpuResources()`），别再读 `IsSoftware()` | 低：`RecycleProcess()` 只是清 `_toDeleteTextures`（`RenderManager.cpp:311`），而且**每帧**已由 `HostFrame.cpp:13` 的 `UpdateFrame(..., RecycleProcess)` 调过，退出期这一支几乎没有实际效果（近死代码） | 无单测；退出期 ASAN/泄漏检查 |
| 6 | `RenderManager.cpp:5068-5069` / `TVPIsSoftwareRenderManager` 封装 | **读 + 进程级 static 缓存**：首次调用固化全局 manager 的值 | 保留，但必须显式标注"值在首次调用时固化、切换后端需重启"，并成为唯一取值入口 | 中：`sdlgpu_test.cpp` 的 `ManagerFixture` 同进程持有 hardware/software 两个 manager，`:3716` 断言的其实**全局** manager，顺序依赖要留意 | `sdlgpu_test.cpp:3716`；G7 若改成动态查询，须补一个"两个 manager 共存"的用例 |
| 7 | `SdlGpuRenderManager.cpp:310` / `SoftwarePassthrough::IsSoftware` | **转发 + 读**，全部分支的取值源头：`return soft->IsSoftware()` | 一分为二：`IsSoftwareBackend()` → `false`；"CPU 读权威"仍 `true`（理由见下节） | **高**：这是唯一的取值源，改这里等于同时打开 #8~#19 | t4（`sdlgpu_test.cpp:3707-3724`）+ 新增三查询组合断言 |
| 8 | `LayerIntf.cpp:64` / `static bool IsGPU()` | **读**：`!TVPIsSoftwareRenderManager()`，进程级缓存；派生 4 个决策点（见下） | 拆成独立的"GPU 持有权威完成路径"查询，今天恒 `false`；不要再从 `IsSoftware()` 反推 | **高**：4 个派生点全是 OGL 时代的 GPU 权威路径（与 SDL_GPU 的 CPU 镜像模型相反） | C1 帧哈希 + `getPixel` / `saveLayerImage` 逐像素（见「间接影响面」） |
| 8a | `LayerIntf.cpp:4541` / `PiledCopy`（派生自 #8） | 假 → `CopyRect` 源矩形**保留绝对偏移**；真 → `rc.set_offsets(0,0)` | 保持假（今天的取值） | 高：改真会让 piled copy 的源矩形错位 | `saveLayerImage` 因为夹具覆盖弱，优先用 C1 帧哈希 + 新增 `layer.copyRect` 夹具 |
| 8b | `LayerIntf.cpp:7623` / `InternalComplete`（派生自 #8） | 假 → `InternalComplete2`（CPU 合成）；真 → `InternalComplete2_GPU` → `Draw_GPU` | 保持假 | **高**：这是本文 #2 的核心风险，会改 `getPixel` / 存档缩略图 / `saveLayerImage` 看到的内容 | C1 + `smoke-frame.bmp` / `text-clip.bmp` 逐像素；先补 `InternalComplete2_GPU` 的可达断点证据 |
| 8c | `LayerIntf.cpp:7645` / `CompleteForWindow`（派生自 #8） | 同上，窗口完成路径 | 保持假 | 高：同 8b，且窗口路径的 update 区域口径不同 | C2 窗口呈现对拍（`window_parity.py`） |
| 8d | `LayerIntf.cpp:7732` / `Complete`（派生自 #8） | 假 → `tCompleteDrawable`（`CopyRect`）；真 → `tCompleteDrawable_GPU`（先 `Fill` 再 `BltImage`） | 保持假 | 高：GPU 版会先把缓存位图按 `ltOpaque` 填成 `0xFF000000` | C1 帧哈希 + `Layer.getBitmap`/`saveLayerImage` 逐像素 |
| 9 | `LayerBitmapIntf.cpp:1172` / `iTVPBaseBitmap::Copy9Patch`（9-patch） | **读**：非软件 → 只画上边三联（LT/T/RT）与左边一条（L），R/C/下边都不画，然后 **`return false`**（源码里写着 `TODO implement universal version`）；软件 → 完整 CPU 9-patch 算法 `return true` | **保持走 CPU**。判据换成"目标纹理可作 render target + 9 区实现完整"的能力查询，硬件后端在能力补齐前回答 false | **高**：翻转会让 `Layer.copy9Patch` 从"返回 margin 矩形"变成"返回 null"（`LayerIntf.cpp:8917-8927` 的 `result->Clear()`），且画面只更新左边与上边 | **当前全仓无覆盖**（`git grep Copy9Patch -- tests/ tools/` 为空）。切换前必须先加夹具：返回值 + `saveLayerImage` BMP 逐像素 |
| 10 | `layerExBase.hpp:167` / `layerExBase_GL::reset` | **读**：软件才取 `mainImageBufferForWrite`/`Pitch`；否则 `_buffer = nullptr`（旧命令漏掉 .hpp，见上） | 换成"CPU 像素缓冲是否可用"的能力查询（hardware 今天=true，行为不变、名字正确） | **中高**：翻转会让 `LayerExRaster`（`LayerExRaster.cpp:54` 早退不画）、`LayerExDraw`（`LayerExDraw.cpp:1964-1973` 明写"非软件不画"）静默不输出；`layerExMovie` 只用基类几何信息 | 无覆盖。至少加单测断言 `layerExBase_GL::reset()` 后 `_buffer != nullptr`（hardware manager），插件场景靠 psbfile/layerExDraw 夹具 |
| 11 | `PrivateMotionGLL.cpp:172` / `selectPrivateMotionGLLRenderMethodLike_0x6DD56C` | **读**：软件 → `GetRenderMethod(opacity,false,bm)`（hardware 的 `GetRenderMethod` 也转发软件，`SdlGpuRenderManager.cpp:286-289`，所以今天两后端同一对象）；非软件 → 10 个 `*_color*` 名字（全仓**未注册** → `nullptr` → `:602` 整条 item 跳过不画） | 按能力查询选方法（`EnumParameterID("color")` ≥ 0），不再读 `IsSoftware()` | **高**：翻转 = 所有 motion 绘制返回 nullptr → 画面空白 | G8 插件夹具 + C1 帧哈希；今天 hardware 下走软件方法，**无 GPU 侧覆盖** |
| 12 | `PrivateMotionGLL.cpp:212` / `beginPrivateMotionGLLStencilLike_0x6DD56C` | **读**：非软件 → 7 处裸 GL（`glDisable(DEPTH_TEST)`/`glStencilMask`/`glClearStencil`/`glClear`/`glStencilOp`/`glDepthMask`/`glDisable(STENCIL_TEST)`） | 模板改 `HasStencil()` + `BeginStencil` 的 GPU 附件（G7b） | **高（阻断）**：SDL_GPU 后端无 GL 上下文 | G8；今天硬件下模板**完全不生效**（转发使 `IsSoftware()` 为真），无任何覆盖 |
| 13 | `PrivateMotionGLL.cpp:231` / `applyPrivateMotionGLLStencilStateLike_0x6DD56C` | **读**：软件 → 直接 return；非软件 → 模板测试状态 | 同上，`SetStencilState(compare,ref,mask)` | **高（阻断）**：同 12 | 同 12 |
| 14 | `PrivateMotionGLL.cpp:259` / `endPrivateMotionGLLStencilLike_0x6DD56C` | **读**：非软件 → `glDepthMask(GL_TRUE)` | 随裸 GL 一起删除（迁移后无意义） | 中：这行只在裸 GL 存在时有意义，删掉即等价 | 同 12 |
| 15 | `PlayerRenderTargets.cpp:463` / `selectD3DRenderMethod` | **读**：软件 → 软件方法；非软件 → `*_color*`（多一个 `alphaOpAdd` → `AlphaBlend_color_a`）+ `alpha_threshold=64` | 同 #11（能力查询） | **高**：同 #11 | 同 #11 |
| 16 | `PlayerRenderTargets.cpp:543` / `beginD3DStencilIfNeeded` | **读**：非软件 → 7 处裸 GL | 同 #12 | **高（阻断）** | 同 12 |
| 17 | `PlayerRenderTargets.cpp:562` / `applyD3DStencilState` | **读**：软件 → return；非软件 → 模板测试状态（`writeRef`/`maskRef` 两分支） | 同 #13 | **高（阻断）** | 同 12 |
| 18 | `PlayerRenderTargets.cpp:592` / `endD3DStencilIfNeeded` | **读**：非软件 → `glDepthMask(GL_TRUE)` | 随裸 GL 删除 | 中：同 #14 | 同 12 |
| 19 | `PlayerRenderInternal.cpp:571` / `isAccurateSlaRenderEnabled` | **读**：`renderManager->IsSoftware()` → 今天恒 `true` → `PlayerRenderTargets.cpp:1537-1554` 走"真实目标图层"的精确 SLA 路径 | `!HasStencil()`（无模板时只能用精确路径）或显式开关；今天保持 true | 中：翻到 false 会改用 `resolveSeparateLayerRenderTarget` 的独立离屏目标，子图层语义与脚本可见性都变 | motionplayer 夹具 + `draw.sla` 日志（`PlayerRenderTargets.cpp:1561-1564` 已打 `accurate={} route={}`） |
| 20 | `layerExPerspective.cpp:256` / `InitPlugin_Perspective` | 注释死码，编译不进 | G7 顺手删除，或在本表标注"永久死码" | 无 | 编译期 |

单测侧另有 4 行断言（`sdlgpu_test.cpp:3715/3716/3720/3723`，t4）把当前语义**固化**：
hardware 必须 `IsSoftware()==true` 且 `IsGpuComposited()==true`，software 两者皆假。
G7 若改语义，这 4 行是第一个要同步改的对照面——它们现在就是"不许悄悄翻转"的守卫。

### 关键结论一：G7 不该做的是"翻转 IsSoftware()"

"像素权威在 CPU"这个说法在今天的 hybrid 模型里**是对的**，即使开了 `KRKR2_GPU_AUTHORITY`：

- 引擎与插件永远通过 `iTVPTexture2D` 的 CPU 接口摸像素（`SdlGpu.h:238-242` 注释即此意）；
- `HybridTexture` 的 `GetScanLineForRead/ForWrite`、`GetPoint/SetPoint`、`Update`、`GetSoftwarePresentationFrame`
  一律先 `EnsureCpu()`（`SdlGpu.h:251-285`），`EnsureCpu()` 在 `cpuMissing` 时 `AllocCpuPixels()` +
  `SyncToSoftware()` 整幅回读（`SdlGpu.cpp:1249-1260`）；
- `gpuAuthority` 只决定"GPU 副本最新时**可以释放** CPU 镜像"（`SdlGpu.h:306-315`、`SdlGpu.cpp:1217-1218`），
  下次 CPU 访问照样物化。

也就是说 hardware 报 `IsSoftware()==true` 在"CPU 读得到正确像素"这一层没有撒谎；
真正错的是**同一个布尔还兼任了"后端是软件光栅器"**，于是 #8~#19 全部按软件光栅器的语义决策。
所以 G7 要拆的是**一个问题变三个**，而不是把一个布尔翻过来：

| 查询 | 回答 | software | hardware | 今天的替代品 |
|---|---|---|---|---|
| `IsSoftwareBackend()` | 这个后端是不是软件光栅器 | true | **false** | 无（被 `IsSoftware()` 兼任） |
| `IsGpuComposited()` | 这一笔能不能交给 GPU 算 | false | true | 已有（2026-12-11） |
| `IsSoftware()`（保留原名，语义写死） | CPU 读是否同步且权威（按需物化） | true | **true** | 今天的行为 |

命名坑：**不要把新查询叫 `*Authority*`**——`KRKR2_GPU_AUTHORITY` / `HybridTexture::gpuAuthority`
已经占用了"GPU 副本为权威、CPU 镜像可释放"的含义，与"像素权威在 CPU"正好相反。

### 关键结论二：间接影响面（不读 IsSoftware，但被它决定的分支改到）

这几个是 G7 验收里点名要"结果不变"的出口，它们自己**不读** `IsSoftware()`，风险全部来自 #8b/#8c/#8d：

| 出口 | 链路 | 今天的正确性来源 |
|---|---|---|
| `Bitmap.getPixel`（`BitmapIntf.cpp:241-250`） | `tTJSNI_Bitmap::GetPixel` → `iTVPBaseBitmap::GetPoint`（`LayerBitmapIntf.cpp:166-171`）→ `iTVPTexture2D::GetPoint` → `HybridTexture::GetPoint` → `EnsureCpu()` | 纹理层按需物化，与 `IsSoftware()` 无关；**但没有任何夹具**（`git grep getPixel -- tools/ tests/` 只有 `sdlgpu_test.cpp:173` 的纹理级 `GetPoint`） |
| `Layer.mainImageBuffer` / `mainImageBufferForWrite` / `mainImageBufferPitch`（`LayerIntf.cpp:11397/11411/11426`） | `GetMainImagePixelBuffer*`（`LayerIntf.cpp:2996-3015`）→ `MainImage->GetScanLine*` → 同上物化 | 同上 |
| 存档缩略图 | 本仓库没有引擎侧 thumbnail API：游戏/夹具都是 `Layer.saveLayerImage` 落 BMP（`tests/smoke/core/AfterStartup.tjs:30` 的 `smoke-frame.bmp`；`imageops`/`text-clip`/`fillcolor-opa` 夹具各自的 bmp） | 等价于 `saveLayerImage` 的证据链 |
| `Layer.saveLayerImage`（`LayerIntf.cpp:2690`） | 直接写 `MainImage`（CPU 权威对象）→ `GetScanLine` | 不经 `IsSoftware()`，但 `MainImage` 的内容被 #8b/#8d 决定 |
| 9-patch（`Layer.copy9Patch`） | 见 #9：脚本可见返回值 + 只画左边与上边 | 今天走 CPU 分支，无覆盖 |

### G7 最小改动清单与顺序

按"行为零变化 → 判据换名 → 只切已验证的点"排序，每步独立提交、独立验证；
**每一步都要求两后端 C1 不变**（S4 是唯一有退出期行为差异的一步）。

| 步骤 | 改动 | 行为变化 | 依赖 / 证据 |
|---|---|---|---|
| **S1** 查询三件套 | `RenderManager.h` 增 `virtual bool IsSoftwareBackend() { return IsSoftware(); }`，`SoftwarePassthrough` 覆写 `false`；`IsSoftware()` 的注释写死"CPU 读同步且权威（按需物化）"；`IsGpuComposited()` 默认改 `false`、`SoftwarePassthrough` 保持覆写 `true`、`tTVPSoftwareRenderManager` 显式覆写 `false` | **零**（无人读新查询；`IsGpuComposited()` 的默认值改动对现有两个后端等价） | 扩展 t4：四查询 × 两后端组合断言；`sdlgpu_tests` 全绿 |
| **S2** 封装修辞 | `TVPIsSoftwareRenderManager()` 注释标注"首次调用固化"、日志（`KRKR2_GPU_STATS` 下一次打印 `[mgrsem] software=… backend=… gpuComposited=…`） | 零（只加日志） | `text-clip-alpha` / `stretch-matrix` 两套夹具日志对照 |
| **S3** 插件像素缓冲 | `layerExBase.hpp:167` 的 `TVPIsSoftwareRenderManager()` → 新能力查询 `CanAccessLayerPixels()`（hardware 仍 true）。**不要**改判成 `IsSoftwareBackend()`：那会让 LayerExRaster/LayerExDraw 静默不画（#10 风险） | 零（新查询在 hardware 上仍返回 true，与今天一致） | 新增单测：hardware manager 下 `reset()` 后 `_buffer != nullptr` |
| **S4** 退出回收 | `RenderManager.cpp:5061` → `manager->IsSoftwareBackend()`（非软件后端才回收），或引入 `HoldsGpuResources()` | **唯一会变的一步**：hardware 退出时开始回收延迟删除队列。因为该队列每帧已被 `HostFrame.cpp:13` 清过，预期无可观察影响，但要单独确认 | 退出期 ASAN / 泄漏检查；可推到 G10 前做 |
| **S5** motionplayer | 归 G8：两个 `select*` 改能力查询、4 个 `end*` 随裸 GL 删除、`isAccurateSlaRenderEnabled` 改 `!HasStencil()`。**G7 不动插件**，只在表里把它们标成"G8 承接" | 零 | G8 的插件夹具 + C1 |
| **S6** 9-patch | 判据换成"目标可作 render target + 9 区实现完整"的能力查询；硬件后端在补完前回答 false。**在补出 `copy9Patch` 夹具前不要改** | 零（今天的取值不变） | 新夹具：返回值 + `saveLayerImage` BMP 逐像素 |
| **S7** `InternalComplete2_GPU` 那 4 点 | 拆成独立查询（如 `UsesGpuOwnedCompletion()`，今天恒 `false`），`IsSoftware()` 不再参与；`Draw_GPU`/`tCompleteDrawable_GPU` 标注为"待 G10 后判定是否死代码" | 零（恒 false = 今天的取值） | C1 + `getPixel`/`saveLayerImage` 夹具；这一步做完，`LayerIntf.cpp` 与 `IsSoftware()` 彻底解耦 |

做完 S1–S3 与 S6–S7 后，`IsSoftware()` 的读行应从 16 行降到 **12 行**（做 S4 则 11 行）：

- 引擎侧 3 行（做 S4 后 2 行）全是"语义搬运"，不再有任何行为分支：转发内的
  `SdlGpuRenderManager.cpp:310`（`IsSoftware()` 保留原名与真值，所以这次读必须留）、
  封装体 `RenderManager.cpp:5069`、以及 `IsSoftwareBackend()` 的基类默认
  `return IsSoftware()`（`RenderManager.h`）；`RenderManager.cpp:5061` 由 S4 收掉；
- 插件侧 9 行全部是 motionplayer（`PrivateMotionGLL.cpp` 4 + `PlayerRenderTargets.cpp` 4 +
  `PlayerRenderInternal.cpp:571` 1），属 G8 范围。

这正是"G8 依赖 G7"的实际含义：G7 把引擎侧的行为分支清零、只留语义搬运行之后，
`IsSoftware()` 的**分支**调用者就只剩插件；要不要翻转插件里那份语义，由 G8 的夹具决定。

### 未验证 / 待补证据

- `getPixel`、`Layer.mainImageBuffer*`、`copy9Patch` 三类出口**今天没有任何夹具**（只有纹理级 `GetPoint` 单测）。
  G7 切换前必须补，否则"结果不变"只能靠 C1 帧哈希间接说明。
- `layerExBase_GL` 的 `_buffer` 行为无测试；`LayerExRaster`/`LayerExDraw` 在无缓冲时是"静默不画"，不会报错。
- 9-patch 的非软件分支是半成品（只画左边与上边 + `return false`），任何"打开硬件纹理路径"的动作都要先补实现。
- motionplayer 在 `hardware` 下模板**今天完全不生效**（转发使 `IsSoftware()` 为真），所以 #12~#18 的
  "翻转后行为"没有任何现网基线可比，必须等 G8 的夹具。
- `LayerIntf.cpp:64` 与 `RenderManager.cpp:5069` 都是进程级 static：语义切换**必须重启进程**才生效，
  测试里两个 manager 共存时断言的是全局 manager（`sdlgpu_test.cpp:3716` 有顺序依赖）。

## 2026-12-12 G7 实施记录：三问拆开、值不翻转

按上一节的 S1–S7 落地。**hardware 下 `IsSoftware()` 仍如实报 true**（CPU 镜像按需物化、
仍是权威副本），拆的是「谁在算」「算在哪」「能不能读」这三件事。

| 步骤 | 落点 | 结果 |
|---|---|---|
| S1 | `RenderManager.h/.cpp` | 新增 `IsSoftwareBackend()`（默认按注册名判断：`Software` 命中、`hardware` 不命中，所以 sdl3 不用覆写）；`IsGpuComposited()` 默认从 `!IsSoftware()` 改成显式 `false`，软件管理器显式覆写 `false`；`IsSoftware()` 注释写死为「CPU 读同步且权威」；新增 `CanAccessLayerPixels() const`（默认 true） |
| S2 | `RenderManager.cpp` 的 `TVPIsSoftwareRenderManager()` | `KRKR2_GPU_STATS` 下一次性打 `[mgrsem] backend=… softwareBackend=… gpuComposited=… cpuPixelAuthority=… canAccessLayerPixels=…` |
| S3 | `cpp/plugins/layerExBase.hpp:167` | 判据 `TVPIsSoftwareRenderManager()` → `TVPGetRenderManager()->CanAccessLayerPixels()`；注释写明**禁用 `IsSoftwareBackend()`**（hardware 下会让 `_buffer` 为空，`LayerExRaster.cpp:54` early-return、`LayerExDraw.cpp:1964-1973` 明写"非软件不画"） |
| S7 | `LayerIntf.cpp` | `static bool IsGPU()` → `static bool TVPUsesGpuOwnedCompletion()`（恒 false），4 个决策点（`PiledCopy`/`InternalComplete`/`CompleteForWindow`/`Complete`）行为不变；注释说明它是 OGL 时代"GPU 持有权威像素"通道，与 SDL_GPU 的 CPU 镜像模型相反 |
| 9-patch | `LayerBitmapIntf.cpp:1172` | **不切**。切换判据用 t18 实测：非软件分支从不解析 margin、脚本拿到 `null`、margin 全 0 时一个像素都不画、margin=(2,2,2,2) 时只画 4 个像素且 `x>=2 && y>=2` 保持初值 |
| motionplayer | — | 不动（G8/t13） |

**残留 `IsSoftware()` 读行：16 → 13（实测，同一口径）**

- 去掉 3 行：`RenderManager.h:271`（`IsGpuComposited()` 默认实现不再读）、`LayerIntf.cpp:64`
  （`IsGPU()` 静态缓存）、`layerExBase.hpp:167`（插件像素缓冲）。
- 剩余 13 = 引擎 4（`SdlGpuRenderManager.cpp:475` 转发内的 `soft->IsSoftware()`、
  `LayerBitmapIntf.cpp:1172` 9-patch、`RenderManager.cpp:5087` 退出期回收、
  `RenderManager.cpp:5115` 封装体）+ motionplayer 9（`PlayerRenderInternal.cpp:575/588/705`、
  `PlayerRenderTargets.cpp:532/551/581`、`PrivateMotionGLL.cpp:203/222/250`）。
- **为什么到不了 12**：再少一行只能动 (a) 退出期回收（`!IsSoftware()`→`!IsSoftwareBackend()`
  会**改变行为**：hardware 退出时开始回收延迟删除队列，t2 把它列为"唯一的行为变化"，
  留给 G10 前的专项确认）；(b) 封装体自身（`TVPIsSoftwareRenderManager()` 就是"CPU 读权威"
  这个语义的载体，删不得）；(c) 9-patch（按验收不切）；(d) motionplayer（归 G8）。
  另外 4 行单测断言（`sdlgpu_test.cpp` 的 t4）与 1 处注释死码（`layerExPerspective.cpp:256`）
  不计入读行，本轮未动。

**S3 的可观测证据（真画出来，不只是判据级）**

`Layer.copyRaster` 是 `layerExRaster` 插件挂在 `Layer` 上的方法，它直接写
`mainImageBufferForWrite` 拿到的缓冲，拿不到就抛 `copyRaster cannot write the layer image`。
用 `Plugins.link("layerExRaster.dll")` 的临时夹具（放在 `out/`，因为
`tests/smoke/repros/fixtures/` 不在 G7 的 inScope）在 32×32 图层上把一张
"黑底 + (8,8) 起 16×16 绿块"的源整幅拷过去再 `saveLayerImage`：

| 二进制 | software | hardware |
|---|---|---|
| G7 之后（本提交） | ok，sha256 `B2C1D96879190696…` | 同左 |
| G7 之前快照（`w-g0-clean`，f3030206） | 同左 | 同左 |

四组产物**逐字节相同**，像素抽查 `(0,0)=(0,0,0,255)`、`(16,16)=(0,255,0,255)`、
`(28,16)=(0,0,0,255)`——即 `copyRaster` 真的写进了图层，且两个后端都画。
探针脚本正文见本节末尾（临时目录，跑完即删）。

**已知瑕疵**：三个查询 `IsSoftware()` / `IsGpuComposited()` / `GetName()` **不是 const**
（`const iTVPRenderManager*` 上调不动），而它们的既有覆写在 `cpp/core/host/sdl3/`，
改签名要动 renderer 的热点文件、并发成本高于收益，所以本轮只有新增的
`CanAccessLayerPixels()` 是 const。等 sdl3 那两个覆写顺手 const 化时回填一次即可，
不作为任何任务的判据。

**未做 / 后续**：motionplayer（G8/t13）；设备 `Reset()` 的图集整清（sdl3 一行调用，
见字形图集 note）；退出期回收改用 `IsSoftwareBackend()`（行为变化，留给 G10 前）。
`LayerExDraw`（blend2d 那条）本轮没有驱动起来（缺绘制夹具），它的"画"仍然只有代码级
依据：判据同样是 `CanAccessLayerPixels()`，且 `LayerExDraw.cpp:1964-1973` 的注释与
`LayerExRaster` 同源。

### 2026-12-12 t31 复核：t11 的选择集已全绿

t11 收口时唯一红项是 `tests/unit/core/visual/backend/sdlgpu/sdlgpu_test.cpp:2331` 的
`R8 textures accept arbitrary sub-rect updates`——当时 renderer 在途的 `UploadRect`
增量路径不写 CPU 镜像。现在 t12 已落地（`c6eca558`）：拆成
`Texture::UpdateMirror`（只写 CPU 镜像、不动 `GpuValid`）+ `Texture::UploadRect`
（从镜像按矩形增量上传），**子矩形 Update 同时写软件镜像与 GPU 副本**，
与软件纹理 `tTVPSoftwareTexture2D::Update` 同一契约；**没有改断言**，
G7 的「CPU 读同步且权威」没有被绕过。

重跑结果（本轮 HEAD，Debug，Windows/Vulkan）：

| 选择集 | 结果 |
|---|---|
| `-Tests 'texture_presentation\|character_code\|glyph\|text'` | **39/39**，含此前红的 `R8 textures accept arbitrary sub-rect updates`（#100）与 `Software texture Update honours a sub-rect destination`（#338） |
| `-Tests 'issoftware\|pixel-authority\|pixel_authority\|glyph\|GlyphAtlas'` | **16/16**（含 `pixel-authority-runtime`、6 个 GlyphAtlas 用例、5 个身份号/几何用例、`glyph-clip-runtime`） |
| 按用例名单跑 G7 查询四例 + renderer 的 t4 | **6/6**（`hardware keeps IsSoftware while reporting the GPU-composited capability`、`copy9Patch still takes the CPU branch on the hardware backend (IsSoftware forwards)`、`layer pixel access stays available regardless of backend identity`、`IsSoftwareBackend keys on the registered name`、`the software backend answers all four queries consistently`、`render manager query defaults are independent`） |

判定：**t11 的验证选择集全绿，无阻断项**；t11 可以改判完成。

探针脚本（G7/S3 的可观测证据，`out/t11-layerex-probe/startup.tjs`）：

```tjs
Plugins.link("layerExRaster.dll");
var win = new Window(); win.setSize(32, 32); win.visible = true;
global.root = new Layer(win, null);
root.setSize(32, 32); root.setImageSize(32, 32); root.type = ltOpaque;
root.fillRect(0, 0, 32, 32, 0xff102030);
global.src = new Layer(win, root);
src.setSize(32, 32); src.setImageSize(32, 32); src.visible = false;
src.fillRect(0, 0, 32, 32, 0xff000000);
src.fillRect(8, 8, 16, 16, 0xff00ff00);
global.dest = new Layer(win, root);
dest.setSize(32, 32); dest.setImageSize(32, 32); dest.visible = false;
dest.fillRect(0, 0, 32, 32, 0xff000000);
dest.copyRaster(src, 0, 32, 1, 0); // maxh=0 → 不位移，等价整幅拷贝
dest.saveLayerImage(System.dataPath + "layerExRaster.bmp", "bmp");
```
