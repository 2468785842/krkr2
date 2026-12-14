# 完全 GPU 后端：缺口、阶段顺序与转正条件

Status: archived（已被 GPU-only 决定取代；保留历史事实与缺口清单）

> **2026-12-14 起本文被 [GPU 唯一渲染后端：决定与落地结果](../../implemented/architecture/2026-12-14-gpu-only-renderer-decision.md) 取代**：
> 渲染后端只保留 GPU，软件渲染后端已于 2026-12-15 删除。本文的"保留软件后端作为对拍基准/低端回退、
> 翻转两个默认值"不再是实施口径；F1–F7 的缺口事实与逐阶段历史仍可作为参考。

本页是总计划：现状、缺口、顺序、判据、待定决策与未闭合项的归因。稳定实现与操作口径见
[纹理呈现](../../../../docs/subsystems/render-presentation.md)，各专题的取舍与逐条实测见文末入口。
基线 `dev` @ `0609a157`；"现状"一列按 2026-12-13 HEAD（`82d1b8cf` 起）的代码与实测更新，
细节与复跑命令在[过程记录](2026-12-11-full-gpu-backend-plan.log.md)。

## "完全"的判据

`renderer=hardware` 下，脚本可观察的绘制全部由 GPU 完成，或显式回退且可见，并且端到端不劣于软件。

> 过时前提（2026-12-14 作废）：原文写"软件后端始终保留为对拍基准和低端回退，`software` 注册
> 不移除"。GPU-only 决定改为删除软件渲染后端，不再以软件为对照。

| 编号 | 条件 | 现状（2026-12-14） |
|---|---|---|
| F1 算子 | 软件注册的全部方法名都有 GPU 实现 | **满足**：62/62，名字级未接管为空（36 显式 + 26 宏展开） |
| F2 几何 | 三角形、任意四边形、透视、旋转不因几何回退 | **未完全**：顶点管线已接管（G4），但 tslm 仍有 6 次 `RemoveConstOpacity × warp` 回退（记在 `geometry`） |
| F3 缩放 | 软件支持的 `StretchType` 全部接管 | **满足**：Nearest / Area / Linear / Cubic 四条路径都在；`areaScale` 只统计 GPU 重采样失败 |
| F4 模板/目标 | `Begin/EndStencil`、`SetRenderTarget` 有 GPU 实现 | **已实现、本机无正向证据**：见下 §G7b |
| F5 像素权威 | 每帧 readback/upload 趋零，只在显式物化时发生 | **部分（矩形同步已落地）**：默认档 `uploadBytes` 11406→901MB、`readbackKB` 11748000→549917、整层上传 18576→627；整层回读仍 14756（FillARGB 遗留）。详见[GPU 权威契约](2026-12-13-gpu-authority-contract.md) |
| F6 插件 | motionplayer 不再依赖裸 GL 和 `IsSoftware()` 转发 | **满足**：G8 落地（探针 exit 0、`gl[A-Z]` 零命中） |
| F7 平台 | 四平台的合成与呈现都有运行证据 | **部分**：Windows ✓；macOS 2026-12-14 本轮取得 reference 0/0 与传输计数；Linux 仅设备级软件 Vulkan；Android 不在范围 |
| F8 转正 | `KRKR2_GPU_COPY`、`KRKR2_GPU_AUTHORITY` 默认开启 | **历史（判据已作废）**：端到端不劣于软件未达成（1.41× wall / 1.26× cpu），且矩形化后默认档耗时 32.71→34.4–37.5s；翻转档传输 17880MB vs 默认档 901MB。2026-12-14 改为删除选项与软件后端，不再翻转默认值 |

## F1：62/62 与两处口径更正

软件管理器共注册 **62** 个名字（`cpp/core/visual/RenderManager.cpp` 的 36 个显式
`RegisterRenderMethod` + 26 个 `REGISER_BLEND_*` 宏展开）。旧版本页写的"62 个里 11 个未接管"
整段已过时——那 11 个（8 个单纹理算子、3 个通用转场）在 G1/G2 落地，其余在当时已接管。

派发分布（合计 62）：`TryGpuCopy` 7、`LookupDstBlend` 双采样 33、`TryGpuFill` 6、
`TryGpuFilter` 8、`TryGpuColorMap` 4、`TryGpuUnivTrans` 3、`TryGpuAlphaD` 1。

两处口径更正：

