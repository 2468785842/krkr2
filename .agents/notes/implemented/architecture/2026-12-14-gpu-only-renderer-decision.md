# GPU 唯一渲染后端：决定与落地结果

Status: implemented（2026-12-15 迁移落地；最终树 t29 验收 PASS 7/7、t31 review pass；同日后续补齐 F7 两项边界与 Windows CI；随后完成 Phase 0/2–6 的 GPU 常驻/CPU 供给收敛，本地 ctest 508/508）

> 决定日期 2026-12-14，用户确认；2026-12-15 随 t22 复验完成。稳定实现、开关/计数口径与当前基线在
> [纹理呈现](../../../../docs/subsystems/render-presentation.md)；逐条冲突文档的审计与处置在
> [过程记录](2026-12-14-gpu-only-renderer-decision.log.md)。
> 迁移前盘点与旧契约在 [archived](../../archived/architecture/2026-12-14-sdlgpu-primary-backend-inventory.md)。

## 决定

1. **渲染后端只有 GPU**：SDL_GPU `hardware` 是唯一渲染后端，不保留第二个可渲染的后端。
2. **CPU 只做命令提交与资源供给**：解码/格式转换输出、上传数据、渲染方法与参数、目标/源与
   矩形、位图存储；混合、重采样、滤镜等算子运算不在 CPU 执行。
3. **CPU 读像素只由显式数据消费触发**：`getPixel`/`mainImageBuffer*`/`copy9Patch`/
   `saveLayerImage`、截图/帧哈希、存档缩略图、插件直写扫描线的物化。读回结果只是缓存，
   不是像素权威，不按帧整层同步。
4. **软件渲染后端删除**：`settings::Renderer`、`--renderer`、`software` 工厂注册、
   `tTVPSoftwareRenderManager`、`SoftwarePassthrough`、`TVPGetSoftwareRenderManager`/
   `TVPIsSoftwareRenderManager`/`IsSoftwareBackend` 与把权威放回 CPU 的开关全部删除。
5. **GPU 不可用即失败**：设备、着色器或呈现初始化失败时输出明确错误并以非零码结束，
   不回落 CPU 合成。

## 落地结果（按迁移批）

