# 渲染后端架构路线：现状核对与分阶段计划

Status: proposed

## 范围与基线

- 2026-12-19 对 KrKr2 渲染后端做只读评审，源码基线 `HEAD a9b7dc64`。评审期间工作树出现并行的
  motionplayer 扁平化求值/无头观测改动（`FrameDiagnostics`、host、motionplayer），不是本计划
  范围；本计划不假设它们已经完成或可直接作为干净基线。
- 同日晚后续改动：Windows/Linux 的窗口呈现也统一为 SDL_GPU swapchain，窗口 `SDL_Renderer`
  呈现路径与 `KRKR2_GPU_PRESENT` 开关已删除；这是代码事实，不代表 Windows/Linux/Android
  已在目标硬件复验（平台证据仍按 P0 待补）。
- 本次只做静态核对与低成本检查：`python tools/trace/scene_matrix.py --check` 通过（51 个方法、
  9 个无 live scene）；`ctest -N` 在本机已有 debug 构建列出 521 项（只计数，不是通过）。
  未构建、未跑 CTest/真实游戏。文中的 12-17 数字均为当时 dirty 树的同机 A/B，不是当前树结果。
- 现状总览、CPU/GPU 算子清单、评审发现和阶段说明见
  [渲染后端架构与演进路线](../../../../docs/subsystems/render-backend-architecture.md)；
  逐项实现历史与统计口径见[纹理呈现](../../../../docs/subsystems/render-presentation.md)。

## 已锁定的架构前提

- 渲染后端只有 SDL_GPU `hardware`；软件渲染管理器、CPU 合成回退、`--renderer` 和 CPU 权威
  开关已删除。内置算子在 `OperateRect`/`OperateTriangles`/`OperatePerspective` 未接管即拒绝并
  抛错（`cpp/core/visual/backend/sdlgpu/SdlGpuRenderManager.cpp` 的 `RefuseCpuComposition`）。
- GPU 是像素第一权威；RGBA/Gray 图层是 `HybridTexture`，CPU 镜像按需物化、默认在 GPU 落笔后
  释放并按矩形重建。`IsSoftware()==true` 只是“CPU 读同步可访问”的查询，不再表示软件后端。
- 每进程一台共享 `SDL_GPUDevice`；引擎合成与窗口呈现借用同一设备；两个宿主启动时
  `RequireGpuBackend()`，GPU 不可用明确错误并退出 1，不回落 CPU 合成。
- 固定不再作为路线选项：恢复软件后端/Zig 等旧宿主、CPU 合成回退、`--renderer`、CPU 权威模式、
  `KRKR2_GPU_STRICT/COPY/AUTHORITY/DROP_CPU/SCALED_RECT`、窗口 `SDL_Renderer` 呈现回退、
  `KRKR2_GPU_PRESENT` 开关、同帧回读批、以 G 阶段编号决策。
- 已落地工作不重新立项：GPU-only 迁移；12-17 的逐行传输、命令合批、Area 权重缓存、管线/
  临时纹理/网格资源复用、整目标乒乓、直接上传/读回；字形 Gray/RGBA 图集默认开
  （B0–B2）；全平台统一 SDL_GPU 呈现的代码路径；motionplayer SDL_GPU 网格绘制。
  12-17 的性能数据和结论见 `../implemented/performance/`，不是本路线的起点基线。

## 已核对的关键事实与缺口

- **算子**：`kGpuMethodSchema` 62 个唯一名字、8 种参数 profile、5 种参数变换。`OperateRect`
  按 Fill→Copy(含 SD)→AlphaD→UnivTrans→Filter→ColorMap 顺序派发；17 个着色器覆盖固定管线、
  目标读取混合（41 个 op code）、重采样、色图、转场、warp、9-patch、高斯与 motion 遮罩。
