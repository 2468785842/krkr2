# motionplayer 私有 GL 合成迁移到渲染管理器：结果与遗留

Status: implemented

G8 的落地记录（[完全 GPU 后端计划](../../archived/architecture/2026-12-11-full-gpu-backend-plan.md)，已定决策 4）。
迁移前的调用点清单、两后端基线与接口设计在[设计期记录](2026-12-12-motionplayer-render-manager-migration.log.md)；
本页只留现状、证据与遗留。

## 现状（2026-12-13）

| 项 | 事实 |
|---|---|
| 裸 GL | `git grep -n "gl[A-Z]" -- 'cpp/plugins/motionplayer/*.cpp' 'cpp/plugins/motionplayer/*.h'` **零命中**；两份 GL 头包含已删除；`cpp/plugins/motionplayer` 不再传递依赖 GLEW |
| 合成路径 | 全部经 `iTVPRenderManager`：仿射项走 `OperateRect`/`OperatePerspective`，网格项走 `OperateTriangles`；模板三函数合并为 `motion::internal::render_detail` 的一份实现 |
| 方法选择 | 不再读 `IsSoftware()`：先按 `WillTakeOverTriangles(...)` 预判这一笔会不会被接管，会接管才请求 `color`/`alpha_threshold`，否则用**软件方法对象**且不设 colour |
| 呈现失效 | `captureCanvas` → `NotifyCpuDirectWrite()` 等价物 → `targetLayer->Update(false)`；`KRKR2_MOTION_TRACE_CPUDIRECT=1` 落 `[motion-cpudirect]` 三计数 |
| 判据结果 | `motion_sla_baseline` 探针 exit 0、两后端逐字节相同、`blendColorDropped` **归零**；`[gpu-fallback]` 只剩 `scale methods: AlphaBlend` 与 `notHybrid methods: Copy` |

`IsSoftware()` 在本插件只剩一处读：`PlayerRenderInternal.cpp` 的 `[motion-stencil] isSoftware=`
日志字段（引擎侧读行见[语义拆分记录](../../proposed/architecture/2026-12-09-issoftware-forwarding.md)）。

**一个必须记住的接口细节**：模板比较一律用命名枚举 `StencilCompare`，编号是 **SDL 的**
（`Disabled=0`、`Never=1`、`LessEqual=4`、`Always=8`）。设计期写的"1=ALWAYS、8=LEQUAL"是错的
（那是另一套枚举），照那个传会把裁剪传成全通过——症状是"遮罩完全不起作用"，而不是报错。

**已知的陈旧引用**：`tools/game-smoke/repros/motion_sla_baseline.py` 的 docstring 仍写本页在
`proposed/` 下的旧路径（`tools/` 不在文档同步的范围），下次改那个脚本时一并更新。

## 现状事实（迁移前的代码结构，供回溯）