1. `UnivTransBlend{,_d,_a}` **不在** `IsSupportedName` / `LookupDstBlend` 两张表里，
   由 `TryGpuUnivTrans` 按方法名选变体接管（`try` 在 `OperateRect` 里独立于 `gpuCopy` 门）。
   所以"表里没有 = 未接管"这个推论对本族不成立。
2. **名字级未接管为空**：62 个名字每个都能落到一条 GPU 派发入口。剩下的是"某一笔的
   几何/参数不满足"（条件性回退，见 docs 的回退类别表），不是"某个名字没有实现"。

**F1 仍未满足"不静默"的一处**：`SdlGpuRenderManager::OperateRect` 顶部的
`if(gpuCopy || WantsScaledBlit(rctar, textures))` 把 `TryGpuFill`/`TryGpuCopy` 整族挡在门后。
默认配置（`KRKR2_GPU_COPY` 关）下这一族既**不接管也不记账**——没有 `[gpu] 接管`、也没有
`[gpu] 回退`。它与 G10 的翻转同源：默认值一翻，门就打开，记账自然出现。因此不能拿
"默认配置下回退汇总为 0"证明 F1 的静默性。

**覆盖对账（t35 的结论）**：`tools/trace/scene_matrix.py` 列的 51 个方法里 9 个没有 live scene、
22 个的名字直接出现在单测里，其余 29 个由 26 个 `scene:blend-matrix` + 3 个 `scene:sd-transition`
覆盖。矩阵的 `blank`/`blocked` 反映的是**场景覆盖**而不是单测覆盖——反例是 `ApplyColorMap` 家族
在矩阵里标 `blank`，但算子级已有 273 条对软件函数指针的逐值对拍（G5-B1a）。本轮另给四个
原本只有"接管计数"的方法补了 oracle 断言：`AlphaBlend_a` 192 条、`ConstColorAlphaBlend` 90 条、
`CopyMask` 72 条、`FillMask` 153 条（提交 `d543b5fa`，全部以 `blend_functor_c.h` 的整数实现为基准）。

**`scale methods: Copy=1` 的定论**：imageops 夹具 `startup.tjs` 的 `stretchCopy(..., mode=0)`
是 64x64 → 96x64 的**非 1:1 最近邻**复制，`TryGpuCopy` 在 `sw != dw || sh != dh` 处拒绝
（软件对"源>目标"是裁剪、对放大是插值拉伸，与 GPU 最近邻语义不同）。设计如此，不是缺陷；
拒绝点日志已带矩形与 `StretchType`。

## 条件性回退：15 类，全部可见