- **覆盖**：`scene_matrix.json` 仅 51 个方法，9 个无 live scene；另有 11 个 schema 名未进入
  矩阵（FillARGB/FillColor、RemoveConstOpacity、AdjustGamma*、PerspectiveAlphaBlend_a、
  AlphaToAdditiveAlpha/AdditiveAlphaToAlpha、DoGrayScale、BoxBlur*）。`AlphaBlend_SD` 没有
  引擎调用点。`FallbackKind` 登记 17 类，但 `transSwitch`/`transVariant` 已无发射点，实际可达
  15 类；拒绝原因仍有“按软件路径/交回软件”的旧措辞，`compose` 统计的是被拒绝请求数。
- **CPU 边界**：`ImageOps` 整像素 `Resize/BoxBlur/Warp*` 已无生产调用，生产只用
  `MakeAxisFilter`/`CubicWarpTable`/`PerspectiveTransform` 等系数、表和矩阵辅助；整像素实现
  只剩独立库/测试 oracle 角色。`tvpgl`/`blend` 的多数混合指针同样成了测试 oracle，但
  `extrans`、TLG、字体和 `layerExImage` 仍有部分真实调用者，不能整块删除。
- **CPU-only 路径仍脚本可达**：`layerExDraw`（blend2d CPU 光栅器，取整层写基址，可能触发
  整层回读+重传）、`extrans`/`extNagano`（逐行 CPU 转场，不经过严格拒绝）、
  `layerExImage` 的 `light` 与内置 GPU `Layer.light` 同名且取决于插件加载顺序、
  `shrinkCopy`/`layerExBTOA`/`LayerExAreaAverage`/`LayerExRaster` 等 CPU 滤镜，以及
  `Copy9Patch` 的边缘解析用整层 `GetScanLine` 物化。它们不是引擎合成回退，但“GPU-only”
  的严格性/文档承诺不覆盖它们。
- **可观测性**：HEAD 有 32 个 `KRKR2_ZONE` 调用点、22 个名称（另有一处 `KRKR2_FRAME_END`），
  都是 CPU 墙钟区间；无 GPU 硬件时间查询（SDL_GPU 3.4.8 头文件也没有 timestamp API）。
  `[gpu-stats]` 是退出时累计汇总，快照等字段只在 env 打开时累加，缺逐算子成功计数/时间、
  显存/暂存/CPU 镜像/RSS 总量；`[frame-stats]` 在 HEAD 只由窗口宿主输出；接管日志一次性、
  族统计的多数回读/重传归入 `unknown`。Tracy 预设只有 Windows/macOS，CI 不构建。
- **平台/呈现**：macOS arm64/Metal 是唯一有当前树全量门限证据的平台（2026-12-15 构建）。
  Windows 的 GPU 证据是 12-13 迁移期历史，Linux 只有 lavapipe 设备级正确性，Android 未跑。
  评审提交时 Windows/Linux 默认 `gpuMode=false`：`UpdateDrawBuffer` 从 `SdlGpuFrame` 退到
  `GetSoftwarePresentationFrame` 做整帧 GPU→CPU 回读，再由 SDL_Renderer 贴帧；仅
  `KRKR2_GPU_PRESENT=1` 选开 SDL_GPU swapchain。该默认路径与开关已在同日后续删除，改为所有
  平台固定 SDL_GPU swapchain（窗口 `SDL_Renderer` 路径不保留）；平台运行证据仍是待验证缺口。
- **证据质量**：四份 12-17 报告都绑定 `fa6feb0d` 上方 dirty working tree、非严格交错，依赖
  忽略目录 `out/pair` 的临时 bench/ps 采样/临时插装/xctrace；没有入库的干净基线或
  baseline comparator。motionplayer 全帧 hash 有进程间波动，`notHybrid Copy` 曾瞬态拒绝未复现。