| 项 | 事实（位置，2026-12-12 复核） |
|---|---|
| 裸 GL 头 | `cpp/plugins/motionplayer/PrivateMotionGLL.cpp:19-23`、`PlayerRenderTargets.cpp:19-23`（两份逐字相同：`#if __EMSCRIPTEN__` → `GLES2/gl2.h`，`#elif !KRKR2_WASMTIME_HEADLESS` → `ogl/ogl_common.h`）；非 headless 构建下插件传递依赖 GLEW（`cpp/core/visual/CMakeLists.txt:107-108`） |
| 裸 GL 调用 | 共 **36 处**（两份各 18，非 34）：GLL `:204-210`（7）、`:226-240`（10）、`:251`（1）；D3D `:533-539`（7）、`:557-571`（10）、`:582`（1） |
| `IsSoftware()` 调用点 | 直接调用 **8 处**（骨架前：GLL `172/212/231/259`、`PlayerRenderTargets.cpp:463/543/562/592`）+ 1 处封装（`PlayerRenderInternal.cpp:574`，`isAccurateSlaRenderEnabled`）。骨架把两个 `select*` 里的各 1 处收敛进共享选择器（`PlayerRenderInternal.cpp:587/645`），模板三函数里的 6 处未动 |
| GPU 方法名 | `*_color`/`*_AlphaTest` 共 10 个名字（`PrivateMotionGLL.cpp:146-167`、`PlayerRenderTargets.cpp:432-456`）在全仓库**没有任何注册**：软件只注册 62 个名字，`GetRenderMethod(name)` 查不到即 `krkr::renderhost::ReportUnsupportedOperation(name, GetName())` 并返回 `nullptr`（`cpp/core/visual/RenderManager.cpp:2544-2559`） |
| `hardware` 下的实际行为 | `IsSoftware()` 如实转发软件管理器（`SdlGpuRenderManager.cpp:310`；同一处 `:316` 把 `IsGpuComposited()` 覆盖为 true），所以两个 `select*RenderMethod` 恒走软件分支；模板三函数先调 `BeginStencil`/`EndStencil`（`:349-352` 转发软件，基类空实现 `RenderManager.h:281-282`），再因 `IsSoftware()` 为真跳过裸 GL。即**今天 hardware 下模板完全不生效**，也没有 GL 上下文被触碰 |
| 模板缓冲 | SDL_GPU 后端所有渲染通道都只带颜色附件（`SDL_BeginGPURenderPass(cmd, &targetInfo, 1, nullptr)`：`SdlGpu.cpp:513/924/1088/1416/1682/1936/2525/2767`），没有深度/模板纹理 |
| 几何绘制 | 两条路径都经 `OperateTriangles`（`PrivateMotionGLL.cpp:363/416`、`PlayerRenderTargets.cpp:598/651`），每个四边形 2 个三角形、逐格调用；`hardware` 下只有轴对齐矩形被接管，其余回退软件 |
| 渲染目标 | `SetRenderTarget(targetTexture)`（`PrivateMotionGLL.cpp:200/572`、`PlayerRenderTargets.cpp:529`）；目标纹理来自 `GetDrawTargetBitmap` + `GetTextureForRender(true,&clipRect)`（`PrivateMotionGLL.cpp:557/565`）或 `D3DAdaptor::ensureTargetTexture` 的 `CreateTexture2D`（`D3DAdaptor.cpp:124`） |
| 像素出口 | D3DAdaptor 捕获走 `GetScanLineForRead` 整幅回读（`D3DAdaptor.cpp:167`）后 `layer->Update(false)`（`:94`）；SLA 路径由 `Layer_UpdateRect` 触发 `Draw_GPU` |

"约 36 处 gl* 调用"的原始估计是对的：实测 36 = 18 + 18。早先记的"34 = 7+12+1 两份"是把两段 `apply*Stencil*` 的 10 处误计成 12 处（`7+12+1=20` 也与 34 自相矛盾），以本节实测为准。

## G8 实施记录（t13，2026-12-12）

### 已落地

| 项 | 现状 |
|---|---|
| 裸 GL | `git grep -n "gl[A-Z]" -- 'cpp/plugins/motionplayer/*.cpp' 'cpp/plugins/motionplayer/*.h'` **零命中**；两份 GL 头包含删除。仓库里还剩 8 处命中，全在 `docs/MOTIONPLAYER_*.md`，是**上游参考实现**的 GL 描述（glViewport/glUniform/glReadPixels），不是本仓库代码 |
| 模板三函数 | 合并为 `motion::internal::render_detail` 的一份实现（`BeginMotionStencilFrame` / `ApplyMotionStencilState` / `EndMotionStencilFrame`），GLL 与 D3D 各自只剩调用；`DepthMask(TRUE)` 恢复调用删除 |
| compare | 一律 `StencilCompare::{Disabled,LessEqual,Always}`（SDL 编号 0/4/8）。设计稿早期写的「1=ALWAYS、8=LEQUAL」是错的——照那个传会把裁剪传成全通过 |
| 无模板能力 | `isAccurateSlaRenderEnabled()` 改成 `!MotionStencilCapability(mgr)`：本机 `HasStencil()==false`，带遮罩项的帧整帧走 `renderAccurateSlaLike_0x6C9CA8` 精确路径；D3D/GLL 路径在「有遮罩项但无能力」时**拒绝绘制**并让调用方落地（`drawCompat` 的 shared-D3D 分支改为继续走普通路径） |
| 选方法 | 不再读 `IsSoftware()`：用**现有名字**（`PsAddBlend`/`AlphaBlend`/`AlphaBlend_a`…）查方法，`EnumParameterID("color") >= 0` 才走能力路径（同时写 colour、opacity，alphaTest 时写阈值 64），不可用则回退**软件方法对象**（`TVPGetSoftwareRenderManager()->GetRenderMethod(opa,false,bm*)`）。画完 `ResetMotionBlendMethod` 把 color 归零 |
| 呈现失效 | `captureCanvas` 之后 `FinishLayerDirectWrite()`：capture → 纹理侧 CPU 权威（`NotifyCpuDirectWrite` 的接口级等价：混合纹理的写扫描线） → `layer->Update(false)`。`KRKR2_MOTION_TRACE_CPUDIRECT=1` 落 `[motion-cpudirect] … captures=N notifies=N updates=N` |
| 夹具 | `fixtures/motion-sla/` 删掉 t25 的 1×1 时钟层；前三个姿态走捕获路径（`drawCapture`，覆盖失效链路），后两个走精确路径（`drawAccurate`，覆盖两种遮罩形态） |