| 批 | 结果 |
|---|---|
| 传输批量化（t3，t23/F4 收口） | 供给上传批保留（`FlushPendingUploads`：共享 transfer buffer + 一次提交；`supplyUploadBatches/Items/KB/MaxItems`、`wholeUploadOrigins` 计数；失败后 `GpuUploadValid()` 触发下一次 `EnsureGpu` 整层重传）。同帧回读批与 `readbackBatches*` 计数已删除（t23/F4：t14 后无调用方，回读走 `SyncRects` 逐块/同纹理多矩形）。136596 次整层上传归因为文字位图资源供给首传（`cpuauthority=0`） |
| 后端选择与软件移除（t5） | `RenderSettings.h` 删除 `Renderer`；`SettingsArguments.cpp` 删除 `--renderer`（传入退出 2）；`RenderHost.cpp` 的 `RendererName()` 固定 `hardware` 并新增 `RequireGpuBackend()`（两宿主启动期调用，失败退出 1 + 明确错误）；`TVPGetRenderManager()` 不再选后端；`HeadlessHost`/`SdlHost` 启动即注册检查 |
| 关闭逐笔 CPU 合成（t8/t12/t14） | 三出口（`OperateRect`/`OperateTriangles`/`OperatePerspective`）统一 `RefuseCpuComposition`：打印 `[gpu] refusing CPU composition: method=… kind=… rect=… site=… reason=…` 并抛 `std::runtime_error`；预判（`WillTakeOverProbe`）只记类别不落笔；删除 `SoftwareFallbackScope` 与 `MirrorStretchTypeToCompatFallback`；`KRKR2_GPU_STRICT` 不再读取、`GpuStrictModeEnabled()` 恒 true；拒绝按族记 `families` |
| GPU 原生纹理（t10/t15/t19） | 新增 header-only `CpuTexture2D` 自持 CPU 镜像，`soft->CreateTexture2D` 归零；`tTVPBaseBitmap` 的 RGBA 与 Gray(8bpp) 位图都经 GPU 管理器 `CreateTexture2D`（`HybridTexture`），Gray 走 R8 填充；`GetTextureStat` 去软件 cast |
| GPU 原生方法与参数（t11/t18） | `GpuMethodPrototype` + `kGpuMethodSchema`（62 个唯一名字，参数 id/值与旧软件方法类逐名一致）；`GetRenderMethod` 只查本管理器缓存/schema；`soft->` 调用在 `cpp/` 归零；`GpuRenderMethod` 自持参数镜像（`color`/`alpha_threshold` 为 GPU 专有） |
| 删除软件渲染管理器（t19） | `RenderManager.cpp` 5190→716 行：删除 CPU 纹理家族、18 个软件方法类、`tTVPSoftwareRenderManager` 本体与 `TVPGetSoftwareRenderManager`/`TVPIsSoftwareRenderManager`/`IsSoftwareBackend`/`_totalVMemSize`；`IsSoftware()` 保留为纯语义查询（唯一 GPU 管理器恒 true）；`SoftwarePassthrough` 更名 `GpuRenderManager` |
| motion 接管（t8/t12） | 最近邻缩放按 `ImageOps::resizeNearest` 的 double 算式生成 Q11 系数并默认接管（`KRKR2_GPU_SCALED_RECT` 删除）；非预乘 `AlphaBlend` 顶点两趟路径默认放开（`KRKR2_GPU_WARP_ALPHA=0` 仅诊断）；motionplayer 不再取软件方法对象；默认精确路径，`KRKR2_GPU_MOTION_STENCIL=1` 才选模板（模板路径与精确路径不等价，只作对拍入口） |
| GPU 唯一像素权威（t20） | `dropCpuPixels=true` 默认；CPU 镜像在 GPU 落笔后释放、CPU 读时按需下载重建（`[gpu-mirror]`）；`KRKR2_GPU_DROP_CPU` 读取即忽略；`wholeUploadOrigins.cpuauthority=0`、`presentUploads=0`。2026-12-15 Phase 2 起改为所有尺寸都释放（删除 1MB 阈值），`Texture` 懒分配 CPU 镜像，`Update` 整层覆盖不回读 |
| 测试与工具（t9/t16/t17） | runtime 用例改为同 GPU 后端重复确定性 + 脚本 golden 常量；`tests/` 与 `tools/` 的 `--renderer=software` 归零；`gpu_authority_probe.py` 只剩三个同后端档；`window_parity.py` 两侧都跑 GPU；CPU oracle 固化为 `tests/unit-tests/golden/`（141 个 `.bin`，约 2.0MB；`KRKR2_GOLDEN_RECORD=1` 仅测试内录制）+ `support/cpu_texture.*` |
| 呈现与清理（t23/t24） | macOS 呈现固定 SDL_GPU（`KRKR2_GPU_PRESENT` 忽略+提示），呈现初始化失败 stderr+`std::exit(1)`、不回退 SDL_Renderer；`KRKR2_GPU_PRESENT_FORCE_FAIL=1` 诊断注入；删死回读批 API/计数、`KRKR2_DBG_UP`；`GpuUploadValid()` 失败重传单测；`imageops_repro.py` 单一 `hardware` 配置（删 `--renderer`/`--profiles`/`--software-texture`）、workflow 移入 lavapipe；`window_perf.py` 单一 `gpu` 档、`text_parity.py` 两次运行 `gpu-a`/`gpu-b`；`cli_smoke.py`/`window_parity.py` 夹具临时副本运行、夹具补 `.gitignore`、删 savedata 日志；新文件入 index；t24 review pass |
| SD 跨尺寸与拒绝分类（t27/t30） | `Device::BlendWithOverRect` 支持 dst/src1/over 三纹理尺寸互不相同，src1 按 rc1、over 按 rc2 各自取源（over 先按 rc2 快照到绘制矩形尺寸），约束与软件 `TransBlt` 一致（等尺寸/不缩放/不翻转/不越界）；tslm crossfade 的 `ConstAlphaBlend_SD` 不再拒绝。`FallbackKind` 新增 `device`/`alias`（17 类），`ReportDeviceFallback` 打印 `[gpu] 设备失败 <name>：<lastError>`；各 `Try*` 几何/参数/格式/设备失败补齐分类（不再 `unspecified`）；别名 `dst==src2`/`src1==src2` 支持、`dst==src1` 记 `alias` 拒绝；+9 条 SD/分类用例；`text_parity` 默认 `--lead` 60→180；t31 review pass |
| 文档与索引（t6/t25/t32） | 本 note 与 `render-presentation.md` 从"迁移期"落为现状；t25 同步 t23 后现状（呈现固定/硬失败、删回读批与 `--profiles`、非 macOS 呈现阻断项、F7 已知边界、工具标签与夹具副本）；t32 同步 t27–t31 最终结果（基线 `5b5b8e11…`、t29 PASS 7/7、t31 review pass、SD 跨尺寸/拒绝分类、低优遗留）；索引、技能、工具 README 同步 |