- **文档/CI 漂移**：评审发现时 `docs/subsystems/imageops.md` 消费者表、`docs/guides/building.md`
  zone 列表、`render-presentation.md` 的旧计数/行数/`kKinds` 缺口/“GPU 文字路径仍待做”等已过期；
  `gpu_authority_probe` 的 `hardware`/`hardware-copy1` 实际只差已忽略开关且都钉
  `KRKR2_GPU_RESIZE_COPY=0`（产品默认 true），`window_parity` 仍写“software vs hardware”并
  设置已忽略的 `KRKR2_GPU_COPY=1`，`run_game.py` 默认历史 `hash` 字段而文档使用当前
  `hash_mac`，`windows-gpu` 是可选 self-hosted 作业。本轮已同步可安全修改的 docs（主文档 §9），
  工具/CI/代码注释及其余文档随 P0/P3。

## 阶段计划

| 阶段 | 目标 | 核心工作 | 验收门 |
|---|---|---|---|
| **P0 基线真值与平台闭环** | 让“当前树到底在哪个平台/呈现模式验证过、与哪个基线比较”成立 | 冻结路线起点（并行改动落盘或记录 dirty）；重跑 macOS/Windows 硬件 Vulkan/Linux 硬件+lavapipe/Android 真机矩阵；Windows/Linux 已统一为 SDL_GPU swapchain 并删除窗口 SDL_Renderer 路径/`KRKR2_GPU_PRESENT` 开关，补验该路径的像素、失败硬退出与性能；修 `gpu_authority_probe` 默认与旧配置、`window_parity` 文案/开关、`run_game` hash 选择/黄金重采、CI 中已忽略开关与门禁；清理 `imageops.md`/`building.md`/`render-presentation.md` 的当前性矛盾。 | 平台证据表含 commit、构建类型、二进制 SHA-256、GPU/驱动、命令、退出码、跳过/回退状态；所有标准场景 `[gpu-fallback] total=0 compose=0`、无 `refusing CPU composition`；至少一份干净提交的完整性能基线；未验证平台/模式明确写作未验证；CI 门禁按证据级别分级且不再设已忽略开关。 |
| **P1 统一观测与性能数据** | 让下一次优化能由仓库内工具回答“谁花时间、传多少、占多少内存” | 修计数无条件性/族与 `compose` 口径；在 `OperateRect`/`OperateTriangles` 入口加每族调用/CPU 时间；传输/快照/submit/fence wait/管线构建加累计时间；纹理/临时池/权重/网格/镜像/图集加当前与峰值字节及可选 RSS；按主文档 §4.3 加 JSONL 逐帧通道（如 `KRKR2_RENDER_METRICS=1`）与 baseline/compare 工具；补 present/丢帧/帧间隔指标与 `FrameRates` 日志；给 Metal/Vulkan 外部捕获配方，评估可选平台 GPU 时间 hooks 或 submit→fence 诊断；补 Tracy zone 并锁定文档清单，同场景帧哈希验证无副作用。 | 同场景重复运行计数可复现、时间有分布/背景限制；新增字段有解析/缺省单测且旧 `[gpu-stats]` 解析/测试仍过；插装默认零开销、Tracy 仍选开；性能报告命令可从树内重跑，原始 trace 留 `out/`，汇总 JSON 按模板入库。 |
| **P2 算子语义单一真源、覆盖与拒绝收口** | 用一个登记表连接 62 个方法名、shader/op code、形状/格式、拒绝类别与测试/场景证据 | 建算子登记表（名字、族、参数 profile/transform、入口/形状、GPU handler/`BlendOpCode`、拒绝类别、oracle/测试标签、scene 覆盖），先驱动统计/文档/检查，再逐步替换 `IsSupportedName`/`LookupDstBlend`/重复族分类；用表断言 62 个 schema 名、41 个 blend op code、62 名 `scene_matrix` 全集；补 9 个无 live scene 的夹具或正式 `unit-only` 理由；给每族加格式/alpha 边界/裁剪/flip/缩放/别名/纹理数/参数缺失的差分测试与设备失败注入；修 warp `dst==src` 守卫/快照、`TryGpuFilter` 源零尺寸分类、`TryGpuSdBlend` 非 SD 两纹理 guard、stencil+批/Reset live 纹理/设备创建失败等缝隙，调查 `notHybrid Copy`；对 `KRKR2_GPU_TEXT_FAST`、`KRKR2_GPU_MOTION_STENCIL`、`AlphaBlend_SD` 做去留决定；采样器/uniform 槽加反射或构建期校验。 | 登记表与 schema/shader/scene/测试一致且检查可入 CI；62 名每个有正向与至少一个拒绝/边界证据；无 live scene 不再是无解释空白；既有 `sdlgpu` 单测、golden、运行时集成与标准场景像素结果不退步；正式 GPU 路径没有未分类拒绝/未知拒绝；实验开关与未接线方法有明确结论。 |
| **P3 CPU 边界登记与死代码/依赖清理** | 把 CPU 职责变成可检查清单，删除误导性死代码和依赖 | 建脚本可达 CPU 像素路径清单与夹具：`layerExDraw`、`extrans`/`extNagano`、`layerExImage`、`shrinkCopy`、`layerExBTOA`、`LayerExAreaAverage`、`LayerExRaster`、`Layer.light` 同名优先级、`Copy9Patch` 边读取、motionplayer 兜底；解决 `Layer.light` 加载顺序语义并加夹具；`Copy9Patch` 改矩形读取/缓存；`layerExDraw` 改矩形 staging 或有界 CPU 权威并记录整层代价；自定义转场加 staging/GPU 或正式标为 CPU 合成边界；删除 `LayerBitmapIntf.cpp` 约 27 个 `#if 0` 块（约 3,124 行）与 `RenderManager.cpp` 旧位图块/空 include/死宏，核实后移除 `core_visual` 的 FFmpeg swscale/xxHash/lz4 残留依赖，按调用图拆分 oracle-only 与仍有生产调用的 `tvpgl`/`ResampleImage`/`blend`，清理 `TextureStorage`/`--software-*` 空转分支；更新 `imageops.md`、`plugin-parity.md` 和旧注释。 | CPU 边界每项有测试或明确“仅兼容/不验证”标注，整层/矩形搬运计数有优化前后基线；`Copy9Patch` 回归断言仅回读边缘矩形或缓存等价；删代码/依赖后目标平台构建闭包与全部黄金/像素测试一致；不存在“脚本可达 CPU 合成但文档未提及且无测试”的路径。 |
| **P4 后端结构、统一帧编码与资源生命周期** | 在不改变像素/API 行为的前提下把巨石和分散提交收口为可维护、可测量、有界的后端 | 拆出独立后端目标（如 `core_sdlgpu`，仅依赖 render/imageops 与必要底层），将 `SdlGpu.cpp` 拆为设备/纹理传输/算子族/呈现，将 `GpuRenderManager` 拆为 schema/参数、派发/probe、诊断适配，测试入口移入诊断头；让 Resample/Warp/ColorMap/Filter/BoxBlur/Patch9/Gaussian/MaskAlpha 等热路径进入同一帧命令编码并在依赖允许时合并 pass，建立临时资源/管线 retire 依赖跟踪与批内释放测试（stencil+blend+upload+readback 同批）；建立纹理/池/权重/网格/暂存的预算、峰值和淘汰（接 P1），固化 Reset/live handle、创建失败、加载线程/主线程契约（注册表/线程枚举或显式拒绝），补长跑/线程压力测试；以 P1 数据驱动减少快照/整帧回读、跨调用命令缓冲等候选优化，干净同机交错 A/B（≥3 次、median/p95、全部样本、像素一致、内存峰值）后才宣称收益。 | 单测/黄金/运行时/标准场景像素全部一致；热路径每帧命令缓冲数与 pass 复用有可比基线；同场景长跑 VRAM/RSS 有界（含回收），资源/fence 测试无早释放/悬垂；线程与 Reset 契约有测试或明确报错；干净 A/B 至少目标指标改善且无回退；每个阶段回写 docs/README、`render-presentation.md`、`.agents/README.md` 与相关 note，路线完成后迁移生命周期。 |

