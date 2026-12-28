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
