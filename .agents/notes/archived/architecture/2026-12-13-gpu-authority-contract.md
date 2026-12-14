# GPU 权威模型落地契约：阻断点、阶段顺序与验收门限

Status: archived（S1–S3 已交付；S4 由 GPU-only 删除批完成；保留历史契约与测量）

> **已落地（2026-12-15，t22 复验）**：GPU 是唯一渲染后端、软件渲染管理器已删除，见
> [GPU 唯一渲染后端：决定与落地结果](../../implemented/architecture/2026-12-14-gpu-only-renderer-decision.md)。本页的 S4「翻默认值」与非目标
> 「software 后端与注册也不动」已被取代（改为删除选项与后端）；S1–S3 的落地事实、计数口径与
> 括号契约仍有效，历史数字保留。

本页是「SDL_GPU hardware 后端改为 GPU 权威」的契约与进度：哪四处代码把权威钉在 CPU、按什么顺序
翻、每阶段门限、本轮做到哪、还剩什么。稳定实现、开关默认值、`[gpu-stats]` 计数口径与括号契约见
[纹理呈现](../../../../docs/subsystems/render-presentation.md)；逐阶段命令、测量史与证据链见
[过程记录](2026-12-13-gpu-authority-contract.log.md)；缺口清单见
[完全 GPU 后端计划（archived）](../../archived/architecture/2026-12-11-full-gpu-backend-plan.md)，语义拆分见
[IsSoftware() 转发的影响面](../../proposed/architecture/2026-12-09-issoftware-forwarding.md)，转正数据见
[GPU 合成转正判定（archived）](../../archived/architecture/2026-12-09-gpu-composite-flip-decision.md)。

基线：`HEAD c697b72` + dirty 工作树；最终字节 `krkr2` sha256 `5c6c6641…`（Release、full scope、
macOS 26.5.1、SDL3 3.4.8、Mac15,12）、`git diff HEAD` `6c6b6abe…`——本页引用本轮数字时都以此身份为准。
本页按函数名/符号定位，不引用行号。

## 不变量（每个阶段都不许破）

1. **单一权威 + 两条矩形记账**：`HybridTexture` 用 `cpuNewer`/`gpuNewer` 两组半开矩形记账，
   `RectRegion` 超集安全（超限并包围盒，只多搬不漏搬）；两组互斥——写 CPU 前先把这块从
   `gpuNewer` 摘掉（`MarkCpuModifiedRect`）。CPU 镜像是否存在由 `cpuMissing` + `DropCpuPixels`/
   `AllocCpuPixels` 表达，GPU 权威期允许缺失。
2. **按矩形物化，整层仅兜底**：需要 CPU 像素时按矩形下载（`EnsureCpuRect` → `SyncRect`），写回只标
   落笔矩形；整层只在三种情况发生：①无 GPU 副本的首传；②括号外 `GetScanLineForWrite`（插件直写
   扫描线）；③矩形失效（越界、回读失败、括号内写到声明矩形外 → `writeOutOfRect`）。
   **"不读目标"的算子也不能免掉物化**：`FillARGB` 的软件路径先经 `Independ()` 整幅拷贝 CPU 镜像，
   跳过物化会把陈旧像素复制成新纹理的权威内容（t12 的 57 px 回归即此，钉子见
   `tests/unit-tests/core/environ/sdlgpu/fill_materialize_test.cpp`）。
3. **不支持的操作先物化再回退**：先物化、交软件在同一副本执行、再按矩形上传；回退必须可见
   （`[gpu] 回退 <方法>：<原因>` + `[gpu-fallback] summary`）。
4. **呈现不落回 CPU**：同设备上的根图层由 `SdlGpuFrame` 直接呈现（`SdlHost::UpdateDrawBuffer`
   先 `EnsureGpu()` flush 脏矩形再取帧）；非 GPU 帧才走 `UploadSoftwareFrame`。