## 顺序、风险与完成条件

- 顺序：**P0 → P1 →（P2 与 P3 可并行，P2 先行锁语义）→ P4**。P0 未完成时 P1/P4 的收益没有
  可比基线；P1 的逐族/传输/内存字段是 P2 优先级和 P4 取舍的输入；P2 的登记表/gap 测试先于
  P4 大拆分；P3 的死代码清理可降低 P4 阅读负担，但不得绕过 P2 的行为测试。
- 风险：Windows/Linux/Android 硬件与真机可能不可得——若不可得，证据表必须写“代码存在但
  未验证”，不得用 lavapipe/自建 CI 替代；Tracy/GPU 时间钩子可能受 SDL_GPU 3.4.8 平台 API
  限制——先外部分析和 submit→fence 诊断，不伪称 GPU 时间；motionplayer 动画 hash 不稳定——
  性能/像素门限改用确定性夹具、区域检查点或记录重试政策，不降低阈值掩盖；`layerExDraw`/
  extrans 等 CPU 兼容路径可能无产品理由 GPU 化——保留为显式、有测试、有代价记录的 CPU 边界；
  大拆分可能引入回归——每步保持同一套像素/黄金测试，不一次重写。
- 备选：若跨平台证据长期不可得，可缩小承诺到 macOS，但必须把 Windows/Linux/Android 从“已
  完成”改为“未验证/非支持范围”，不能继续以 macOS 结果外推；若某阶段收益不足，保留数据并
  记录“不实施”，不用扩大容差、删测试或改默认行为替代。
