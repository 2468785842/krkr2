# MotionPlayer 性能优化实施日志（2026-12-28）

本日志记录 [实施计划正文](2026-12-21-motionplayer-performance-roadmap.md) 的日期分段证据；
原始计时、截图与日志位于忽略的 `out/`。

## 2026-12-28 图层 ID 复用与遮罩结果缓存实验

- **图层 ID 复用（默认开）**：`ResourceManager` 释放的图层 ID 进入最小号优先的 free 集合；`activateMotion` 的所有调用方补传 `_resourceManagerNative`，修复子动画切换时旧节点 ID 只清节点未释放、导致每次重建树都换新 Layer 对象并使 SLA 复制缓存无法命中的问题。`SeparateLayerAdaptor` 与 `_accurateSlaCopyCache` 因同一序号复用旧 Layer，子动画（如睁眼/口型）的静态层也能复用。
- **遮罩结果缓存（实验开关 `KRKR2_MOTION_SLA_MASK_CACHE=1`，默认关）**：记录遮罩目标/遮罩图层内容代次、相对偏移与宽高；命中时跳过遮罩累加层重建与 `MaskAlpha`，目标被再次遮罩前先恢复干净底图。`[motion-stats]` 新增 `sla_reused_mask_items`。实验版在 nekopara-vol0 500–720 帧把 `sla_mask_us` 从约 2909 降到 1952、`sla_us` 从 8743.6 降到 7988.5，但开启时部分 KAG 场景的脚本时间线推进帧会随机前后偏移（遮罩关闭时固定为金标准哈希），默认关闭，后续需查明脚本时序耦合再决定是否启用。
- 验证（Windows x64 Release，dirty working tree）：`motionplayer_blink_tests` 89 项/33367 断言、`motionplayer_snapshot_tests` 4/4、`test_motion_ab` 12 项通过；`motion_sla_baseline.py` 默认/`KRKR2_MOTION_SLA_CACHE=0` 逐姿态截图与序列一致；`nekopara-vol0` 默认配置 10/10、checkpoint `6958fd36…`（遮罩缓存关闭路径连续 3 次一致）。未验证其他平台。

### 图层 ID 分配开销

- `ResourceManager.cpp` 从 1 连续发号，已发范围内未进入空闲集合的 ID 即为占用。去掉重复的占用哈希集合，释放时检查范围和插入结果，仍按最小号复用。
- Windows x64 MSVC /O2，提取申请与释放函数，连续 2 万轮每轮申请 64 个匿名 ID 再顺序释放，三次中位数 616 → 422 ms，校验和均为 41600000。仅衡量 ID 操作，未测游戏帧耗时。Release 两组测试分别通过 90 和 4 项。

### 5a 单源遮罩与绘制项索引

- `PlayerRenderTargets.cpp`：单个有效遮罩完全覆盖目标且图层不同时，直接按相对位置调用 `MaskAlpha`，沿用 128 阈值。多源、局部覆盖和自引用保留透明临时层。按绘制遍次复用临时向量，仅诊断时记录被遮罩项集合。实验结果缓存仍默认关闭，开启时对同时用作遮罩源的目标先恢复干净像素，避免前向引用读到上次的遮罩。
- `PlayerRenderItems.cpp`：用本地节点下标查找绘制项，逆序建立按可见祖先分组的链表，保留稳定排序后的候选顺序及重名节点首项，避免每个复合层扫描全部绘制项。临时存储随节点和绘制项数线性增长，尚未测稀疏场景内存。
- Windows x64 Release，隔离副本，加入绘制项索引前两对反序 A/B，500–720 帧各 221 帧。关闭/开启直接裁剪的 `sla_mask_us` 均值分别为 3022/1377、3007/1372；第二对全程 3680 次合成中 2587 次改用直接裁剪。四次均通过 10 步且三张 BMP 一致。只说明局部计时，没有五对关闭统计的整帧结论。
- 加入索引后，开启统计的一次回放第 7 步区域哈希为 `328a1b75…`，预期 `6958fd36…`。首个 motion 计数差异在第 621 帧，复制数 59→20，复用数 0→39，尚未归因。关闭统计连续三次默认路径均通过 10 步且三张 BMP 相同，未改黄金。公开夹具旧版与新版 80 个帧哈希、6 张 BMP 相同，但两版均有换姿哈希仅 4 种、遮罩形态仅 3、缺少捕获日志三项失败。Release 单测 91/91、快照 4/4、Python motion_ab 12/12。其他平台未验。
- 仍待完成：持久化绘制指令、局部上传和相邻批次合并。上述索引只在当前准备阶段有效。