逐类触发条件与日志格式见 [纹理呈现 §回退类别](../../../../docs/subsystems/render-presentation.md#回退类别gpu-fallback)。
要点：`noColor`/`noOpacity` 绝不按 255 兜底（那会把 `opa<255` 静默画成不透明）；
`blendColorDropped` 专门暴露"带 `color`/`alpha_threshold` 的一笔未接管、软件侧会静默丢参数"；
`transSwitch`/`transVariant`/`transParam` 让通用转场的三条边界可见。

## 阶段状态

| 阶段 | 状态 | 关键结论 |
|---|---|---|
| G0 基线 | 完成 | 干净快照 `f3030206` 的构建身份、设备枚举与 7 条会让判据失效的环境事实 |
| G1 单纹理算子 | 完成 | 8 个名字，公式照抄 `tvpgl.cpp`，表上传原表 |
| G2 通用转场 | 完成 | `_c`/`_d`/`_a` 与 `vague<512` switch 路径都接管（`3ece3c12`/`402b103d`/`c5b246ca`） |
| G3 Area 缩放 | 完成 | 两条数值路径分别复刻（`a2b554df`） |
| G4 任意几何 | 完成 | 顶点管线；`rcclip` 原点只减一次；预乘 `AlphaBlend_a`/`PerspectiveAlphaBlend_a` 逐位复刻 |
| G5 字形图集 | 完成 | 页式图集 + 增量上传；G10 结论翻默认值，已由 `55cc9800` 执行 |
| G6 传输收敛 | 完成 | 子矩形 `UploadRect`/`UpdateMirror`、`Independ()` 不清零镜像、`Reset()` 清图集 |
| G7 语义拆分 | 完成 | 四问分开、值不翻转；读行 16 → 13（G8 后插件只剩 1 处日志读） |
| G7b 模板 | 已实现、本机无正向证据 | 见下 |
| G8 motionplayer | 完成 | 去裸 GL、模板与混合走渲染管理器、接管预判接入 |
| G9 平台 | 未满足 | 只有 Windows 取得 C1/C2/C5/C6；Linux 设备级 |
| G10 转正 | 不满足 | 不翻两个开关；字形图集翻 |

### G7b 模板：已实现、本机无正向证据

设备侧有 `BeginStencil(w,h)`/`EndStencil()`/`SetStencilState(compare,ref,writeMask)` 与
一次性自检 `StencilCapable()`（D24S8 附件 + 带模板管线 + 读回）；管理器侧有 `HasStencil(mgr)`
与命名枚举 `StencilCompare`（**SDL 编号**：`Disabled=0`、`Never=1`、`LessEqual=4`、`Always=8`）。

机制已查明：`SDL_GPUTextureSupportsFormat(D24_UNORM_S8_UINT, 2D, DEPTH_STENCIL_TARGET)`
返回 1（格式支持），但决定性探针 `compare=NEVER` 与 `depthCompare=NEVER` **照样画出像素**
——SDL_GPU 把整段 depth-stencil 状态丢弃，不是格式不支持、也不是探针误判。后果：

- 本机 `HasStencil()` 为 false，`stencil clipping works when the attachment is honoured` 与
  `the stencil attachment is cached by size and re-created on reset` 两条用例 **SKIP**；
  `ctest` 443/443 全绿里含这 2 条 skip，**不得当作模板能力已验收**。
- `sdlgpu_tests` 现在打印 `[skip-summary] cases=… passed=… failed=… skipped=…` 与逐原因计数
  （`depth-stencil-unavailable: 2`、`gpu-copy-not-in-effect: 1`），CI 写进 `GITHUB_STEP_SUMMARY`。
- 设备侧实现保留：在真正支持模板的平台上自检通过后，同一批用例自动从 SKIP 变实跑。

### 字形图集的最终结论

增量上传路径到位：240 字形场景 `localUploads 2396→239`、`localKB 546→54`；888 字形
`4422→887`、`1211KB→243KB`（−80~90%）。**t12 记的 99.84% 只是"增量部分"的比例、不含页首传**。
页尺寸策略改为"小页起步 + 按需整合"后，盈亏点从 ~1400 字形降到 **~30–50 字形**
（B 240 字形 −52%、C 888 字形 −10%、A 4 字形仍 +1KB）。G10 的结论因此是**默认值翻为开**，
已由 `55cc9800` 执行（两个后端都开，`KRKR2_GLYPH_ATLAS=0` 是逃生口）；`55cc9800` 的复测里
text-clip 产物在 software / hardware 默认开 / 显式 `KRKR2_GLYPH_ATLAS=0` 三种情况下
sha256 全等（`D27D5C2C…2739FDD`）。

## G5-B0 的前提更正

`HybridTexture` 的 `GpuValid`/`CpuValid` 拆分**早已在 `b53abfa3` 落地**，本阶段不需要重做；
G5-B0 的交付是传输统计与证据：把 `SyncToSoftware()` 末尾临时改回拆分前语义后实测，
一次"GPU 用 → 回读 → 再 GPU 用"的整层上传是 **1 → 2**，当前是 **1 → 1**（`UploadCount` 1→1，
字节不减），用例 `a readback does not re-upload while the GPU copy stays current` 钉住这条不变量。

## 直方图的两条口径限制

- `[gpu-stats]` 的尺寸直方图只统计 `HybridTexture` 的**整层**上传/回读；局部 `Update`
  （字形插入、子矩形转发）由 `localUploads`/`localKB` 覆盖，二者不可相加成"总传输"。
- 计数器**无条件累加**、打印才受 `KRKR2_GPU_STATS` 控制。跨构建比"次数"时两次跑的路径必须一致
  （开/关图集、开/关快速路径都会改路径），否则比较无意义。

## G4 repair-3 的更正

本节末原先写"`PerspectiveAlphaBlend_a` 记 WarpAlpha 回退"——那是 G4b 的临时门，**已撤**：
warp 路径的 `AlphaBlend_a` / `PerspectiveAlphaBlend_a` 已由顶点管线逐位复刻
（imageops 两后端 `sha256` 相同、`differing_bytes=0/294966`），`WarpAlpha` 现在只剩
**非预乘 `AlphaBlend`**（软件 `hda_translucent_op` 是另一套整数公式，本轮未做）。

## 流程约束（G4 repair 轮起生效，G5+ 必须遵守）

- **红/绿两提交**：每个算子先提交只含用例的改动（红，说明里附实现前的失败输出），再提交实现（绿）。
- **已知不可复核项**：`8d7287f7`（标红）夹带了 `SdlGpu.cpp +62` / `SdlGpu.h +27` 的接口骨架
  （说明里未声明），归入"已知不可复核"那批，不再作为先红后绿的证据；`e7c9ce51`（红）含参数
  注册但说明里已声明，属合规。合规样例：`22427d85`（红，仅用例 + CMake）、`dc3e9a83`（绿，仅实现）。
- 每次修复都要在单测里断言**回退类别增量**（`FallbackCount(...)`）；固定管线无法逐位复刻的
  路径一律整条回退，不许用几何容差兜底。
- **编译卫生**：工作树须可编译，按可编译里程碑提交，提交前先跑整树 `-Build`。实测环境事实：
  Debug 整树增量构建以 PDB 链接为主（约 50 分钟）；`LNK1236 corrupt COFF` 的根因是被杀死的
  构建留下的坏 `.obj`。

## 测试调用口径

- `ctest -R` **大小写敏感**；`motionplayer_snapshot_tests` 未构建时选择集里会出现
  `*_NOT_BUILT` 占位（不是失败）。
- 六个单进程种子当前每次 **3 个 skip**（1 个聚合 `gpu-copy-not-in-effect` + 2 个模板），
  已由 `[skip-summary]` 打成可见计数。

## 本轮新增的运行期缺陷（已修，落档给后来者）

1. **软件渲染管理器单例可能未初始化**：`TVPGetSoftwareRenderManager()` 返回的单例只在被
   `TVPGetRenderManager("software")` 走过时才 `Initialize()`；引擎当前管理器是 `hardware` 时
   `RenderMethodCache == nullptr`，直接取 `GetRenderMethod(opa,false,bm*)` 会 SIGSEGV。
   任何插件要拿软件方法对象，取到后必须按需 `Initialize()`。
2. **`WillTakeOver` 预判要能兜住引擎异常**：崩溃根因是矩形运算抛 `Out of Rectangle` 穿透调用方
   （"目标 640x480 + 源 120x80"这类不匹配输入），现已在预判入口 `try/catch` 兜住并安全返回 false。
3. **`NoteFallback` 的统计表曾按指针存**：签名收 `const std::string&`、内部却把 `&name` 存进
   `std::map<const std::string*, long long>`，任何传字面量/临时值的调用点都是悬垂指针——
   症状是跑完全部用例都不报错，只在退出时打 `[gpu-fallback] … methods:` 那一行 use-after-free，
   因此只有随机种子才暴露（实测 4/6 个种子 0xC0000005）。已改成按值存 `map<string,long long>`；
   回退路径不在热路径上，代价可忽略。

## G9 平台证据

- **Windows 11 + Vulkan**：C1/C2（5 夹具 × 默认/`GPU_COPY=1` 共 10 次 `window_parity`，其中 9 次
  `max_delta` 为 0，`blend-matrix` + `GPU_COPY=1` 是 1 灰阶、在 C1 允许范围内）、C2 呈现
  （GPU swapchain，0 差）、C5（device 行 24、`[gpu] 接管` 158 行；nvidia-smi 里 `krkr2.exe`
  类型 `C+G`）、C6（tslm `total=6 geometry=6`、blend-matrix 600 帧 `total=0`）、像素权威
  （tslm `uploads=537 bytes=1158MB readbacks=992`；pixel-authority 夹具两 tier 的 `getPixel` 与
  BMP sha256 完全一致）。
- **Linux（WSL + llvmpipe）**：只有设备级软件 Vulkan 正确性证据（`device type=4`、
  `--require-hardware` 以 4 拒绝）；引擎级对拍未取得（WSL 缺 `libgl1-mesa-dev`，构建中止）。
  替代门禁是 CI 的 lavapipe 步骤（`--require-hardware` 必须失败 + `ctest -R sdlgpu` 断言无 SKIP）。
- **macOS**：本轮未复跑。**Android**：本轮不在范围。
- CI 门禁：`windows-gpu` 作业（self-hosted、`native_gpu` 输入、`--require-hardware` → `ctest`
  全量 → 5 夹具两后端 parity → C5 自证逐文件扫日志 → 真实游戏门限 `vars.KRKR2_TSLM_GAME_ROOT`）。

## 已定决策（2026-12-12，用户确认）

1. **任意几何的容差**：接受容差对拍，数值在 G4 开工时写进 C1 例外清单；其余场景仍
   `max_delta<=1`、超阈 0。
2. **Windows 继续用 Vulkan**：不引入 dxc/D3D12。
3. **无头不再作为性能口径**：性能判定只用窗口配对量测；无头仍用于正确性对拍与帧哈希。
4. **motionplayer 迁移到渲染管理器**：模板用 `DEPTH_STENCIL_TARGET` 或等价裁剪。
5. **Linux 用 WSL、Android 本轮不做**：Linux 只能取得软件 Vulkan 的正确性证据，不算硬件证据。

## 待定决策

- G2 的 switch 路径是否需要更细的回退分类（目前只在拒绝时记 `transSwitch`）。
- F2 残差的处置：给 `RemoveConstOpacity × warp` 单独归一类 `warpMethod`，或补该混合的 GPU 实现。

## 风险与回退

- 着色器槽序、16 字节 uniform 槽、`flat` 限定符这类错误编译通过但画面静默变错；新增采样器
  必须核对生成的 `GpuShaders.h` 签名。MSL 槽序**只由生成顺序保证**，本轮只在 Vulkan 上跑过，
  Metal / Windows-D3D12 未验证。
- 同一帧内连续两笔预乘 warp 会各拍一份目标快照，快照纹理按尺寸复用（`SnapshotScratch`）；
  这一场景已由 t23 覆盖且未发现缺陷，但仍是同一套风险面。
- 共享构建目录会污染验收数字：每人一个构建目录，验收前完整重建并记录二进制哈希。
- 任何阶段不达标都停在原地：开关默认值不变，已落地的算子与测试保留，不回退代码。

## 完成条件

F1–F8 逐项有证据；C1–C6 在已验证平台全绿；`ctest` 与单进程随机顺序通过；真实游戏无头对拍和
窗口呈现对拍各有一条固定命令；docs 写明默认值、未验证平台和剩余例外。

## 仍未闭合的项与原因

| 项 | 状态 | 原因 / 下一步 |
|---|---|---|
| F2 几何 | 6 次 `RemoveConstOpacity × warp` 回退 | 该混合的 warp 形式未实现，当前记在 `geometry` 下；建议单独归类或补混合 |
| F4 模板 | 已实现、无正向证据 | 本机 SDL_GPU 丢弃 depth-stencil 状态；需要支持模板的平台复跑两条 SKIP 用例 |
| F5 像素权威 | 默认档整层回读 14756、矩形回读 46988 次/帧序 | FillARGB 回退与 `Independ()` 整幅拷贝；下一轮先做 FillARGB 上 GPU 与传输批量化，见契约 note 的「下一轮范围」；无头每帧回读仍按已定决策 3 不改造 |
| F7 Linux | 引擎级证据缺 | WSL 构建被 OpenGL 开发包阻塞；替代门禁在 CI（软件 Vulkan，证据等级=正确性） |
| F7 macOS | 已取得本轮证据 | 2026-12-14 本轮 macOS arm64 Release：reference 三场景 0/0、steps 10/10、四档探针复采；window 组超阈为改前既有 |
| F8 转正 | 不翻 | 端到端 1.41× wall / 1.26× cpu；翻档传输量仍 19.8× 默认档。门槛与下一轮拆解见[GPU 权威契约](2026-12-13-gpu-authority-contract.md) |
| 直方图 | 只覆盖 `HybridTexture` 整层传输 | 局部 `Update` 另用 `localUploads`/`localKB`；两者不可相加 |
| MSL 槽序 | 只由生成顺序保证 | 仅 Vulkan 实跑；Metal/D3D12 未验证 |

## 入口

- 稳定实现与操作口径：[纹理呈现](../../../../docs/subsystems/render-presentation.md)
- 逐条实测、复跑命令与环境事实：[过程记录](2026-12-11-full-gpu-backend-plan.log.md)
- 转场语义与 G2/G4c：[UnivTransBlend 分析](../../implemented/architecture/2026-12-12-univtrans-gpu-analysis.md)
- 文字与字形图集：[字形图集方案](../../proposed/architecture/2026-12-08-glyph-atlas-gpu.md)
- 语义拆分：[IsSoftware() 转发的影响面](../../proposed/architecture/2026-12-09-issoftware-forwarding.md)
- motionplayer 迁移：[迁移结果与遗留](../../implemented/architecture/2026-12-12-motionplayer-render-manager-migration.md)
- 转正判定：[GPU 合成转正判定](2026-12-09-gpu-composite-flip-decision.md)
