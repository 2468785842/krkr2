# MotionPlayer 架构概览

> **文档索引：** [`README.md`](README.md)  
> **代码路径：** `cpp/plugins/motionplayer/`  
> **样本数据：** [`tests/unit/data/emote/e-mote3.0バニラパジャマa.json`](../../../../tests/unit/data/emote/e-mote3.0バニラパジャマa.json)（由同名 `.psb` 经 `psbfile` 导出，**非运行时格式**）
> **API 与脚本用法：** [`MOTIONPLAYER_API_GUIDE.md`](MOTIONPLAYER_API_GUIDE.md)  
> **PSB 字段字典：** [`MOTIONPLAYER_PSB_STRUCT.md`](MOTIONPLAYER_PSB_STRUCT.md)  
> **渲染调试：** [`MOTIONPLAYER_RENDER_TEST.md`](MOTIONPLAYER_RENDER_TEST.md)

---

## 1. 概述

MotionPlayer 是 M2 Inc. 为 KiriKiri / TVP 提供的 **Motion / E-mote** 插件在 KrKr2 中的实现。原版 Windows 上分为 `motionplayer.dll`（MTN 场景动画）与 `emoteplayer.dll`（PSB 立绘）；本仓库将二者 **合并为静态库** `motionplayer`，经 `krkr2plugin` 链入引擎。

| 产品线 | 文件扩展名 | 脚本播放器 | 典型用途 |
|--------|------------|------------|----------|
| **E-mote** | `.PSB` | `Motion.EmotePlayer` | 立绘、口型/眨眼、差分 Timeline、物理 |
| **Motion** | `.MTN` | `Motion.Player` | KAG `[motion]`、场景特效、按钮 Hit |

脚本按 **扩展名** 选择播放器，与 PSB 根字段 `object.*.type` 无严格一一对应（e-mote 3.0 常见 `type: 0` 仍走 `EmotePlayer`）。

---

## 2. 分层架构

以 E-mote 立绘为例，先区分三种容易混淆的“层”。

| 层次 | 数据 | 生命周期与用途 |
|---|---|---|
| PSB 图层定义 | `layerList`、`children`、`frameList` | 描述动作的层级、关键帧和资源引用 |
| 动画实例 | 每个 `PlayerRuntime` 的 `nodes` | 建树时生成 `MotionNode`，逐帧更新参数、累积变换和几何 |
| 引擎显示层 | TVP `Layer` 或适配器提供的绘制目标 | 接收图元，随后参与窗口合成 |

一张立绘的多个节点可以共同画到一个目标 Layer。节点还可能只提供变换、形状或蒙版。
排查时先看节点是否求出了正确位置，再看它是否生成了绘制项，最后确认绘制目标。

## 3. 源码导航

| 追踪对象 | 入口与职责 |
|---|---|
| 脚本调用 | [EmotePlayer.cpp](../EmotePlayer.cpp) 包装内部 `Player`，调整时间步并转发绘制请求 |
| 资源定义 | [ResourceManager.cpp](../ResourceManager.cpp)、[RuntimeSupport.cpp](../RuntimeSupport.cpp) 加载 PSB，建立模块对象与快照的关联 |
| 播放实例 | [Player.h](../Player.h) 保存播放器控制状态和物理实例，[RuntimeSupport.h](../RuntimeSupport.h) 定义 `MotionSnapshot`、`PlayerRuntime` 和绘制项 |
| 动作切换 | [PlayerCore.cpp](../PlayerCore.cpp)、[PlayerMotionLoad.cpp](../PlayerMotionLoad.cpp) 选择动作、建树、初始化变量 |
| 节点状态 | [NodeTree.cpp](../NodeTree.cpp) 构建 [MotionNode](../MotionNode.h)，[PlayerUpdateLayers.cpp](../PlayerUpdateLayers.cpp) 调度求值 |
| 帧推进 | [PlayerFrameProgress.cpp](../PlayerFrameProgress.cpp) 协调时间轴、控制器、物理、图层和事件；[MotionTimeline.cpp](../MotionTimeline.cpp) 负责时间轴时钟、控制轨窗口与输出混合的纯计算，[PlayerTimelineControl.cpp](../PlayerTimelineControl.cpp) 将结果写入 Player 状态 |
| 绘制 | [PlayerDrawDispatch.cpp](../PlayerDrawDispatch.cpp) 识别目标，[PlayerRenderTargets.cpp](../PlayerRenderTargets.cpp) 执行对应的目标路径 |

## 4. 运行时数据流

### 4.1 加载与初始化

1. `ResourceManager::load` 优先取匹配的预热快照，未命中时调用 `loadPSBVariant`。成功构造快照时返回其 `moduleValue()`。
   若快照加载失败，仍会尝试把 PSB 根对象转换为 TJS 值。因此拿到字典并不能证明动作可播放。
2. `lookupModuleSnapshot` 从模块字典的原生实例取快照。字典持有数据，播放器的原生句柄持有字典，
   数据只弱引用句柄。同路径重载会重新解析并更新别名。管理器清缓存不会撤销其他管理器、
   旧脚本句柄或播放器仍在用的模块。`ensureMotionLoaded` 和 `onFindMotion` 选择动作，
   当前资源保存在 `_runtime->activeMotion`。`addEmoteFile` 首次追加附件时分离当前播放器的资源表，
   原模块保留原始数据。更换模块或追加附件后，旧的源图和绘制缓存失效。
3. 播放路径先 `buildNodeTree()`，再 `initVariables()`。建树优先使用选中 clip 的非空
   `layerList`，否则使用快照的 `layerList`。节点与子实例的组织见第 5 节。

子动画可能逐帧重载同一动作。[PlayerCore.cpp](../PlayerCore.cpp) 在动作激活时保存变量名的有序副本，
立即同步选择器。脚本首次读取 `variableKeys` 时才创建 TJS 数组。同一次加载期间，重复读取返回同一
可修改数组。不同播放器或重新加载的动作各有自己的数组。按名称卸载资源保留已同步的变量名，
`unloadAll()` 则同时清除待读取的变量名和已创建的数组。