## 2026-12-15 后续补齐（F7 边界、Windows CI、清理）

- **Gray（8bpp）**：`TryGpuFill` 不再拒绝 R8 上的 `FillMask`/`ConstColorAlphaBlend*`。`FillMask`
  走 R8 填充（覆盖率 = opacity）；`ConstColorAlphaBlend` 族按覆盖率/alpha 语义走
  `FilterOp::GrayConstColorAlphaBlend{,_d,_a}`（`gpu_filter.frag` op 8/9/10）；`SnapshotScratch`
  按目标格式分别复用 RGBA 与 Gray 暂存纹理。
- **彩色字形（numcolor > 256）**：`InternalBlendText` 对 `FullColored` 按 `bltmode` 选择
  `AlphaBlend_d`（bmAlphaOnAlpha，opa>0）/`AlphaBlend_a`（bmAlphaOnAddAlpha）/`AlphaBlend`
  （其余），RGBA 源整字形上传；负 opacity 的 bmAlphaOnAlpha 与 krkrz 一样不绘制。修复
  `DrawGlyph` 读取 `glyph[7]` 位图后被 `glyph[8]` numcolor 覆盖同一 variant 的既有 bug（改用
  独立的 `bitmapValue`）。删除已无用的 `cpp/core/visual/TextComposeRoute.h` 与
  `tests/unit-tests/core/visual/text_compose_route_test.cpp`。
- **AlphaBlend_d 早退对齐**：彩色字形集成用例暴露出 GPU `AlphaBlend_d`（opa=255）没有复刻
  `TVPAlphaBlend_d` 的三个早退（srcA==0 目标不变、srcA==255 目标=源、dstA==0 目标=源），源比目标亮
  时会比软件少 1。gpu_blend2.frag case 23 补齐早退；扩展 `AlphaBlend_d replaces the pixel when
  the source is opaque` 与 65536 对表测试的期望函数。
- **Windows CI**：新增根 `.gitattributes` 把 `tests/unit-tests/golden/**` 标成 binary（Windows
  `core.autocrlf=true` 检出会把含 0x0A 的 golden 转成 CRLF，尺寸差 1）；工具/复现脚本读取引擎日志
  与子进程输出统一 `encoding="utf-8", errors="replace"`；`universal-transition-runtime` TIMEOUT
  300→900（Windows lavapipe 实测超 300s，Linux 约 20s），探针每轮向 stderr 打 `[run]`。
- **清理**：删除未引用的 `cpp/core/visual/RenderManager_software.h`；把 `layerExBase.hpp`、
  `SdlGpu.h`、`SdlGpuRenderManager.{h,cpp}`、`f1_coverage_test.cpp` 中"回退软件/像素权威仍在
  CPU 镜像/软件管理器不实现"等过期注释同步为 GPU-only 现状；`--software-draw-thread`/
  `--software-texture` 仍保留为无消费者的兼容 CLI 选项。
- **测试**：新增 `Gray (R8) targets take over FillMask and ConstColorAlphaBlend*`（f1_coverage）与
  `colored-glyph-runtime`（`fixtures/colored-glyph` + `colored_glyph_repro.py`，覆盖 ltAlpha/
  ltAddAlpha/ltOpaque 三种 DrawFace 与 AlphaBlend 接管日志）。macOS arm64 Release 本地复跑：
  `ctest` 502/502、`-R sdlgpu` 6/6（171 cases/9136 assertions）、`tests/python/game-smoke`
  228/228；真实游戏 steps/tslm 门限本轮未复跑（没有游戏副本），以单测与 `colored-glyph-runtime`
  覆盖。