### 实测（`--frames 60`，5 姿态 × 12 帧，两后端逐字节相同）

| 项 | software | hardware |
|---|---|---|
| 每姿态 distinct 哈希 | 1（共 5） | 1（共 5） |
| 逐帧换姿序列 | period5=True、5 distinct | 同 |
| `[motion-stencil]` | `refs=[1]`（口パク）/`refs=[3]`（全体構造）、`route=accurate`、`capability=0`、`capabilityCompiled=1` | 同 |
| `[motion-cpudirect]` | 36 行，captures==notifies==updates | 同 |
| 逐姿态截图 sha256 | 与 hardware 逐字节相同 | 与 software 相同 |
| `[gpu-fallback]` | 无（软件管理器不注册） | `scale methods: AlphaBlend=…`、`notHybrid methods: Copy=…`，**没有** `Ps*Blend`/`OperateTriangles`，但有 `blendColorDropped=12~24`（见下） |

### t40 接管预判接入后的实测（2026-12-13）

`krkr::sdl::gpu::WillTakeOver(mgr, method, target, rctar, src, rcsrc)` 已接进两个
`select*RenderMethod`：会接管 → 能力路径；会回退 → 软件方法对象且不设 colour。
几何按实际绘制口径传（源=整张源纹理，目标=这一项自己的 AABB 尺寸放在原点）。

实测两件事：

1. **传整张目标纹理会让 hardware 崩**：预判按"源 120x80 → 目标 640x480"计算时，
   hardware 侧进程直接退出（`engine closed the channel`，日志停在
   `[gpu-fallback] … 缩放请求回退软件`）。改成传这一项的 AABB 后不再崩。这种
   "矩形远大于源、且与真实绘制不符"的输入值得在 t40 侧补一条鲁棒性用例。
2. **预判与三角绘制不一致（仍未达标）**：`AlphaBlend quad=120x80 src=120x80` 时
   预判 `willTakeOver=1 fallback=""`，但真实的 `OperateTriangles` 这一笔回退且
   丢参数——同一次运行里 `[gpu-fallback] summary total=1 blendColorDropped=1`
   且没有对应 scale 行，说明就是这一笔。hardware 各捕获姿态仍是 12~24 笔
   `blendColorDropped`。

结论：t40 的预判目前按 `OperateRect` 形状建模，插件实际用的是
`OperateTriangles`（任意四边形/网格）。要落地设计稿的「回退项必须用软件方法
对象」，预判需要覆盖三角形状（或给插件一个等价的"这一笔的三角形会不会被接管"
入口）。复现：`KRKR2_MOTION_TRACE_BLEND=1` + motion-sla 夹具的 `drawCapture()`，
对照 `[motion-blend]` 与 `[gpu-fallback]` 两组行。

### t42 之后：预判按三角形状，`blendColorDropped` 归零（2026-12-13）

t42（`42ee6d01`）补了 `WillTakeOverTriangles(mgr, method, target, rcclip, pttar,
src, rcsrc)`（pttar = 4 个角点 LT/RT/LB/RB），插件改用它，几何按实际绘制口径：
- 仿射项（`meshType==0` / `geometryType==0`）：`makeAffineTargetQuad` /
  `affineTargetQuadLike` 的 p0/p1/p2/p3 作为 4 个角点；
