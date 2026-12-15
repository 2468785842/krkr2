# tools/trace

Role: 观测引擎可观察状态——无头协议探针、确定性检查、双引擎对拍与执行轨迹比较。
Lifecycle: 长期；观测格式与引擎追踪开关绑定。
Platform: 桌面三平台；无头部分不需要显示服务与音频设备，窗口对拍需要能建窗口的桌面会话。
Needs: Python 3.11+、`krkr2`（`headless_diff.py` 等双引擎对拍需要两个引擎构建各一个）。

## 内容

| 脚本 | 作用 |
|---|---|
| `headless_probe.py` | 协议与状态：图层树、命中、点击、截图、稳定等待、正常退出 |
| `headless_determinism.py` | 同种子逐帧一致、定时器计数、不同种子必须改变画面 |
| `headless_mcp_probe.py` | MCP 服务端到端（工具清单、启动、步进、截图、退出） |
| `headless_diff.py` | 双引擎逐帧哈希对拍，首处分叉给出双方哈希与图层几何 |
| `diff_exec_trace.py` | 执行轨迹对拍（`C/R/N/B`），归一化函数名后按事件序比较；只读日志，不启动引擎 |
| `headless_compare.py` | 双脚本后端（TJS2/Ciallang）在剧情检查点比截图像素 + 图层树 + TJS 探针；全量比完 |
| `window_parity.py` | 有头窗口对拍：一条命令用截帧钩子跑同一 GPU 后端的两次运行（left/right），比较参考帧与窗口帧两组数据；不再有 `--renderer-left/right` |
| `scene_matrix.py` | 混合方法覆盖矩阵：渲染/校验 `scene_matrix.json`，核对派发表与夹具 |
| `headless_checkpoint.py` | 用游戏自身 `saveBookMark`/`loadBookMark` 存档与读档 |
| `headless_playthrough.py` | `play` 自动推进到底并录制，`replay` 复跑录制逐步对拍 |
| `text_parity.py` | 对话密集场景下只比文字区域的 C1 判据（max_delta≤1 且超阈 0）；证据分级：有 `[gpu] 接管`/`[text] fast-path` 才是 gpu 级，只有 `[text] route=` 记录时降级为 route 级并如实标注，`--require-takeover` 恢复硬门。t23/F9：GPU 唯一后端下两次运行标签为 `gpu-a`/`gpu-b`（同一 GPU 后端，比两次独立运行的自洽/确定性，不是跨后端对照） |
| `window_perf.py` | 窗口帧耗时/CPU 对照：t23/F9 起只有单一 `gpu` 档（删除了 `software`/`hardware_gpu_copy_*` 假标签与 `KRKR2_GPU_COPY` 钉值；`--frames`/`--repeat` 控制采样） |
| `gpu_authority_probe.py` | 传输/回退计数探针：按 `--config`（hardware / hardware-copy1 / hardware-copy1-resize）跑一次 `steps`，解析 `[gpu-stats] summary` 与 `[gpu-fallback] summary`，落 JSON；`--merge` 把多份 JSON 汇成基线表 |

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
的 `BltImage` 映射或夹具的 `CELLS` 表不一致，需要更新矩阵。

## 与其它目录的分工

- 协议客户端 `krkr2_headless/`、`steps.json` 执行器与观测格式定义都在
  [game-smoke/core](../game-smoke/core/README.md)，本目录只放"探测与比较"，不复制实现。
- 跨后端对照的场景与删除条件见 [migration](../migration/README.md)；
  对拍用的事件字段（`C/R/N/B`）与本仓库 `TJS_TRACE_EXEC` 一致。
- ctest 只注册了 `headless_probe`/`headless_determinism`/`headless_mcp_probe` 三个
  （`CMakeLists.txt` 的 integration 组），且需要 `KRKR2_ENABLE_HEADLESS_SMOKE=ON`；
  其余脚本的纯逻辑由 `tests/python/game-smoke/test_trace_tools.py` 与
  `test_window_parity.py` 覆盖，不做引擎级集成。