5. **脚本可见像素不变**：`getPixel`/`mainImageBuffer*`/`copy9Patch`/`saveLayerImage` 是硬门
   （`pixel-authority-runtime`），不为省传输改值。
6. **计数可证（整层/矩形分别可证）**：`NoteUpload`/`NoteReadback` 无条件累加，并分别记
   `rectUploads`/`rectReadbacks`，于是**整层上传次数 = `uploads` − `rectUploads`**、
   **整层回读次数 = `readbacks` − `rectReadbacks`**；打印受 `KRKR2_GPU_STATS` 控制。门限只比
   同一构建内的配对差值，不看原始调用次数（`GetScanLineForRead` 每帧上千次，与传输不是一回事）。

## 现状：四处把权威钉在 CPU 的代码

| # | 位置（函数/符号） | 原状 | 为什么曾阻断 GPU 权威 | 本轮处置 |
|---|---|---|---|---|
| A | `LayerIntf::TVPUsesGpuOwnedCompletion()`（派生点：`PiledCopy` 源偏移、`InternalComplete`、`CompleteForWindow`、`Complete` 的 drawable 选择） | 恒 `false` | 完成路径永远走 CPU drawable；`Draw_GPU`/`tCompleteDrawable_GPU` 是 OGL 时代近似（`DrawCompleted` 仍 `BltImage` → `OperateRect`），不逐位等价 | **已改为后源自报**（问 `IsGpuComposited()`），遍历保持区域精确；不启用 `Draw_GPU` |
| B | `SoftwarePassthrough::IsSoftware()` / `IsGpuComposited()` | 前者转发软件管理器（真），后者自报 `true` | 三个问题只有两个答案，没有"权威在 GPU"的查询 | 判据取自 `IsGpuComposited()`，不新造查询；`IsSoftware()` 的值**不翻**（G7 定论） |
| C | `SdlHost::UpdateDrawBuffer` 的 `UploadSoftwareFrame` 分支 | 拿不到 `SdlGpuFrame` 时整幅上传 CPU 帧 | 每帧一次整幅上传，且不计入 `[gpu-stats]` | 正常路径命中 `SdlGpuFrame`；上传只留作软件后端/跨设备/无 GPU 的兜底 |
| D | `HybridTexture::EnsureGpu` / `EnsureCpu` / `EnsureCpuRect` | 整层上传 / 整层回读 | 触发面是每帧每笔，`GpuValid=false` 时先整层回读再整层上传 | **已按矩形同步**（t3），整层只剩不变量 2 的三种兜底 |

## 阶段顺序与完成度

| 阶段 | 范围 | 状态（2026-12-14） |
|---|---|---|
| S1 传输收敛 | 缩触发面、补可观测计数 | **基本完成**：矩形同步 + `rect*` 计数；字节改善成立、耗时如实记为回归；呈现侧上传次数与 `EnsureCpu` 触发者类别仍无计数（记入下一轮） |
| S2 权威翻转 | 判据 + 完成路径 + 呈现 + 物化点 | **部分**：判据与呈现已改、`KRKR2_GPU_DROP_CPU` 与归属解耦；`KRKR2_GPU_AUTHORITY` 默认不翻 |
| S3 warp/批量化 | 非预乘 warp 混合族、同帧合并提交 | **部分**：非预乘 `AlphaBlend` warp 两趟路径已实现（`KRKR2_GPU_WARP_ALPHA=1` 才开）；批量化未做 |
| S4 默认值 | 翻 `KRKR2_GPU_COPY`/`KRKR2_GPU_AUTHORITY` | **已被取代**：GPU-only 决定不翻默认值，改为删除这两个开关的 CPU 权威语义与软件后端；原结论（翻转档传输量 19.8× 默认档）保留为历史 |

完成条件：S1–S3 逐项有配对证据；S4 由 GPU-only 删除批完成（删除而非翻转）；docs 的默认值与
回退类别同步；未验证平台如实列出。本页保留在 `proposed/`：S2/S3 只完成一部分，剩余项见下文
「本轮结果」与「下一轮范围」。

