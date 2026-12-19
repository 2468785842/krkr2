# Motion `progress` 逻辑流程对照

> **文档索引：** [`README.md`](README.md)  
> **版本：** 2026-05-28（勘误）  
> **API 入口：** [`MOTIONPLAYER_API_GUIDE.md`](MOTIONPLAYER_API_GUIDE.md)  
> **基准游戏：** NEKOPARA Vol.0（`AffineSourceMotion.tjs` → `drawAffine` → `_player.progress`）  
> **代码真源：** 以 `PlayerFrameProgress.cpp`、`EmotePlayer.cpp` **当前实现**为准；本文描述架构与参考关系，不断言未复现问题的根因。

---

## 0. 勘误（2026-05-28）

以下结论在 **2026-05-27 版** 及关联 PLAN/API 文档中曾出现，**现已作废**：

| 作废表述 | 更正 |
|----------|------|
| sdl3 存在与 KrKr2 同构的 **progress 双路径分流**（`advanceEmoteFrame` vs 全量） | ❌ sdl3 **只有** `EmotePlayer::progress` 一个入口；内部分支是 `_varList.size()>0`，**无** `Player` / `frameProgress` / `updateLayers` |
| E-mote **必须**靠 `isEmoteLikeMotion` 做 progress 策略路由 | ❌ `isEmoteLikeMotion` 是 KrKr2 **内部启发式**（见 §2.3），用于 eval/updateLayers 等细节；**不是** sdl3/原版 API 的必备架构 |
| NEKOPARA **卡死/killed** 根因 = 子 Player 每帧全量 `updateLayers` | ❌ **未证实**；属代码结构推断 + 日志联想，**不能**作为设计依据 |
| 日志 `emoteMode=0` ⇒ 走错 progress 路径 / 不是 emote | ❌ 仅表示 PSB 根 `type!=1`；**不能**单独推导路径或故障原因 |
| 脚本 E-mote 走 `progressCompatMethod` | ❌ 生产路径是 `Motion.EmotePlayer.progress` → `advanceByMilliseconds`（见 §1.2） |

**维护原则：** sdl3 仅作 **emotefile 树 + tick 语义** 的只读参考；KrKr2 反编译 `Player` 管线与之 **架构不同**，不宜用「必须分流否则卡死」概括。

---

## E-mote 控制轨与关键帧

`PlayerUpdateLayerEval.cpp` 的 Phase 2 选帧后，delta 和时间线求值共用当前节点的
`FrameContentState`，避免重复复制曲线与来源列表。时间线仍独立计算插值比例，
将插值结果写到临时状态，保留原始选帧数据供跟踪使用。无有效帧时从活动槽取回变换。
每次 Phase 2 遍历使用独立的临时状态，节点之间只复用容器容量，不保留上一个节点的数据引用。
E-mote 选帧保留遍历时找到的当前帧字典，
仅在活动槽或下一槽的帧索引变化、需要重新填槽时读取变换顺序。

`PlayerUpdateLayerEval.cpp` 在 Phase 2 更新图标尺寸和原点。如果选帧有效、快照存在，
且插值源和活动槽指向同一个非空资源，`PlayerUpdateGeometry.cpp` 的顶点阶段直接使用这次结果。
`sourceGeometryRefreshed` 在每次选帧前重置，顶点阶段读取后立即清除。缺帧、换源或时间线
没有更新时，顶点阶段仍按活动槽查询。两阶段之间的相机约束只改变累计位置。

`PlayerUpdateGeometry.cpp` 计算形状顶点时，圆形、8×8 网格和四边形的三角形索引
分别有 192、384、6 项，同一拓扑复用索引。`EmoteSurface.h` 按线程保留曲面链的矩阵和点缓冲，
每次构造求值器都清空当前链的矩阵有效位，缩短链时保留容量。曲面逐点结果由
`../../../../tests/unit/plugins/motionplayer/emote_surface_test.cpp` 逐位对照。

物理规则更新时，`PhysicsControl.cpp` 只为有效规则建立有序、去重的锚点标签表。
`RuntimeSupport.cpp` 的 `ensurePhysicsAnchorCache` 按标签表匹配本树的 `nodeLabelMap`，
同名节点使用最后登记的索引。追加节点、重建树或更换标签集合都会重新匹配。
`NodeTree.cpp` 按建树顺序记录类型 3 的子动画节点索引，遍历时再取得当前子播放器。
`PlayerFrameProgress.cpp` 仍按深度优先顺序采样，同名锚点按访问顺序覆盖。
缓存只记录绑定关系，每次推进仍重新计算坐标，保留 60 Hz 固定步和零步时的控制输出。