## 2026-12-15 Phase 0/2–6 GPU 常驻与 CPU 供给收敛（本地完成，未推送 CI）

- **Phase 0（传输归因）**：新增 `krkr::render::TransferSource`（`Engine`/`DataSupply`/`GlyphAtlas`/
  `TextCompose`/`CpuPixelAccess`/`FrameCapture`/`Present`）与 thread-local `TransferSourceScope`
  （`onlyIfUnset` 语义）；`TransferStats` 增加 `uploadSources`/`readbackSources` 次数与字节、
  `supplyUploadRectCount`/`supplyUploadRectBytes`，`[gpu-stats] summary` 输出
  `uploadSources=…`/`readbackSources=…`。`SdlHost.cpp` 呈现回退、`GlyphAtlas.cpp`、文字合成、
  `LayerBitmapImpl.cpp` 各上传点与 `HybridTexture` 的默认供给/读回均已归因。
- **Phase 2（GPU 常驻 + CPU 按需镜像）**：`Texture` 的 CPU 镜像改为惰性分配
  （`EnsurePixels()`/`HasCpuMirror()`，CPU-only 快照/暂存不再预占整块缓冲）；`HybridTexture` 删除
  1MB `kDropCpuMinBytes` 阈值，GPU 权威下所有尺寸都释放 CPU 镜像；`Update` 按矩形供给上传；
  `GetPoint`/`SetPoint` 按 1x1 矩形物化，`SnapshotScratch` 分离 RGBA/Gray 暂存。
- **Phase 3（引擎 CPU 算子 GPU 化）**：`Copy9Patch` 的九区绘制迁到 `Device::Patch9` +
  `gpu_patch9.frag`（横向 `TVPInterpStretchCopy`、纵向 `BilinearWeight` 两趟截断，权重 CPU 生成；
  旧 CPU 九区分支删除）；`UDFlip`/`LRFlip` 统一走 GPU 基础实现，`Device::CopyRect` 对自拷贝翻转先
  拍 GPU 快照，并修复 `TryGpuCopy` 用倒置矩形绝对值判断最近邻缩放的问题；`Layer.light` 用 CPU
  double 精确查表 + `FilterOp::LightContrast` GPU 应用；`Layer.gaussianBlur` 用 `gpu_gauss.frag`
  两趟可分离卷积；删除 `tTVPBaseBitmap::UDFlip/LRFlip` 的旧 CPU 覆盖与死代码。
- **Phase 4（插件/motionplayer staging）**：`iTVPTexture2D` 新增 CPU staging 基址接口
  （`BeginCpuWriteBase`/`EndCpuWriteBase`/`MaterializeCpuReadRect`/`CpuReadBase`），图层层新增
  `BeginMainImagePixelBufferWrite`/`EndMainImagePixelBufferWrite`/`GetMainImagePixelBufferRect` 与
  `tTVPMainImageWriteScope`。`layerExImage`（clip 矩形物化/标脏）、`LayerExAreaAverage`（目标写矩形
  物化、源读矩形物化）、`shrinkCopy`/`shrinkCopyFast`（目标纯覆写不读旧像素）、`AlphaMovie`（帧矩形
  纯覆写）、`layerExBTOA`（写路径括号）、`layerExBase_GL`/`layerExMovie`（不再为几何信息整层回读，
  `needsLayerBuffer()` 仅 `LayerExDraw` 为 true）、`LayerExRaster`（方法内 staging 括号）、
  motionplayer `loadPSBResourceToLayer`/`paintDebugRectIfRequested`（纯覆写矩形）与
  `D3DAdaptor::captureCanvas`（GPU→GPU Copy 接管，避免整帧回读再上传）已迁移。
- **Phase 5（文字/字形上传收敛）**：`tTVPGlyphAtlas` 支持 RGBA `FullColored` 页（独立 RGBA 图集实例，
  按 `Identity` 缓存）；`InternalBlendText` 的彩色字形分支优先走图集，命中不再每帧上传 RGBA；
  `RepackPage` 改为临时缓冲 + 分块 `Update` 并归因 `GlyphAtlas`；`Consolidate` 的页/条目字节按
  1/4 字节每像素统一记账。