## 本轮结果（2026-12-14，macOS arm64 Release）

六开关显式赋值的四档探针（`nekopara-vol0`、`hash_mac`、10 步；产物见过程记录 §5）：

| 配置（COPY/AUTH/RESIZE/WARP/DROP） | uploads | 整层上传 | uploadMB | readbacks | 整层回读 | readbackKB | snapshots |
|---|---|---|---|---|---|---|---|
| hardware（0/0/0/0/0，默认档） | 18576 | **627** | **901** | 46988 | **14756** | **549917** | 9971 |
| hardware-copy1（1/1/0/0/0） | 225699 | 136701 | 30447 | 69497 | 201 | 3395350 | 228805 |
| hardware-copy1-resize（1/1/1/0/0） | 89316 | 311 | 17880 | 1563 | 180 | 2223611 | 228805 |

改前基线（同一场景、`hardware`）：`uploads=18576`、`uploadBytes=11406MB`、`readbacks=32663`、
`readbackKB=11748000`、`durationS=32.714/32.609`。**字节改善**：`uploadBytes` −92.1%、
`readbackKB` −95.3%、整层上传 18576→627（−96.6%）。**耗时不是改善**：改前 32.71s，本轮多次实测
34.42/34.63（t19）与 36.59/37.48（t14），**比改前慢约 5%–15%**（t19 +5–6%、t14 +12–15%），波动
来自机器负载；归因为矩形拆分后 46988 次回读各付一次 transfer buffer + fence 等待。**不得写成
性能改善，也不得只报单个百分比。**