### 2026-12-28 语音停止时序与遮罩复用复验

- 隔离副本中相同输入、种子 0、虚拟步长 16 ms。两次脚本探针均在 8560 ms 收到语音开始，`extractDelay("vlstop")` 分别在 9856/9920 ms，下一次 `envupdate` 在 9872/9936 ms，恰好对应 617/621 帧。两次 `updateAction` 仍按相同虚拟时钟推进。差异在绘制前已经出现。
- `WaveImpl.cpp` 的播放线程按墙钟休眠，解码线程还可能在快速推进时来不及填入下一块。静音虚拟路径改由宿主混音前轮询上一帧位置、同步按需解码，末尾没有有效块时只等待队列排空。实体设备路径不变。探针中两条语音均在 9920 ms 停止，9936 ms 触发更新。没有修改黄金。新增 1312.5 ms 静音夹具对照，验证跨首批四个缓冲、分批推进、尾块和停止帧。
- Windows Release 真实场景遮罩缓存开关交替 6 次，均通过 10 步且三张 BMP 与基线相同。开启后全程 3680 项中复用 1080 项。已默认开启，`KRKR2_MOTION_SLA_MASK_CACHE=0` 可关闭。后续关闭统计的五对回放也均通过，最后一对与编译重叠，前四对墙钟区间重叠，不能据此宣称稳定整帧提升。
- 5a：有序表按序号转移节点，局部坐标改用原始点数组交换，不再复制成扁平数组。当前精确 SLA 每项仍对应独立图层和目标，不能直接合并不同目标的提交。局部上传、合批及其他阶段仍需独立测量。
- 参数绑定：批量写入时按当次子实例与粒子生成参数反向索引，合并全名和后缀命中，保留访问次序和失效次数。500–720 帧开启/关闭均通过黄金，`bind_us` 均值 614.6/883.2（单对）。此索引不允许跳过物理或脚本事件。
- 本地 Release 92 项 MotionPlayer、4 项快照、12 项 Python motion_ab、7 项无头确定性检查通过。未跑其他平台本地构建。早期公开夹具的三项结构性失败仍单独跟踪。

### 选帧区间缓存与独立曲面网格并行

- `PlayerUpdateLayerEval.cpp` 的 `selectEmoteNodeFrames` 对同一帧列表/根层列表/数量/节点类型缓存
  有效时间区间 `[begin, end)` 的 `(current, next)`；区间外或输入变化时重扫，保留乱序、重复
  key 与末尾空 key 回退语义。`KRKR2_MOTION_SELECTION_CACHE=0` 恢复逐次扫描。
- `PlayerUpdateGeometry.cpp` 用 `appendSurfaceKey` 链前缀摘要与 `surfaceKey` 计算网格/形状缓存键；
  节点数至少 12、非物理锚点预遍且线程数大于 1 时，把独立网格收集为 `GridJob`，经
  `imageops::ForRanges` 最多 4 个区间并行 `buildSubdivMesh`，主线程按原节点顺序写回缓存与
  `gpuSurface`；`KRKR2_MOTION_PARALLEL_GRID=0` 恢复串行。`ImageOps` 新增公开 `ForRanges`，
  `ForRows` 复用同一调度池。
- 验证（Windows x64 Release，dirty working tree）：`motionplayer_blink_tests` 94 项/33526 断言、
  `motionplayer_snapshot_tests` 4/4、`test_motion_ab` 12 项通过；`motion_sla_baseline.py` 默认与
  两开关关闭的 12 张 BMP 哈希一致；`nekopara-vol0` 默认与两开关关闭均 10/10、checkpoint
  `6958fd36…`、3 张 BMP 逐字节一致。两对反序 A/B（500–720 帧）`geometry_us` 均值
  5346/6098 与 5159/6092（约 −12%/−15%，中位数 6327/7895、6321/7846），`update_us` 中位数
  30277/31719 与 30211/31761；`selection_us` 单对 3253/4146（约 −22%，中位数 3323/4309）。
  仅为主线程局部计时，未做五对整帧统计，其他平台未验证。

### 变量名数组按需创建