- **Phase 6（本地验收与文档）**：macOS arm64 Release 本地 `ctest` **508/508**、0 failed、SKIP 0；
  Python `game-smoke` 单测 228/228（Python 3.13）；10 条 integration runtime（含
  `colored-glyph-runtime`、`pixel-authority-runtime`）全部通过。新增单测覆盖 Copy9Patch golden、
  Layer.light/gaussianBlur CPU 公式、GPU 翻转、staging 基址/读矩形、RGBA 字形图集。**未推送 CI，
  未重跑真实游戏 steps/tslm（无游戏副本）与 Windows/Linux 平台**；Phase 1（非 macOS SDL_GPU
  swapchain 呈现）按用户决定暂不处理。

## 验证证据（t4/t21/t22/t23/t24/t27/t29/t30/t31，2026-12-15，macOS arm64）

- 树/引擎：最终树 `krkr2` sha256 `5b5b8e11…`（44536952 字节，mtime 2026-12-15 05:47:04），
  HEAD `7a0775e4` + 316 行 dirty（staged 192 / unstaged 138 / untracked 0）；t29 最终字节验收
  **PASS 7/7**，t31 review pass；完整门限复验在 t4/t21/t22（`1fbe29ad…`）与 t23（`53c53d60…`）
  后由 t29 在最终字节复测，结果一致。Release、full scope、macOS 26.5.1 / Mac15,12 / Apple M3。
  默认配置不传 `--renderer`、不设 `KRKR2_GPU_*`。
- 启动日志：`renderer=hardware: GPU compositing and GPU pixel authority are the only mode …`；
  唯一注册 `hardware`。
- `ctest` 498/498 passed、0 failed、**SKIP 0**（35.96 s）；`-R sdlgpu` 6/6（170 cases/9004
  assertions × 6 seed）；9 条 integration runtime 全过。
- steps 默认档 10/10（t29 三次：2 默认 + 1 stats）；检查点 `hash_mac = ebeef6aa…` 断言命中；三张
  BMP sha 与 t1 基线逐字节相同（`ad08089d…`×2、`00e614a0…`）；`pixel_diff --threshold 0` 全 0/0。
- 真实游戏 tslm（t29）：`text_parity` 默认参数 exit 0（6 样本 `max_delta=0`、`serial_a==serial_b`、
  `tier=gpu`、takeover 含 `ConstAlphaBlend_SD`/`_SD_d`）；`run_steps tslm --hash-set hash_mac`
  13/13（旧值 opening `600f7ffe…`、dialog `8608802e…` asserted；2026-12-15 因 `AlphaBlend_d`
  早退修正重采为 opening `eca6239c…`、dialog `03e7058d…`）；`refusing=0`、`total=0 compose=0`、
  `families sd:0,0,0,0,0`；stats `uploads=253/272MB`、`cpuauthority:0/0KB`。`t26` 的 crossfade 显式
  拒绝阻断项已由 t27 消除（跨尺寸 over）；`tslm` 不带 `hash_mac` 时 `dialog` 因 macOS 字体栈
  golden 失败，属既有事实、不是门限。imageops 非 capture 单配置 exit 0；window_perf 单 `gpu` 档
  exit 0（slope 18.44 ms/帧 wall，仅记录）。
- motion 默认与（已作废的）`KRKR2_GPU_STRICT=1` 环境两档均 PASS；pose sha 与 t8 基线相同；
  `[gpu-fallback] summary total=0 compose=0`；`refusing CPU composition` 0 行。
- `window_parity` blend-matrix/stretch-matrix/nekopara-vol0 reference+window 全 `max_delta=0`/超阈 0。
- GPU 不可用：`KRKR2_GPU_FORCE_UNAVAILABLE=1` 无头与桌面宿主均 exit 1 + 明确错误；
  `--renderer=*` exit 2；`scene_matrix.py --check` exit 0。
- 呈现（t23/F8）：macOS 正常窗口 `presenter=sdlgpu(metal)` 退出 0；`KRKR2_GPU_PRESENT_FORCE_FAIL=1`
  时 stderr `GPU presentation unavailable: forced by KRKR2_GPU_PRESENT_FORCE_FAIL` + 退出 1，不回退
  SDL_Renderer。
