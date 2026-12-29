# tools/trace

Role: 观测引擎可观察状态——无头协议探针、确定性检查、双引擎对拍与执行轨迹比较。
Lifecycle: 长期；观测格式与引擎追踪开关绑定。
Platform: 桌面三平台；无头部分不需要显示服务与音频设备，窗口对拍需要能建窗口的桌面会话。
Needs: Python 3.11+、`krkr2`（`headless_diff.py` 等双引擎对拍需要两个引擎构建各一个）。

## 内容

| 脚本 | 作用 |
|---|---|
| [motion_ab.py](motion_ab.py) | MotionPlayer 普通窗口日志统计、最终层跳过的双进程对照与计时 |
| `headless_probe.py` | 协议与状态：图层树、命中、点击、截图、稳定等待、正常退出 |
| `headless_determinism.py` | 同种子逐帧一致、定时器计数、不同种子必须改变画面 |
| `headless_mcp_probe.py` | MCP 服务端到端（工具清单、启动、步进、截图、退出） |
| `headless_diff.py` | 双引擎逐帧哈希对拍，首处分叉给出双方哈希与图层几何 |
| `diff_exec_trace.py` | 执行轨迹对拍（`C/R/N/B`），归一化函数名后按事件序比较；只读日志，不启动引擎 |
| `headless_compare.py` | 双脚本后端（TJS2/Ciallang）在剧情检查点比截图像素 + 图层树 + TJS 探针；全量比完 |
| `window_parity.py` | 有头窗口对拍：一条命令用截帧钩子跑同一 GPU 后端的两次运行（left/right），比较参考帧与窗口帧两组数据；不再有 `--renderer-left/right` |
| `scene_matrix.py` | 混合方法覆盖矩阵：渲染/校验 `scene_matrix.json`，核对派发表、夹具与 62 名算子登记表 |
| `headless_checkpoint.py` | 用游戏自身 `saveBookMark`/`loadBookMark` 存档与读档 |
| `headless_playthrough.py` | `play` 自动推进到底并录制，`replay` 复跑录制逐步对拍 |
| `text_parity.py` | 对话密集场景下只比文字区域的 C1 判据（max_delta≤1 且超阈 0）；证据分级：有 `[gpu] 接管`/`[text] fast-path` 才是 gpu 级，只有 `[text] route=` 记录时降级为 route 级并如实标注，`--require-takeover` 恢复硬门。t23/F9：GPU 唯一后端下两次运行标签为 `gpu-a`/`gpu-b`（同一 GPU 后端，比两次独立运行的自洽/确定性，不是跨后端对照） |
| `window_perf.py` | 窗口帧耗时/CPU 对照：t23/F9 起只有单一 `gpu` 档（删除了 `software`/`hardware_gpu_copy_*` 假标签与 `KRKR2_GPU_COPY` 钉值；`--frames`/`--repeat` 控制采样） |
| `gpu_authority_probe.py` | 传输/回退计数探针：按 `--config`（hardware / hardware-copy1 / hardware-copy1-resize）跑一次 `steps`，解析 `[gpu-stats] summary` 与 `[gpu-fallback] summary`，落 JSON；`--merge` 把多份 JSON 汇成基线表 |
| `render_metrics.py` | 解析 `KRKR2_RENDER_METRICS=1` 的 `[render-metrics-run]`/`[render-metrics]` JSONL，按帧号排除 warmup，输出 mean/min/max/p50/p95 基线 JSON，并比较两份基线的共同指标 |

### 逐帧渲染观测（KRKR2_RENDER_METRICS）