- 完成条件：P0–P4 的验收门全部满足并留证；平台矩阵和干净基线可追溯；算子的 CPU/GPU 边界、
  严格拒绝与登记表一致；插装能区分 CPU/传输/GPU 限制且不改变像素；CPU 死代码/依赖风险清除，
  后端结构/资源生命周期可维护、有界；文档、索引与 note 生命周期同步，未验证平台/场景显式列出。
  完成前不宣称“全平台 GPU 呈现完成”“所有算子 live 覆盖”或“性能已提升”。

## 2026-12-23 P0 进展（Windows）

- 已修工具/CI 漂移：`gpu_authority_probe.py` 三档都按产品默认显式钉 `KRKR2_GPU_RESIZE_COPY=1`、移除作废开关并把旧档名标为历史别名；`window_parity.py` 清理 software/hardware 旧文案与 `KRKR2_GPU_COPY` 示例；`run_game.py` 新增并透传 `--hash-set`；`.github/workflows/tests.yml` 删除已忽略的 `KRKR2_GPU_COPY=1`，Linux 与 `windows-gpu` 作业加入 `scene_matrix.py --check`。
- 当前树 Windows 10 + GTX 1650 Vulkan（`cb7aee2a` 上方 P0 dirty 工作树）已取得：4 个自制夹具 `window_parity` 全部 `max_delta=0` 且重复确定；`tslm` Release 无头 13/13（Windows 黄金 2026-12-23 重采为 opening `eca6239c…`/dialog `dbc8d74d…`）；`gpu_authority_probe --config hardware` `[gpu-fallback] total=0 compose=0`；三个 headless 探针通过。证据见[报告](../../../reports/2026-12-23-windows-gpu-p0.json)。
- 另修复 Debug CTest `unknown transition names still fall back to crossfade` 退出期崩溃：`trans_provider_registry_test.cpp` 的 `ProviderRef` 缺少移动/拷贝控制，NRVO 未生效时双重 Release 默认 provider，表静态析构访问已释放对象；删除拷贝并加移动构造后通过。MotionPlayer 真实游戏双轨（窗口 900 / 无头 1740）已跑通。
- 仍未完成：干净提交后的全量重跑（本轮在同一内容上完成验证后提交）、Linux 硬件/lavapipe 与 Android 当前树复跑、macOS 当前树复验、GPU 时间与 P1 观测、P2–P4。

