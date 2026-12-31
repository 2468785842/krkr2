# 游戏与交互测试

工具位于 `tests/smoke/`，需要 Python 3.11 或更新版本。
真实游戏验证使用独立副本（引擎会把 `savedata/` 写进游戏目录）；公共 CI 使用可分发的自制场景，
不提交商业素材、脚本或存档。本文是流程与命令的唯一权威：协议细节见
[无头宿主与控制协议](../subsystems/headless-host.md)，数据集格式见
[tests/smoke/games](../../tests/smoke/games/README.md)。

## 三条入口

```sh
# 1) 真实游戏：准备独立副本 → 跑 steps → PNG + 剧情位置 + 帧哈希
python tests/smoke/core/run_game.py <game-id> --source <游戏安装目录或解包目录> [--hash-set hash_mac]

# 2) 同一份 steps 在另一个引擎上重跑并逐步对拍（第一处不同即停，退 1）
python tests/smoke/core/run_game.py <game-id> --source <安装目录> --diff <另一个 krkr2>

# 3) 已有副本只跑步骤 / 协议冒烟
python tests/smoke/core/run_steps.py <game-id> --engine <krkr2> \
    --game-root out/game-smoke/<game-id>/games/<game_dir>
python tools/trace/headless_probe.py --engine <krkr2> --output-dir out/headless
```

`--source` 可以是含 XP3 的安装目录，也可以是解包后的目录：顶层没有 `*.xp3` 时
`run_game.py` 建整树副本并排除 `savedata/`（引擎会把存档写进 `--game` 指向的目录），
`smoke-manifest.json` 记 `mode: directory` 与文件数。解包目录不必重新打包。

副本只在**首次**准备时建立，之后复跑复用同一目录（`--fresh` 才删掉重做）；因此
复用会带着上一轮的 `savedata/`，要复现"从首次启动开始"的流程得加 `--fresh` 或换
`--output-dir`。`--diff` 每次都会重建第二份副本。

素材默认**硬链接**而不是真复制：XP3、图片、音频与源目录共享数据，几 GB 的归档
创建几乎瞬时完成。脚本与配置（`.tjs`/`.ks`/`.txt`/`.csv`/`.json`/`.ini`/`.xml`/
`.cfg`/`.ksd`）仍然真复制——这类文件会被插装和热补丁就地改写，硬链接会让改动
直接落到原始安装上。跨卷或其他原因链接失败时自动回落普通复制，行为不变。

参数口径：工具参数一律命令行（`--source`/`--game-root`/`--games-dir`/`--allow-original-game`/
`--unstrict-archives`），环境变量只用于引擎侧跨进程诊断开关；`KRKR_GAMES_DIR` 仅作
`--games-dir` 的兜底。

退出码：`0` 通过或 `skipped`（manifest 声明的归档哈希不符或文件缺失，换版本不算失败）、
`1` 步骤失败或对拍分歧、`2` 用法错误、缺副本、引擎缺失。哈希默认严格：不符即停止，
提示里给出 `--unstrict-archives`；加上它才继续运行，并把实际哈希写进
`steps-report.json` 的 `archives`（重压/重打包但逻辑一致的变体用这个，不必改 manifest）。
缺 `smoke-manifest.json` 的目录一律 `refused` 退 2，`--allow-original-game` 才放行——它会让
引擎写原始安装的 `savedata/`。

## 对拍必须用无存档副本

引擎把存档写进 `--game` 指向目录的 `savedata/`，而**存档会改变游戏初始状态**：有档时游戏直接
读档（对话框内容、淡入进度、甚至标题页都不同），哈希与帧时间都不再可比——而且不报错。
实测同一二进制、同一 `steps.json`：

| 副本 | `dialog` 检查点 | 结果 |
|---|---|---|
| 含存档（`data999.ksd`/`datasc.ksd`/`datasu.ksd`/`savecheck`） | `3e47340c…` | 第 11 步失败 |
| 删掉 `savedata/` | `d81f12a1…`（macOS 系统字体栈，2026-12-17 重采；Windows 旧 `hash` 为 `d66abe91…`，2026-12-23 已重采为 `dbc8d74d…`） | 13/13 通过 |

区域字节哈希绑定**引擎版本 + 字体面 + 缩放**，不跨平台通用：同一 `dialog` 检查点上，
macOS 用系统字体栈得 `d81f12a1…`（2026-12-17 移除内置 Noto 后重采；此前内置 Noto 的历史值为 `03e7058d…`），Windows `hash` 2026-12-12 至 2026-12-23 为 `d66abe91…`（现为 `dbc8d74d…`），2026-12-12 之前的
Windows 构建（黑体）则是 `a14bba9b…`。逐平台取值与重采记录见
[tslm 场景说明](../../tests/smoke/games/tslm/README.md)；跨字体面/跨平台比较用
`pixel_diff.py` 而不是字节哈希。

所以 `run_steps.py` 默认**拒绝**在含存档的副本上运行，并给出可操作提示；`run_game.py` 与
`run_steps.py` 的准备流程都不复制 `savedata/`。三个显式开关：

- `--allow-savedata`：承认本次包含存档继续跑，报告里 `savedata.allowed=true` 并列出文件（只用于
  调试，不要用它采基准）；
- `--purge-savedata`：先删私有副本 `savedata/` 下的存档再跑，并打印删了什么；原始安装目录
  （无 `smoke-manifest.json`）一律拒绝，因为那里的存档可能是真实存档；
- `--allow-original-game`：只放行"不是私有副本"这一条，不放行存档检查。

注意：**私有副本跑一次就会重新产生 `savedata/`**（引擎启动即写 `data.cfu` 等），所以采基准或
对拍前要么 `--purge-savedata`，要么换新副本；连续在同一副本上复跑会读到上一轮的存档。

## 回归对拍与 golden