设置 `KRKR2_RENDER_METRICS=1` 后，无头与 SDL3 宿主会在 stderr 写一行运行头
`[render-metrics-run]`（schema、宿主、BuildInfo：commit/dirty/版本/平台/编译器）与逐帧
`[render-metrics]` JSONL（`schema=render-metrics/1`）。帧内新增：
`ops`（九个算子族的 `calls`/`cpu_us`，在 `OperateRect`/`OperateTriangles`/`OperatePerspective`
入口计数与计时）、`timing`（`snapshot_us`/`pipeline_builds`/`pipeline_build_us`/`upload_us`/
`readback_us`）、`present`（`attempts`/`presented`/`dropped`/`acquire_us`/`interval_avg_us`/
`interval_max_us`；无头全为 0）、`memory`（纹理/CPU 镜像/字形图集/网格缓存与进程 RSS 的
当前与峰值字节；`raw_texture_*` 是 `texture_*` 中直接持有 SDL 纹理句柄的常驻暂存/权重纹理
子集）。`KRKR2_GPU_STATS=1` 时 `[gpu-stats] summary` 末尾另追加 `opCalls=`/`opUs=`/`uploadUs=`/
`readbackUs=`/`pipelineBuildUs=`/`textureKB=`/`texturePeakKB=`/`cpuMirrorKB=`/
`cpuMirrorPeakKB=`/`glyphAtlasKB=`/`glyphAtlasPeakKB=`/`rawTextureKB=`/`rawTexturePeakKB=`/
`rssKB=`/`rssPeakKB=`，既有字段与顺序不变。

```sh
python tools/trace/render_metrics.py summarize out/run.log --warmup 60 --out out/base.json
python tools/trace/render_metrics.py summarize out/run2.log --warmup 60 --out out/cand.json
python tools/trace/render_metrics.py compare out/base.json out/cand.json --markdown-out out/compare.md
```