## 2026-12-23 P1 进展（统一观测）

- 已落地逐帧 `KRKR2_RENDER_METRICS`（schema/运行头 + 算子族调用/耗时、快照/管线/上传/回读耗时、present/帧间隔、纹理/镜像/图集/网格内存）与 `tools/trace/render_metrics.py`（warmup 排除、p50/p95、基线/比较），并扩充 `[gpu-stats]` 末尾字段与 `[frame-rates]` 日志。
- 验证：`sdlgpu_tests` 197 例 12735 断言、`motionplayer_blink_tests` 89 例 33367 断言、Python `test_render_metrics` 与 trace 工具通过；无头/窗口实测产出 ops/timing/memory/present 字段。收尾后重新构建全部 Debug 目标并跑全量 CTest（结果见 P1 报告）。
- 收尾（2026-12-23）：新增 `raw_texture_*`/`rawTextureKB`（常驻原始 SDL 暂存/权重纹理，计入纹理总量）与 `rss_*`/`rssKB`（Windows/Linux/Android/macOS 进程驻留内存，宿主在观测开启时每帧采样），sdlgpu 单测与 `test_render_metrics` 增补解析断言；`game-testing.md` 增补 Vulkan RenderDoc / Metal Xcode Frame Capture 外部捕获配方（未在本轮真机验证）。Release `nekopara-vol0` 无头 840 帧（warmup 60，dirty 树）基线存 [P1 Release 基线](../../../reports/2026-12-23-render-metrics-p1-baseline-release.json)。重建后的 Release 与 Debug `opening-room` 实测同为 `6958fd36…`，此前 Release 的 `1f712a53…` 未复现，已从游戏 README 的差异说明中更正。
- 仍缺：GPU 硬件时间（SDL_GPU 无 timestamp API，需外部捕获）、`present.dropped` 精确掉帧口径、一次性临时原始纹理与 SDL 内部缓冲计入、其他平台实测与干净提交基线，以及 P2–P4。

## 2026-12-23 P2 进展（算子登记表与场景矩阵全集）

- 新增 `GpuOperatorRegistry.h/.cpp` 作为 62 名唯一登记表（族、profile/transform、`gpuSupported`、DstBlendOp）与 41 项 shader op 编码；`SdlGpuRenderManager.cpp` 的 schema/`LookupDstBlend`/`IsSupportedName`/两份族分类、`SdlGpu.cpp` 的 `BlendOpCode` 改由登记表驱动。
- `scene_matrix.json` 补齐 11 个此前未入矩阵的 schema 名，`scene_matrix.py --check` 增加登记表 62 名全集校验；当前 62 名、20 个无 live scene（6 blank、3 blocked、11 直接调用）。
- 新增 `operator_registry_test.cpp`（3 用例/856 断言）、warp `dst==src` alias 守卫及回归用例；Debug `sdlgpu_tests` 全量 202 例/17751 断言、`test_trace_tools`、`scene_matrix.py --check` 通过；Debug 全量 CTest 587/587（282.44s），Release `krkr2` 重建通过。详见 [P2 报告](../../../reports/2026-12-23-render-operator-registry-p2.json)。
- P2 仍待：20 个无 live scene 的夹具/unit-only 理由、每名正向+拒绝/边界证据、`TryGpuFilter` 源零尺寸与 `TryGpuSdBlend` 非 SD 两纹理明细、stencil+批/Reset/设备失败注入、`notHybrid Copy`、三个实验开关/方法去留、shader 槽位反射校验。
