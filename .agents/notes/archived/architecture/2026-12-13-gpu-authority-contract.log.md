# GPU 权威契约：过程记录（命令、测量与证据链）

Status: 过程记录；契约正文与决定见 [GPU 权威模型落地契约](2026-12-13-gpu-authority-contract.md)

本页保留逐阶段命令、改前/改后测量与交付门限的原始记录。契约正文只留现状、决定与入口；
数字的最终口径见[纹理呈现 · `[gpu-stats]` 计数口径](../../../../docs/subsystems/render-presentation.md#gpu-stats-的计数口径)。

## 0. 构建身份与改前基线（t2，2026-12-13）

- 引擎：`out/macos/release/bin/krkr2/krkr2.app/Contents/MacOS/krkr2`，sha256 `6bc8d082…`（Release）；
  代码 `HEAD c697b72` + 7 个未提交改动（本轮开始前的树）。
- 场景：`out/game-smoke/nekopara-vol0/games/NEKOPARA-Vol.0`（`smoke-manifest.json` 校验通过），
  `steps=nekopara-vol0`（10 动作，seed 0），`--purge-savedata`。hash-set：software/hardware=`hash_mac`，
  hardware-copy1=`hash_gpu`（`hash_gpu` 字段在 steps.json 里没有 → 只记录）。
- 探针：`python3 tools/trace/gpu_authority_probe.py --engine <krkr2> --game nekopara-vol0
  --game-root <副本> --config software|hardware|hardware-copy1 --output-dir out/team/gpu-authority/baseline/<config>`；
  三档都设 `KRKR2_GPU_STATS=1`，hardware 显式 `KRKR2_GPU_COPY=0`。产物 `baseline/run1|run2/`。
- 改前计数（run1=run2 逐项相同，只有计时量不同）：

| 配置 | uploads | uploadMB | readbacks | readbackKB | snapshots | durationS |
|---|---|---|---|---|---|---|
| software | — | — | — | — | — | 17.5 量级（无 GPU 汇总行） |
| hardware | 18576 | 11406 | 32663 | 11748000 | 9971 | 32.714 / 32.609 |
| hardware-copy1 | 225699 | 30447 | 159102 | 22904780 | 228805 | 106–115 |

## 1. 各阶段验收命令与指标（提案口径，已按实现修订）

### S1 传输收敛（默认档：`GPU_COPY=0`，`hardware`）

```sh
ctest --test-dir out/macos/release -R "sdlgpu" --output-on-failure --no-tests=error   # 6 个单进程聚合
KRKR2_GPU_STATS=1 python3 tools/game-smoke/core/run_steps.py nekopara-vol0 --engine <krkr2> \
  --game-root out/game-smoke/nekopara-vol0/games/NEKOPARA-Vol.0 \
  --output-dir out/game-steps/gpu-authority-s1 --engine-arg=--renderer=hardware \
  --hash-set hash_mac --purge-savedata
python3 tools/trace/window_parity.py --engine <krkr2> \
  --game tools/game-smoke/repros/fixtures/blend-matrix \
  --output-dir out/window-parity/gpu-authority-s1 --frames 30 --repeat 2
```

指标：`uploads`/`readbacks` 不再随绘制笔数线性增长，`snapshots` 与 dst-reading 笔数同阶，
`snapshotAllocs` 只随尺寸种类增长；整层次数用 `uploads − rectUploads`、`readbacks − rectReadbacks`。
**哈希口径**：软件合成档（`hardware` + `GPU_COPY=0`）用 `hash_mac`（Windows 用 `hash`），
与 software 后端的黄金值一致；GPU 合成档（`GPU_COPY=1` 或 `GPU_AUTHORITY=1`）的 `steps.json`
没有 `hash_gpu` 字段（`tslm` 是 `null`、`nekopara-vol0` 连字段都没有），只能**只记录不断言**，
需要断言时先给 `steps.json` 补 `hash_gpu`；跨后端像素用 `pixel_diff.py --threshold 1`。

### S2 权威翻转（`GPU_AUTHORITY=1` 显式开启）

```sh
ctest --test-dir out/macos/release --output-on-failure --no-tests=error   # 全量
KRKR2_GPU_COPY=1 KRKR2_GPU_AUTHORITY=1 KRKR2_GPU_STATS=1 \
  python3 tools/game-smoke/core/run_steps.py nekopara-vol0 --engine <krkr2> \
  --game-root out/game-smoke/nekopara-vol0/games/NEKOPARA-Vol.0 \
  --output-dir out/game-steps/gpu-authority-s2 --engine-arg=--renderer=hardware \
  --hash-set hash_gpu --purge-savedata   # 无该字段 → 检查点只记录
python3 tools/trace/window_parity.py --engine <krkr2> --env KRKR2_GPU_AUTHORITY=1 \
  --game tools/game-smoke/repros/fixtures/blend-matrix \
  --output-dir out/window-parity/gpu-authority-s2 --frames 30 --repeat 2
```

指标：稳态 `uploads` 增量为 0、`readbacks` 次数等于显式物化次数、`snapshots` 只随 dst-reading
笔数增长；`[gpu-fallback] summary` 的 `total` 不因翻转上升。

### S3 warp 混合族与批量化

```sh
ctest --test-dir out/macos/release -R "sdlgpu" --output-on-failure
KRKR2_GPU_WARP_ALPHA=1 KRKR2_GPU_STATS=1 python3 tools/trace/window_parity.py --engine <krkr2> \
  --game tools/game-smoke/repros/fixtures/stretch-matrix \
  --output-dir out/window-parity/gpu-authority-s3 --frames 30 --repeat 2
```

指标：`warpAlpha` 归零或独立归类；`snapshots` 不升的前提下提交次数下降；`uploads`/`readbacks`
保持在默认档水平。批量化还需要"每帧提交次数"计数（今天只有 `WarpDrawCount`/
`WeightedResampleDrawCount`），未实现。

### S4 默认值（翻两个开关）

```sh
ctest --test-dir out/macos/release --output-on-failure --no-tests=error
python3 tools/trace/window_perf.py ...   # 窗口配对量测，判据见转正判定
KRKR2_GPU_STATS=1 <同一条 run_steps，不设 GPU_COPY/AUTHORITY>
```

指标：默认配置的 `uploads`/`readbacks`/`snapshots` 与显式翻转档同序同量级；窗口配对
400→600 斜率不劣于软件。**未执行**：翻转档传输量仍远高于默认档，见 §5。

## 2. 矩形同步的实现与改前/改后（t3，2026-12-13）

实现：`HybridTexture` 用 `cpuNewer`/`gpuNewer` 两组半开矩形（`RectRegion`，超集安全）；
`EnsureGpu` 逐块上传，`EnsureCpuRect`/`SyncToSoftware` 逐块回读（新增 `Texture::DownloadRect`）；
GPU 绘制按实际矩形标脏（`MarkGpuDrawRect`/`MarkGpuDrawRegion`）；软件回退三个出口用
`SoftwareFallbackScope`（`BeginCpuWrite`/`EndCpuWrite`）只物化/只标落笔矩形。新增
`tests/unit-tests/core/environ/sdlgpu/dirty_region_test.cpp`（6 cases / 89 assertions）。

改前（`baseline/run1/hardware`）→ 改后（`after-t3`，默认档）：

| 口径 | 改前 | 改后 |
|---|---|---|
| `uploadBytes` | 11406MB | 903MB（−92.1%） |
| `readbackKB` | 11748000 | 549917（−95.3%） |
| 1m-4m 档上传 / 回读（尺寸直方图） | 3221 / 3227 | 342 / 13 |
| 单次平均体积（上传 / 回读） | 629KB / 360KB | 49.8KB / 11.7KB |
| 原始调用次数（uploads / readbacks） | 18576 / 32663 | 18576 / 46988（矩形拆分后回读次数上升） |
| `durationS` | 32.7 | 34.0 |

门限：完整 ctest 472/472 passed（当时总数；7 个既有 skip）；steps 10/10；三次截帧与 10 个 step
帧哈希与基线逐字节相同。

## 3. 物化旁路归因与翻转重估（t8）

- **归因纠正**：默认档 46988 次下载全部来自括号内 `EnsureCpuRect`（`EnsureCpu` 真实下载
  roundTrips=0）；按方法 `AlphaBlend=29203`、`FillARGB=14744`、`Copy=3036`、`ConstAlphaBlend_SD=5`。
  `Independ()` 只重建 14769 次（no-op 634886），136394 次写时复制来自 `SetSize(keepimage=true)`
  （`setSize=137702`），不是每笔 `Independ()`。
- **收敛**：FillARGB 曾并入纯覆写（默认档回读 46988→32244、`readbackKB`→470187），
  **该改动已被 t12 撤回**（见 §4，470187 作废）；`KRKR2_GPU_RESIZE_COPY`（默认关）把 `SetSize`
  的写时复制改到 GPU：翻转档整层上传 136701→311、`uploads` 225699→89316、`readbackKB`
  3395350→2223611（文件名 `copy1-final`）。
- **翻转重估**：默认档整层上传 627 全是"没有 GPU 副本的首传"（`wholeNoGpu=627`、
  `wholeWithGpu=0`），不再由写时复制造成；翻转档即使收敛仍 17880MB / 89316，故默认值不翻。

## 4. FillARGB 纯覆写的撤回（t12）

把 `FillARGB` 当"不读目标的纯覆写"、跳过目标物化后，无头截帧 `shot-9-opening-late` 与 software
稳定差 57 px（`max_delta=181`，bbox x355-1034 y270-284）：`tTVPBaseBitmap::Fill` 先经
`Independ()` 整幅拷贝 CPU 镜像，跳过物化会把陈旧像素复制成新纹理的权威内容。改动已撤回，
回归钉子为 `tests/unit-tests/core/environ/sdlgpu/fill_materialize_test.cpp`，默认档数字回到
`readbacks=46988`、`readbackKB=549917`、整层回读 14756。

## 5. 最终字节四档计数（t14 / t19，最新结论）

探针六开关显式赋值：`KRKR2_GPU_STATS=1` + `GPU_COPY`/`GPU_AUTHORITY`/`GPU_RESIZE_COPY`/
`GPU_WARP_ALPHA`/`GPU_DROP_CPU`。产物 `out/team/gpu-authority/t19-verify/after/<config>/`。

| 配置（COPY/AUTH/RESIZE/WARP/DROP） | uploads | 整层上传 | uploadMB | readbacks | 整层回读 | readbackKB | snapshots | durationS |
|---|---|---|---|---|---|---|---|---|
| software（—/0/0/0/0） | — | — | — | — | — | — | — | 17.455 |
| hardware（0/0/0/0/0） | 18576 | **627** | **901** | 46988 | **14756** | **549917** | 9971 | 34.633 / 34.423（t14：37.481 / 36.587） |
| hardware-copy1（1/1/0/0/0） | 225699 | 136701 | 30447 | 69497 | 201 | 3395350 | 228805 | 106.658 |
| hardware-copy1-resize（1/1/1/0/0） | 89316 | 311 | 17880 | 1563 | 180 | 2223611 | 228805 | 92.234 |

整层值 = `uploads − rectUploads` / `readbacks − rectReadbacks`（默认档 `rectUploads=17949`、
`rectReadbacks=32232`；t19 直接解析引擎新字段，t14 为后处理，两条路径同值）。
`localUploads=33`、回退 89154（`notHybrid`）与 89174（+`geometry=20`）、接管 5 与 9。
计时量随机器负载波动（同一二进制两轮差可达 8%），**只有计数与字节可当确定性指标**。

**相对改前的字节改善（默认档）**：`uploadBytes` 11406→901MB（−92.1%）、`readbackKB`
11748000→549917（−95.3%）、整层上传 18576→627（−96.6%）。
**耗时不是改善**：改前 32.71s；本轮多次实测 34.42/34.63（t19）与 36.59/37.48（t14），
即比改前慢约 5%–15%（t19 +5–6%、t14 +12–15%），波动来自机器负载；归因是矩形拆分后 46988 次回读
各付一次 transfer buffer + fence 等待。不能只报单个百分比。

## 6. `KRKR2_GPU_DROP_CPU` 独立实测（t20 / t21）

默认档（`--renderer=hardware`、`GPU_COPY=0`）+ `KRKR2_GPU_DROP_CPU=1`：
`uploads` 18576→**20484**、`readbacks` 46988→**50835**、`readbackKB` 549917→**1332621**
（550MB→1.27GB），steps 10/10；整层上传仍 627、整层回读 14778。
叠加 `KRKR2_GPU_COPY=1`：`uploads` 225699（不开 DROP 时同为 225699）、`readbackKB`
**4611669**（3.4GB→4.6GB）。产物 `out/team/gpu-authority/t20-dropcpu-run/`、
`t21-default-drop/`、`t21-copy1-drop*/`。
注意：`gpu_authority_probe.py --config hardware` 会自建 env，**无法**用外部环境变量覆盖这些开关，
所以上面两组是 `run_steps + KRKR2_GPU_STATS` 直测（探针缺陷见契约 note 的下一轮范围）。

## 7. 交付门限实跑（t19，绑定最终字节）

- 二进制 sha256 `5c6c6641d44ef59c24d2913ced603e363f937009f33ece3dc60df943812d60b7`（44934376 字节）；
  平台 macOS 26.5.1 / SDL3 3.4.8 / Mac15,12（Apple M3）；`HEAD c697b72`，`git diff HEAD` sha
  `6c6b6abe…` 开始/结束一致，`ctest -N`=481。
- `ctest --test-dir out/macos/release -E "unknown transition names still fall back to crossfade"
  --output-on-failure --no-tests=error` → **480/480 passed、0 failed**；被排除用例单跑 **1/1**
  （NSAlert 被 watcher 关闭）。SKIP 7 条与改前同名同数（2 条模板、2 条 warp 快照/BoxBlur、
  2 条 Copy9Patch 在本机抛 `bad_alloc`、1 条 `gpu-copy-not-in-effect`）。
- steps 双后端各 **10/10**，`hash_mac` checkpoint `ebeef6aa…` 断言命中；三次截帧两跑 sha256 全同，
  `pixel_diff --threshold 0` 三张 `max_delta=0 / over=0`。
- `window_parity`：reference 三场景（blend-matrix、stretch-matrix、nekopara-vol0）全
  `max_delta=0` / 超阈 0 **PASS**；window 组 blend-matrix 85 / 348/1779200（0.020%）、
  nekopara 186 / 6248/3558400（0.176%）超 `<=32` 门限——与 t5/t14/t17 各轮逐项相同，是改前
  既有的呈现滤波差异（非整数缩放 linear vs nearest），不是本轮回归；stretch-matrix window 组 0/0 PASS。
- 四档探针计数与 t14 逐项相同（见 §5），只有计时量变化。

## 8. 三条既有事实（不是本轮回归）

1. `window_parity` 的 window 组 `max_delta<=32` 门限在本机既有失败（blend-matrix 85、nekopara 186），
   与改前各轮逐项相同；reference 组三场景 0/0 PASS。
2. `trans_provider_registry_tests` 的 NSAlert 会让无人值守 full ctest 挂起；交付门限用 `-E` 排除该用例，
   再单独跑 1/1（需关掉弹窗），两条都记录退出码。
3. 默认档仍有 14756 次整层回读（`FillARGB` 回退 + `Independ()` 整幅拷贝），S4 翻身前必须解决。

## 9. 文档修订记录（t17 / t20 / t21）

- t17：docs 重写默认值段落与开关表（`KRKR2_GPU_AUTHORITY` 改为完成路径归属，新增
  `KRKR2_GPU_DROP_CPU`/`KRKR2_GPU_RESIZE_COPY`/`KRKR2_GPU_WARP_ALPHA`），把"不做局部同步"改成
  按矩形同步 + 三种整层兜底，新增"括号契约与已知遗留"；契约 note 的 I1/I2/I6/S2 与实现对齐、
  行号引用清零；探针解析补 `rect*` 字段。
- t20：docs 的整层回读改为 14756 = 46988 − 32232（14744 由 FillARGB 引起、其余 12），补
  DROP_CPU 独立实测；python 用例补 rect* 与缺失字段两条。
- t21：复核通过；残留一条 `SdlGpuRenderManager.cpp` 的 DROP_CPU 注释仍是翻转档数字（见下一轮）。