- 网格项（mesh/bezier）：逐格形状在 operate*Mesh 里生成，这里传 `nullptr`
  → 保守地**不请求 colour**（宁可不上色，也不要静默丢参数）。

实测（`--frames 60`，两后端逐字节相同，探针 exit 0）：

| 项 | software | hardware |
|---|---|---|
| 每姿态 distinct | 1（共 5） | 1（共 5） |
| 逐帧换姿序列 | period5=True | period5=True |
| `[motion-stencil]` | `refs=[1]`/`[3]`、`route=accurate`、`capability=0`、`capabilityCompiled=1` | 同 |
| `[motion-cpudirect]` | 36 行，三计数相等 | 36 行，三计数相等 |
| `[gpu-fallback]` | 无 | `scale methods: AlphaBlend=12/24`、`notHybrid methods: Copy=12/60/40`，**没有 `blendColorDropped`** |

### 途中发现的坑：软件管理器单例的 RenderMethodCache 可能为空

把回退项改成 `TVPGetSoftwareRenderManager()->GetRenderMethod(opa,false,bm*)` 之后，
hardware 首帧就 SIGSEGV（栈落在 `ManagerMotionBlendSelector::SoftwareMethod`）。
原因：`TVPGetSoftwareRenderManager()` 返回的单例只在被
`TVPGetRenderManager("software")` 走过时才 `Initialize()`；引擎当前管理器是
hardware 时它从未初始化，`RenderMethodCache == nullptr`，`GetRenderMethod(opa,…)`
直接解引用空缓存。修法：取到软件单例后按需 `Initialize()`（见 `SoftwareMethod`
的注释）。其它直接拿软件单例取 `opa` 方法的插件会踩同一个坑。

### 阻塞发现：hardware 下 `blendColorDropped` 非 0

捕获路径（D3D 分支）现在会按能力给 `AlphaBlend` 写 colour，但那些笔的几何是**缩放**（源纹理尺寸 ≠ 目标四边形），GPU 不接管，软件回退不认识这两个参数 → 管理器记 `blendColorDropped`（每个捕获姿态 12 笔，与 `scale methods: AlphaBlend=12` 同源）。像素不变（软件侧丢参数，C1 仍逐字节相同），但按 t13 的验收口径「非 0 即该帧颜色没画对」这是**未达标**。

根因是接口缺口：插件无法在选方法前知道「这一笔会不会被 GPU 接管」（那是几何层的判断，只有管理器知道）。可行修法：

1. **引擎侧（renderer）**：给一个 `bool WillTakeOver(method, geometry)` / `bool CanComposeThisDraw(...)`，插件据此选软件方法对象——与设计稿「回退项必须用软件方法对象」一致，是本问题的正解；
2. 插件侧启发式：只在轴对齐 1:1（无缩放）时请求 colour——要复制管理器的接管规则，脆弱；
3. 暂不请求 colour（回到迁移前行为）：计数器归零，但 t8 的能力在 motionplayer 里落空。

在 1 落地前，插件保持现状（请求 colour），并把 `blendColorDropped` 当作"这一笔没被接管"的诚实信号。

## 完成条件、判据与遗留

- 完成条件（均已满足）：`cpp/plugins/motionplayer` 无 `gl*` 调用与 GL 头包含；含遮罩项的 motion
  在 `software` 与 `hardware` 下帧哈希一致（逐字节相同）；`hardware` 下回退汇总不再出现
  `Ps*Blend`/`OperateTriangles`（`blendColorDropped` 也归零）。
- 遗留 1：**模板能力本机不可用**，带遮罩项走精确路径；模板语义（`LEQUAL` 对 8 位 ref、255 个
  遮罩上限）只在单测级验证过，场景级正向证据要等支持模板的平台。
- 遗留 2：`D3DAdaptor` 的 `GetScanLineForRead` 捕获依赖"GPU 绘制后 CPU 镜像失效 → 先同步"这条
  链路；已用 `[motion-cpudirect]` 三计数（capture/notify/update 相等）覆盖，但没有像素级回归
  用例证明"同步后读到的就是 GPU 刚画的内容"。
- 遗留 3：交替 `draw(adaptor)` 的行为判据没有实现（本机只能到结构性证据，原因与两组反证写在
  探针 docstring）。
- 未验证：模板附件纹理在 Android/Linux 驱动上的支持（G9 范围）。