三条既有事实（window 组 `max_delta<=32` 本机既有失败、NSAlert 让无人值守 full ctest 挂起、
默认档 14756 次整层回读）与门限实跑见
[纹理呈现 · 历史测量](../../../../docs/subsystems/render-presentation.md#历史测量2026-12-1314-传输收敛)。

## 下一轮范围（独立立项）

1. **传输批量化**：现状 46988 次回读各一次 transfer buffer + fence 等待（耗时 34.4–37.5 vs 改前
   32.7）。判据：一次 buffer 装多个矩形、每帧一次等待；`durationS` 回到 32.71 以下且四项计数不升。
2. **FillARGB 上 GPU**：现状 14744 次回退造成 14756 次整层回读中的绝大多数。判据：`TryGpuFill`
   接管 FillARGB（需放行或单列开关）后整层回读趋近 12，`[gpu-fallback]` 对应计数下降，像素门限不变。
3. **Independ/CreateTexture2D 整幅拷贝收敛**：现状 136394 次写时复制来自 `SetSize(keepimage=true)`；
   `KRKR2_GPU_RESIZE_COPY=1` 已把翻转档整层上传 136701→311，但会撞 `RecycleProcess` 队列缺陷。
   判据：默认档 627 首传之外无整层上传；翻转档开该开关后整层上传 ≤311 且无崩溃/泄漏。
4. **（已被取代）翻转默认值重估**：原门槛是翻转档传输量与默认档同量级、窗口配对不劣于软件。
   GPU-only 决定不再翻转默认值，改为删除 `KRKR2_GPU_COPY`/`KRKR2_GPU_AUTHORITY` 与软件后端；
   本条只保留为历史。
5. **可观测性/探针缺陷**：`gpu_authority_probe.py --config hardware` 自建 env，无法用外部环境变量
   覆盖 DROP_CPU 等开关；呈现侧 `UploadSoftwareFrame` 与 `EnsureCpu` 触发者类别仍没有计数（只有
   `[gpu] 回退 present` 日志）。判据：加 `--env`/`--switch` 透传或新增档、能复现 t20 的 DROP_CPU 数字；
   呈现上传与物化触发来源各有一条计数或一次性日志。
6. **`SdlGpuRenderManager.cpp:424-427` 的 DROP_CPU 注释**仍是翻转档数字（18576→225699、
   550MB→4.6GB），与 docs 口径不一致。判据：改成"仅 DROP_CPU：18576→20484、550MB→1.27GB；
   叠加 `GPU_COPY=1`：3.4GB→4.6GB、`uploads` 225699 不变"。（生产文件不在本轮 inScope。）

## 每阶段共用的像素门限

- `pixel-authority-runtime`：exit 0；`getPixel`/`mainImageBuffer*`/`copy9Patch` 三轮数值相同、
  落盘 BMP 逐字节相同。
- `universal-transition-runtime`：exit 0；frame 与 window 两组像素判据通过（有 GPU 时三条
  `[gpu] 接管` 行齐全）。
- `window_parity`：reference 组 `max_delta<=1` 且超阈 0；window 组 `max_delta<=32` 且超阈占比
  ≤0.1%；`--repeat` 同后端 `max_delta=0`。
- `ctest`：S2/S4 跑全量 exit 0，S1/S3 用 `-R sdlgpu` 的 6 个单进程聚合；skip 必须带原因并在
  `[skip-summary]` 计数。
- steps 哈希：软件合成档用 `--hash-set hash_mac`（Windows 用 `hash`）；GPU 合成档的 `steps.json`
  没有 `hash_gpu` 字段（tslm 为 `null`、nekopara-vol0 无该键），只能**只记录不断言**，需要断言时
  先补字段；跨后端像素用 `pixel_diff.py --threshold 1`。

## 非目标

- **不改 TJS 可见行为**：脚本能看到的像素与返回值是硬门，省传输不许改 `getPixel`/9-patch 语义。
- **不改 Ciallang**：TJS2/Ciallang 替换与渲染权威分开验收（AGENTS.md 的平台替换与 Ciallang 分列）。
- **不恢复 OGL 依赖**：`Draw_GPU`/`tCompleteDrawable_GPU` 只作语义参考，不引入 GL 上下文或 `gl*`。
- **不放弃无头整幅回读**：无头帧哈希/截图要的 `HybridTexture::GetSoftwarePresentationFrame` 必须
  整幅物化；无头不是性能口径（已定决策 3）。~~`software` 后端与注册也不动~~ → 该条已被 GPU-only
  决定取代：软件后端已删除（2026-12-15）。

## 回退条件（停而不是降级）

- 任一阶段，`pixel-authority-runtime`、`universal-transition-runtime`、`window_parity` **任一不过
  即停在该阶段**：开关默认值不变，已通过阶段的代码保留，不回退已落地的算子与用例。
- 不许用调阈值、加像素容差、把 skip 当通过来"修"门限；例外先写进 C1 例外清单并单独评审。
- 静默性失败同样停机：没有 `[gpu] 回退` 行/没有计数的回退、或平台缺证据，该阶段不算过。
- 性能门限：删除批之前沿用"窗口配对不劣于软件"；删除完成后软件基线不存在，性能以同机历史
  基线（本轮默认档 median 28.815 s / min 28.765 s）为参照，见 GPU-only 决定。

## 风险与未验证

- 整层物化是刻意设计（不变量 2），只能降频；局部同步的前提是括号契约的三条（单一派发入口、
  只报声明矩形且纯覆写不外扩、方法不越界写），任一条被破坏都会退回整层语义并放大搬运。
- 非预乘 warp 的 `KRKR2_GPU_WARP_ALPHA` 只有单测逐字节证据，场景级没有造出来（motion-sla 全量跑
  不到该分支）；Metal 上 warp 快照/BoxBlur 仍 SKIP。
- 未验证平台：Windows 本轮没有重跑（数字沿用 2026-12-13 记录）、Linux 只有设备级软件 Vulkan、
  Android 不在范围。

## 入口

- 稳定实现与计数口径：[纹理呈现](../../../../docs/subsystems/render-presentation.md)
- 逐阶段命令、测量史与证据链：[过程记录](2026-12-13-gpu-authority-contract.log.md)
- 缺口清单：[完全 GPU 后端计划（archived）](../../archived/architecture/2026-12-11-full-gpu-backend-plan.md)