物理更新前的那一遍图层遍历带有 `_physicsAnchorPass`：曲面阶段只计算 `EmotePhysics`
声明的锚点中心，已初始化的纯非锚点子动画在该遍跳过；最终一遍仍完整刷新所有子动画。
未初始化的子 Player、排队中的子动画和节点换帧标记不走跳过路径。形状点也按完整曲面链
输入签名缓存，链变换、继承位或控制点改变时才重算。

`advanceEmoteFrame` 按当前局部帧采样 PSB 的控制轨。主轨使用播放开始时的基础变量作第一段插值起点，按混合比例写入控制值。差分轨在主轨之后叠加。每帧从基础变量重新求值，有限主轨结束时把终值按混合比例写回基础变量。瞬时轨直接取关键帧值，内部空帧暂停该轨的贡献，末尾空帧保留上一有内容关键帧的值。循环按 `loopBegin` / `loopEnd` 取余，淡入淡出从当前混合值重新插值。

E-mote 的图层槽按当前帧选择有效内容。到达末尾空帧后，贴图层停止显示，布局和碰撞形状保留最后有效几何。插值结果仍交给现有的变换、几何与 RenderManager 绘制流程。眨眼读取合成后的控制值，并把结果写入当帧控制值。

脚本为普通变量设置过渡时，从当前基础值重新插值，再叠加时间线控制。`EmotePlayer.speed` 以毫秒/帧计，默认 60 fps。存档保留变量过渡、速度及运行中时间线的起始变量和混合参数，旧存档缺少起始变量时使用其恢复后的基础值。该行为参照 [krkrsdl3 c774f5e 的控制轨](https://github.com/krkrsdl3/krkrsdl3/blob/c774f5e5a34a2aea1a6435bfd479f20109157fab/plugins/emoteplayer/emoterunner.cpp) 和 [图层关键帧选择](https://github.com/krkrsdl3/krkrsdl3/blob/c774f5e5a34a2aea1a6435bfd479f20109157fab/plugins/emoteplayer/emoteframeselect.h)。

## 1. 脚本入口与 C++ 映射（当前代码）

### 1.1 共同脚本行为

```
AffineSourceMotion.drawAffine()
  ├─ setCoord / setScale / setRotate / setDrawAffineTranslateMatrix
  ├─ _player.progress(_interval) 或 progress(0)
  └─ _player.draw(target)          // 与 progress 分离

AffineSourceMotion.sync()
  ├─ _player.pass()                // 无参
  └─ _player.progress(1)
```

**参数：** 脚本传 **毫秒**；C++ 内 `delta * (60/1000)` 为帧时间（`kMotionFramesPerMillisecond`）。

### 1.2 KrKr2 两条 NCB 入口（勿混为一谈）

| 脚本类 | C++ 链 | 说明 |
|--------|--------|------|
| **`Motion.EmotePlayer`**（立绘，`AffineSourceMotion`） | `EmotePlayer::progress` → **`Player::advanceByMilliseconds`** | **生产主路径** |
| **`Motion.Player`**（MTN / KAG） | `Player::progressCompatMethod` | 含 `isEmoteLikeMotion` 分支（见 §3.2） |

两条入口都可以进入 `advanceEmoteFrame`。其中 `advanceByMilliseconds` 在入口检查当前运行时，`progressCompatMethod` 在加载动作后检查，详见 §3。

---

## 2. `isEmoteLikeMotion` 是什么？为何出现在代码里？

### 2.1 定义

```cpp
// RuntimeSupport.h
inline bool isEmoteLikeMotion(const PlayerRuntime &runtime) {
    return runtime.isEmoteMode ||
        (runtime.activeMotion &&
         !runtime.activeMotion->variableLabels.empty());
}
```

| 条件 | 含义 |
|------|------|
| `isEmoteMode` | PSB 根 `type == 1` |
| `variableLabels` 非空 | 解析了 `metadata.base.variableList` |

### 2.2 与 sdl3 的对应关系（局部、非整架构）

sdl3 在 **同一** `EmotePlayer::progress` 内：

```cpp
if (_currentfile->_metadata->_varList.size() > 0) {
    updateEyeControl(clockPassed);
    updateTimelineControl(clockPassed);
    _currmotion->progress(0, ...);
} else {
    _currmotion->progress(clockPassed, ...);
}
```

KrKr2 的 `isEmoteLikeMotion` **近似** sdl3 的「有 variableList」这一 **数据条件**，用于在 **Player 反编译架构** 里调整 eval/updateLayers 行为（例如 Phase2 非 parameter 节点 `nodeEvalTime=0`、`updateLayers()` 内选用 `evaluateEmoteLayers`）。

### 2.3 它不是什么

- **不是** 文件格式权威标签（`.PSB` 仍由脚本 `_storageType=="emote"` 决定用哪个 TJS 类）。
- **不是** sdl3 里的独立 progress API。
- **不应** 再写成「E-mote 必须依赖 progress 双路径才能运行」。

---

## 3. 三套实现对照

### 3.1 sdl3（只读，`out/upstream/krkrsdl3/plugins/emoteplayer/` 下的 `emoteplayerclass.cpp` + `emotefile.cpp`）

- **架构：** `emotefile` / `emotemotion` / `emotenode` 单树递归。
- **progress：** 一个函数；墙钟 `clockPassed += mstime/speedRatio`；有 varList 时树 tick=**0**。
- **无：** `frameProgress`、`updateLayers`、子 `Player`、Phase3 网格管线。

```mermaid
flowchart TD
    A[EmotePlayer::progress mstime] --> B{_varList.size > 0?}
    B -->|是| C[updateEyeControl + updateTimelineControl]
    C --> D[emotemotion::progress tick=0]
    B -->|否| E[emotemotion::progress clockPassed]
    D --> F[emotenode 递归]
    E --> F
```

### 3.2 KrKr2 `Motion.Player` — `progressCompatMethod`

```
ensureMotionLoaded
if (isEmoteLikeMotion) → advanceEmoteFrame
else → frameProgress + updateLayers() 全量 + calcBounds + dispatchEvents
```

立绘脚本 **通常不用** 此入口（见 §1.2）。

### 3.3 KrKr2 `Motion.EmotePlayer` — `advanceByMilliseconds`（生产）

`PlayerFrameProgress.cpp` 中的 `advanceByMilliseconds` 对已识别的 E-mote 动作调用 `advanceEmoteFrame(deltaMs, nullptr)`。
其余动作加载后按毫秒换算时间步，依次执行 `frameProgress`、有节点时的 `updateLayers` 和 `calcBounds`。

`advanceEmoteFrame` 在物理规则生效时先采样锚点，执行 `updateSwingPhysics` 并同步控制参数，然后完整求值图层。
无有效物理规则且相机速度为零时只做最终求值。曲面链的求值器位于 [EmoteSurface.h](../EmoteSurface.h)，
`PlayerUpdateGeometry.cpp` 用 `computeMeshCacheKey` 和 `computeShapeCacheKey` 判断能否复用曲面数据。

### 3.4 `updateLayers` 与轻量变体

`Player::updateLayers()` 内部：

```
if (isEmoteLikeMotion) → evaluateEmoteLayers()
else → Phase1/2 + 全量 Phase3（Vertex/Particle/Shape/…）
```

| 函数 | Phase3 |
|------|--------|
| `evaluateEmoteLayers` | 相机约束、顶点、可见性、形状、子动画和曲面求值 |
| 全量 `updateLayers` | Camera、VertexComputation、Particle、Anchor… |

这是 **updateLayers 实现选择**，不等于 progress 层「必须两套公开 API」。

---

## 3.5 显式求值任务栈与诊断（2026-12-19）

`updateLayers` / `evaluateEmoteLayers` 现在用一个局部 `LayerTaskFrame` 栈代替
Player 间 C++ 递归：父帧保存 MotionSubNode / ParticleSystem 的节点游标、粒子下标、
待恢复的 `_physicsAnchorPass`；子 `frameProgress` 后把子 `updateLayers` 压入同一栈，
完成后回到父帧继续 `updateEmoteSurfaceGeometry` 或 ParticleEmitter → ParticleSystem →
AnchorNode。`prepareRenderItems` / `appendPreparedRenderItems` 同样拆成可挂起的帧
（`PlayerRuntime::renderPrepareState` 保存本节点构造游标与 pending child），恢复前还原
子 Player 的 drawAffine、合并 child items、清空 child list。锚点采样/物理锚点判断、
`bindParameterValue`、`getAllplaying`、`calcBounds`、`hitTestLayer` 也已改为显式遍历；
物理 60 Hz 固定步、事件派发与稳定段每帧 10 次 `onFindMotion` 重载保持原计数。

诊断（默认关闭，不改变求解）：`KRKR2_FRAME_STATS=1` 在窗口与无头宿主逐帧输出既有
`[frame-stats]` 和新增 `[motion-stats]`（调用次数、最大/直方图深度、重复进入、
按 pass 求值、tree reset/findMotion 计数）；`KRKR2_MOTION_TRACE=<file>` 写 JSONL
建树事件（frame/稳定 Player id/parent/phase/slot/flags/节点数/shape 指纹/前后 detail），
`KRKR2_MOTION_TRACE_RANDOM=1` 追加随机抽取；`KRKR2_MOTION_CHILD_STATE=<file>` 逐帧
导出根与全部子 Player 的时间线、变量、参数、物理积分器、节点、眨眼与随机计数。
`KRKR2_MOTION_CHILD_STATE_FROM` / `_TO` 可限定 1 基 engine frame 区间。
`KRKR2_MOTION_STATE_DUMP` 的参考 schema 未改。

计划缓存/版本（P0-B）、物理锚点依赖闭包与相机预遍拆分（P0-D）、结果版本与跳过
（P0-C）尚未完整实施，见 `.agents/notes/proposed/architecture/2026-12-19-motionplayer-flat-evaluation.md`。
当前已有 `EvaluationGeneration{topology,resource,physicsRules}` 与按根子树指纹缓存的
`MotionEvaluationPlan` 骨架（稳定帧 `plan_topology_rebuilds=0`，资源重建只计
`plan_resource_rebinds`；`[motion-stats]` 输出 `plan_*` 五项），计划尚未被调度器消费。
另有 `EvaluationResultKind{Invalid,AnchorOnly,Final}` 结果状态骨架，按当前
`EvaluationPass` 在 Evaluate 任务结束时记账（`result_*` 计数）；输入版本与跳过尚未实现。

---

## 4. 时间语义参考（sdl3 → KrKr2 可对齐的片段）

| 概念 | sdl3 | KrKr2 中常见映射（分散在多处） |
|------|------|-------------------------------|
| 墙钟 | `clockPassed += mstime/speedRatio` | `frameProgress` / `preProgressPlayingTimelines` |
| 有 varList 时 body tick | `progress(0)` | `_clampedEvalTime=0`、`nodeEvalTime=0`（Phase2）等 |
| 口/眼帧 | `getTickByIdx` / parameter | `parameterEntries` + `syncParameterEntriesFromVariables` |
| 眨眼 | `updateEyeControl` | **待完整移植**（PLAN F-10） |

**注意：** KrKr2 `Player._speed` 为 **bool**，与 sdl3 `speedRatio`（默认 20）**不等价**；时间倍率需单独对照游戏脚本。

---

## 5. 日志解读（保守）

| 日志 | 可确定 | 不可确定 |
|------|--------|----------|
| `emoteMode=0` | PSB 根 `type=0` | 是否走错 progress、是否卡死原因 |
| `hidden=81` / `draw=n` | 可见性/渲染链可能未就绪 | 与 progress 分流无直接因果 |
| `emote init diag` 刷屏 | 诊断过 verbose | 性能问题需 profiling，不单归因子 Player |
| 进程 killed | 需复现 + 采样 | **勿**预设为 MotionSubNode 风暴 |

---

## 6. 源码索引

| 角色 | 路径 |
|------|------|
| sdl3 参考 progress | `out/upstream/krkrsdl3/plugins/emoteplayer/emoteplayerclass.cpp` — `EmotePlayer::progress` |
| sdl3 树 | `out/upstream/krkrsdl3/plugins/emoteplayer/emotefile.cpp` — `emotemotion::progress` |
| Emote 生产 progress | `EmotePlayer.cpp` → `PlayerFrameProgress.cpp` — `advanceByMilliseconds` |
| Player progress | `PlayerFrameProgress.cpp` — `progressCompatMethod` / `advanceEmoteFrame` / `frameProgress` |
| updateLayers | `PlayerUpdateLayers.cpp` |
| 启发式 | `RuntimeSupport.h` — `isEmoteLikeMotion` |
| 脚本 | `data/system/AffineSourceMotion.tjs` |

> 上行两条 `out/upstream/...` 是**本地检出的上游参考源码**（`out/` 已被 `.gitignore`
> 忽略），不属于本仓库编译单元。

---

## 7. 修订记录

| 日期 | 说明 |
|------|------|
| 2026-05-27 | 初版（含已作废的「卡死根因 / 必须分流」叙述） |
| 2026-05-28 | **勘误：** 区分 EmotePlayer vs Player 入口；撤回卡死根因与 sdl3「双路径」等价说法；以当前 `advanceByMilliseconds` 代码为准 |
| 2026-12-19 | 记录 Player 间显式任务栈、render items 状态机、P0-0 诊断与确定性随机池；P0-B/D/C 仍待实施 |