GPU 是唯一渲染后端（见[纹理呈现 · 架构决定](../subsystems/render-presentation.md#架构决定gpu-唯一渲染后端)），
测试与工具不再做跨渲染后端对拍：同一条 `steps` 在同一 GPU 后端上重复运行必须逐字节一致，画面
回归用已捕获的 golden 常量/哈希与 `pixel_diff.py` 阈值判断。

```sh
# 默认档（不传 --renderer；macOS 选 hash_mac 黄金）用权威画面场景 tslm 跑两次，逐字节对比
python tests/smoke/core/run_steps.py tslm --engine <krkr2> \
    --game-root out/game-smoke/tslm/games/tslm \
    --output-dir out/game-steps/run1 --hash-set hash_mac --purge-savedata
python tests/smoke/core/run_steps.py tslm --engine <krkr2> \
    --game-root out/game-smoke/tslm/games/tslm \
    --output-dir out/game-steps/run2 --hash-set hash_mac --purge-savedata
python tests/smoke/core/pixel_diff.py out/game-steps/run1 out/game-steps/run2 --threshold 0
```

`--windowed` 让同一条 `steps` 跑在真实窗口里（默认无头）：帧推进仍由命令驱动，用于验证
呈现路径与窗口内耗时。控制通道本来就让引擎只看虚拟时钟，所以窗口运行与无头运行逐帧对齐
（实测两边每个动作后的帧哈希与检查点哈希完全相同，窗口运行可以直接断言无头录制的黄金值）。

窗口下截图默认取引擎软件帧（`--screenshot-target frame`，图层尺寸），与无头同一份像素；
需要窗口像素（letterbox 后的物理分辨率）时显式给 `--screenshot-target window`。
`--windowed` 只影响宿主与截图目标，不影响 `steps` 语义。

`--hash-set` 选择检查点用 `steps.json` 里的哪个黄金字段断言（`steps.json` 中已有 `hash`/
`hash_mac`/`hash_gpu` 等字段）；`run_steps.py` 与 `run_game.py`（含 `--diff` 的右侧引擎）都接受
该参数，默认 `hash`。Windows GPU-only 的 `hash` 由当前构建重采（如 tslm、nekopara-vol0）；
`hash_mac` 是 macOS 默认字体栈采集的黄金，`hash_gpu` 通常为 `null`（只记录不断言）。GPU-only
后不再由软件后端实时产生新值，断言哪个字段由 `--hash-set` 决定；缺字段时该检查点只记录，
需要断言先补字段。不同平台/字体栈/渲染实现的结果不保证逐字节相同，跨构建不可共用一份黄金。
字节哈希只在同一构建、同一字体栈/平台内可比（换字体面/跨平台比较用 `pixel_diff.py`）；不要用
帧哈希判断混合路径：GPU 管线舍入与软件定点公式可能差 1~2 个灰阶，只有"拷贝类"操作才可用哈希
相等断言。**画面 hash 的权威基准用 tslm**（不依赖 motionplayer）：2026-12-17 移除内置字体后，
macOS 系统字体栈重采 `opening = eca6239c…`、`dialog = d81f12a1…`，13/13 通过。历史值：
`600f7ffe…`/`8608802e…` 是 `AlphaBlend_d` 早退修正前 GPU 管线的 1 灰阶差（Windows `opening` 于 2026-12-23 重采为 `eca6239c…`），
`03e7058d…` 是 2026-12-15 内置 Noto 字体的修正后值。nekopara-vol0 使用 motionplayer 动画，
画面 hash 不作为权威判据（其旧 `opening-room = ebeef6aa…` 与 t1 截图不再作为当前回归门限），
可按单场景另行对拍（见
[当前实测基线](../subsystems/render-presentation.md#2026-12-15-当前实测基线默认配置macos-arm64)）。

单元测试侧的 CPU oracle 也已固化为 golden：`tests/unit/golden/`（142 个 `.bin`，约 1.64MB）、
`tests/unit/support/golden.h`（`KRKR2_GOLDEN_RECORD=1` 仅测试内录制）与
`support/cpu_texture.*`（测试专用纯 CPU 纹理）；机制与覆盖见
[验证与剩余边界](../subsystems/render-presentation.md#验证与剩余边界)。

tslm 的历史双后端测量（2026-12-08，独立构建 `out/macos/team-verify`，二进制 sha 前缀
`29e2cd3b`/重建后 `d3a3cc44`；黄金值按软件路径重采）：两个后端都跑满 13 个动作；软件与"未开
`KRKR2_GPU_COPY`"的硬件逐字节一致（`max_delta=0`）；开启 GPU 拷贝后 `opening` 步 `max_delta=1`、
超阈 0，`dialog` 步 `max_delta=2`、超阈 440/921600（0.048%），属已知的 `AlphaBlend` 管线 `/255`
与软件 `>>8` 舍入差。`KRKR2_GPU_COPY` 与软件后端现已删除，该段只作历史；重采流程见
[games/tslm](../../tests/smoke/games/tslm/README.md)。

### 窗口逐帧统计

设置 `KRKR2_FRAME_STATS=1` 后，无头宿主每次更新后、窗口宿主每次更新和呈现尝试后
向 stderr 写一行 `[frame-stats]`。默认关闭。控制模式下暂停等命令
不产生统计行。实现见 `cpp/core/host/sdl3/SdlHost.cpp` 和 `cpp/core/common/FrameDiagnostics.h`。

设置 `KRKR2_RENDER_METRICS=1` 时，同一帧另写一行 `[render-metrics]` JSON（`schema=render-metrics/1`），
并在首次输出前写 `[render-metrics-run]`（含 BuildInfo 的 commit/dirty/平台/编译器）。`memory`
字段包含纹理（含常驻原始 SDL 暂存/权重纹理的子集 `raw_texture_*`）、CPU 镜像、字形图集、
网格缓存与进程 RSS（`rss_bytes`/`rss_peak_bytes`）的当前与峰值字节；`[gpu-stats] summary`
末尾追加对应 `rawTextureKB`/`rawTexturePeakKB`/`rssKB`/`rssPeakKB`。字段与
`tools/trace/render_metrics.py` 的基线/对比用法见 [tools/trace/README.md](../../tools/trace/README.md#逐帧渲染观测krkr2_render_metrics)。
`present` 对象另含超分/补帧观测：`sr_passes`、`sr_cpu_us`、`sr_texture_bytes`、
`fi_frames`、`fi_passes`、`fi_cpu_us`、`fi_texture_bytes`。
窗口宿主在 `KRKR2_FRAME_STATS=1` 下每 0.5s 另写 `[frame-rates] fps=… ups=… update_ms=…`。
实际窗口帧率按采样区间内成功提交交换链的帧数除以实时时长计算。使用单窗口并区分更新次数
与呈现次数，排除启动和切换场景时段。普通桌面窗口连续绘制 MotionPlayer 时，设 `KRKR2_WINDOW_FRAME_PACING=0`
可对照原先每轮最多等待 16 毫秒的节拍。无头、虚拟时钟和控制步进不参与这个对照。
帧统计与渲染观测的计时都是 CPU 墙钟，不代表 GPU 执行时间。无头与有头不能直接比较分项占比：无头没有呈现，GPU 反压通常落在 `command_acquire_us` 并抬高 `update_us` 内的插件计时；有头在帧首等待上一帧的 present fence，计入 `present_wait_us`，此时 `update_us` 内的 `progress_us`/`draw_us` 会显得更小。对比 MotionPlayer 优化应固定宿主口径，分别报告 `frame_total_us`、`present_wait_us`、`update_us` 与计数，不应把无头占比直接套到窗口。

### 外部 GPU 捕获

SDL_GPU 3.4.8 没有 GPU timestamp query API；`timing.*`、`submits.cpu_us`、`fences.wait_cpu_us`
都只是 CPU 墙钟。需要硬件执行时间或逐 pass 归因时，用外部图形调试器**在窗口宿主**上捕获，
并同时开启 `KRKR2_RENDER_METRICS=1` 取得可对齐的 CPU 侧帧号与提交计数（配方未在本轮真机验证）：

- **Vulkan（Windows/Linux/Android 调试）**：用 RenderDoc 的 Launch Application 指向
  `krkr2.exe`，参数与正常窗口运行相同（私有副本、固定 seed/分辨率，先预热再抓稳定段的一帧）。
  需要校验层时另设 `KRKR2_GPU_DEBUG=1`。导出 GPU 时间线与 `[render-metrics]` 同一帧号对照，
  不要把硬件时间与 CPU 墙钟相加。
- **Metal（macOS）**：用 Xcode 的 Metal Frame Capture（附加到运行中的窗口宿主或从 Xcode 启动），
  捕获稳定段一帧；GPU 时间片与 `timing.pipeline_build_us` 等 CPU 侧提交耗时分开记录。
- 捕获文件（`.rdc`/`.gputrace`）和导出 CSV 只放忽略的 `out/`；报告写明构建、驱动、分辨率、
  帧号与是否硬件 Vulkan/Metal。GPU 硬件时间不能从 `present_us`/`submit_us` 反推。

### MotionPlayer 出场预热

已知下一场景的动作文件时，可在加载画面中先调用 `Motion.ResourceManager.preload(path)`。
使用与正式 `load` 完全相同的路径字符串，先设置游戏原有的密钥种子。调用返回真表示该管理器
已有待用快照。保留管理器至出场，正式加载可以由同一脚本线程的另一图层管理器发起。
预热不创建角色图层，不发布 `psb://` 别名，也不改变 `isExistMotion` 或最后一次加载结果。

对确定会绘制的动作，分次调用 `preloadTextures(path, count)`，每次最多检查 `count` 个
`src/` 候选，返回检查数，返回 0 即可停止。候选中包含结构节点和找不到像素的项。
可按加载进度每次处理少量候选，跳过出场前就会替换的动作。两种调用都在当前线程同步执行，
一次性放在出场前一帧会把等待移到该帧。例中 `sceneResources` 是场景已有的管理器，
`path` 由场景提供。

```tjs
var pending = sceneResources.preload(path);
// 在后续加载进度回调中每次执行一次
if (pending) pending = sceneResources.preloadTextures(path, 8) > 0;
```

每个管理器最多保留 32 份待用快照，构造参数 `cacheSize` 按输入文件字节和已准备的
RGBA 像素计费。字典、解压中间数据和显存另计。若场景取消，调用该管理器的
`unload(path)` 或 `clearCache()` 释放待用项。正常加载会重新核对输入内容和种子，
只消费一次。文件变化、超预算或预热失败时仍能按需加载。

对照时在同一场景分别运行无提示、仅预热动作和同时预热贴图三种路径。独立记录提示
调用总耗时和内存峰值，再比较出场帧、随后连续动画的耗时及图像哈希。
在 `[motion-stats]` 中，`prepared_motions` 是实际消费的快照数，`prepared_icons` 是
实际取得的已初始化内嵌图数。贴图预热包括解码、通道转换和纹理 CPU 像素初始化，
GPU 上传仍在首次使用时进行。

### MotionPlayer 逐帧统计

用 Release 构建、相同场景和分辨率，在真实窗口下打开 `KRKR2_FRAME_STATS=1`。按帧号配对
`[frame-stats]` 和 `[motion-stats]`，把首次出场和持续动画分开统计。先核对 `frame_total_us`、
`event_wait_us`、`present_wait_us`、`update_us` 与 `present_us`，再看更新内部的耗时。
`window_compositions` 与 `window_compose_us` 统计进入 `tTVPDrawDevice::Update` 合成阶段的次数和耗时，
包含所有图层管理器的更新、回调和嵌套绘制，不含后续 Show 和宿主呈现。不能与 `draw_us` 直接相加。
把该进程的标准错误保存为 `out/window.log`，用
[`python tools/trace/motion_ab.py window-log out/window.log --last 300`](../../tools/trace/README.md#motionplayer-普通窗口日志)
查看均值、分位数、最大值和每批合成笔数。

`[motion-stats]` 中 `motion_gpu_submits`、`motion_gpu_submit_us`、`motion_gpu_waits`、
`motion_gpu_wait_us` 单独统计 MotionCompute 的提交与栅栏等待，未并入渲染后端的 `submits` 和 `waits`。
`motion_tween_reads`、`motion_channel_reads`、`motion_state_reads` 分别计补间、物理通道、
物理状态的成功读回次数，`motion_readback_bytes` 是三者总字节数。等待计入实际发生等待的帧，
可能对应前一帧的工作。仅看纹理 `readback_bytes` 为零无法排除这类同步。
默认合并普通变量、五类控制器和同一时间线内的独立补间。`KRKR2_MOTION_CONTROLLER_BATCH=0`
可单独关闭这项合并，对比 `motion_tween_reads` 和 `motion_gpu_wait_us`。物理首次上传与首步
共用一次提交。物理读回字节包括实际请求的通道和静止检查标志。提交后会先准备参数接收者，
栅栏查询已完成时只计读回，仍需调用等待函数时才计等待。静止复用和仅积分速度时无需读回。

`[frame-stats]` 的 `geometry_us` 记录 `updateEmoteSurfaceGeometry` 的累计墙钟时间，包含构建父链、
求锚点、网格采样和等待并行任务完成的时间。`grids` 与 `vertices` 记录本帧实际生成的网格数和顶点数。
`mesh_hits` 统计节点网格缓存命中次数，与 GPU 顶点缓存命中次数分开。复测[曲面链求值](../../cpp/plugins/motionplayer/docs/MOTIONPLAYER_ARCHITECTURE.md#曲面链求值)
时，先核对这些计数、帧哈希和可见图层，再比较同帧耗时。

同帧的 `[motion-stats]` 记录 `calls_bind` 次参数绑定的合计 `bind_us`，以及分层绘制总时长 `sla_us`。
`calls_bind` 包括按标签记账的逻辑调用。`bind_index_builds` 为本帧构造参数消费者索引的次数，
`bound_entries` 为实际写入路径命中的条目次数，`changed_bindings` 仅统计归一化后的值或模式有变化的条目。
`fingerprint_saves` 统计为最终层跳过或诊断保存状态指纹的次数。结合 `skip_miss_no_final`、
`skip_layer_hits` 和 `eval_final` 核实是否省去了指纹计算，以及实际复用了多少次求值结果。
嵌套子播放器的保存条件见[动画推进](../../cpp/plugins/motionplayer/docs/MOTIONPLAYER_PROGRESS.md)。
`tree_resets` 只统计
`resetNodeTreeForBuild` 的执行次数，不包含资源激活内部的清理。
`sla_prepare_us` 包括绘制项准备与平移，`sla_commands_us` 是命令构建，`sla_item_us` 是逐项处理，
其中 `sla_copy_us` 包含源获取、图层尺寸调整及复制尝试。`sla_items` 与 `sla_copies` 计进入对应区间的次数。
`sla_mask_us` 是遮罩处理，`sla_update_us` 是精确路径绘后更新。5a 前置拆解在 `sla_copy_us`
内另计 `sla_fetch_us`（源缓存加载）、`sla_resize_us`（图层尺寸调整）、`sla_mesh_build_us`
（网格点构建）、`sla_copy_call_us`（仿射或网格复制调用）、`sla_post_us`（位置/类型/
可见性/透明度写入），以及 `sla_copied_items`/`sla_affine_items`/`sla_mesh_items` 次数；
`sla_reused_items` 统计命中 SLA 复制缓存、跳过取源/`setSize`/`AffineCopy`/
`MeshCopy` 的项数；`KRKR2_MOTION_SLA_CACHE=0` 可关闭该缓存做同二进制 A/B。
`sla_mesh_call_us` 单独统计其中的精确分层网格绘制，包含专用路径及回退。

普通窗口下用同一个构建分进程对照。测试前清除之前设置的实验开关。

| 环境变量 | 分层网格路径 |
|---|---|
| `KRKR2_MOTION_BATCH=0`、`KRKR2_MOTION_SLA_GRID=0` | 引擎通用网格接口，用于对照 |
| `KRKR2_MOTION_BATCH=0`、`KRKR2_MOTION_SLA_GRID=1` | 插件直绘到独立子层，后续逐层合成 |
| `KRKR2_MOTION_BATCH=1` | Vulkan/Metal 默认按层序直接采样多个子层，每批至多 15 张。显式指定 `KRKR2_MOTION_SLA_GRID=0` 会禁用两者 |

`sla_direct_grids` 是使用专用路径的网格数，`motion_deferred` 是已绘出独立纹理并登记为可批量合成的次数。
`motion_materialized` 统计因读图、遮罩等退出批量合成的次数。退出时可复用已有纹理，不表示发生了读回。
`motion_batch_layers` 和 `motion_batches` 统计实际合成笔数和计算批次，前者除以后者为平均每批笔数。
同一图层的多个更新区可各记一笔。若前者为零，检查是否为普通窗口、是否启用 Vulkan/Metal 原地混合，
以及遮罩、转场和裁剪是否要求独立操作。结合 `render_passes`、`gpu_draws`、
`draw_batch_submits`、`window_compose_us` 检查收益。先核对状态、逐帧哈希、遮挡及脚本读图，
再关闭统计比较同一段稳定动画的实际 UPS。大范围稀疏更新的批处理成本可能更高。

`KRKR2_GPU_CLIENT_BATCH=1` 将直绘所在作用域的命令缓冲提交上限从 32 扩展为 64。
更长批次会推迟首批网格送达 GPU，可能增加下一帧同步取回物理通道时的等待。
`KRKR2_WINDOW_COALESCE=0` 保留同轮中的第二次空合成。
用 [窗口更新探针](../../tests/smoke/repros/window_update_coalescing.py) 比较重复请求与回调执行次数。
`window_compose_us` 包含回调里的动画推进和绘制，不能与 `progress_us`、`draw_us` 相加。

全帧的 `mesh_clear_us` 统计网格复制显式调用 `FillRect` 的耗时，`mesh_combined_clears`
统计并入网格绘制的整层清屏次数。启动时设 `KRKR2_MOTION_MESH_CLEAR=0` 可关闭合并。
`mesh_compute_us` 统计 `ProduceMesh` 在调用线程准备网格并录制计算命令的耗时。
这些区间可能嵌套，不能相加或当作 GPU 执行时间。
可用 `KRKR2_GPU_MESH_UNIFORM=0` 关闭小网格的 uniform 输入；Metal 的顶点 uniform 推送上限为 4 KiB，超过时回退计算网格。
`copy_passes` 包含网格 storage buffer 上传。与未统计该通道的旧版比较时应分开核对。
`sla_reused_mask_items` 统计遮罩结果缓存命中项；`KRKR2_MOTION_SLA_MASK_CACHE=0`
可单独关闭默认启用的遮罩结果缓存。关闭 SLA 复制缓存也会停用遮罩结果缓存。
开启帧统计后，`[motion-mask]` 按每次精确 SLA 绘制报告直接裁剪数 `direct` 和走临时层合成的次数 `accumulated`。
单个遮罩覆盖整个目标且源、目标为不同图层时默认直接裁剪，可用 `KRKR2_MOTION_SLA_DIRECT_MASK=0` 对照。
`KRKR2_MOTION_NODE_PREFETCH=0` 关闭选帧循环对后续节点数据的预取提示。可比较相同回放的 `selection_us`。
`KRKR2_MOTION_SELECTION_CACHE=0` 关闭选帧区间、正向跨键续查及依赖该区间的局部时间线结果复用。
`KRKR2_MOTION_TIMELINE_CACHE=0` 关闭局部时间线与依赖它的节点采样复用。
`KRKR2_MOTION_NODE_CACHE=0` 单独关闭节点采样和锚点复用。统计中 `reused_samples`
计入省去选帧与插值的节点访问，其中父级也干净的次数为 `clean_samples`。
`reused_anchors` 独立统计整条曲面链输入未变、直接沿用中心坐标的次数。
`KRKR2_MOTION_PARALLEL_GRID=0`
关闭整张网格与网格分片的并行求值。对照时需分进程设置开关，检查动画状态、帧哈希和
`selection_us`、`geometry_us`、`progress_us`。前两项包含在推进时间内。
`KRKR2_MOTION_PARALLEL_ROOTS=0` 关闭同帧多个根播放器之间的网格投影调度，
`parallel_projection_roots` 只统计确实跨根并行的根数。逐人交替推进和绘制时可以为零。
`KRKR2_MOTION_PARALLEL_EVAL=0` 关闭前一帧活跃角色的并行局部选帧。
`parallel_eval_roots` 统计参与准备的根数，`parallel_eval_nodes` 统计参与节点数，
`parallel_eval_hits` 统计消耗预计算选帧区间的次数。比较开关时关注包含准备工作的 `progress_us` 和整帧耗时。
`KRKR2_MOTION_GRID_PROJECTION=0` 关闭曲面作业内的投影。`KRKR2_MOTION_FLAT_ITEMS=0` 恢复逐层构建绘制列表。
`KRKR2_MOTION_PARALLEL_SURFACES=0` 关闭并入网格作业的锚点和角点计算，
`parallel_surface_batches` 和 `parallel_surface_nodes` 记录相应批数及节点数。
这些是嵌套子区间，不能相加还原 `sla_copy_us`/`sla_item_us`。
`sla_submit_us`、`sla_wait_us` 是绘制范围内已统计的 GPU 提交与显式等待的主线程耗时，
和上述区间重叠，不相加，也不能当作 GPU 执行时间。用 [motion_ab.py](../../tools/trace/README.md#motionplayer-最终层跳过对照)
的 `--costs` 独立采集，避免把状态转储耗时计入推进。

开启 `KRKR2_FRAME_STATS=1` 后，`[motion-stats]` 的 `force_reloads` 只统计
`Player::onFindMotion` 带 `PlayFlagForce` 且找到快照的调用。每帧的 `force_reload_us`
从通过早退检查后计到播放与隐身动作处理结束。每次调用分为下列连续区间，单位为微秒。

| 字段 | 计时范围 |
|---|---|
| `reload_lookup_us` | 更新请求名、解析动作快照 |
| `reload_reset_us` | 激活快照、释放图层 ID、清理旧节点、时间线和参数表 |
| `reload_timelines_us` | 初始化主时间线与差分时间线 |
| `reload_keys_us` | 更新模块、变量名和选择器 |
| `reload_setup_us` | 重置播放状态、选择 clip |
| `reload_params_us` | 解析参数表 |
| `reload_tree_us` | 建树及传播 clip 默认参数 |
| `reload_vars_us` | 初始化变量并填入默认值 |
| `reload_sync_us` | 将变量同步到参数表 |
| `reload_finish_us` | 初始化收尾、按请求启动时间线、更新播放和隐身动作状态 |

十项分别取整，求和与总数可能相差几微秒。已有的 `tree_us` 包含其他建树调用，与这些区间重叠。
`reload_node_hits` 和 `reload_node_misses` 按非根节点统计所有强制建树对图层默认值缓存的访问，
包括直接调用 `play` 的路径。启动进程时设 `KRKR2_MOTION_RELOAD_CACHE=0` 可关闭缓存做同二进制对照，
此时两个计数均为零。此开关也关闭强制建树时的两帧解码、图层字典字段和变量标签复用。
开启缓存时，重复加载同一资源、同一动作和同一树形会合并建树调试日志。实际次数看
`force_reloads`、`trees` 与 `KRKR2_MOTION_TRACE`。
`KRKR2_MOTION_BIND_INDEX=0` 关闭基础变量和时间线控制输出到参数序号的两套索引，保留逐变量遍历。

测人物出场时，从清空存档的隔离副本启动，单列触发出场的首帧、后续过渡段和同屏稳态帧。
分别记录帧号、`frame_total_us`、超过 33.33 毫秒的比例和画面哈希。整段耗时包含脚本、资源加载和绘制，
不能只用预热后的平均帧率判断出场卡顿。逐帧读回、状态记录和截图可单独跑一轮，避免混入计时。

用 `motion_ab.py --costs` 可在每个构建的 `mean_per_frame` 中查看这些字段的帧均值。

下表中的开关按进程生效。更换配置时启动新的隔离进程，沿用同一输入、设备和种子。

| 环境变量 | 默认值 | 作用与观测 |
|---|---|---|
| `KRKR2_MOTION_DEPENDENCIES` | 1 | 加载时编译图层依赖、参数和时间线初值。对照重载的 `reload_timelines_us`、`reload_params_us`、`reload_tree_us` |
| `KRKR2_MOTION_PREDICT_DIRTY` | 0 | 开启求值跟踪时另写 `prediction` 事件，记录预测脏节点数和是否全量 |
| `KRKR2_MOTION_RETAIN_ITEMS` | 1 | 复用绘制项存储与局部顶点。`retained_items` 计复用的槽，`retained_commands` 计位置、几何和材质相同的局部命令，`changed_vertices` 计重算的网格点 |
| `KRKR2_MOTION_PROJECTION_CACHE` | 1 | 复用网格投影。`projection_hits`、`projection_misses` 区分沿用与重算 |
| `KRKR2_MOTION_PARALLEL_CHARACTERS` | 1 | 控制多角色局部选帧和投影。投影需要开启投影缓存。`parallel_characters`、`parallel_projection_vertices` 统计独立投影调度的角色数、顶点数 |
| `KRKR2_MOTION_MESH_BATCH` | 1 | `merged_mesh_cells` 计合并后省下的绘制次数，`batched_mesh_items` 计共享方法状态的额外网格项 |
| `KRKR2_MOTION_GROUP_CACHE` | 0 | 依赖 SLA 复制及遮罩缓存。首次只记录键，重复出现才存位图。`group_hits`、`group_stores`、`group_evictions` 分别计组命中、存入、淘汰，`group_bytes` 为各次绘制结束时缓存的 RGBA 字节数之和 |
| `KRKR2_MOTION_PARTIAL_UPLOAD` | 0 | 实验性稀疏网格上传。GPU 统计的 `meshPartialUploads` 和 `meshPartialBytes` 记录次数和上传字节 |
| `KRKR2_MOTION_ADAPTIVE_LOD` | 0 | 仅绘制阶段按几何误差选择网格密度。单独对照画质，不改变物理、事件或脚本查询的频率 |

- `frame` 为宿主帧号，`engine_steps` 为引擎更新入口次数。`events`、`continuous`、
  `window_updates` 分别数事件派发、连续事件派发和窗口更新派发的入口，不数单个回调。
- `progress` 合计 EmotePlayer 和 Player 的推进调用，`player_api` 是其中 Player 脚本入口的次数。
  `distinct` 按本帧对象地址去重，`max_dt` 为最大传入时间步（毫秒）。`frame_progress` 是
  内部 frameProgress 入口次数，`child_steps` 统计有父对象的调用，`zero_child_steps` 是其中 dt 为零的调用。
- `players`、`children` 数 Player 构造及其中带父对象的构造。`trees` 数建树入口，
  `built_nodes` 累加正常建树结束的节点数（含根）。`nodes` 为 Phase 2 遍历的非根节点次数，
  `grids`、`vertices` 只数实际细分求值的网格及顶点，`mesh_hits` 数图标网格缓存命中。
- 除下节跨线程资源计时外，`*_us` 是宿主主线程墙钟微秒数。引擎更新、动画推进、选帧、几何、绘制等区间有嵌套，
  递归建树也会重复计入子调用。`present_us` 只计窗口 Present，帧首回收在其外，呈现内部复用资源的等待在其内。
  `submit_us`、`wait_us`、`acquire_us` 分别是 SDL GPU 提交、显式等待、获取交换链纹理的
  调用耗时，可能在更新或呈现内发生，不能相加推算帧耗时或 GPU 硬件执行时间。
  计时、对象去重和日志有开销，统计用于定位调用量和耗时分布。

#### MotionPlayer 分级视觉采样

`KRKR2_MOTION_VISUAL_HZ` 控制 E-mote 分级视觉采样，进程启动前设置；未设置时默认 12 Hz，
设为 `0` 或无效值关闭降频、恢复逐帧精确路径。可设为 8 到 30 之间的整数。以默认 `12` 为例：

| 场景 | 视觉更新策略 |
|---|---|
| 正在播放的动作或控制器 | 按动画时间每秒采样 12 次，各根错开 |
| `isAnimationActive()` 返回假的待机角色 | 取设定值的一半，向下取整，最低 8 Hz，本例 8 Hz |
| 首次推进、零步、相机运动、变换补间或显式变量修改 | 本次刷新 |
| `Hold` 帧 | 跳过预遍和 Final 的渲染相关求值，累计物理帧到下一采样帧；时间线、控制器、眨眼、事件和参数同步仍执行 |
| 换图、遮罩、命中形状、需要精确边界或角点明显移动 | 相关网格按需重算 |

实际帧率低于目标采样率时可能每次都更新。采样间隔使用速度调整过的动画时间。
低频档会降低局部变形和脚本读取节点姿态的刷新频率；物理输出只在采样帧更新。
小规模物理（至多 96 个状态记录）和至多 64 项补间批处理在 Player 路径直接使用 CPU 双精度
计算，避免每帧小批量 GPU 提交与同步等待；`KRKR2_REQUIRE_MOTION_GPU=1` 强制保留 GPU 路径。
具体限制见[分级视觉采样](../../cpp/plugins/motionplayer/docs/MOTIONPLAYER_ARCHITECTURE.md#分级视觉采样)。

开启 `KRKR2_FRAME_STATS=1` 后，在同一场景分别采集关闭和开启降频的普通窗口日志，
用 `python tools/trace/motion_ab.py window-log out/window.log --last 300` 查看均值、P50、P95 和最大值。
窗口汇总将微秒转换为毫秒。常规 `motion_ab.py` 进程对照会清理外部的 `KRKR2_MOTION_*` 环境变量。

- `emote_logic_us` 包含时钟、控制器、参数同步、变换、规则和求值计划。
- `emote_prepass_us` 包含预遍、物理积分与参数再同步。无预遍时为零。
- `emote_final_us` 统计最终图层调度，`emote_finish_us` 统计边界、事件和子树诊断。
  这些值包含在 `progress_us` 内。脚本重入可能使统计嵌套。
- `visual_samples` 和 `visual_holds` 统计根播放器选择采样和沿用上次完整结果的次数。
  `Hold` 帧不进入 pre/final 调度；`visual_mesh_reuses` 只数真正省掉的变形网格重算，精确签名命中仍计入 `mesh_hits`。

先核对 `visual_mesh_reuses`、`grids` 和 `geometry_us`，再比较 `progress_us` 与整帧 P95。
同时检查开口与闭口、眨眼、角色切换、遮罩和拖动。实际帧率需另关统计复测。

#### 资源统计与预加载预算

同一行的 `frame_total_us` 从宿主建立帧采样到开始写统计，窗口模式包括事件等待和上一帧回收，
无头模式包括虚拟计时器推进。它不含写日志、进程启动或帧外 RPC 的时间。
`cpp/core/common/ResourceDiagnostics.h` 在首次启用采样后跨线程累计，按完成时间归入下一次输出，
会包括帧间操作。各计时可能重叠，不能相加推算主线程阻塞时间。

| 字段 | 口径 |
|---|---|
| `storage_read_us` | 本地文件流和 stdio 流的 Read 调用，含可能的内存命中 |
| `xp3_decompress_us` | XP3 压缩索引及数据段的 zlib 解压 |
| `image_decode_us` | 同步主图、遮罩、异步图片的格式处理器 Load，含内部读取，不含直接纹理加载 |
| `image_cache_hits` / `image_cache_misses` | 启用缓存时的实际加载查找，排除预加载探查和完成时复查 |
| `image_cache_limit` / `image_cache_bytes` | 当前图片缓存上限和已记账字节 |
| `async_queue_size` / `async_pending_bytes` | 等待工作线程的全部图片命令数、已预留且尚未释放的预加载像素字节，均为采样瞬时值 |
| `preload_duplicates` / `preload_skipped` | 合并的在途预加载数、取消或完成时未入缓存的预加载数及队列达到上限的次数 |

`cpp/core/system/impl/SysInitImpl.cpp` 根据 `-gclim`（MiB 或 auto）设置系统上限，最高 512 MiB。
`cpp/core/visual/loader/GraphicsLoaderIntf.cpp` 的实际缓存初始关闭，脚本设置
`System.graphicCacheLimit`（字节，-1 取系统上限，0 关闭）后生效。单图过大时跳过缓存，
其余插入后从最近最少使用的一端淘汰，缩容立即执行检查。

`System.touchImages(storages, limitbytes, timeout)` 仍异步返回。0 使用当前容量，正数取较小值，
负数从当前容量扣除其绝对值。每批按 32 位像素累计预留，跨批在途像素另受当前容量限制。
预留一直保留到主线程处理结果，缩容不强制释放正在解码的内存。该限制不含解码器临时内存、
行对齐、已缓存图片、普通异步加载和 GPU 纹理。相同规范化路径只保留首个在途预加载，
最多保留 1024 条，达到上限停止本批入队。超时按单调时钟毫秒计算，0 不限时，
在入队、开始加载、申请像素和接收结果时检查，不中断正在执行的解码器。

在仓库根使用 Release 构建和 Pillow 运行自制场景，或汇总已有日志。

```sh
python3 tests/smoke/repros/resource_perf.py --engine <engine> --output-dir out/resource-perf
python3 tests/smoke/repros/resource_perf.py --log <output-dir>/engine.err.log
```

自制场景固定种子，分别记录启动至首步、背景轮换、立绘切换、每帧连续加载五张图、淡化转场和图层平移。
首步含进程和 RPC 开销，不清空操作系统文件缓存。快进和动画只模拟图层负载。
摘要按最近秩给出 P50/P95/P99（微秒）和超过 50 毫秒的帧数，旧日志回退到 `update_us`。
峰值队列和字节取帧采样最大值，可能漏掉帧内短峰。macOS 和 Linux 还报告子进程峰值 RSS。
末尾独立检查跨批去重、超限跳过、预算用尽、缓存命中和预留释放。

#### 异步图片工作线程与交付预算

`cpp/core/visual/loader/GraphicsLoadThread.cpp` 在引擎启动时读取以下环境变量。
只接受范围内的十进制正整数，其他输入使用默认值。

| 环境变量 | 默认值 | 范围 | 控制项 |
|---|---:|---:|---|
| `KRKR2_IMAGE_WORKERS` | 2 | 1～8 | 图片工作线程数，1 走串行解码 |
| `KRKR2_IMAGE_COMPLETIONS` | 8 | 1～1024 | 每帧最多交付的普通请求与预加载结果总数 |
| `KRKR2_IMAGE_UPLOAD_KIB` | 8192 | 1～524288 | 每帧普通异步图片预上传额度，单位 KiB |

后台一次只允许一个工作线程访问存储，包含归档读取、XP3 解压和格式探测。多线程模式下，
内建处理器接收的 `.png` 文件在签名匹配且文件不超过 16 MiB 时读入私有缓冲；
关闭原流并按队列顺序预留像素后，可并行解码像素。编码缓冲每个线程最多额外占用 16 MiB。
其他格式、插件和较大文件保持串行。主线程在入队时复制处理器信息，接收结果时修改缓存、
创建纹理和分派事件。

- `Bitmap.loadAsync` 未命中时优先于排队的 `System.touchImages`。每类按请求顺序交付。
  同一规范化路径的普通请求共享一次解码，每个接收者获得独立可写像素和自己的回调。
  普通请求替代同名预加载，避免继承其截止时间或字节限制。清空或缩小缓存会取消旧预加载。
  已经进入解码的任务允许结束，取消的结果不入缓存。退出时先停止取任务并等待工作线程，再释放脚本对象。
- 普通请求最多允许工作线程数的两倍独立解码任务已取出且尚未交付首个接收者。
  主线程在 `tTVPApplication::Run` 中处理结果。按宽 × 高 × 4 计预上传额度，
  单张超额时允许本帧首张有像素的图片通过，其他有像素的请求顺延。预上传失败保留绘制时按需上传。
  预加载只写 CPU 缓存。同步加载、缓存命中的立即回调和确定性模式的普通加载不经过该预算。
  因此额度不限制整帧所有 GPU 传输，也不保证单个脚本回调的耗时。
- 同一行 `[frame-stats]` 中，`async_merged` 统计合并的普通请求，
  `async_completed` 统计主线程从两类队列取出的结果（含失败和跳过），
  `async_upload_bytes` 为成功预上传的逻辑像素字节，`upload_bytes` 为 GPU 路径传输计数。
  `async_pool_png` 统计私有流 PNG 解码成功次数。多线程 PNG 的原文件读取在解码计时之外。

使用 Pillow 和桌面 Release 引擎运行。第二条命令会打开普通窗口，不传固定 seed 或控制参数，
以覆盖真实异步回调。探针固定每帧最多两项和 128 KiB，验证超额单图仍能推进。

```sh
python3 tests/smoke/repros/resource_async.py --engine <engine> --workers 2
python3 tests/smoke/repros/resource_async.py --engine <engine> --workers 2 --window
```

无头探针生成 16 张 1024×768 纯色 PNG，从请求发出计时到帧日志出现完整缓存容量，
包含 RPC、轮询和主线程交付。随后验证一次缓存命中，再发起新批次并退出。
可用 1、2、4 个线程交错复测，分别指定 `--output-dir` 保留日志。

#### KAG 图片预测加载

设置 `KRKR2_KAG_PREFETCH=1` 开启，默认关闭。脚本须已启用图片缓存。
该开关用于采用原生 `KAGParser` 或 `KAGParserEx` 的游戏，适合在翻页等待期间准备下一张图。
启用后可配合 `KRKR2_FRAME_STATS=1` 判断实际命中情况。

- `cpp/core/script/kag/KAGParserEx.cpp` 只在解析器实际返回字面量 `[p]`、`[l]`、
  `@p` 或 `@l` 时提出候选。`KagImageLookahead.h` 只看同一行紧接的标签，或接下来
  8 行内跳过空行和分号注释后的第一项。只接受 `image`、`img` 和静态 `storage`，
  可附带 `layer`、`page`、`visible`、`left`、`top`、`opacity`。
  支持小写 `.png` 或省略扩展名，后者只尝试同名 PNG。候选文本最多 512 个 UTF-16 码元。
  不展开宏、不计算条件、不跟随跳转，也不跨越文字、标签行、脚本块或其他指令。
- 解析器需在等待点停留一个完整引擎帧。同帧或下一帧直接越过的图片不入队。
  快进处理依据解析器的实际推进，不读取游戏自定义的跳过变量。跳转、切换剧本、读档、
  赋值、清空和中断使该解析器的旧候选失效，其他解析器和脚本显式预加载不随之取消。
  队列在主线程帧入口清理，已开始的读取允许返回，PNG 解码到扫描行检查点可以中止。
- `cpp/core/visual/loader/GraphicsLoadThread.cpp` 优先处理普通请求和显式预加载。
  有 XP3 过滤器时不启动预测。每帧最多收集 8 个候选，全局最多保留 2 个预测任务，
  每项从入队起最多保留 10 秒。单项编码数据和解码像素分别不超过 16 MiB，
  像素同时占用预加载在途预算。只走内建 PNG 处理器。预测结果不会直接写入图片缓存。
- `GraphicsLoaderIntf.cpp` 仍在正式加载时解析真实扩展名、蒙版和区域图并打开文件。
  只对默认颜色键、无指定尺寸、无蒙版的普通图片尝试复用。文件字节须与预测时完全一致；
  未就绪、失效、解码失败或内容变化时，沿用同步加载及其错误处理。命中仍有读取和比对成本。

`[frame-stats]` 中 `kag_queued` 统计入队，`kag_ready` 统计解码就绪，
`kag_used` 统计正式加载复用，`kag_discarded` 统计清理掉的未使用请求。
缓存查找未命中也可能复用预测结果。统计按事件发生的帧归集，需跨帧汇总。

```sh
python3 tests/smoke/repros/kag_prefetch.py --engine <engine>
python3 tests/smoke/repros/kag_prefetch.py --engine <engine> --benchmark
```

第一条对照开关两种状态的标签、游标、脚本回调和引擎画面，并检查取消和缓存行为。
第二条使用自制 1920×1080 PNG，各测 7 次取标签及同步加载所在的 RPC，
每次清空图片缓存并留出约 100 毫秒等待。结果包含 RPC 往返，不含等待阶段和后续帧呈现。

#### 双帧呈现

窗口默认最多保留一帧。实验性 `KRKR2_GPU_DOUBLE_PRESENT=1` 允许同一窗口最多保留两次呈现提交。
帧首先查询最早的栅栏，满两帧时至少回收一帧。软件上传、视频、FPS 或虚拟光标路径沿用单帧保护。
无头模式不走窗口交换链。用以下命令比较窗口截图并额外运行 1080p 连续混合负载。

```sh
python3 tests/smoke/repros/gpu_present.py --engine <engine> --stress
```

`KRKR2_FRAME_STATS=1` 下，`present_depth` 为该采样帧各窗口提交后未回收数的最大值，
没有提交为零。`present_ready` 为查询时已完成的回收数，`present_waits` 和
`present_wait_us` 为显式等待次数和耗时，已包含在总等待中。`clear_restore_bytes` 为利用
清屏值在 CPU 恢复的有效字节，含零值，不能直接视为新增节省量。
同时检查 `acquire_us` 和 `frame_total_us`，等待可能转移到交换链。整帧耗时不等于输入到显示的延迟。

#### GPU 命令与传输

在 `run_game.py` 输出目录的 `engine.err.log` 中筛选 `[frame-stats]`。无头模式不含交换链。
计数范围为当前线程的帧采样区间，帧外 RPC 截图和取哈希不计入。实现见
`cpp/core/common/GpuDiagnostics.h`、`cpp/core/visual/backend/sdlgpu/SdlGpu.cpp` 与
`cpp/core/host/sdl3/SdlHost.cpp`。

- `render_passes`、`copy_passes` 数成功开启的通道，`gpu_draws` 数 SDL 绘制命令。
  `instanced_draws` 统计实例数大于一的绘制，`instances` 为这些绘制的实例总数。图集复制计入 `copy_bytes`。
  `draw` 是动画绘制入口。复用通道时一趟可有多次绘制。
- `present_commands` 记录窗口与离屏叠加回放的绘制条数。`snapshot_build_us` 包含呈现参数整理和
  必要的光标准备，`snapshot_replay_us` 为通道内编码耗时。无头模式通常没有窗口命令。
- `blend_commands` 记录普通与实例化矩形混合回放次数，每批算一次。`blend_instances` 只累加
  实例化路径中的矩形数，包含单矩形批。`blend_replay_us` 计回放编码，不含之前的源复制和后续提交。
  这些墙钟耗时可能已包含在更新或呈现中，不能与整帧时间相加，也不代表 GPU 执行时间。
- `command_acquires` 和 `command_acquire_us` 分别记录获取命令缓冲的次数和墙钟耗时。
  与交换链的 `acquire_us` 分开。队列积压时获取命令缓冲可能阻塞，即使 `wait_us` 为零。
  批处理会改变等待发生的位置，对比时应同时检查后续帧的回读等待和跨帧总耗时。
- `submits` 数提交尝试。其中 `draw_batch_submits`、`upload_batch_submits`、`fence_submits`
  分别是绘制批（可含上传）、独立供给上传批和取栅栏的提交，余量为普通直接提交。
- `upload_bytes` 为纹理上传，`vertex_bytes` 为独立的顶点缓冲上传，`copy_bytes` 为纹理间
  直接复制的单份载荷，`readback_bytes` 为下载。按编码时的有效数据量统计，包含随后取消的命令，
  不含着色器采样、混合读写、行对齐及驱动内部传输，不能据此认定显存带宽饱和。
- `area_allocs` 与 `area_alloc_bytes` 统计本帧 Area 中间纹理分配成功次数及 RGBA32F 逻辑容量之和，
  含首建与空闲回收后重建，不代表峰值显存。扩容改用 SDL 延迟回收后，
  `area_resize_waits` / `area_resize_wait_us` 保留用于与旧日志对照，正常为零。
- `waits` 和 `wait_us` 包含回读栅栏等待 `readback_waits` / `readback_wait_us`。
  等待可能涵盖此前排队的工作。分析长帧时同时检查回读尺寸、等待类型和前序提交。
- 排查重复绘制时另跑一轮逐帧取哈希，比较相邻画面与 `gpu_draws`。取哈希可能引入同步，
  耗时以不逐帧查询的轮次为准。硬件执行时间需另用平台分析器采集。

### 窗口呈现对拍（有头）

无头对拍只覆盖引擎的软件帧；**窗口呈现**（swapchain、留边、缩放）要靠宿主的截帧钩子，
`tools/trace/window_parity.py` 把手工拼的环境变量固化成一条命令：同一场景在 GPU 唯一后端上跑
两次（left/right），截到帧后结束进程，再比较两组帧。`reference` 组始终与呈现方式无关。

```sh
python tools/trace/window_parity.py \
    --engine <krkr2> \
    --game tests/smoke/repros/fixtures/blend-matrix \
    --output-dir out/window-parity/blend-matrix --frames 30 --repeat 2
```

报告 `window-parity-report.json` 含两组数据，互不混用：

| 组 | 来源 | 尺寸 | 判据 |
|---|---|---|---|
| `reference` | `KRKR2_CAPTURE_REFERENCE`：引擎软件帧，与呈现后端无关 | 图层尺寸 | `max_delta<=1` 且超阈（>1）像素数 0 |
| `window` | `KRKR2_CAPTURE`：窗口像素帧，含留边与缩放采样 | 窗口像素尺寸 | `max_delta<=32` 且超阈（>1）占比 ≤0.1% |

`window` 组允许亚像素采样边界差异，这是默认判据里唯一的放宽项；`reference` 组不允许放宽，
否则说明合成公式本身不同。两侧都跑同一个 GPU 后端，跨侧对比因此是**同后端重复确定性**门限；
`--repeat 2` 也要求同一运行重复的 `max_delta=0`。`--json` 打印完整报告，`--env` 开关会同时作用于
两次运行（所有平台都走 SDL_GPU 呈现，没有呈现平台选择开关）。当前三场景实测 reference/window
均 `max_delta=0`/超阈 0（2026-12-15 macOS 证据；Windows/Linux/Android 当前树未重新验收）。

视频叠加层不适用上面两条默认阈值，要单独定阈值：本地历史探针（96x64 YV12 画面放大 3 倍）实测整窗
`max_delta=61`、超阈 2048/344064（0.6%），差异包围盒是 8 列宽、256 行高的硬边界带。原因是两条
路径的转换顺序不同——CPU 路径先把整帧 YUV→RGB 再缩放，SDL 路径逐 texel 转换后插值，而颜色空间
转换是非线性的，放大后硬边一圈必然不同。SDL_Renderer 路径已删除，这组数值只作历史记录；真实视频
没有这种极端硬边，含视频的场景矩阵仍需独立阈值，定下来之前视频场景不计入呈现对拍结论。

工具行为与边界：

- 截帧钩子只有 `KRKR2_CAPTURE`、`KRKR2_CAPTURE_REFERENCE`、`KRKR2_CAPTURE_SIZE`、
  `KRKR2_CAPTURE_FRAMES` 四个变量，外加合成输入 `KRKR2_AUTOKEY`/`KRKR2_AUTOCLICK`
  （源码在 `cpp/core/host/sdl3/SdlHost.cpp`）。`KRKR2_CAPTURE` 存在时宿主启用虚拟时钟，
  动画与淡入只取决于帧号，两次运行才可比。
- **有窗口的宿主截完帧不会退出**，所以工具等两份 BMP 大小稳定后自行结束进程；报告里每次
  运行记 `stopped`（`tool` = 工具停止，`self` = 进程自己先退出），退出码不代表游戏正常退出。
- `KRKR2_CAPTURE_SIZE` 只在第一次截帧前生效，场景自己 `setSize` 时会以场景为准；
  macOS Retina 下窗口像素是逻辑尺寸的两倍。两次运行最终尺寸一致才可比，尺寸不同按失败报。
- **夹具在临时副本上运行**：`--game` 指向 `fixtures/<name>` 时，`window_parity.py` 先把场景复制到
  `<output-dir>/scene-<label>` 再启动引擎，跑完断言仓库树没有新增未跟踪文件；
  `fixtures/blend-matrix`、`fixtures/sd-transition` 带 `.gitignore` 兜底 `savedata/`。
  `cli_smoke.py` 的 GPU-unavailable 检查同样复制到临时目录并断言夹具不被污染。
- **呈现初始化失败**：所有平台上 SDL_GPU 呈现失败（含 `KRKR2_GPU_PRESENT_FORCE_FAIL=1` 注入）会
  stderr 报 `GPU presentation unavailable` 并直接退出 1，不回落 SDL_Renderer；呈现平台选择开关
  `KRKR2_GPU_PRESENT` 已删除。
- 需要能创建窗口的桌面会话（锁屏或纯 SSH 环境无法截帧）；无头对拍用上面的 `run_steps.py`。
- **合成输入要求窗口有焦点**：`KRKR2_AUTOKEY`/`KRKR2_AUTOCLICK` 只在获得焦点的窗口上生效
  （失焦时宿主 `SetFocused(0)`，`GetWindowActive()` 为假，按键/按钮处理直接返回）。直接
  spawn 引擎时窗口通常没有焦点，于是"合成输入推进游戏"变成空操作，两次运行都停在启动画面，
  "一致"就成了假通过。`window_parity.py` 因此在给了 `--key`/`--click` 时会额外跑一份
  **无输入基线**：帧完全相同就判 `input 合成输入改变画面: FAIL`（报告字段 `input_effect`），
  不做"两边都没动所以一致"的结论。确实不需要输入时用 `--no-input-check` 显式跳过。
  需要焦点时按 macOS 的方式启动（`open -n <bundle> --args …` + `launchctl setenv` 传环境变量），
  或改用不依赖合成输入的夹具（视频叠加层启动即播放、转场夹具走 RPC 逐帧驱动）。

转场专用的 `ConstAlphaBlend_SD` 族不能放进静态场景：crossfade 只在过渡图层被再次完成时
推进，而 TJS 的每帧钩子在虚拟时钟下不触发。它们由
`python3 tests/smoke/repros/sd_transition_probe.py --engine <krkr2> --output-dir out/sd-transition`
经 RPC 逐帧 `step` + `update()` 驱动（已注册 ctest `sd-transition-runtime`），同时核对两次运行
的像素（`max_delta<=1`、超阈 0）与**证据分级**——只有像素一致不足以证明覆盖（未接管会显式
拒绝，但仍需接管行自证走的是 GPU 路径）。分级沿用 `tests/smoke/core/backend_evidence.py`：
日志出现 `[gpu] 接管 ConstAlphaBlend_SD*`（或文字快速路径 `[text] fast-path`）记 gpu 级；
引擎自己记录 `[text] route=…` 路径选择时记 route 级（工具内部名 `software`，仅文字路径诊断，不是渲染后端选择）；
两者都没有判失败。默认**不**硬要求接管，只有 `--require-gpu` 才要求至少一侧给出 GPU 接管证据
（无 GPU 的 CI 因此不会假失败）；`--renderer` 已删除，两侧都跑 GPU。

**视频叠加层与虚拟光标默认不在截帧里**：`KRKR2_CAPTURE`/`KRKR2_CAPTURE_REFERENCE`
只重绘引擎图层源纹理（在离屏/呈现目标上重画引擎图层），视频与光标属于宿主叠加层，必须加
`KRKR2_CAPTURE_OVERLAY=1` 才会一起合成（该开关与其他布尔开关同语义：`0`/`false`/`off`/`no` 与
空串都算关闭，见 [纹理呈现](../subsystems/render-presentation.md#sdl_gpu-呈现windowslinuxmacosandroid-统一)的
取值表）——默认关闭，因为打开会改变截帧像素、动到既有对拍基线（历史 tslm 双后端实测默认关时
reference 0/0、window 20/198；当前 GPU 唯一后端见当前基线）。

视频场景用**独立阈值**，不要并进全局 0.1% 的窗口门限（成因、踩坑与交叉校验方法见
[视频叠加层验证记录](../../.agents/notes/implemented/testing/2026-12-09-video-overlay-verification.md)）。
两条入口：

```sh
# 1) 一条命令：生成素材（无需 ffmpeg）+ 同后端两次截帧 + 颜色/位置断言
python3 tests/smoke/repros/video_overlay_repro.py --engine <krkr2> --output-dir out/video-overlay

# 2) 走 window_parity，用视频专用门限
python3 tests/smoke/core/raw_yv12_avi.py --out <game>/colors.avi   # 夹具需要 colors.avi
python3 tools/trace/window_parity.py --engine <krkr2> --game <game> \
    --output-dir out/video-overlay-wp --frames 60 --env KRKR2_CAPTURE_OVERLAY=1 \
    --window-max-delta 80 --window-max-ratio 0.01
```

超分与 overlay 视频补帧的窗口回归：

```sh
python3 tests/smoke/repros/render_postprocess_repro.py --engine <krkr2> \
    --output-dir out/render-postprocess
```

该脚本检查：等尺寸 `--sr-mode=fsr1` 与默认截帧逐像素一致；放大 2 倍时 FSR1/Lanczos
相对线性呈现有可见变化且重复运行一致；`--fi-mode=blend|flow` 在 1 fps 测试视频的
两帧之间产生中间色，硬切黑白画面回退当前帧；`KRKR2_RENDER_METRICS=1` 记录 SR/FI 计数。

依据（历史双后端对比口径；software 呈现与 SDL_Renderer 呈现路径均已删除）：GPU 呈现是
"CPU 先转 RGB 再 Linear 采样"，SDL_Renderer 呈现路径是 SDL 逐 texel 转换后插值，两者只在颜色
分界处的一条窄带里不同。2026-12-09 实测（构建 `team-verify-t28`，sha256 前缀
`54d392a3`）：窗口帧 `max_delta=70`、超阈（>1）`2048/294912 = 0.694%`、差异包围盒
`[380,64,388,320]` 即 **8px 宽竖带**（与 t4 记录的"整窗 0.6%、8 列平滑带、max_delta=61"
同一现象）；同轮用真实窗口按窗口 id 抓帧的独立观测（5440 红 / 5355 绿样本、
`hw left=(0,1,253) right=(1,255,4)`）与本截帧路径的数值一致，说明截帧的 overlay 合成
与真实窗口呈现一致。因此判据定为：单通道差 ≤80、超阈（>80）占比 ≤1%，且差异只能落在
宽度 ≤16px 的边界带内（`video_overlay_repro.py` 会分别打印 boundary(>1) 与 gate(>80)
两档，并断言左右半色与背景色，证明"真的画了"而不是"都没画"）。

场景选择见 `tools/trace/scene_matrix.json`（`python3 tools/trace/scene_matrix.py --check`
校验矩阵与引擎派发表、夹具是否一致）：`blend-matrix` 是自制网格，逐格覆盖图层混合方法与
`_d/_a/_HDA` 变体；真实游戏（`tslm` 等）能给出画面级结论，但没有逐方法覆盖。
`python3 tools/trace/scene_matrix.py` 打印完整矩阵（含 `GpuOperatorRegistry.cpp` 的 62 个 schema
名全集校验）；当前 20 个方法无 live scene，集中在不由图层类型派发的路径——文字合成
（`ApplyColorMap`/`_d`/`_a`、`RemoveOpacity`）、颜色填充（`ConstColorAlphaBlend` 族）、掩码
（`CopyMask`/`FillMask`）、转场（`*_SD`、`AlphaBlend_SD`）以及直接 `GetRenderMethod` 的
`FillARGB`/`FillColor`、`AdjustGamma*`、`BoxBlur*`、`DoGrayScale` 等（矩阵 note 写明直接调用者）。

## steps.json 动作

`run_steps.py` 按 `games/<id>/steps.json` 执行；格式骨架与每个动作的参数见
[tests/smoke/games/template.json](../../tests/smoke/games/template.json)，
写入规则（断言优先、检查点回填、`engine_args` 固定引擎侧参数）见
[games/README.md](../../tests/smoke/games/README.md)。支持：

| 动作 | 参数 | 说明 |
|---|---|---|
| `step` | `frames` | 推进帧 |
| `wait_layer` | `name`、`frames` | 等某个图层出现 |
| `click_layer` | `name` | 点图层中心 |
| `click` | `x`、`y`、`times`、`frames` | 点窗口坐标 |
| `key` | `code`、`times`、`frames` | 按键（`return`/`space`/`escape`） |
| `text` | — | 记录当前 `storage`/`line`/`text`，供报告与 `--diff` 使用 |
| `expect_position` | `storage`、`min_line` | 断言剧情位置，不符即失败 |
| `checkpoint` | `name`、`region`、`hash` | 区域哈希；`hash: null` 只记录 |
| `screenshot` | `name` | 存无头帧（BMP，`run_game.py` 另转 PNG） |
| `eval` | `script` | 执行 TJS 表达式，返回值进报告 |
| `quit` | — | 退出并记录帧哈希 |

每个动作都会记录当前帧哈希，`--diff` 就是逐步比它加上 `text`/`checkpoint` 的结果。

`steps.json` 顶层的 `engine_args` 会原样透传给引擎命令行（每个元素一个参数），用于需要固定
读取编码等参数的游戏（渲染后端已固定为 GPU，`--renderer` 参数已删除）：

```json
{ "id": "example", "seed": 0, "engine_args": ["-readencoding=Shift_JIS"], "steps": [] }
```

不写也通常没问题：脚本编码由引擎按 BOM 或[文本编码识别](../subsystems/text-encoding.md)
的候选打分自动判断，判错时只记日志、不中断脚本。仍有素材被误判时再显式传
`-readencoding=Shift_JIS` 整局固定编码。这类比特位级别的症状要靠截图判断，不能只信图层树
（历史上 `sabbat` 的立绘定义文本被误判，图层照样建出来但画不出东西：`visible=true`、
`hasImage=true`，画面里没有人物；换用确定性检测后不传参数也正常）。

两条实测判据：`wait_layer`/`click_layer` 只认**可见**图层（游戏常在建树时就创建标题按钮，
但转场结束前一直隐藏）；KAG 在 `[trans]` 期间**忽略点击**，所以 `wait_layer` 之后通常要加一个
settle 步骤（`{"action":"step","frames":90}`），否则第一次点击会被吞掉、点击目标停在标题。

没有可点图层时用 `eval` 起步：编译剧本型游戏（`KAGEnvPlayer`）的标题页是自绘面板，
无头下没有可命中图层，而 `scn/*.ks.scn` 只有从 XP3 归档启动才解析。已验证模板见
[games/nekopara-vol0](../../tests/smoke/games/nekopara-vol0/README.md)：

```json
{ "action": "step", "frames": 240 },
{ "action": "eval", "script": "world_object.playerExecMode=1" },
{ "action": "eval", "script": "kag.process(\"start.ks\",\"*start\")" },
{ "action": "step", "frames": 480 },
{ "action": "text" }
```

## 无头快速回归

日常回归先用[无头宿主与控制协议](../subsystems/headless-host.md)：它不建窗口、不等真实时间，
用虚拟时钟推进帧并直接读图层树与帧哈希，比按秒等待窗口验收快一到两个数量级。
无头模式固定种子，同步加载图像，定时器与音频按虚拟时间推进。
`cpp/core/sound/backend/WaveMixer.cpp` 在静音渲染器与虚拟时钟同时启用时，
先按上一帧的播放位置轮询缓冲，再混入本帧采样。`WaveImpl.cpp` 在这条路径按需同步解码，
沿用 60 ms 的缓冲检查周期，避免真实线程休眠改变语音结束事件所在帧。使用实体音频设备时保留工作线程。
`tools/trace/headless_determinism.py` 比较一次性和分批推进的播放位置与停止帧。

```sh
krkr2 --game out/game-smoke/run-01 --headless --frames 600
krkr2 --game out/game-smoke/run-01 --headless --frames 600 --seed 7
python tools/trace/headless_probe.py --engine <krkr2> --output-dir out/headless-probe
python tools/trace/headless_determinism.py --engine <krkr2> --output-dir out/determinism
```

`--rpc=stdio` 与 `--headless` 是独立的：去掉 `--headless` 会用真实窗口跑同一条协议，
适合需要窗口像素、原生菜单/对话框或视频画面的场景；代价是每帧仍有 16 ms 的宿主节奏。
两种宿主的帧哈希取自同一份引擎软件帧，可以直接比较，差异与限制见
[窗口宿主下的控制通道](../subsystems/headless-host.md#窗口宿主下的控制通道)。

### 真实游戏冒烟

运行时调试的默认入口是
`python tests/smoke/core/run_game.py <game-id> --source <安装目录>`：它准备独立副本、
按 `games/<id>/steps.json` 驱动无头宿主、把引擎软件帧转成 PNG 并打印剧情位置与帧哈希。
`run_steps.py` 只接受带 `smoke-manifest.json` 的副本，避免引擎把 `savedata/` 写进原始安装；
`--allow-original-game` 显式放行。`run_game.py` 与 `run_steps.py` 都接受 `--hash-set`，默认用
`steps.json` 的 `hash` 字段；macOS 上断言当前 TSLM 黄金请用 `run_steps.py --hash-set hash_mac`
（工具补齐/黄金重采登记在[渲染后端架构与演进路线](../subsystems/render-backend-architecture.md)）。

`headless_game_smoke.py` 是 `game_smoke.py` 的无头对应物：同样先准备隔离副本，但不要钩子、
不按秒等待，而是用协议推进固定帧数并回报剧情位置与帧哈希。

```sh
python tests/smoke/core/headless_game_smoke.py prepare D:/games/example out/game-smoke/run-01
python tests/smoke/core/headless_game_smoke.py run <krkr2> out/game-smoke/run-01 --seconds 25 \
    --engine-arg=-smoke-cli=测试=a=b --probe-engine-args \
    --record out/game-smoke/run-01-recording.json
```

`prepare` 复制 XP3 与兼容 patch（不含 savedata），逐个记录 SHA256 并写入
`smoke-manifest.json`，拒绝复用已有目录，也不安装 `AfterStartup.tjs`。
`run` 按 60 帧/秒把 `--seconds` 换算成帧数，按 `--chunk` 采样剧情位置与帧哈希，
报告写到 `<game>/headless-smoke-report.json`：命令、引擎 SHA256、manifest SHA256、
执行/呈现帧数、帧率、不同帧哈希数、位置序列、退出码、脚本错误、stderr 尾部与 `passed`。

通过表示：进程干净退出、至少呈现过一帧、没有脚本错误、并且（除非
`--no-require-kag`）游戏暴露过剧情位置。它不证明窗口、菜单、对话框、IME、视频或音频输出。

`--probe-engine-args` 用 `eval System.getArgument(...)` 直接核对命令行传入的
`-name=value`，不需要落盘；`--record` 写出的命令序列可以直接喂给
`headless_diff.py` 复跑对拍。

无头模式不覆盖窗口边框、原生菜单、对话框、IME、视频画面与声音结束事件，
这些仍需下面的有头验收。

### 已用真实游戏验证

『天神乱漫 LUCKY or UNLUCKY!?』（KAG3，1280×720）从隔离副本跑通：声明页 → 标题 →
点 START → 进入对话，`storage:line` 从 `custom.ks:53` 走到 `１.ks:28`，截图与真实窗口画面一致。
录下 24 步交互后让两个独立进程按同一脚本同步推进，逐帧哈希完全一致。

同一轮也暴露了两处只有真实游戏才会触发的问题，均已修复：启动期归档校验的日志曾泄漏到
stdout 污染协议流；客户端不排空 stderr 时，游戏刷日志会把引擎阻塞在写管道上。

该游戏的 KAG 变体不提供标准对白字段，`text` 只给出 `storage`/`line`、正文为 `null`。
`text` 属于"有则更好"：判断进度应优先用 `storage`/`line`、图层树和帧哈希。

『ネコぱら Vol.0』（KAG EX 3.27 + KAGEnvPlayer，1280×720）记录在
[`games/nekopara-vol0`](../../tests/smoke/games/nekopara-vol0/README.md)：剧本是编译过的
`scn/*.ks.scn`，只有从 XP3 归档启动（`inXP3archivePacked=1`）才走 `KAGEnvPlayer`；
`steps.json` 用两个 `eval` 把 `world_object.playerExecMode` 补成 1 并调用
`kag.process("start.ks","*start")`，正篇首场景渲染立绘后以区域哈希做检查点。这组步骤只覆盖
「进入正篇首场景」，不覆盖标题按钮、语言页、存读档与音频。

### 与有头验收的分工

| 范围 | 无头回归 | 有头验收 |
|---|---|---|
| 启动到某个剧情位置、脚本不报错 | 是，确定性可复现 | 是 |
| 图层树、命中区域、帧哈希、截图 | 是 | 是（真实窗口截图） |
| 窗口边框、原生菜单、文件对话框、IME | 否 | 是 |
| 切焦、最小化恢复、关闭否决 | 否 | 是 |
| 视频画面、声音输出与播完事件 | 否 | 是 |

日常回归走无头；平台与外设相关的能力仍以有头探针为准。

### 实用提示

- 真实游戏启动日志可达数十 KB，运行加 `--loglevel=warn` 能明显减少噪声并加快启动。
- `--rpc=stdio` 下引擎日志全部走 stderr，从命令行解析后即生效（含归档校验）。
  客户端必须持续排空 stderr，否则管道写满会让引擎卡在写日志上；
  `krkr2_headless.HeadlessClient` 已用后台线程处理。
- 无头运行同样要在隔离副本里进行：`System.exePath` 指向项目目录，存档与游戏自写的
  绝对路径都会落在那里。

### 测试库

`tests/smoke/core/krkr2_headless/` 是协议的 Python 封装，不依赖引擎头文件或显示服务器：

```python
from krkr2_headless import HeadlessClient

with HeadlessClient(exe, game, seed=0) as client:
    client.wait_for_layer("title")
    client.click_layer("start")
    client.step(30)
    client.wait_text("……")
    assert client.frame_hash() == expected
```

客户端默认追加 `--headless`；传 `windowed=True` 时保留真实窗口（引擎仍只在命令到来时
推进），用来验证窗口像素截图、原生对话框或视频画面。

提供 `step`/`state`/`text`/`hit`/`click`/`key`/`screenshot`/`eval`/`wait_text`/
`wait_stable`/`quit`，以及在图层树上工作的 `find_layer`（累加父级偏移得到窗口坐标）、
`layer_names`、`wait_for_layer`、`click_layer`。`Recording` 把命令序列连同每步的帧哈希
存成 JSON，`replay` 重放并在第一处不一致时报出步骤。
命令单元测试：`python -m unittest tests/python/smoke/test_headless_client.py`。

### MCP 服务

`tests/smoke/core/krkr2_mcp.py` 是 stdio 上的 MCP 服务，把工具调用翻译成引擎协议。
它自己启动引擎子进程，只走本机管道，不额外依赖任何包：

```sh
python tests/smoke/core/krkr2_mcp.py --engine <krkr2> [--game PATH] [--seed N]
```

工具为 `krkr2_start`/`step`/`state`/`layers`/`hit`/`click`/`key`/`wait_text`/
`wait_stable`/`screenshot`/`eval`/`quit`。`krkr2_state` 默认不返回图层树，
`krkr2_layers` 返回扁平的名字与绝对坐标，截图需显式请求并可降采样——默认返回量小，
避免把调用方上下文撑爆。`krkr2_eval` 执行任意 TJS。引擎侧没有开关或门控，所谓"只在测试环境启用"只是部署约定，
不要把无头协议暴露给不可信的调用方。

### 双脚本后端逐帧对拍

`tools/trace/headless_diff.py` 让两个脚本后端的引擎构建跑同一命令序列，每步等画面静止后比较帧哈希，
在第一处不一致时给出双方的哈希、剧情文本与图层几何：

```sh
python tools/trace/headless_diff.py \
    --left out/macos/tjs2-current/bin/krkr2 \
    --right out/macos/ciallang/bin/krkr2 \
    --game out/game-smoke/run-01 --frames 300
```

退出码 0 表示全程一致，1 表示分叉，2 表示一侧启动失败。
这只是"外部可观察状态"的对拍，不比执行轨迹；需要定位到具体函数调用时用前面的
`diff_exec_trace.py`。

## 游戏副本与心跳

这一节是**有头**启动检查：它按真实时间等待、靠钩子写文件回报状态。
无头回归用[真实游戏冒烟](#真实游戏冒烟)——协议直接读 KAG 位置、图层树与帧哈希，
不需要安装钩子，也不需要按秒等待。两者共用"隔离副本"这一前提，但准备方式不同：
无头用 `headless_game_smoke.py prepare`（不装钩子），有头用 `game_smoke.py prepare`（装钩子）。

在已有完整游戏目录之外准备全新目录：

```powershell
python tests/smoke/core/game_smoke.py prepare D:/games/example out/game-smoke/run-01
python tests/smoke/core/game_smoke.py run out/windows/debug/bin/krkr2/krkr2.exe out/game-smoke/run-01 --seconds 25 --launch-style game --probe-engine-args
```

`prepare` 复制 XP3 和兼容 patch，不复制 savedata，记录 SHA256，安装自编 `AfterStartup.tjs`。
源目录若已有该钩子则拒绝，需要显式设计组合顺序。
钩子在真实 startup 返回后记录 KAG、脚本位置和 Timer 心跳，不修改原 startup 或归档查找顺序。
运行目录不可重复使用，控制器拒绝旧状态和请求。

`--launch-style game` 使用 `--game`；`xp3` 使用 `--xp3`，默认 `legacy` 保留位置参数路径。
`--target directory` 显式测试目录入口，否则有 `data.xp3` 时工具可自动选择该归档。
`--engine-arg=-name=value` 可重复；`--probe-engine-args` 通过真实 `System.getArgument`
检查中文、重复覆盖、等号、空值和默认 yes。
实际入口语法见 [Desktop 启动](../subsystems/desktop-cli.md)。

报告包括 exe/hash、命令、PID、状态序列、退出码、期限时存活状态和 `forced_stop`。
游戏 smoke 在期限后结束自己启动的进程，通过只表示该报告中的 KAG/心跳/参数条件满足。
标题画面、剧情输入、音视频、存读档和正常退出需要各自的实际证据。

当前引擎的 `System.exePath` 指向项目目录，默认 savedata 也在项目目录；
游戏自定义的绝对写入路径仍应单独核对。

## 当前桌面宿主验收

桌面探针覆盖 Windows（`sdl_windows_repro.py`）与 Linux（X11/Wayland 的 `sdl_*_repro.py`）；
macOS 目前没有原生输入/窗口驱动（见 [drivers/macos](../../tests/smoke/drivers/macos/README.md)），
有头验收需人工操作，或改用无头协议的范围。Android 见 [Android SDL3 宿主](../subsystems/android-sdl3.md)。
使用全新输出目录，记录实际 exe 和场景 SHA256、构建 scope、UI 驱动开关及退出状态。
游戏副本心跳只证明相应脚本阶段仍运行，不证明完整剧情或正常退出。

Windows 使用系统输入、菜单、文件对话框和真实窗口截图：

```powershell
python tests/smoke/repros/sdl_windows_repro.py out/windows/debug/bin/krkr2/krkr2.exe out/game-smoke/native-windows-01
```

该工具使用自制场景和 Win32 SendInput，验证切焦、最小化恢复、菜单、消息框、文件选择、
关闭否决与接受。需要交互式桌面和 Pillow；不启用组件驱动。
报告须要求所有事件与路径正确、`forced_stop=false`、退出码 0，并实际查看截图。
命令和范围见[Windows SDL3](../subsystems/windows-sdl3.md)。

Linux 的原生窗口/对话框 X11 验收脚本与 KAG 存读档、音视频探针已移除；Linux CI 只运行 CTest、
`cli_smoke.py` 与 `imageops_repro.py`（GPU-only 单一 `hardware` 配置，在 Mesa lavapipe 下运行；不再传
`--renderer`/`--profiles`），不使用商业素材作为公共 CI 输入。相关背景见
[桌面运行时](../subsystems/native-runtime.md)及 `.github/workflows/tests.yml`。

## 解包目录运行与热补丁

引擎运行期的存储就是普通文件或 XP3。把游戏的全部 XP3 解包到一个目录后可以直接用
`--game <目录>/` 运行，不需要重新打包；修改脚本后重启进程即可验证，适合反复插装定位。
`game_smoke.py prepare` 只复制 XP3，不适用于已经解包的目录。

先构建解包工具，命令见[仅构建 XP3 解包工具](building.md#仅构建-xp3-解包工具)。
macOS Debug 产物为 `tools/bin/mac/dbg/xp3`，`xp3 -o <输出根> a.xp3` 会写到
`<输出根>/a/`，需要按下面的布局搬运。

目录布局要还原 `data.xp3` 中 `system/Initialize.tjs` 的 auto path 注册
（`Storages.addAutoPath`，后加入者优先）：

- `data.xp3` 内容放游戏根：宿主把 data 归档根当作存储根，`system/`、`sysscn/`、
  `image/`、`startup.tjs`、`AppConfig.tjs` 都在这一层；
- `video.xp3`→`video/`、`sound/`→`sound/`、`bgm/`→`bgm/`、`fgimage/`→`fgimage/`、
  `bgimage/`→`bgimage/`、`scenario/`→`scenario/`、`voice/`→`voice/`、`main/`→`main/`、
  `evimage/`→`evimage/`，对应 `useArchiveIfExists` 的归档前缀；
- 游戏自己的 `Storages.tjs` 会继续给 `fgimage/角色名/`、`voice/缩写/` 等子目录加
  auto path，立绘定义 `*_info.txt` 就在这些子目录里；
- `patch.xp3` 内容放游戏根（它覆盖同名脚本和场景），原目录的 `patch.tjs` 也保留；
- 不在 `Initialize.tjs` 的 `useArchiveIfExists` 列表里的 XP3 不会被挂载，是否解包以
  实际启动日志的挂载列表为准。

脚本通常是 UTF-16LE（带 BOM）或 CP932，热补丁要按原编码保存。游戏根路径优先级最低，
`system/` 等子目录路径在其后加入；目录模式没有 `patch.xp3` 的自动前缀，覆盖文件放
游戏根或对应子目录。已有 `startup.tjs` 的解包目录可用 `--target directory` 显式指定。

插装只改 `out/` 下的一次性副本；先用 `dm()`/`Debug.message` 小范围打点，定位后移除，
不要把商业素材或临时插装提交。

## 双脚本后端差分定位 Ciallang/TJS2 语义差异

真实游戏出现“TJS2 正常、Ciallang 报错/显示异常”时，不要先改游戏脚本；用**同一份解包
目录 + 同一套插装 + 两个后端各跑一次**，对比同一剧情位置的运行数据，能最快锁定是语言/
标准库/宿主桥接的哪一处语义不同。用于 Ciallang 后端排查；TJS2 参考宿主可执行文件在
`out/macos/tjs2-current/bin/krkr2`，Ciallang 在 `out/macos/ciallang/bin/krkr2`。

1. 按上一节解包游戏目录（只改 `out/` 下的副本，不写原始游戏）。
2. 在副本的 `AfterStartup.tjs` 里加 Timer 自动化，避免人工点击误差：
   标题阶段调 `kag.process("custom.ks", "*tsel_game")` 进入 START 流程；剧情中
   `kag.conductor.status == kag.conductor.mWait` 时 `trigger("click")` 自动推进，
   并用 `global.dm("POS " + curStorage + ":" + curLine)` 记录进度。
3. 在两个后端都会执行的脚本位置加同样的 `global.dm(...)` 打点，打印函数名、入参和
   关键成员的类型+值（例如 `typeof _disp + ":" + _disp`）。注意 `KAGEnvImage` 自带
   同名 `dm()` 方法，类内裸 `dm(...)` 会被它拦截且默认静默，插装必须写 `global.dm(...)`。
4. Ciallang 侧可叠加诊断环境变量（见 `external/Ciallang/doc/faq.md`）：
   `CIAL_TRACE_MEMBER=名字列表`、`CIAL_TRACE_CALL=函数名`、
   `CIAL_DUMP_FUNC_SOURCE=xxx.tjs`；开启后原生异常会打印调用栈各帧局部变量，
   可直接看出“哪个变量是 void / 哪个成员读空”。
5. 让两个后端跑到同一剧情位置（用 `POS` 行对齐，不要按时间对齐），对同一段日志做
   `diff <(grep '关键字' a.log) <(grep '关键字' b.log)`；第一处数值/类型分叉就是候选差异。
6. 把分叉收敛成 `tests/unit/core/tjs2/` 下的最小自检用例（先确认 TJS2 语义），修 Ciallang 语言/
   标准库/桥接实现并补回归；不要用“游戏特例”或改游戏资源绕过。
   若两侧数据一致但 Ciallang 仍异常，再转向宿主事件、对象生命周期或图层时序。

本轮实例：同一 `[佐奈 ...]` 标签在 TJS2 日志为 `_disp=Integer:1`、setter 收到
`v=Integer:4/5`，Ciallang 为 `_disp=void`、setter 收到 `v=void`，由此收敛出
“类静态成员未沿基类链解析”；另一处 `getPropInfo` 缺名返回 void 被读成 Integer 1，
收敛出“隐式 void 返回漏补”。两处都先写成 `tests/unit/core/tjs2/` 用例再修实现。


### 不指定脚本/函数的最小差分抓取

不想逐函数插装时，只在 `AfterStartup.tjs` 里写一个通用 Timer 即可得到“按剧情行对齐”的
运行数据：每次 `kag.conductor.status == kag.conductor.mWait` 时先把
`kag.conductor.curStorage + ":" + curLine`、`kag.fore`/`kag.back` 的
`base/layers/messages` 参数，以及 `global.world_object.env` 的 `layers`/`characters`
（`disp/pose/dress/face/xpos/ypos/level`、`targetLayer.visible/opacity/left/top`）逐行
`global.dm("DUMP " + ...)` 到日志，然后才 `trigger("click")`；每隔若干行再用
`kag.lockSnapshot(); kag.snapshotLayer.saveLayerImage(path, "bmp"); kag.unlockSnapshot();`
保存一帧。两个后端跑同一份目录后，按 `DUMPLINE` 分组 diff 文本、按 `snap-l<行>.bmp`
做像素 diff，第一处不同就是候选差异，不需要知道任何函数名。

注意：`kag.snapshotLayer` 是转场用的快照层，可能保存的是转场开始时的画面而不是最终
合成画面（本轮曾在 Ciallang 侧长期看到标题层残留、TJS2 正常，而脚本可见的
`layers/messages/characters` 参数逐行完全一致）。出现这种“文本状态一致、快照图片差异大”
时，必须再用真实窗口截图（CUA / 宿主截图接口）或把当前 `fore.base` 复制到可保存图层后
复核，不能直接把 snapshotLayer 的差异当成最终画面差异。当前 macOS 桌面处于锁屏时
无法做真实窗口截图，这类复核要等解锁后再做。

## 执行轨迹差分（函数入口/返回、内置调用、条件分支）

状态/截图差分只能看到“结果不同”；要定位到“哪个函数第几次调用、参数值/返回值的类型和值、
哪个条件分支走向不同”，打开执行轨迹对拍：

- Ciallang：`CIAL_TRACE_EXEC=1`（`CIAL_TRACE_EXEC_LIMIT=N` 默认 20000 条事件，
  `CIAL_TRACE_EXEC_SOURCE=<源码名子串>` 只记录调用方在该源码里的事件）；
- TJS2：`TJS_TRACE_EXEC=1`（`TJS_TRACE_EXEC_LIMIT`、`TJS_TRACE_EXEC_SOURCE` 同名含义）。

两个后端都会把事件写到 stderr，单行格式：

```
[cial-exec] C <seq> <文件:行> n=<函数名> argc=<n> this=<接收者> args=[<类型(值)>, ...]
[cial-exec] R <seq> n=<函数名> v=<类型(值)>
[cial-exec] N <seq> <文件:行> argc=<n> args=[...]        # 内置/宿主函数调用前
[cial-exec] N <seq> r=<类型(值)>                         # 内置/宿主函数返回
[cial-exec] B <seq> <文件:行> taken=<0|1> cond=<判定值>
[tjs-exec] C/R/B ...                                      # 字段同上，TJS2 不区分 N（原生调用也记 C）
```

用统一工具对拍（会忽略函数名/接收者等引擎特有字段，把 Ciallang 的 N 事件归并成
C/R 以与 TJS2 对齐）：

```sh
python3 tools/trace/diff_exec_trace.py cial.log tjs2.log          # 默认比较
python3 tools/trace/diff_exec_trace.py --keep-names cial.log tjs2.log
```

输出前若干处分叉（事件序号、双方事件、上下文），退出码 0 表示归一化后一致、1 表示分叉、
2 表示输入没有轨迹事件。轨迹的“第几次调用”按事件序对齐，不需要人工指定脚本或函数。

为了可重复，建议用 `*_TRACE_EXEC_SOURCE` 把轨迹限制在一段确定性的脚本窗口内，例如
`out/game-smoke` 副本里 `AfterStartup.tjs` 末尾放一组纯函数/类调用，两个后端各跑一次：

```sh
CIAL_TRACE_EXEC=1 CIAL_TRACE_EXEC_SOURCE=afterstartup ./krkr2 ... --game <dir> 2> cial.log
TJS_TRACE_EXEC=1 TJS_TRACE_EXEC_SOURCE=afterstartup ./krkr2 ... --game <dir> 2> tjs.log
python3 tools/trace/diff_exec_trace.py cial.log tjs.log
```

窗口开关：两个引擎都把 `global.__traceExecActive` 当作总开关——脚本在前后的剧情位置
`global.__traceExecActive = true/false`（或 `[eval exp="..."]`，注意 KAG 的 eval 标签返回值
在 TJS2 下可能报类型错），只在窗口内记录，避免启动/定时器噪声。Ciallang 另有
`CIAL_TRACE_EXEC_ALWAYS=1` 跳过脚本开关；TJS2 默认不读脚本开关（实验性
`TJS_TRACE_EXEC_GATE=1` 会读，但当前经 global PropGet 读取会破坏执行状态，勿用于正式对拍）。

当前覆盖范围与已知缺口：Ciallang 记录脚本函数（含方法/构造器）的 C/R、核心 VM 路径的
内置调用 N、`Test`/`CompareTest`/比较指令 + 条件跳转的 B；TJS2 记录经 `CallFunction*`
的调用与 `VM_JF/VM_JNF` 分支，原生函数在 TJS2 侧与脚本调用同样记为 C。尚未记录：
Ciallang 通过“类对象/`new` 回落路径”与宿主桥接（`CiallangRuntime.cpp` 的 HostObject）
的调用，因此首次对拍通常在构造器或宿主内置函数处出现“Ciallang 少一条事件”的分叉——
这是覆盖缺口而不是脚本语义差异，补上对应路径后再看第一条参数/参数类型分叉。

## 截图与像素

宿主截图应来自实际窗口或 SDL3 宿主截图接口；KAG `snapshotLayer` 只覆盖游戏合成层，
不能证明窗口边框、原生菜单/对话框或独立视频视口正常。
采集失败要保留失败记录，不能用旧图或模拟回调代替。
无头宿主的 `screenshot` 直接写引擎软件帧（BMP，可整数降采样），只证明合成画面，
同样不能替代窗口截图。

ImageOps 自制场景使用正式 Layer 与插件（GPU-only 单一 `hardware` 配置，不传 `--renderer`）：

```sh
python tests/smoke/repros/imageops_repro.py /path/to/krkr2 out/game-smoke/imageops-01
```

检查缩放、模糊、仿射和透视结果、导出的图层及正常退出。`--capture` 仍需
`KRKR2_ENABLE_UI_TEST_DRIVER=ON` 的测试构建（需要实际窗口）；`--profiles`/`--software-texture`/
`--renderer` 已删除（t23/F2），Linux CI 在 Mesa lavapipe 下运行该探针。当前应用不注册旧 OpenGL
工厂；`pointer_repro.py`、`text_repro.py`、`interaction_repro.py` 等旧宿主工具不用于当前验收；
历史代码和证据只用于追溯，不表示当前宿主仍支持旧测试协议。

## 结果与调试

通用测试先核对实际注册，再使用 `--output-on-failure --no-tests=error` 执行。
编译通过、单元测试通过、原生交互通过和商业游戏兼容是不同结论，分别记录。
崩溃调查保留匹配的 exe/PDB、异常码、栈、dump 和失败前操作顺序；旧 RVA 不直接用于新构建。
原始日志、图像及 dump 放在忽略的 `out/`，notes 保留必要摘要与定位信息。
物理高 DPI、IME 候选窗、手柄、Wayland、移动端生命周期和完整剧情需各自专项验收。