- 基于 `4da6ec82` 的 dirty working tree。[测量报告](../../../reports/2026-12-28-motion-variable-keys.json)
  记录构建身份、输入、命令与各轮数据。重载子动画时会为未读取的变量名逐个调用 TJS Array.add。
  `PlayerCore.cpp` 改为同步时保留有序标签，首次读取才创建数组。保留独立副本以维持按名称卸载后的可见值，
  不跨播放器或重载共享可写数组。选择器同步、建树、时间线与事件仍立即执行。
- 公开夹具只在末尾读键时，重复绑定的耗时明显下降。真实游戏五对关闭统计的完整回放中四对更慢；
  两对分批交替推进的主机墙钟一快一慢，进程 CPU 时间均略降。保留局部优化，不据此推断整帧提速。
  下一步优先分解强制重载的时间线初始化与参数表解析，不放宽重载条件。
- Windows Release 的 MotionPlayer CTest 与 Python motion_ab 通过。标准隔离回放步骤和 BMP 一致，
  交替推进的批末哈希一致。公开 SLA 探针新旧版逐帧哈希、截图一致，两版仍因换姿哈希数量、
  遮罩形态和捕获日志断言失败，未改黄金。窗口、其他平台和完整内部状态未验。

### 强制重载分项计时与图层默认值缓存