warmup 按帧号（`frame <= warmup` 排除）过滤；缺失字段统计里不记 0。所有时间都是 CPU 墙钟，
不是 GPU 硬件执行时间；`submit`/`fence` 仍是 CPU 调用耗时。窗口宿主 `KRKR2_FRAME_STATS=1`
另写 `[frame-rates] fps=… ups=… update_ms=…`（FrameRates 每 0.5s 采样）。`memory.rss_*`
由宿主每帧采样（Windows `GetProcessMemoryInfo`，Linux/Android `/proc/self/statm`，macOS
`task_info`），与显存计数不在同一口径，不能相加当总占用。GPU 硬件时间需外部捕获，见
[游戏与交互测试](../../docs/guides/game-testing.md#外部-gpu-捕获)。

### MotionPlayer 普通窗口日志

以 `KRKR2_FRAME_STATS=1` 启动真实窗口，将单次进程的标准错误保存到 `out/window.log`。
`python tools/trace/motion_ab.py window-log out/window.log --last 300` 汇总最后 300 个有帧记录的样本，
可用 `--start`、`--end` 限定帧号（含首尾）。支持 UTF-8 和带 BOM 的 UTF-16。
时间以毫秒计，缺失项不补零。每批笔数按总笔数除以总批数计算。实际 UPS 另看窗口的帧率统计。
实验开关和计数说明见[逐帧统计](../../docs/guides/game-testing.md#motionplayer-逐帧统计)。

### MotionPlayer 最终层跳过对照

若出现大量 `skip_miss_no_final`，加 `--trace-inputs` 在增量诊断轮写出 `incremental/inputs.jsonl`。报告的 `inputs` 核对缺失次数，按阶段统计 Final 失效。仅当同帧同一 Player 的 binding 或 sync 紧邻 invalidate 且序号连续时，才区分值变化与仅模式变化。其余参数失效记为 `parameter_unattributed`。计数表示首次失效前的写入，后续参数仍可能变化。

对缺少 Final 的叶节点，`leaf_misses` 统计候选数，`leaf_fingerprint_matches` 比较当前完整指纹与上次保存值。另按 Player 和结果序号对齐保存、复查两次 fingerprint，`leaf_local_comparable` 统计可对齐次数，`leaf_local_matches` 统计排除祖先变量表与参数表后的匹配次数。仅在追踪时计算局部指纹。相同的局部状态仍可能对应不同的父级输入、预遍覆盖或资源重建，不作为跳过依据。

在 Final 遍第一阶段结束、节点主循环开始前，`after_sync` 再取一次指纹。报告以 `after_sync_comparable` 为分母，用 `after_sync_full_matches` 和 `after_sync_local_matches` 判断参数同步后是否恢复一致。这个位置已经执行相机更新、参数绑定等操作，不能据此跳过整个第一阶段。

先以仓库公开 PSB 运行，输出目录必须尚不存在。Windows 示例使用 Release 和 Vulkan。

```sh
python tools/trace/motion_ab.py --engine out/windows/release/bin/krkr2/krkr2.exe --output-dir out/motion-check
python tools/trace/motion_ab.py --engine out/windows/release/bin/krkr2/krkr2.exe --track window --pairs 5 --per-frame --output-dir out/motion-window
python tools/trace/motion_ab.py --reference-engine <BEFORE> --engine <AFTER> --costs --pairs 5 --output-dir out/motion-builds
```

- 默认新起三个独立进程，seed 0。Full 和重复对照均用 `KRKR2_MOTION_SKIP_EVAL=0`，Incremental 用 `1`。两侧都保留现有调度、物理预遍裁剪和几何缓存。每个进程单独写状态、日志和两张 BMP。公开夹具固定一个多层姿态，连续回调每帧推进并绘制，前 20 帧预热，统计第 21–80 帧。
- 加 `--reference-engine` 时用指定基线构建重复两次，再与 `--engine` 对照，两侧均用 `KRKR2_MOTION_SKIP_EVAL=1`，公开夹具统计第 21–200 帧。两个构建都须支持扩展状态。加 `--costs` 在诊断对照后为每侧各起一个进程，仅开启逐帧统计，报告 `mean_per_frame`。字段见[MotionPlayer 逐帧统计](../../docs/guides/game-testing.md#motionplayer-逐帧统计)。窗口合成、网格直绘、MotionCompute 提交、等待和读回等可选统计按各侧构建实际输出汇总，保留微秒的小数。同一次运行的统计段内字段集须保持一致。窗口控制步进时不等待日常帧节拍，分析实际 UPS 需另采普通窗口日志。
- `KRKR2_MOTION_VERIFY=1` 配合 `KRKR2_MOTION_CHILD_STATE` 写扩展 JSONL。根和子状态增加 bounds 和按节点顺序排列的 geometry，派发前另写 dispatch 记录（0 为 onAction，1 为 onSync），表示尝试派发。默认转储和原版对照格式保持不变。对照按记录顺序严格比较，仅允许 motion 字段的私有副本前缀不同。诊断 ID 分配顺序或内部脏位变化也会报差，需人工区分实现变化和脚本差异。
- 检查 `report.json` 的 `passed` 和 `skip_exercised`。输出一致且跳过为零只能证明回放一致。需要实际跳过时加 `--require-hits`。缺统计、统计段任一帧缺根状态、引擎提前退出、状态或截图不一致均失败。失败后按首差行号查看两份 JSONL，原始输出含本地路径，只放忽略目录。
- `--pairs N` 在对照通过后另起 N 对进程，逐对交换运行顺序，关闭本工具诊断。计时轮只核对预热末帧的尺寸和哈希，避免计时前额外读回，统计段结束后再核对 BMP。默认一次 RPC 推进统计段，报告整段墙钟毫秒。`--per-frame` 改为逐帧调用，另报每次运行的帧时中位数和 P95，含 RPC 与帧哈希开销。两种口径分开比较。
- 真实场景附加 `--profile <GAME> --game-root <GAME_ROOT>`，要求 [run_game.py](../../tests/smoke/core/run_game.py) 生成的带标记副本、匹配 manifest 的归档和 seed 0 的固定步进场景。每轮再隔离并排除 savedata。只回放预热段的 step 和 eval，忽略截图、文本和黄金观察，其他动作拒绝。窗口在 720 帧结束预热，推进到 900 帧。无头在 840 帧结束预热，推进到 1740 帧。首尾截图取引擎输出，无法验证实际显示器呈现。黄金检查仍由原运行器负责。

### `[gpu-stats]` 的计数口径（探针按这一份解析）

`uploads`/`readbacks` 是**全部**搬运次数（整层 + 脏矩形），`rectUploads`/`rectReadbacks`
是其中"只搬了子矩形"的那部分。因此：

- **整层上传次数 = `uploads` − `rectUploads`**
- **整层回读次数 = `readbacks` − `rectReadbacks`**

验收只比这两项与 `bytes`/`readbackKB`，不看原始调用次数（`GetScanLineForRead` 之类
每帧上千次，和传输次数不是一回事）。`rect*` 是 t3 起才有的字段：老引擎的 summary 行没有
它时，探针把四个字段记成 `null`、`rectFieldsReported=false`，并在 JSON 与 `--merge` 表的
"备注"列如实标注，**不当 0 用**。`[gpu-fallback] summary total=… compose=…` 中 `total` 是
拒绝类别计数之和、`compose` 是被拒绝的 CPU 合成请求数；GPU-only 下标准场景两者都为 0。
`wholeUploadOrigins`、`supplyUpload*`、`families` 等新字段的完整含义见
[纹理呈现](../../docs/subsystems/render-presentation.md#gpu-stats-的计数口径)。
同帧回读批与 `readbackBatches*` 计数已删除（t23/F4，t14 后无调用方）；供给上传批保留
（`supplyUploadBatches/Items/KB/MaxItems`，默认场景平均批量≈1）。

退出码统一：`0` 全部匹配/通过，`1` 有分歧或失败，`2` 用法错误、前置条件不满足或一侧到不了检查点。
启动引擎的脚本都要求 `smoke-manifest.json` 标记的独立副本，`--allow-original-game` 才放行。
`window_parity.py` 的两条门限是：参考帧 `max_delta<=1` 且超阈像素 0；窗口帧 `max_delta<=32`
且超阈占比 ≤0.1%（`--repeat` 另要求同后端重复运行 `max_delta=0`）。`--game` 指向 `fixtures/<name>`
时每轮先把场景复制到 `<output-dir>/scene-<label>` 再跑（真实游戏目录与 XP3 不复制，
`--copy-scene=always|never` 可覆盖），跑完断言仓库树没有新增未跟踪文件——夹具把运行时产物
写到项目目录（`System.exePath` 即项目目录），原地跑会把 `rule.bmp`、`interaction-events.txt`
之类丢进仓库树。
`scene_matrix.py --check` 返回 1 表示矩阵与 `RenderManager.cpp` 的派发表、`LayerIntf.cpp`
的 `BltImage` 映射、夹具的 `CELLS` 表或 `GpuOperatorRegistry.cpp` 的 62 名算子登记表不一致，
需要更新矩阵。

## 与其它目录的分工

- 协议客户端 `krkr2_headless/`、`steps.json` 执行器与观测格式定义都在
  [tests/smoke/core](../../tests/smoke/core/README.md)，本目录只放"探测与比较"，不复制实现。
- 跨后端对照的场景与删除条件见 [migration](../migration/README.md)；
  对拍用的事件字段（`C/R/N/B`）与本仓库 `TJS_TRACE_EXEC` 一致。
- ctest 只注册了 `headless_probe`/`headless_determinism`/`headless_mcp_probe` 三个
  （`CMakeLists.txt` 的 integration 组），且需要 `KRKR2_ENABLE_HEADLESS_SMOKE=ON`；
  其余脚本的纯逻辑由 `tests/python/smoke/test_trace_tools.py` 与
  `test_window_parity.py` 覆盖，不做引擎级集成。

```sh
python tools/trace/headless_probe.py --engine <krkr2> --output-dir out/headless
python tools/trace/headless_diff.py --left <a> --right <b> --game <副本>/tslm --frames 300
python tools/trace/window_parity.py --engine <krkr2> \
    --game tests/smoke/repros/fixtures/blend-matrix \
    --output-dir out/window-parity/blend-matrix --frames 30 --repeat 2
python tools/trace/scene_matrix.py --check
python tools/trace/text_parity.py --engine <krkr2> --game-root <副本>/tslm \
    --output-dir out/text-parity/tslm --gpu-stats
```

`text_parity.py` 与按整帧对拍的工具不是二选一：整帧对拍看"哪里都不一样"，
它只判文字区域的 C1 口径（max_delta≤1 且超阈 0），并把"没有 GPU 路径证据"这种假通过直接判成失败；
`--allow-no-takeover` 只用于采基线。

`gpu_authority_probe.py` 是"搬了多少"的口径，不是像素对拍：每档配置跑一次同一份
`steps`，主指标是 `uploads`/`uploadBytes`/`readbacks`/`snapshots`/`localUploads`，
覆盖面指标是 `[gpu-fallback] summary` 的分类计数与 `[gpu] 接管` 的算子名集合。

`--switch KRKR2_GPU_RESIZE_COPY=0` 等可重复指定，逐项覆盖档位（旧开关 `KRKR2_GPU_COPY`/
`KRKR2_GPU_AUTHORITY`/`KRKR2_GPU_DROP_CPU` 在引擎里读取即忽略，探针从环境里移除它们，
不再写入档位；`--switch` 也不再接受它们）。
所有档位显式钉 `KRKR2_GPU_RESIZE_COPY=1`（产品默认）；`KRKR2_GPU_WARP_ALPHA`/
`KRKR2_GPU_MOTION_STENCIL` 不写，保持引擎默认（未设置），仅在对照时显式覆盖。
`--strict` 要求步骤通过、两类汇总行都出现、`[gpu-fallback] total=0`、零回退同步与 `families`
各族计数为 0（`unknown` 桶允许无回退上下文的显式读回，如请求无头截图；该桶仍计入读回总量）。
判据通过不代表性能达标。对比时同时看 `compose`、`fenceWaits`、`cpuSyncRequests`、
`fallbackSyncRequests` 和 `presentUploads`。无头宿主按请求读取已冻结的 GPU 帧，窗口上传需另测。

`text_parity.py` 默认等候标题层出现后再步进 90 帧，可用 `--start-delay` 调整；`--lead` 默认 180 帧（点 start 后先推进的帧数，t30 记录）：tslm 的标题 crossfade 后对话文本要 ~150 帧才出现，60 帧时前 3 个采样区域还是空白、会被 `min_text_pixels` 判据直接判失败；需要别的时序仍可用 `--lead` 覆盖。
`--gpu-stats` 开启引擎统计。对白图片不提供字形接管证据，另用
`tests/smoke/repros/text_clip_alpha_repro.py --require-gpu` 核实。

档位（已知开关一律先 pop，**父 shell 的值一个都不继承**；旧 `KRKR2_GPU_COPY`/`AUTHORITY`/
`DROP_CPU` 已被引擎忽略并移除，`WARP_ALPHA`/`MOTION_STENCIL` 保持引擎默认不写入）：

| `--config` | `KRKR2_GPU_RESIZE_COPY` | 语义 |
|---|---|---|
| `hardware` | 1 | 产品默认档（尺寸变化写时复制在 GPU 上做） |
| `hardware-copy1` | 1 | 历史档名别名，当前行为同 `hardware` |
| `hardware-copy1-resize` | 1 | 历史档名别名，当前行为同 `hardware` |

`KRKR2_GPU_STATS=1` 每档都设（不设就没有两类退出汇总行）。引擎的
`KRKR2_GPU_RESIZE_COPY` 自 2026-12-16 起默认开启；探针现在与产品默认一致，三档都显式钉 1。
要做关闭时的诊断对照，传 `--switch KRKR2_GPU_RESIZE_COPY=0`。`--config software` 已删除
（t9，GPU 是唯一渲染后端），也不再有 `--renderer` 传参。

量测前先清 `savedata/`（`run_steps.py --purge-savedata`），输出目录每次自动唯一；
游戏目录必须是带 `smoke-manifest.json` 的副本，否则拒绝并退 2。基线落在
`out/team/gpu-authority/baseline/<run>/<config>/`（`<run>` 是 `run1`/`run2` 这类独立
运行标签，两次运行逐项比即可证明计数可重复），`baseline/summary.md` 是合并表：

```sh
python3 tools/trace/gpu_authority_probe.py --engine <krkr2> --game nekopara-vol0 \
    --game-root <副本>/NEKOPARA-Vol.0 --config hardware \
    --hash-set hash_mac --output-dir out/team/gpu-authority/baseline/run1/hardware
python3 tools/trace/gpu_authority_probe.py --merge \
    out/team/gpu-authority/baseline/run2/*/gpu-authority-probe.json
```

`software` 档没有 GPU 合成设备的历史说明已作废：唯一的 GPU 后端下两类汇总行都必须出现，
缺任意一类时探针退 1，用法/副本问题退 2。

窗口对拍的用法与边界（需要桌面会话、宿主截帧后不退出、Retina 下窗口像素翻倍）见
[游戏与交互测试 §窗口呈现对拍](../../docs/guides/game-testing.md#窗口呈现对拍有头)，
场景覆盖情况见 `scene_matrix.json` 与 `tests/smoke/repros/fixtures/blend-matrix`。
窗口对拍在所有平台都走 SDL_GPU 呈现（平台选择开关已删除；`KRKR2_GPU_PRESENT_FORCE_FAIL=1` 可验证
呈现失败 exit 1）；Windows/Linux/Android 的当前树尚未重新验证。
夹具先复制到 `<output-dir>/scene-<label>` 再运行并断言仓库树不被污染（夹具带 `.gitignore`）。