```sh
python tools/trace/headless_probe.py --engine <krkr2> --output-dir out/headless
python tools/trace/headless_diff.py --left <a> --right <b> --game <副本>/tslm --frames 300
python tools/trace/window_parity.py --engine <krkr2> \
    --game tools/game-smoke/repros/fixtures/blend-matrix \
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

`--switch KRKR2_GPU_RESIZE_COPY=1` 可重复指定，逐项覆盖档位（旧开关 `KRKR2_GPU_COPY`/
`KRKR2_GPU_AUTHORITY`/`KRKR2_GPU_DROP_CPU` 在引擎里读取即忽略，保留传参只为历史档名对照）。
所有档位另固定 `KRKR2_GPU_MOTION_STENCIL=0`，仅在插件模板对拍时显式覆盖。
`--strict` 要求步骤通过、两类汇总行都出现、`[gpu-fallback] total=0`、零回退同步与 `families`
各族计数为 0（`unknown` 桶允许无回退上下文的显式读回，如请求无头截图；该桶仍计入读回总量）。
判据通过不代表性能达标。对比时同时看 `compose`、`fenceWaits`、`cpuSyncRequests`、
`fallbackSyncRequests` 和 `presentUploads`。无头宿主按请求读取已冻结的 GPU 帧，窗口上传需另测。

`text_parity.py` 默认等候标题层出现后再步进 90 帧，可用 `--start-delay` 调整；`--lead` 默认 180 帧（点 start 后先推进的帧数，t30 记录）：tslm 的标题 crossfade 后对话文本要 ~150 帧才出现，60 帧时前 3 个采样区域还是空白、会被 `min_text_pixels` 判据直接判失败；需要别的时序仍可用 `--lead` 覆盖。
`--gpu-stats` 开启引擎统计。对白图片不提供字形接管证据，另用
`tools/game-smoke/repros/text_clip_alpha_repro.py --require-gpu` 核实。

档位（全部显式赋值，**父 shell 的值一个都不继承**；旧 `KRKR2_GPU_COPY`/`AUTHORITY`/`DROP_CPU`
/`WARP_ALPHA` 已被引擎忽略，保留传参只为档名与历史报告对照）：

| `--config` | `KRKR2_GPU_COPY` | `KRKR2_GPU_RESIZE_COPY` | 语义 |
|---|---|---|---|
| `hardware` | 0 | 0 | 默认档（旧 COPY/AUTH 开关忽略后行为同 hardware-copy1） |
| `hardware-copy1` | 1 | 0 | 与 t1 GPU 权威档（`hardware-copy1`）同名同口径的对照档 |
| `hardware-copy1-resize` | 1 | 1 | 尺寸变化写时复制在 GPU 上做（resize 档） |

`KRKR2_GPU_STATS=1` 每档都设（不设就没有两类退出汇总行）。引擎的
`KRKR2_GPU_RESIZE_COPY` 自 2026-12-16 起默认开启；probe 为了与历史 t29 量测可比，仍把
`hardware`/`hardware-copy1` 显式钉 0，要看关闭/开启的区别分别跑 `hardware` 与
`hardware-copy1-resize`。`--config software` 已删除（t9，GPU 是唯一渲染后端），也不再有
`--renderer` 传参。

量测前先清 `savedata/`（`run_steps.py --purge-savedata`），输出目录每次自动唯一；
游戏目录必须是带 `smoke-manifest.json` 的副本，否则拒绝并退 2。基线落在
`out/team/gpu-authority/baseline/<run>/<config>/`（`<run>` 是 `run1`/`run2` 这类独立
运行标签，两次运行逐项比即可证明计数可重复），`baseline/summary.md` 是合并表：

```sh
python3 tools/trace/gpu_authority_probe.py --engine <krkr2> --game nekopara-vol0 \
    --game-root <副本>/NEKOPARA-Vol.0 --config hardware-copy1 \
    --hash-set hash_mac --output-dir out/team/gpu-authority/baseline/run1/hardware-copy1
python3 tools/trace/gpu_authority_probe.py --merge \
    out/team/gpu-authority/baseline/run2/*/gpu-authority-probe.json
```

`software` 档没有 GPU 合成设备的历史说明已作废：唯一的 GPU 后端下两类汇总行都必须出现，
缺任意一类时探针退 1，用法/副本问题退 2。

窗口对拍的用法与边界（需要桌面会话、宿主截帧后不退出、Retina 下窗口像素翻倍）见
[游戏与交互测试 §窗口呈现对拍](../../docs/guides/game-testing.md#窗口呈现对拍有头)，
场景覆盖情况见 `scene_matrix.json` 与 `tools/game-smoke/repros/fixtures/blend-matrix`。
窗口对拍在 macOS 固定走 SDL_GPU 呈现（`KRKR2_GPU_PRESENT` 忽略并提示，`KRKR2_GPU_PRESENT_FORCE_FAIL=1`
可验证呈现失败 exit 1）；非 macOS 默认 SDL_Renderer 贴帧、`KRKR2_GPU_PRESENT=1` 选开（未验证）。
夹具先复制到 `<output-dir>/scene-<label>` 再运行并断言仓库树不被污染（夹具带 `.gitignore`）。