首次出场时，[PSBFile.cpp](../../psbfile/PSBFile.cpp) 在一次完整解包期间按索引查已读字符串。
同索引仍生成独立对象，数值数组分块按小端解码。[PSBValue.cpp](../../psbfile/PSBValue.cpp)
为新建的 TJS 数组预留容量，经原生 `Add` 维护闭包引用，字典沿用原顺序和对象绑定。
[PSBMediaRegistry.cpp](../../psbfile/PSBMediaRegistry.cpp) 为多个容器名收集一次资源列表，
再按容器顺序逐项登记副本。`scanValue` 在查找图层和时间线的同一次遍历中收集内嵌资源，
先保存路径，等字符串候选收集完再按原顺序追加。加载、初始化和第一帧绘制仍在调用线程同步完成。

[出场预热](../../../../docs/guides/game-testing.md#motionplayer-出场预热)由调用方提供下一场景的文件名。
[ResourceManager.cpp](../ResourceManager.cpp) 的 `preload` 私有地构造动作快照和有序媒体表，
`preloadTextures` 分批准备内嵌原色图。线程局部表仅持有管理器弱引用，按管理器登记顺序取用。
首次用同一路径加载时比较原始流和密钥种子，匹配后才登记媒体并交出字典。后续重载仍得到独立字典。
[SourceCache.cpp](../SourceCache.cpp) 先查外部覆盖，再使用当前资源视图的像素，最后查全局媒体别名。
贴图 CPU 像素提前初始化，首次绘制时保留源图透明填充与 GPU 上传顺序。着色使用独立副本，
追加资源时丢弃旧视图的预热结果。

切换 clip 会重新选择参数表和默认条目，同名动作换角色或子树已结束时也需重新加载。
带 `PlayFlagForce` 的重载仍会释放图层 ID，重置时间线、参数表和节点，再按当前 clip 建树。
若初始化已清空树，建树入口省略重复重置。编译和即时遍历都检查祖先路径与节点预算，
保留同一子树在不同位置的合法引用。脚本保留的子对象通过弱引用和资源代次核对父实例。
[NodeTree.cpp](../NodeTree.cpp) 为每个播放器保留上次强制建树时各非根节点的
`MotionNodeDefaults`。仅当遍历位置相同且弱引用仍指向同一个只读 PSB 图层字典时，
复用类型、变换顺序、网格和粒子等数值配置。标签、源引用、图层 ID、参数指针、父级设置和
子播放器仍按当前输入创建或绑定。换源或重排后逐项重新核对，缩短的树会截掉多余条目。
普通建树、显式重置动作或卸载当前资源会清除缓存。分项计时与开关见
[MotionPlayer 逐帧统计](../../../../docs/guides/game-testing.md#motionplayer-逐帧统计)。

`loadMotionSnapshot` 在解析 clip 引用和控制器后编译 [MotionDependencies](../RuntimeSupport.cpp)。
快照共享主时间线和差分时间线的初值、按 PSB 字典索引的参数元数据，以及各层的深度优先子树范围、
静态与动态候选列表、参数槽到消费者的反向索引。同一播放器重载相同快照可复用时间线容器，
播放时钟、混合动画、控制轨游标和队列仍重置。参数初值从当前实例的父子链取得。
建树核对图层身份、父下标和数量，未编译或结构变化时走动态解析。
[PlayerVariable.cpp](../PlayerVariable.cpp) 可选记录参数变动影响的子树及祖先。
无法确定间接输入或拓扑、资源、物理规则版本改变时，预测全部节点需要更新。预测不跳过求值。

### 4.2 每帧更新（E-mote）

`EmotePlayer::progress(dt)` 的输入单位为毫秒。经 `dt * DefaultSpeedRatio / _speedRatio`
调整后传给 `Player::advanceByMilliseconds`。以下是已识别为 E-mote 的动作进入
`advanceEmoteFrame` 后的顺序。其他动作及 `Motion.Player` 的入口见[推进专题](MOTIONPLAYER_PROGRESS.md)。

```text
毫秒 × 60 / 1000 → dtFrames
  → 推进播放时钟、Timeline、变量动画和控制器
  → 输出后处理、眨眼、参数同步
  → 应用整体变换补间，检查物理规则，取得求值计划
  → 按需预求值 → 更新摆动物理 → 再同步参数
  → Final 最终求值
  → calcBounds → dispatchPendingMotionEvents
```

路由与节点时间分开判断。`isEmoteLikeMotion` 选择求值路径。
`emoteUsesVariableTimeline` 根据实际变量表决定树的求值时间取 0 还是 `_clipClock`。
取 0 时 Timeline 和控制器仍能推进，参数变化会改变节点姿态。

[PlayerFrameProgress.cpp](../PlayerFrameProgress.cpp) 的 `advanceEmoteFrame` 保留脚本入口、步长检查和状态转储。
`advanceEmoteLogic` 先更新时钟与控制器，零步也做输出后处理、眨眼和参数同步。
`prepareEmoteLayers` 更新变换和物理规则，之后才检查求值计划。
`runEmotePrepass` 按需计算锚点和相机、积分并重新同步参数。
`runEmoteFinal` 按原顺序调度图层和子动画，`finishEmoteFrame` 在事件派发前更新边界。
参数同步把最近四级父对象放在栈上，更深层另存，查找顺序始终从根到叶。

时间轴计算与 Player 状态变更分开。[MotionTimeline.h](../MotionTimeline.h) / [MotionTimeline.cpp](../MotionTimeline.cpp)
提供无 Player 依赖的时钟推进、控制轨重置与跨键、轨道求值、主/差分通道混合和结束判定；
需要写变量或调度动画器的动作通过回调或由调用方执行。[PlayerTimelineControl.cpp](../PlayerTimelineControl.cpp)
编排普通、E-mote 与旧式控制时间线的推进，处理混合输出和结束时的终值写回。
`TimelineControlTrack::sample` 也在这里实现；装载期预计算时间排序和前一个有内容键的索引，
非递减时间轴用二分查找采样，乱序数据仍走线性路径。原有的无调用方时间线推进与跨键旧实现已移除。

#### 分级视觉采样

[MotionVisualCadence.h](../MotionVisualCadence.h) 默认以 12 Hz 运行分级视觉采样，
`KRKR2_MOTION_VISUAL_HZ=0` 恢复逐帧精确路径。
启用方式和统计字段见[游戏与交互测试](../../../../docs/guides/game-testing.md#motionplayer-分级视觉采样)。
时钟沿用传给 `advanceEmoteFrame` 的毫秒数，保留小数余量；根播放器以创建序号错开采样时刻，
一次调用最多做一次视觉采样决策。`Hold` 帧跳过预遍和 Final 的渲染相关求值，并把推进的物理
帧数累计到下一次采样帧一并积分；时间线、控制器、眨眼、事件和参数同步仍每帧执行。
子动画继承根的决策，子树可独立恢复实时求值，粒子分支总是走精确路径。

小规模物理规则（至多 96 个记录）和至多 64 项补间批处理在 Player 路径直接使用 CPU 双精度
计算并发布输出，避免小数据量提交 GPU 后的同步等待；更大的规则集或设置
`KRKR2_REQUIRE_MOTION_GPU=1` 时继续走 MotionCompute 的 GPU 管线。原始 `EmotePhysics`
单测调用默认不接受 CPU 快速路径，因此 GPU 管线断言保持原语义。

[PlayerUpdateGeometry.cpp](../PlayerUpdateGeometry.cpp) 只对 Final 中普通图标（类型 0、11）的非仿射细分网格尝试降频。
先查精确签名，未命中时检查上次可用的图源、帧槽、尺寸、原点和细分数。
直接参数驱动、参与遮罩或边界计算、带脚本层对象或地面修正的节点不能沿用旧网格。
任意角点在任一轴上偏移超过 2 个模型坐标单位或结果非有限时重算。
这个检查无法限制曲面内部的误差，绘制矩阵放大也会放大偏移。

沿用时仍计算当前锚点和脚本读取的四角，绘制使用同一次采样的四角、网格和 GPU 曲面程序。
精确网格签名保持不变。含沿用网格的播放器不发布可供下次跳过的 Final 结果。
直接求值和命中查询不继承上次降频决策。

### 4.3 物理与相机预求值

| 有启用的物理规则 | 相机速度非零 | Final 之前的求值 |
|---|---|---|
| 否 | 否 | 无 |
| 是 | 否 | `PhysicsAnchor`，可按锚点依赖范围裁剪 |
| 否 | 是 | `CameraPrepass` |
| 是 | 是 | `PhysicsAnchorAndCamera`，合并预遍历 |

以头发为例，头部在本帧移动后，物理需要先知道发根的新位置。预求值提供锚点，
`updateSwingPhysics` 采样后更新发链，再用 `writeEvalOutputValue` 写回控制变量。
参数重新同步后，Final 使用这些值计算本帧头发姿态。预求值不提交绘制。
物理专用预遍的曲面阶段在节点索引有效且规则标签一致时，按原节点顺序只访问
`physicsAnchorCache.closureNodes` 中的锚点，保留同名节点。索引不可用时仍按原路径遍历。
父级变换、相机约束和子动画的依赖处理保持原顺序。

- [PhysicsControl.cpp](../PhysicsControl.cpp) 管理规则、锚点和风。
  未由脚本提供规则时，动作切换会从快照取得 `bustRules`、`hairRules`、`partsRules`。
- [EmotePhysics::update](../PhysicsControl.h) 按 60 Hz 固定步积分，单次最多接收 15 帧，
  小数余量留到下次。胸部使用单点状态，头发和部件使用分段链，按规则处理外力、阻尼和约束。
- 仅在 `PhysicsAnchor` 且锚点依赖裁剪生效时，预遍历可以省去可见性、形状包围盒和形状几何等工作。
  联合相机预遍历需要单独判断，不能套用该条件。

### 4.4 绘制与合成

1. `EmotePlayer::draw` 转发给 `Player::drawCompat`，按普通 Layer、
   `SeparateLayerAdaptor` 或 `D3DAdaptor` 选择目标路径。独立层适配器可让立绘在独立目标上合成。
2. [PlayerRenderItems.cpp](../PlayerRenderItems.cpp) 收集 `PreparedRenderItem`，
   子 Player 在父级指定位置直接向根列表追加图元，按子树区间计算局部边界。
   调试日志需要逐层列表时保留原路径。普通节点的 `sortKey` 取 `accumulated.posZ`。
   `finishPreparedRenderItems` 先按键稳定排序下标，再按置换环搬移绘制项。
   相同键保留收集顺序。遇到 NaN 时先按原后序补齐子树排序，根排序完成后建立
   `parentItem` / `childItems` 关系。
3. [PlayerRenderExecute.cpp](../PlayerRenderExecute.cpp) 根据合成路径处理纹理、蒙版和混合，
   使用局部或世界网格调用 `MeshCopy`、`OperateMesh` 等接口。引擎后端见
   [渲染与呈现](../../../../docs/subsystems/render-presentation.md)。
4. 精确分层由 [PlayerRenderTargets.cpp](../PlayerRenderTargets.cpp) 维护脚本所见的子图层。
   [MotionGpuRenderer.cpp](../MotionGpuRenderer.cpp) 在引擎的 `SDL_GPUDevice` 上自建图形和计算管线。
   Vulkan 与 Metal 默认直绘每轴最多 24 点、总计不超过 512 点的兼容网格（Metal 的顶点 uniform
   推送上限为 4 KiB，超过时回退计算网格）。先在每个子层的局部坐标绘制，再用最多 15 张独立纹理
   通过 `gpu_motion_batch.comp`（Vulkan/Metal）按窗口层序合成。同一合成派发只计一次设备批次操作。
   换目标、上传、读回、释放纹理或提交时先结束待合成的批次。窗口裁剪或位置变化无需重新光栅化。
   脚本读取、遮罩或其他绘制可直接使用子层已有的像素。精确 SLA 的内部项图层在仅作为转场源
   （祖先有 `TransDest` 但无 `InTransition`）时允许合并清屏与直绘，更新通知仍在绘制后按原次数发出。
   `KRKR2_MOTION_BATCH=0` 关闭跨角色合成，`KRKR2_MOTION_SLA_GRID=0` 同时关闭分层网格直绘。
5. [MotionGpuGeometry.cpp](../MotionGpuGeometry.cpp) 处理 Layer、SLA、D3D 和 GLL 的仿射、四边形及网格。
   大网格与曲面程序经 `gpu_motion_mesh.comp` 在设备端生成顶点。非轴对齐的混合按原裁剪区先做透视采样，
   再由 [MotionGpuSurface.cpp](../MotionGpuSurface.cpp) 做整数混合（Vulkan 与 Metal 均生成并选择
   对应 SPIR-V/MSL 管线）。清屏、纹理复制、二值与连续遮罩、
   自遮罩和常用矩形混合也可由插件录制。所有 MotionPlayer 着色器源文件见 [shaders](../shaders/)。
6. 引擎负责纹理的写时分离、命令顺序和设备寿命。原生绘制仍发出图层更新通知。
   脚本可覆盖的 `operateAffine` 保持动态调用。硬件模板、部分缩小滤波、通道受限或不支持的目标
   仍可进入兼容路径。详见[渲染与呈现](../../../../docs/subsystems/render-presentation.md)。

[SourceCache.cpp](../SourceCache.cpp) 用原名和解析名索引最近使用顺序中的首个匹配项。
别名命中时同步更新两个名字。移除条目后按链表顺序重新查找，避免同名资源和不同混合方式错配。
首次写入仍先用透明色填充整张位图，再按实际行距复制，源行不足时补零。省掉首次填充会影响出场帧的像素。

父子变换依赖决定节点求值顺序，累积 Z 和合成关系决定画面遮挡。遇到前发被脸挡住时，
应检查最终图元的排序键、同键插入位置和蒙版关系，单看节点下标无法判断前后。

[RenderItemCache.h](../RenderItemCache.h) 把上一帧排序后的绘制项映射回收集顺序，
核对所属播放器、节点、图层 ID 和源键后复用变长存储及局部顶点计算结果。每轮仍重新取得脚本对象、
重建父子指针、稳定排序和提交绘制。排序位置、资源代次、裁剪或网格规格改变时重算局部坐标。
[MotionMeshBatch.h](../MotionMeshBatch.h) 在 GLL 和 D3D 路径合并相邻、无模板、
源和目标严格一比一且边界连续的矩形网格单元。曲面、翻转、缩放和不兼容的单元按原顺序绘制。

[CharacterProjection.h](../CharacterProjection.h) 依据上轮遍历记录的弱引用收集同一个根播放器
下的独立角色。主线程冻结变化的网格和矩阵，至少两个角色、合计 4096 个顶点且最大角色以外
至少 512 个顶点时，按角色分为最多四个区间。工作线程只处理数值，主线程按原顺序合入。
实际消费前再次核对节点、矩阵和点列，首次出现或输入变化时串行重算。独立脚本调用间保持串行。
上一轮至少 4096 顶点的根还可利用当前曲面任务同时投影未分片的图像网格。
节点和网格大小必须匹配已有槽位，绘制时仍逐位核对顶点和仿射矩阵。
SSE2 的投影把同一顶点的 X、Y 并行处理，乘加顺序不变，最后才缩为 float。边界逐点更新，
相等或遇到 NaN 时保留原边界，其他平台沿用标量路径。

[StableGroupCache.h](../StableGroupCache.h) 默认关闭。打开后只保存精确 SLA 在透明底上独立累加的遮罩组。
键包含有序遮罩图层、像素版本、相对偏移和尺寸。首次只记录键，在最近 16 个候选中再次遇到
同一组时才保留只读位图快照，临时位图再次写入时分离。
目标图层仍按当前像素裁剪。自引用和无法跟踪来源的组合不缓存。资源修订、设备重建或显式清缓存
使旧结果失效。同一 SLA 换播放器写入时，同时失效图层复制缓存和组缓存。
每个播放器按最近使用顺序淘汰，最多 16 组且 RGBA 数据合计不超过 8 MiB。

## 5. 节点组织与遍历

### 5.1 每个 Player 有自己的节点数组

`walkTree` 在建树时递归解析 `children`，支持内联字典和指向根图层列表的索引。
节点按深度优先顺序追加，父节点先于子节点。下面是示意结构，方括号内为本实例的下标。

```text
主 Player.nodes
[0] 根       parentIndex = -1
[1] 身体     parentIndex = 0
[2] 头部     parentIndex = 1
[3] 眼睛     parentIndex = 2   type 3 → 子 Player.nodes
                                       [0] 根    parentIndex = -1
                                       [1] 瞳孔  parentIndex = 0
[4] 特效     parentIndex = 0   type 4 → 多个粒子实例
```

跨实例定位节点需要同时记录 Player 和节点下标。类型 0 常用于图像，类型 1 表示形状，
类型 3 引用子动作，类型 4 管理粒子，类型 12 参与蒙版引用。建树还会记录类型 3、4 的
`parameterChildNodeIndices`，参数绑定时通过这些位置读取当前子实例。
[PlayerVariable.cpp](../PlayerVariable.cpp) 的 `bindVariableTable` 为至少 8 项的基础变量表和
时间线控制输出分别建立反向索引。每次按当前深度优先顺序收集参数，完整标签与后缀的命中列表
按原顺序合并。同一遍访问中的多个同名参数只触发一次失效。仅当标签与参数名序列均相同时
复用序号，指针、范围和数值取自当次遍历。控制输出没有接收者时仍写入当帧控制表，不覆盖基础值。
`KRKR2_MOTION_BIND_INDEX=0` 恢复逐变量遍历，用于对照。

精确 SLA 的 [SeparateLayerAdaptor.cpp](../SeparateLayerAdaptor.cpp) 按图层序号在两次绘制之间
转移有序表节点，保留图层对象，绘制参数改变时更新节点内容。仍按当前顺序写绝对层级与命中阈值。
[PlayerRenderTargets.cpp](../PlayerRenderTargets.cpp) 缓存复制使用的局部顶点和遮罩结果，
比较资源代次、图层、几何、混合和遮罩依赖。兼作遮罩输入的目标在复制阶段拒用已裁剪像素，
以免前向引用读到上一帧的遮罩。

[NodeTree.cpp](../NodeTree.cpp) 完成建树后记录节点数、节点类型和结构摘要。求值计划检查
子播放器槽位的原生对象仍可用后复用摘要，节点树重置或槽位失效后重新检查。查找所属父节点
只访问子动画槽位，没有相机、相机约束或形状节点的树可分别省去对应遍历。粒子成员仍按当帧读取。
强制重载保持 `onFindMotion` 和新建子对象的顺序。图层字典相同时复用标签、编辑字典与子层列表，
数字引用仍对当前根列表解析。仅当根字典身份相同时复用只读变量标签与作用域，变量值仍逐次绑定。

[PlayerUpdateLayerEval.cpp](../PlayerUpdateLayerEval.cpp) 的 `selectEmoteNodeFrames` 在帧列表、
根层列表、帧数与节点类型不变且时间落在已算区间内时复用 `(current, next)`，
`KRKR2_MOTION_SELECTION_CACHE=0` 可关闭。主循环直接读取活动槽，仅插值时在本次遍历的缓冲中写结果。
同一选帧区间内还可复用[局部时间线结果](MOTIONPLAYER_PROGRESS.md)，单独查询帧状态时才填充
两帧的诊断信息。[PlayerUpdateLayersInternal.h](../PlayerUpdateLayersInternal.h) 在主线程按源名复用
快照内已找到资源的图标尺寸和原点。仍逐次写回节点，合并附加资源时清空该资源视图的几何缓存。

正向跨键时从上次找到的下一个有效键继续检查，倒放或没有下一个有效键时从头检查。
同一节点在选帧区间内重复访问时，检查帧槽、脏位、参数覆盖和地面校正。插值时间改变时
沿用两帧的槽位并重新插值，采样时间逐位相同时可复用结果。父级干净时保留原始增量，
父级变动时恢复局部工作字段并重新继承变换。可用 `KRKR2_MOTION_NODE_PREFETCH=0` 关闭选帧循环的预取提示。
[PlayerUpdateGeometry.cpp](../PlayerUpdateGeometry.cpp) 用 XXH64 链前缀摘要计算锚点、网格和形状缓存键。
锚点复用要求上次几何有效，且从根到当前节点的控制点、尺寸、位移及继承变换均匹配，
包括跨播放器的祖先。同一遍在前缀中保存遮罩引用数量和贝塞尔标记，回到共同祖先时
恢复其遮罩列表，按首次出现的顺序追加新引用。正常运行物理积分与事件处理。
节点数至少 12、非锚点预遍且线程数大于 1 时，将独立网格收集为 `GridJob`。
并行时按顶点数和曲面链长度估算工作量，优先调度较大的任务。小批次中至少 384 点的网格
可在 16 点边界拆分。工作线程只读冻结的曲面链并写各自的采样区间。整张调度时可复用采样矩阵
编码 GPU 参数，拆分时等所有区间完成后再判断仿射和编码。主线程按原节点顺序写回。设置
`KRKR2_MOTION_PARALLEL_GRID=0` 可关闭并行。

已有至少四张待算网格且剩余至少 64 个节点时，[SurfaceSampleBatch.h](../SurfaceSampleBatch.h)
把后续独立的锚点、矩形角点按父链分块，和网格一起调度。`KRKR2_MOTION_PARALLEL_SURFACES=0`
可关闭。同帧已经完成最终求值的根播放器可由 [CharacterProjection.h](../CharacterProjection.h)
在绘制前合并投影任务，`KRKR2_MOTION_PARALLEL_ROOTS=0` 可关闭。弱引用只记录本帧就绪的根，
按求值代次检查，使用时重新核对矩阵和控制点。脚本回调、事件与物理推进顺序保持不变。

#### 多角色局部求值

逐人推进后立即绘制时，[CharacterEvaluation.h](../CharacterEvaluation.h) 记录最近一帧根和子播放器的弱引用。
[PlayerUpdateLayerEval.cpp](../PlayerUpdateLayerEval.cpp) 在下一帧首次调度时收集仍存活的节点树。
至少两个根、合计 512 个非根节点才分派工作，节点数不到 24 的小树不登记。工作线程只读取现有槽和只读帧表，
计算继承父级、有效选帧区间和活动槽的局部变换。线程汇合后才继续脚本和物理调用。
实际使用时核对帧号、资源、脏标志和实时参数。混合比例变化会重新插值，父级变换仍按原顺序继承。
预遍和最终求值中仅首遍可以消费，重建树会丢弃待用结果。

#### 曲面链求值

[EmoteSurface.h](../EmoteSurface.h) 将矩形四角放在同一批次，按左上、右上、右下、左下的顺序
遍历一次曲面链。支持 SSE2 的构建在偶数批次中一次变换两个采样点，保留双精度矩阵运算、
各点的继承掩码和逐项累加顺序。四点一组的贝塞尔坐标换算保持双精度除法，宽高为零时对应除数取 1。
恢复像素坐标时先按顺序用单精度乘尺寸、减原点、减偏移，再转回双精度减去已有位移。
单点与不支持 SSE2 的构建沿用标量运算。
同一网格各批次共用预先筛选的变换步骤。当内层一直完整继承时，跳过无位移、无需做坐标汇总的
中间单位变换。保留首尾和贝塞尔采样边界，非有限值走完整矩阵重算。

网格、碰撞形状和物理锚点共用 `SurfaceChainEvaluator`。每层先更新各点的线性变换，
仅当下一层需要用合计坐标采样贝塞尔曲面或本层需要输出最终结果时，才按栈序累加各点并加上本层平移。
中间层的平移仍按原顺序写入栈顶。继承掩码不完整时，位移可能需要独立入栈，零位移也保留这个分支。
无旋转、缩放或斜切的层可以跳过单位矩阵乘法，部分继承时仍逐点更新掩码。
SSE2 成对执行坐标相加和交错输出，不改变单点求和次序。若某个坐标的合计为非有限值，
在输出前用完整矩阵重新计算该批，保留零乘无穷值时的传播行为。
相邻曲面之间，如果已累加的坐标前缀没有被线性变换或平移改写，下一次求和直接从已保存的
双精度和继续。前缀失效后从头按栈序累加，避免重新结合浮点运算。
圆形和点形命中区域共用 64 个圆周采样坐标，每批计算 16 个点，中心点仍单独求值。

### 5.2 一次 E-mote 求值如何穿过子实例

1. **进入父实例**。先执行 Phase 1 同步，再由 [Phase 2](../PlayerUpdateLayerEval.cpp)
   根据时间或绑定参数定位关键帧，计算局部属性并结合父节点的累积变换。
   `MotionNode` 用两个 `ClipSlot` 保存帧状态，帧类型 0、2、3 分别代表不可见、静态和插值。
2. **计算几何**。Phase 3 处理相机约束、顶点、可见性、相机节点、形状包围盒和形状几何。
   锚点预遍历的裁剪条件见第 4.3 节。
3. **进入子实例**。`runLayerTaskScheduler` 用显式栈保存父实例的游标和待恢复状态。
   [子动作](../PlayerUpdateChildMotion.cpp)和[粒子](../PlayerUpdateParticles.cpp)
   需要更新子 Player 时压栈，子任务结束后恢复父任务。
4. **回到父实例**。`evaluateEmoteLayersPostSubNode` 调用
   [updateEmoteSurfaceGeometry](../PlayerUpdateGeometry.cpp) 处理曲面几何。
   绘制准备另有自己的遍历状态，详见第 12 节。

## 6. e-mote 3.0 数据格式（索引）

完整字段表与 `✅/⚠️` 标注见 **[`MOTIONPLAYER_PSB_STRUCT.md`](MOTIONPLAYER_PSB_STRUCT.md)**。贴图在世界坐标中的叠乘规则见 **[`MOTIONPLAYER_TEXTURE_WORLD_COORDS.md`](MOTIONPLAYER_TEXTURE_WORLD_COORDS.md)**。

| 文件 | 说明 |
|------|------|
| `e-mote3.0バニラパジャマa.psb` | **运行时**二进制 |
| `e-mote3.0バニラパジャマa.json` | `psbfile` 导出视图（单测 / diff / 文档） |

| PSB 根键 | 运行时用途 |
|---|---|
| `metadata` | 变量、Timeline、控制器与物理规则 |
| `object` | 角色、动作、clip 与图层定义 |
| `screenSize` | 逻辑画布尺寸 |
| `source` | 纹理和 icon 资源引用 |

## 7. 脚本集成要点

### 7.1 插件入口

`data/system/motion.tjs`：优先 `emoteplayer.dll`，失败则 `motionplayer.dll`（KrKr2 静态插件同名注册）。

### 7.2 AffineSourceMotion

| 阶段 | 行为 |
|------|------|
| `_loadImages` | 根据扩展名设 `_storageType`：`psb` → `"emote"` |
| `createPlayer` | `Motion.EmotePlayer` + `play` + `initPhysics` |
| `drawAffine` | 仿射 → `progress` → `setDrawAffineTranslateMatrix` → `draw(adaptor)` |
| Timeline | `_playTimeline` / KAG `elm.timeline` |

### 7.3 与 PSB 解密

部分商业 PSB 需：

```tjs
Motion.ResourceManager.setEmotePSBDecryptSeed(seed);
Motion.ResourceManager.setEmotePSBDecryptFunc(func);
```

---

## 8. 测试与调试

| 手段 | 路径 |
|------|------|
| **立绘不可见 / 离屏无像素** | [`MOTIONPLAYER_DRAW_VISIBILITY.md`](MOTIONPLAYER_DRAW_VISIBILITY.md)（环境变量调试开关说明） |
| **矩阵 / TVP 坐标 / 位置偏差** | [`MOTIONPLAYER_TVP_COORDINATES.md`](MOTIONPLAYER_TVP_COORDINATES.md)、[`MOTIONPLAYER_MATRIX_PIPELINE.md`](MOTIONPLAYER_MATRIX_PIPELINE.md) |
| JSON 结构对照 | `tests/unit/data/emote/e-mote3.0バニラパジャマa.json` |
| 单元测试 | [MotionPlayer 测试目录](../../../../tests/unit/plugins/motionplayer/) |

**绘制调试开关（运行时环境变量，默认全关）：** 本仓库没有 `EMOTE_DRAW_DEBUG` 这类编译宏，
也没有 `EmoteDrawDebug.h`。可用开关为 `KRKR2_MOTION_DEBUG_RECT`、
`KRKR2_MOTION_DISABLE_CHILD_MERGE`、`KRKR2_MOTION_DUMP_PARAMS`，说明与副作用见
[`MOTIONPLAYER_DRAW_VISIBILITY.md`](MOTIONPLAYER_DRAW_VISIBILITY.md) §3。

---

## 9. 实现状态（KrKr2）

当前实现包含 PSB 快照加载、节点求值、摆动物理、适配器分派与网格绘制。
第 4 节描述 E-mote 路径，完整 MTN 兼容性、物理数值和画面一致性仍需按具体用例验证。
`D3DAdaptor` 是插件兼容接口，名称不表示启用了独立的 Windows D3D 渲染后端。

## 10. 相关文档

完整索引见 **[`README.md`](README.md)**。

---

## 11. 维护说明

- **结构真源：** `PlayerMotionLoad.cpp` + `MotionNode.h` / `PlayerInternal.h` > 导出 JSON > [`MOTIONPLAYER_PSB_STRUCT.md`](MOTIONPLAYER_PSB_STRUCT.md) > 本文档 §5–§6。上游 sdl3 的 `emotefile.h` 只作对照。
- API 行为以 [`MOTIONPLAYER_API_GUIDE.md`](MOTIONPLAYER_API_GUIDE.md) 为准；架构变更请同步更新本文档 §2–§5。

## 12. 求值调度与诊断（2026-12-19）

- `Player::updateLayers` / `evaluateEmoteLayers` 用调用栈上的局部显式任务栈调度
  MotionSubNode（type=3）与 ParticleSystem（type=4）子 Player；子帧的
  `updateLayers` 在主调度器内压栈/恢复，父帧通过 `MotionSubNodeStepState` /
  `ParticleSystemStepState` 保存游标、粒子下标、pending child 与 `_physicsAnchorPass`。
- `prepareRenderItems` 用可挂起帧
  （`PlayerRuntime::renderPrepareState`）处理子 Player，保持 render item 插入位置、
  child affine 恢复、stable_sort、parentItem/childItems 链接与 native field lifetime。
- 查询/写回路径（锚点采样、`hasPhysicsAnchor`、`bindParameterValue`、
  `getAllplaying`、`calcBounds`、`hitTestLayer`）均为显式栈/遍历，不再依赖 C++ 递归。
- `NodeTree.cpp` 按建树顺序将类型 3 和 4 的节点位置写入 `parameterChildNodeIndices`，
  `resetNodeTreeKeepRoot` 同步清空。`PlayerVariable.cpp` 绑定参数时只查这些位置，
  每次仍从当前节点和粒子数组读取子实例。先按原序取子对象，再反转栈的新增部分，
  保持深度优先写入顺序。索引不持有 Player 或 TJS 对象。
- 逐帧调用/深度计数见 `FrameDiagnostics.h` 的 `MotionCallGuard` 与 `[motion-stats]`；
  建树归因、随机抽取与全子 Player 状态分别由 `KRKR2_MOTION_TRACE`、
  `KRKR2_MOTION_CHILD_STATE` 导出，`KRKR2_MOTION_STATE_DUMP` 保持不变。
- 回调按批转移待处理事件，脚本重入可以独立推进和派发。异常退出会恢复求值、物理预遍和绘制标志。
  [求值进展](MOTIONPLAYER_PROGRESS.md) 里的重置次数是历史基线。

### 图层与捕获

普通图层启用 `useD3D` 时，共享适配器显式开启捕获。空姿态按清屏策略发布，拒绝绘制时保留普通图层路径。
适配器直接使用目标纹理，取消了未写入的同尺寸 CPU 缓冲。`D3DEmoteModule.setMaxTextureSize(w,h)`
限制之后新分配的适配器纹理，任一轴非正表示该轴不再附加限制，已分配的纹理保持原尺寸。
更换 SLA 目标时释放前一个目标上的私有层和分层对象，原目标重复赋值以及自赋值保留现有层。
精确 SLA 直接生成其所需的局部点，并通过源和目标图像的写时复制状态验证复用。
普通窗口中需要整层清屏的网格复制可在网格绘制开始时清屏，省去单独的填充通道，保留两次图层更新通知。
适用条件及回退路径见[纹理呈现](../../../../docs/subsystems/render-presentation.md)，
用 `sla_mesh_call_us` 和 `mesh_combined_clears` 对照 `KRKR2_MOTION_MESH_CLEAR=0`。
网格转仿射需要同时满足原有逐点双线性残差上限 0.02 像素，以及每轴四角闭合差上限 0.08 像素。
可运行[公开回归](../../../../tests/smoke/repros/motion_lifetime.py)核对模块、捕获和目标切换。

## SDL_GPU Compute 计算（动画、物理与网格）

动画补间、物理积分和曲面网格变形共用渲染后端的共享 `SDL_GPUDevice`，由构建期生成的
计算着色器执行，不再依赖 OpenCL、额外 SDK、CMake 开关或 SDL3 源码补丁。非 macOS 平台内嵌
SPIR-V，macOS 内嵌 `spirv-cross` 生成的 MSL（见[构建指南](../../../../docs/guides/building.md#motionplayer-的-gpu-计算与网格)）。

- `MotionCompute.cpp` 使用 `gpu_motion_tween.comp` 批量采样根节点位置、缩放和旋转的活动补间。
  在 CPU 侧用双精度时间先计算相对进度，避免大时钟转为单精度后丢失小步长。
  `PlayerFrameProgress.cpp` 与 `PlayerTimelineControl.cpp` 通过 `sampleQueuedBatch` 批量插值变量动画、
  时间线控制轨和队列片段。
  [MotionQueuedAnimators.h](../MotionQueuedAnimators.h) 让普通变量与五类控制器的首个子步共用一次
  采样，后续控制器每个子步各采样一次。同一时间线的混合权重可与控制轨一起采样。
  `KRKR2_MOTION_CONTROLLER_BATCH=0` 用于对照原先的逐控制器采样。
  队列、端点赋值、跨循环分段与写回顺序仍由 CPU 维护。相同设备代次下，最近一次已完成的至多
  64 个任务的批次若输入逐字节一致，可复用读回结果，按当前输出地址写回。
- 物理使用 `gpu_motion_physics.comp`。`PhysicsControl.h` 保留 60 Hz 固定步累积和锚点准备。
  每个播放器的 `EmotePhysics::Resident` 持有独立的规则、位置、速度、弯曲相位、风场和随机状态。
  一次派发推进至多 15 步，同一工作组线程在每步共享阵风，按规则并行、按链段顺序积分；外力旋转、
  响应曲线和波形同样在计算着色器中完成。锚点、控制量和风场配置改变时才重新上传。
- 首次状态上传和第一次物理计算共用命令缓冲。没有命名输出要发布时（`namedOnly`），
  最多保留两次在途更新。下一次读取时将读取和在途更新的 fence 一起等待。
  仅下载当前可用且需要发布的通道，按规则顺序写入同帧 CPU 控制变量。等待前先收集本次绑定
  所需的子播放器，栅栏已完成就直接映射。零步且通道输入未变、没有风场重启时可复用已发布的通道。
  `motionGpuTransfers()` 分别统计物理状态上传、完整快照和输出读取次数。
- 无风、锚点不动且输入未变时，GPU 在最后一个固定步比较位置、速度、弯曲和相位的位模式，
  随通道返回每条规则一个状态标志。全部静止后可跳过后续派发。如果只有无合力、阻尼不放大的
  单弹簧仍在衰减，且加上速度后位置舍入不变，继续在 GPU 上积分速度，省去通道下载。
  输入改变即重新计算，恢复运动不会丢失速度，也不借用上一帧的动态输出。
- 调试快照、共享副本首次分离、切换队列和派发失败恢复时读取完整物理状态。
  重置规则直接丢弃旧缓冲。提交前失败可恢复到 CPU，提交后读取失败会报错，避免重复积分。
- 有序调用 `ResetSharedDevice()` 时，在设备销毁前保存仍在使用的物理状态。恢复时按设备代次重建管线
  和缓冲，副本可分别继续推进。旧设备已不可读或保存失败时无法恢复，后续操作会报告错误。
- 计算着色器使用 GPU float 运算并以 `precise` 抑制不希望的融合收缩；CPU 路径仍是 double。
  插值和物理与 CPU 对照使用近似容差，静止后恢复运动与完整 GPU 积分逐值比较，曲面网格测试
  与 CPU 网格逐像素比较。七人场景在 Windows Vulkan 实测逐帧对照；2026-12-30 在 macOS arm64
  Metal 上完成有头/无头七人场景、公开 SLA 夹具与逐帧渲染路径对照，其他平台未重跑。
- 图层采样、子动画调度、粒子生成与生命周期、事件和脚本查询仍走原路径。标量动画和有命名输出的
  物理仍会等待 GPU 读取结果。
- 运行 `motionplayer_blink_tests "[compute]"` 可检查插值、物理和共享设备重建；
  设置环境变量 `KRKR2_REQUIRE_MOTION_GPU=1` 可要求这些测试观测到实际 GPU 派发。

### SDL_GPU 网格计算

`PlayerUpdateGeometry.cpp` 在曲面缓存未命中时调用 `EmoteSurface.h` 的 `compileSurface`，
把从内到外的控制网、继承掩码对应的矩阵和偏移编码为不可变 `krkr::mesh::Surface`。
`PlayerRenderItems.cpp` 随绘制项传递该快照和当前绘制矩阵（`gpuProjection`），
子播放器合并后仍使用各自的矩阵；`PlayerRenderExecute.cpp` 仅在当次生成局部网格时用
`MotionMesh.h` 的 `krkr::mesh::DrawScope` 绑定当前 `gpu_motion_mesh.comp` 输入。
沿用历史局部几何、链深超过 16 层或重复应用相机偏移时，不使用该快照，退回 CPU 展开网格。

插件的 `Geometry::mesh` 使用自己的管线、传输缓冲和顶点缓冲。调用方仍保留 CPU 侧边界与命中测试需要的点。
启用局部上传等不适合直绘的选项时，通用路径的 `SdlGpuMeshCompute.cpp` 中 `ProduceMesh` 检查设备属性 `krkr.mesh.compute`
（`KRKR2_GPU_MESH` 默认开，`=0` 关闭），把曲面程序或普通点网格上传到 storage buffer，
然后把 `gpu_motion_mesh.comp` 直接记录到调用方的命令缓冲。每个网格点仅求值一次，
按原图元顺序写入相邻单元共享该点的所有顶点槽。每格输出两个三角形的顶点
（位置、UV 和 1.0），写入带 `VERTEX | COMPUTE_STORAGE_WRITE` 用途的顶点缓冲。随后同批绘制
直接读取该缓冲，成功路径不把生成的顶点读回 CPU。首次网格和四边形变形轮换共享顶点缓冲，
第二次出现升级专用缓冲的缓存策略保持不变。

可选的局部上传只用于已有匹配专用缓冲、至少 81 个点且仅一到两个点变化的普通网格。
设备复制未变区间至轮换的目标缓冲，仅上传变更的 XY。曲面或密集变形走完整路径。
可选的 [MotionGridLod.h](../../../core/visual/backend/sdlgpu/MotionGridLod.h) 在绘制时尝试
按 4 或 2 倍步长抽取网格。要求两个方向都能整除、每轴至少保留两个单元、无退化或翻折且
目标坐标下顶点最大位移不超过 0.25 像素。此阈值衡量几何误差，不能保证像素相同。
两项实验默认关闭，开关见[逐帧统计](../../../../docs/guides/game-testing.md#motionplayer-逐帧统计)。

这里覆盖 `MeshCopy` 的曲面和普通网格路径。CPU 仍生成/保存网格点用于边界、裁剪、缓存判等、
命中测试和回退；直接 `OperateMesh`、仿射绘制和物理控制量不经过 `ProduceMesh`。
设备不支持、属性未启用或输入不满足条件时，同一调用回退到 CPU 生成顶点再上传。
运行 `sdlgpu_tests` 的 `motion surface GPU vertices match CPU mesh pixels` 并设置
`KRKR2_REQUIRE_GPU_MESH=1` 可要求曲面计算着色器实际派发。