- 传输/耗时（仅回归护栏，无优化目标）：`uploads=136596`、`bytes=12626MB`、`readbacks=69396`、
  `rectReadbacks=67824`、整层回读 1572、`readbackKB=2006109`、`snapshots=228805`、
  `presentUploads=0`、`fenceWaits=69395`、`cpuauthority=0`、`supplyUploadBatches=33/items=33/KB=9`
  （t29 与 t20/t23/t26 逐项相同）；`durationS` 74.02/74.15（中位 74.09、min 74.02；stats 73.45；
  loadavg 4.61–7.09）。
- **基线口径（t21 书面修正、t22 复验、t29 复测一致）**：护栏基线 = t1 GPU 权威档（`hardware-copy1`：
  136596 / 12626MB / 69337 / 整层 1434 / 1833969KB / 82.26s）。当前相对它：uploads/bytes 持平、
  readbacks +59（+0.09%，t15）、整层回读 +138（t15 +59 + t20 +79）、矩形回读 −79（t20）、
  readbackKB +172140（+9.4%，t15 +30499 + t20 +141641）、duration 更低。增量已被书面接受；
  t1 旧默认档（18576/901MB/46937/549300/28.815s）是已删除的 CPU 权威模式，只作历史。
- 参与/原始证据在 `out/team/gpu-resume/t{4,21,22,23,27,28,29,30,31}/`；本页只留结论与数字。

## 遗留与限制

- **未验证平台 / 非 macOS 呈现阻断项**（t23/F8）：仅 macOS arm64 复跑；Windows/Linux/Android 的旧
  证据来自 2026-12-13 迁移期，当前树未复跑。这些平台默认仍由 SDL_Renderer 贴已由 GPU 合成的帧
  （不是 CPU 合成）；`KRKR2_GPU_PRESENT=1` 可选开 SDL_GPU swapchain（失败硬退出），但未在该平台
  验证。平台验收前不得声明四平台 GPU 呈现完成。真实设备故障只用 `KRKR2_GPU_FORCE_UNAVAILABLE=1`
  模拟（`KRKR2_GPU_PRESENT_FORCE_FAIL=1` 为呈现失败诊断注入）。