- 基于 `4da6ec82` 的 dirty working tree，起点含上轮 `variableKeys` 改动。
  [测量报告](../../../reports/2026-12-28-motion-reload.json)区分原始对照、仅加计时和最终构建。
  [分项口径](../../../../docs/guides/game-testing.md#motionplayer-逐帧统计)覆盖
  `Player::onFindMotion` 中带 `PlayFlagForce` 且找到快照的路径。
- 两次基线中建树都占重载时间的一半以上。优先缓存只读 PSB 图层数值，另合并重复的动作名转换与
  时间线查表。保持重载条件、图层 ID 分配、参数重绑、子播放器创建与时间线初始化。
  见[加载与初始化](../../../../cpp/plugins/motionplayer/docs/MOTIONPLAYER_ARCHITECTURE.md#41-加载与初始化)。
- Windows x64 Release 的 MotionPlayer CTest、关闭缓存的重载用例和 Python motion_ab 通过。
  隔离场景标准回放的步骤、截图与逐帧结构计数一致。五对独立进程中建树占比均降低，
  重载总时长的中位数基本持平。两对同二进制按批交替推进时，建树和重载总时长都下降。
- `motion_ab.py` 真实无头回放的旧版、重复旧版和新版状态文件 SHA-256 都为 `7a09947e…`，
  第 840、1740 帧哈希和 BMP 一致。公开夹具 `--costs` 跨构建对照通过，旧版省略重载字段。
  关闭诊断的五对分批推进中，各轮平均帧时的中位数略降，P95 和进程峰值工作集的中位数增加。
  同二进制开关缓存时峰值变化方向不一，尚未归因。不据此认定整帧提速。
- 逐帧读回另有波动。首对第 503 帧哈希不同，补测同帧 BMP 一致。第 501–540 帧逐帧补测时，
  旧版、新版关闭和开启缓存均出现局部像素差异，旧版重复运行在第 517 帧也有差异。
  未改黄金。下一步固定该段输入，在旧版重复捕获并对照绘制指令与资源内容，区分状态与像素差异。
  窗口、其他平台与其他真实场景未验。

### 加载期依赖、持久化绘制项与独立角色投影

- 起点为同一提交上包含上一节重载优化的工作树。见[分项与回放报告](../../../reports/2026-12-28-motion-optimization.json)、
  [插件架构](../../../../cpp/plugins/motionplayer/docs/MOTIONPLAYER_ARCHITECTURE.md)与
  [开关及统计](../../../../docs/guides/game-testing.md#motionplayer-逐帧统计)。
- 2a 在快照解析完成后编译时间线、参数默认值、图层范围及参数消费者，强制切换时重置实例状态。
  预测脏集只作跟踪。Windows x64 Release、Vulkan、同二进制开关依赖编译交替推进两对，
  500–720 帧每次 2,150 次强制重载。每帧重载均值分别从 1,045 降至 881 微秒、
  从 1,253 降至 1,046 微秒。时间线和参数解析均下降，建树未下降。未单独测量加载期编译成本。
- 5a 复用排序前的绘制项槽和局部几何。清理旧脚本引用时允许终结回调清空缓存。
  同一 SLA 换写入者时失效复制和组合缓存。样本窗口复用 95,844 个槽、49,135 条局部命令，
  未命中相邻网格合并。4 仅并行同一根播放器下的独立角色网格投影，共调度 1,163,721 个顶点。
- 3b 复用已完成的短插值批次和未变化的零步物理读回，网格计算按唯一点分派。
  CPU 仍保留完整几何。局部上传在两个稀疏网格样本中合计上传 112 字节，逐像素对照通过。
  5b 只缓存透明底遮罩组。首次即存位图时，样本窗口 294 次存入、257 次淘汰、3 次命中。
  改为重复出现再存后，3 次存入、无淘汰、无命中。组缓存和局部上传均默认关闭。
- 6 实验按目标坐标下 0.25 像素的几何误差选择网格密度，默认关闭。没有降低脚本或物理更新频率，
  未做动画烘焙、降频插值或按整帧预算切换档位。
- MotionPlayer CTest 127 项、回退路径 12 项、Vulkan 默认与实验配置各 3 项、
  Python motion_ab 12 项通过。标准回放的步骤、逐帧结构计数和三张 BMP 一致。
  公开夹具跨构建对照通过。真实无头回放 43,520 条状态记录逐字节一致，840、1740 帧画面一致。
- 第 501–840 帧关闭统计，按 10 帧交换进程先后顺序做五对。各轮平均帧时的中位数
  30.535 → 30.842 ms，两对较快、三对较慢。P95 中位数 46.565 → 46.195 ms，
  进程峰值工作集中位数 390.94 → 412.67 MiB。未证明整帧稳定提速。旧版重复运行有 18 个
  帧号的哈希不唯一，新版有 17 个，均在第 510–540 帧内。不能认定逐帧像素完全一致。
  另取旧版与默认新版各两次补抓，第 513、517 帧在两次旧版间各有 306、703 个像素差异。
  第 514 帧四张截图相同，未复现依赖开关对照时该帧的哈希差异。
- 单开自适应网格，在隔离副本用独立字段采样，没有覆盖默认黄金。相对最终默认构建，
  第 720、840 帧的 1280×720 截图分别有 3,559、4,248 个像素改变。未评定可接受的画质范围。
  后续优先核对逐帧差异、分开测各缓存的驻留成本。窗口、其他平台、其他真实场景及 GPU 独立耗时未验。

## 2026-12-28 七人同屏持续动画

- 基于 `3a9b32e6` 和本次工作区改动，见[同机测量](../../../reports/2026-12-28-seven-character-performance.json)。通过游戏的场景恢复入口加载七个角色，检查每个目标层及可见图像子层。加载和预热不计入稳定段。
- 窗口最终更新区域碎片导致 `InternalComplete2` 多次遍历同一批图层，重复提交小块混合。在没有转场时精确重分块，保持逐帧更新与绘制面积。曲面四角共用一次链遍历，SSE2 成对变换双精度采样点。
- 旧版重复回放画面一致。两轮交换启动顺序，所有配对均缩短帧时，检查点 BMP 和逐帧抽查均一致。峰值工作集略增，未区分临时纹理尺寸变化和进程波动。双人标准回放与转场探针通过。
- 新版 Tracy 采集的最后 60 帧中，扣除已标记的子区间后，主线程耗时前三为 `motion.geometry`、`motion.draw.sla` 和 `motion.selection`。三个检查点的帧哈希都与 Release 一致。
- 下一步优先分解动画推进中的选帧和几何，以及精确分层绘制的复制调用。无头吞吐不代表实际窗口帧率，本轮不关闭整体性能计划。

## 2026-12-28 七人场景三处热点复测

- 对照上一轮工作区 Release，沿用同一恢复入口与时间段，见[分项与整帧对照](../../../reports/2026-12-28-seven-character-hotspots.json)。
  初测与另一次回归部分重叠，最终整帧数据在其余构建和回归退出后重新采集。两个版本交替先后并反向启动。
- 选帧直接借用下一槽，图标尺寸和原点随资源视图缓存。计算曲面网格和编码参数时共用矩阵。
  首次分项测试未见几何稳定下降，随后按预计工作量动态分配网格，保留节点写回顺序。
- 精确分层绘制每帧提交大量不同的网格。设备缓存改为按哈希筛选后精确匹配，按使用顺序维护链表。
  容量淘汰分开统计在用和空闲字节，避免在缓冲回池时清空仍可用的条目。
- 反序分项对照中三处热点的平均耗时均有下降。绘制面积、节点数和网格顶点数逐帧相同。
  另将新版的并行网格和选帧缓存同时关闭，逐帧对照上轮默认配置，帧哈希一致。双人标准回放一致。
- 剩余开销包括分层绘制的网格复制和网格生成。下一步可测合并整层清屏与网格绘制，
  需保留局部裁剪、模板、透明色和写时复制语义。实际窗口、其他平台和完整剧情仍未验证。

## 2026-12-28 分层网格复制复测
- [七人场景对照](../../../reports/2026-12-28-seven-character-mesh.json)沿用上轮 Release。关闭 GPU 网格计算会改变预热帧哈希，未采用。
- 窗口派发允许重复入队。在派发期间停用合并会让整段样本都失去优化，最终只合并 GPU 清屏与网格绘制，保留两次图层更新通知。
- 同一二进制反序对照各 120 帧，平均每帧合并 205.53 次清屏。网格复制从 6.88 降至 5.44 毫秒，119 对更快。
- 新旧版关闭诊断各 360 帧，整帧均值从 78.94 变为 77.47 毫秒，10 批中 5 批更快。初测版数据单列，批间有波动。连续 240 帧哈希和 19 步回放一致。剩余耗时包括网格计算与命令录制。实际窗口、跨窗口转场及其他平台未验证。
- [窗口合成复测](../../../reports/2026-12-28-seven-character-composition.json)使用临时目标保留更新区空洞并在 Vulkan 上原地混合。每帧快照 1034 → 31 次，正反序 30 对批次有 29 对更快，仍未稳定达到 30 FPS。
- [首次出场与稳态复测](../../../reports/2026-12-28-seven-character-reuse.json)中，首次贴图省掉透明填充导致第 244 帧局部相差 1，已保留填充。另两轮逐帧调用该帧均值 5.08 → 4.29 秒，CPU 周期变化 -16.6%。另开帧诊断的两轮第 244 帧反而从 6.56 升到 8.80 秒。每轮出场 46 帧与 4464 条状态一致，另验稳态 240 帧和 19 步回放。
- [动作快照与贴图预热](../../../reports/2026-12-28-seven-character-preload.json)保留正常 GPU 上传顺序。提前上传和共享源图的试验改变了出场首帧的局部像素，已撤回。局部采样与锚点按不同条件复用，仍执行父级传播和物理积分。

## 2026-12-29 精确分层与动画批处理的离屏对照
- 基线 `bb5524b` 与本轮工作树。Linux、SDL 3.4.8、SwiftShader Vulkan。206 张变化网格和 31 次二值裁剪与基线逐目标一致。新增 35 层重叠与裁剪用例合为 2 批，期间无读回，另验透明像素局部复制、目标切换、脚本写入和整面覆写。独立混合对照 1874028 个像素无差异。更新区稀疏时可能更慢。
- 独立编译并运行网格与遮罩 6 项、MotionCompute 16 项、曲面和投影 18 项。七组各含一个变量和五个活跃控制器的合成测试中，每帧补间提交、等待、读取各 42 → 7 次，仍读回 168 字节，结果相同。物理初始化不再单独提交，需发布的通道仍同步读取。
- 全工程 CMake 配置缺少 FFMPEG，未验证完整窗口、真实游戏、物理 GPU 和其他平台。整图直绘和跨角色合成默认关闭。按[逐帧统计](../../../../docs/guides/game-testing.md#motionplayer-逐帧统计)核对三个模式的状态、图像和耗时，当前证据不能推断实际 UPS。

## 2026-12-30 动画时间轴计算重构

- 时间轴计算从 Player 帧推进与状态变更中拆出：新增 `MotionTimeline.h/.cpp`，提供无 Player
  依赖的普通/E-mote 时钟推进、控制轨重置与跨键、控制轨采样、主/差分通道混合及结束判定。
  新增 `PlayerTimelineControl.cpp`，承载状态写入、旧式控制动画器步进与终值写回编排。
- 移除无调用方的 `applyTimelineControlFrameCrossing`、`stepTimelineControlAnimators`、
  `stepTimelineBlendAnimators` 与 `RuntimeSupport` 中的 `stepTimelines`，并合并重复的结束判定。
  `PlayerFrameProgress.cpp` 的 `applyEvalResultPostProcess` 改为调用共享混合与结束函数。
- 新增 `motion_timeline_test.cpp` 覆盖时钟环绕/钳制、零与正时长调度、控制轨重置与跨键、
  主/差分混合顺序和结束条件，并登记到 `motionplayer_varlist_seed_tests`。
- 控制轨装载期建立时间排序检查与 `lastContentBefore` 索引，有序轨道采样改为二分查找，
  乱序轨道保留线性路径；推进中复用标签并在压缩列表时移动字符串，输出表预留容量。
  新增索引与线性采样一致性用例，以及真实样本 PSB 的 5 ms 推进预算用例
  （Release 下另验 7 角色）。本机 macOS arm64 Release 实测单角色 0.34 ms/帧、
  7 角色 2.35 ms/帧，均低于 5 ms；Debug 单角色约 1.1 ms/帧，7 角色约 7.8 ms/帧，
  因此 7 角色预算只在 Release 构建断言。
- macOS arm64 Debug/Release 构建通过；MotionPlayer 三个测试可执行文件共 203 个用例通过
  （`motionplayer_varlist_seed_tests` 17、`motionplayer_blink_tests` 182、
  `motionplayer_snapshot_tests` 4）。未验证其他平台与真实游戏回放。

## 2026-12-30 七人同框动画耗时占比（本机 macOS arm64 Release 无头）

- 使用本地素材独立无存档副本，1280×720、seed 0，无头控制协议。标题后从正常入口自动推进剧情，
  在七名角色立绘同框段落停止点击，等待场景位置稳定后取连续 300 帧，独立重复 3 次。
  七人段落确认 7 个角色图层可见，共 255 个可见图像子层；三次起止场景位置一致。
- `KRKR2_FRAME_STATS=1` 三次均值：`frame_total` 59.40 ms；动画推进 `progress` 50.63 ms，
  占 **85.23%**；分层绘制 `draw` 4.88 ms，占 **8.21%**；推进+绘制合计 **93.44%**。
  推进内分项：`emote_logic` 0.55 ms（0.92% 帧）、`emote_prepass` 46.44 ms（78.18%）、
  `emote_final` 3.63 ms（6.11%）、`emote_finish` 0.003 ms；`selection` 1.24 ms（2.08%）和
  `geometry` 2.31 ms（3.88%）嵌套在推进内。分项不可相加。
- 推进内 90.03% 时间落在 `emote_prepass` 的 `motion_gpu_wait`：45.58 ms/帧，占整帧 **76.73%**。
  每帧 7.13 次 MotionCompute 提交与 7.13 次等待，七名角色各一次；时间轴逻辑本身仅 0.55 ms/帧。
- 仅本机 macOS arm64 Metal 无头统计，不含真实窗口事件等待与呈现；日志计时含诊断开销，
  未测试其他平台、真实窗口或完整剧情。本段只采集占比，未改代码与画面黄金。

## 2026-12-30 七人同框动画优化到 5 ms 内

- 计划分三层：①小规模物理（≤96 状态记录）与补间批处理（≤64 项）在 Player 路径走 CPU 双精度，
  避免每帧小批量 GPU 提交/等待，`KRKR2_REQUIRE_MOTION_GPU=1` 保留原 GPU 断言路径；②默认启用
  12 Hz 分级视觉采样（`KRKR2_MOTION_VISUAL_HZ=0` 恢复逐帧精确），修复每帧 `setCoord`/
  `setRotate`/`setScale` 与同值 `setVariable` 反复 invalidate 的问题，`Hold` 帧跳过预遍和 Final
  的渲染相关求值并累计物理时间到下一采样帧；③保留时间轴/控制器/眨眼/事件/参数同步逐帧执行。
- `tests/smoke/games/nekopara-vol0/steps.json` 增加 132 次消息区点击（每次 8 帧）、180 帧稳定和
  `seven-characters` 截图，`eval` 记录到 `00_02.ks:348`，七名角色图层可见。
- 本机 macOS arm64 Release 无头七人场景 300 帧实测：动画推进 `progress_ms` 从基线
  50.63 ms/帧 降到 **2.98 ms/帧**（P50 2.92、P95 5.35、最大 9.13）；`selection` 0.54 ms、
  `geometry` 1.32 ms、`emote_logic` 0.47 ms、`emote_prepass` 0.51 ms、`emote_final` 1.99 ms；
  `motion_gpu_wait` 为 0；`visual_samples` 平均 1.71、`visual_holds` 5.29。三次复测均值稳定在
  2.98–3.02 ms/帧。七人同屏画面仍由 `steps` 截图确认；CPU 物理与降频视觉会带来像素差异，
  旧的逐帧精确黄金需以 `KRKR2_MOTION_VISUAL_HZ=0` 重采。MotionPlayer 三个测试可执行文件
  （17/182/4 个用例）在 Debug、Release 下全部通过。

## 2026-12-30 有头与无头瓶颈口径对照

- 同一 macOS arm64 Release 二进制、seed 0、默认 12 Hz 视觉采样与 CPU 小规模物理，
  七人同框 255 个可见图像子层，取稳定段第 1517–1816 帧共 300 帧。无头两轮与有头两轮
  均完成相同操作序列，场景位置 `00_02.ks:348`，7 名角色可见。
- 两轮计数一致：`sla_items=262`、`sla_copied_items=58.72`、`sla_reused_items=200.24`、
  `visual_samples=1.71`、`visual_holds=5.29`、`force_reloads=8.30`、`motion_gpu_waits=0`。
  `sla_copied_items` 与 `visual_samples` 相关系数约 0.94，每个采样角色约重拷 36–38 项，
  Hold 帧为 0；复制来自视觉采样帧上所有项目的局部几何变化，不是遮罩失效或资源重载。
- 无头（两轮范围）：`frame_total_us` 33.55–35.61 ms，`update_us` 33.44–35.50 ms，
  `progress_us` 2.74–2.98 ms，`draw_us` 5.95–6.38 ms，`command_acquire_us` 17.38–18.14 ms。
  无头没有呈现，帧背靠背提交填满 GPU 队列后阻塞在 `SDL_AcquireGPUCommandBuffer`。
- 有头（两轮范围）：`frame_total_us` 37.12–37.17 ms，`update_us` 7.87–7.93 ms，
  `present_wait_us` 29.11 ms，`progress_us` 1.37 ms，`draw_us` 2.19–2.21 ms，
  `command_acquire_us` 0.039–0.043 ms；`[frame-rates]` 约 25–26 fps/ups。
  有头在帧首等待上一帧 present fence，GPU 在这段时间排空；插件 CPU 计时随之变小，
  不能据此认定插件变快。实际帧仍由约 29 ms 的呈现等待决定。
- 有头整帧同时编码约 386 条混合命令、455 次 copy pass、489 次 draw 和约 31.8 MB 目标复制
  （无头约 39.1 MB，宿主整帧口径）。precise SLA 在 macOS Metal 上未走直接网格/批量合成：
  `sla_direct_grids=0`、`motion_deferred=0`、`motion_batches=0`，逐层引擎合成与每层目标快照
  是当前 GPU 侧主要工作量。Vulkan 的批量合成路径本次未测。
- 下一步优化有头呈现链路与精确 SLA：减少逐层目标快照与混合命令、减少每采样角色全量重拷或
  单次拷贝的 pass/提交数；保持逐帧计数、遮罩与像素对照。仅确认 macOS arm64 Metal 有头命令驱动，
  未验证自由运行窗口、其他平台及 Vulkan 批量路径。

## 2026-12-30 Metal 原地混合、精确 SLA 直绘与批合成

- 基于 `8a9f2b14` 的 dirty working tree，macOS arm64 Apple M3 Metal Release、七人同框场景。
  `SdlGpu.cpp` 在 Metal 支持 RGBA8 同时读写存储纹理时启用 `gpu_alpha.comp` 原地混合，
  `gen_shaders.py` 为 `gpu_alpha.comp` 与 `gpu_motion_batch.comp` 生成 MSL，并把 texture、sampler
  槽位重排为 SDL_GPU Metal 约定（首次生成的 MSL 顺序错误，`AlphaBlend` 像素对照失败；修正后
  与快照路径逐像素一致）。`MotionGpuRenderer` 的 grid/cut 管线改用 MSL；Metal 启用
  `krkr.mesh.uniform`，超过 4 KiB 的网格回退计算路径。`GetFullMeshTarget` 增加仅供精确 SLA
  内部项图层使用的重载，允许祖先仅有 `TransDest`（转场源）而无 `InTransition` 时合并清屏与直绘，
  引擎默认调用保持原约束。
- 同状态（262 项、58.72 次复制/帧）有头对照：基线 `frame_total_us` 37.17/37.12 ms，
  `update_us` 7.93/7.87，`present_wait_us` 29.11，`progress_us` 1.37，`draw_us` 2.21/2.19，
  `command_acquire_us` 0.039–0.043，`render_passes` 491.3，`copy_passes` 455.2，`gpu_draws` 489.1，
  `copy_bytes` 31.85 MB，`submits` 18.66，帧率 25–26。仅启用 Metal 原地混合：`frame_total_us`
  16.69 ms，`update_us` 5.76，`present_wait_us` 4.82，`present_us` 6.03，`copy_passes` 83.85，
  `render_passes` 119.97，`gpu_draws` 117.73，`copy_bytes` 3.16 MB，`submits` 18.66，约 60 fps。
  再启用直绘与批合成：`frame_total_us` 14.13 ms，`update_us` 6.61，`present_wait_us` 7.35，
  `render_passes` 118.45，`copy_passes` 32.53，`gpu_draws` 116.11，`copy_bytes` 3.16 MB，
  `submits` 12.95，`draw_batch_submits` 11.32，约 77–79 fps；`sla_direct_grids=50.05`、
  `motion_deferred=50.05`、`motion_batches=38.88`、`motion_batch_layers=217.99`、
  `mesh_compute_us=0`。`sla_items` 256 的另一轮状态帧时为 9.52 ms、约 97–99 fps，不与 262 项状态
  直接比较。无头优化后 `frame_total_us` 7.73 ms（旧 35.5），`update_us` 7.68，`progress_us` 1.49，
  `draw_us` 2.58，`command_acquire_us` 2.45，`render_passes` 117.79，`copy_passes` 34.68，
  `copy_bytes` 10.47 MB，`submits` 12.07，`sla_direct_grids=50.10`、`motion_batches=39.15`。
- 像素与回归：同一二进制关闭 `KRKR2_GPU_ALPHA_COMPUTE`、`KRKR2_GPU_MESH_UNIFORM`、
  `KRKR2_MOTION_BATCH`、`KRKR2_MOTION_SLA_GRID` 与默认配置的七人场景截图逐字节相同
  （SHA-256 `8c92abb6…`）；公开 SLA 夹具两侧 12 张 BMP 逐字节相同（夹具原有断言失败两侧一致，
  见上文）。场景逐次运行的帧哈希有两种既有变体、`sla_items` 偶有 256/262 差异，与本次优化开关
  无关；同状态对比已固定。仅验证 macOS arm64 Metal，未重跑 Vulkan、其他平台或真实自由运行窗口。
- 剩余热点：有头 `update_us` 约 6.6 ms 中 `progress_us` 1.9、`draw_us` 2.5、其余约 2.2 ms 引擎
  图层合成/提交；`present_wait_us` 约 7.4 ms。MotionPlayer 内精确 SLA 的 `sla_prepare_us`
  约 1.1 ms、`sla_copy_us` 约 0.74 ms（58.72 次/帧，仍随每帧视觉采样角色全量变化）、
  `sla_mask_us` 约 0.18 ms，是下一步削减对象。无头 `command_acquire_us` 仍 2.45 ms，对应 12 次提交。
- 最终构建复测（同状态 262 项、58.72 次复制/帧，起止帧哈希与基线一致）：有头
  `frame_total_us` 16.63 ms（p50 16.64、p95 16.97、最大 17.24），`update_us` 6.05，
  `present_us` 8.63，`present_wait_us` 1.87，`progress_us` 1.65，`draw_us` 2.39，
  `render_passes` 118.79，`copy_passes` 32.69，`gpu_draws` 116.67，`copy_bytes` 3.16 MB，
  `submits` 13.00，`[frame-rates]` 60 fps/ups；无头 `frame_total_us` 8.52 ms（p50 7.34、
  p95 16.12），`update_us` 8.47，`progress_us` 1.43，`draw_us` 2.73，`command_acquire_us` 3.37，
  `render_passes` 117.45，`copy_passes` 34.52，`copy_bytes` 10.47 MB，`submits` 12.01，
  `sla_direct_grids=50.05`、`motion_batches=38.88`、`motion_batch_layers=217.99`、
  `mesh_compute_us=0`。相对优化前有头 37.17 ms/25–26 fps、无头 35.61 ms，均有明显下降；
  有头达到 60 fps 呈现上限。MotionPlayer 剩余 CPU 大头是 `sla_prepare_us`（有头 1.13 ms）与
  每采样角色的 58.72 次/帧复制（`sla_copy_us` 0.65 ms）。