- `dev@47dbe61` 的托管 Windows 作业编译成功，设备探测在 `vkCreateInstance` 返回 `-9` 后退出。
  Mesa 26.3.1 压缩包的散列与 CI 锁定值一致，ICD 的静态导入均为 Windows 系统 DLL。
  Vulkan Loader 对高完整性进程忽略 ICD 环境覆盖。Windows 步骤为提升权限的 runner 补充
  `HKLM\SOFTWARE\Khronos\Vulkan\Drivers` 注册，并让 SDL 与 Python 探测使用同一份 loader。
  门禁要求枚举结果全部为软件 Vulkan。修改后仍需在 Windows runner 复验。
  [Windows 驱动发现与权限说明](https://github.com/KhronosGroup/Vulkan-Loader/blob/vulkan-sdk-1.4.350.0/docs/LoaderDriverInterface.md#driver-discovery-on-windows)
- **彩色字形与 Gray（8bpp）边界**：已由 2026-12-15 后续补齐解决——`FullColored` 走 GPU
  `AlphaBlend_d`/`AlphaBlend_a`/`AlphaBlend`；R8 上的 `FillMask`/`ConstColorAlphaBlend*` 走 GPU
  R8 管线，不再拒绝。
- **`SoftwareTexture` 压缩存储**随软件纹理家族失效（统一普通位图）；`--software-draw-thread`/
  `--software-texture` 仍被 CLI 接受但无渲染消费者；`RenderManager_software.h` 已删除。
- **文字资源供给上传**：历史基线（136596 次/12.6GB，10 步）归因为文字尺寸位图首传；Gray 与
  RGBA 字形现已接入页式图集，但图集关闭/放不下/快速路径对照仍会逐字形上传。
- **CPU 镜像释放**：无 1MB 阈值，所有尺寸在 GPU 落笔后释放并按需物化；旧 sweep 只作历史记录。
- `scene_matrix` 9 个方法无 live scene；`AlphaBlend_SD` 只有算子级证据；`copy9Patch` 绘制已在 GPU。
- 插件（`layerExRaster`/`shrinkCopy`/`layerExImage`/`AlphaMovie`/`layerExBTOA` 等）仍是 CPU 算法
  边界，读写经矩形 staging 接口；`layerExDraw` blend2d 仍占用 CPU 面。真实游戏/场景验收未单列。
- GPU 拒绝分类继续覆盖非 SD 方法的双纹理调用和滤镜的空源矩形（均为 `geometry`）。
  `takeover_probe_test.cpp` 统计包含 `device` / `alias`，逐次核对预判前后计数及实际绘制的类别增量。
  `device` 类别仍无自然故障设备单测。
- **工具限制**：`imageops_repro.py --capture` 需 `KRKR2_ENABLE_UI_TEST_DRIVER=ON` 测试构建（t29 按
  captain 口径记工具限制，Release 以非 capture 单配置 exit 0 为证据）；`run_steps tslm` 不带
  `--hash-set hash_mac` 因 macOS 字体栈 golden 在 `dialog` 失败（既有事实）。`text_parity` 默认
  `--lead=180`（t27/t30；tslm 对话文本约 150 帧后出现，60 帧会空白判失败；`--lead` 可覆盖，判据未改）。
- 源码/测试注释残留：`SdlGpuRenderManager.{h,cpp}`、`SdlGpu.h`、`f1_coverage_test.cpp`、
  `layerExBase.hpp` 的"回退软件/像素权威仍在 CPU 镜像/`IsSoftwareBackend()`"旧注释已在 2026-12-15
  后续补齐中同步为 GPU-only 现状。

## 入口

- 稳定实现、开关与 `[gpu-stats]` 口径：[纹理呈现](../../../../docs/subsystems/render-presentation.md)
- 冲突文档审计与处置：[过程记录](2026-12-14-gpu-only-renderer-decision.log.md)
- 迁移前盘点：[SDL_GPU 唯一主后端盘点（archived）](../../archived/architecture/2026-12-14-sdlgpu-primary-backend-inventory.md)
- 历史计划与判定：`archived/architecture/` 的
  [完全 GPU 后端计划](../../archived/architecture/2026-12-11-full-gpu-backend-plan.md)、
  [GPU 合成转正判定](../../archived/architecture/2026-12-09-gpu-composite-flip-decision.md)、
  [GPU 权威契约](../../archived/architecture/2026-12-13-gpu-authority-contract.md)

## 2026-12-16 resize 默认 GPU 拷贝与 motionplayer 遮罩 GPU 化

- `KRKR2_GPU_RESIZE_COPY` 默认改为开（`=0` 仅保留 CPU `CpuTexture2D` 行拷贝做诊断），
  `sdlgpu_tests` 新增 “texture resize keeps the overlap on the GPU by default”，校验默认
  改尺寸路径无 CPU 回读且重叠区逐字节保留；`gpu_authority_probe.py` 的档位仍显式钉
  `RESIZE=0` 以保持历史量测可比，详见 `docs/subsystems/render-presentation.md` 的开关表。
- motionplayer/emoteplayer 的 `applyMotionAlphaMaskLike_0x6AF104` 主路径迁到
  `iTVPRenderManager::MaskAlpha` / `Device::MaskAlpha` + `gpu_motionmask.frag`；复合模板
 蒙版按 krkrsdl3 `SetMask` 语义二值裁剪（alpha < 128），其余模式保留旧 CPU 整数公式；
  非双驻留/非 RGBA 才回退 CPU。
- 同步修 emote 运行/动画逻辑：timeline 结束帧 final sample 后写回 base、`play()` 复位
  控制轨/变量/眨眼、`stop()` 停止门、仅 variableList 非空才冻结 body tick、末尾多空帧
  帧选择、物理输出 control-only + 同帧二次求值、参数值不再按 discretization 截断、
  emote `setVariable` 走 base tween/selector 递归，以及 EmotePlayer 暴露
  `playing`/`allplaying`/`tickCount`。详情与剩余项见
  `.agents/notes/proposed/game-compat/2026-12-11-motionplayer-emote-animation-repro.md`。
