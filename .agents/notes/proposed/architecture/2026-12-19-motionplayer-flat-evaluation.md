# MotionPlayer 扁平化求值与变化跳过计划

Status: proposed

## 结论与范围

建议做，但要把两笔收益分开：P0-A/B 只把 `Player` 之间的推进、求值和渲染项准备从 C++ 递归改为显式任务栈并缓存执行计划，这一步不减少求值量；P0-D/C 才减少真实计算。仅“递归改循环”不应承诺性能收益；在 P0-0 测出实际递归深度前，也不假设 30 个子 Player 等于 30 层递归。

实施顺序为 **P0-0 → P0-A（A1–A6）→ P0-B → P0-D → P0-C → P1**。**P0-0 的调查结论经审查确认前不开工 P0-A**；P0-B 另以查清稳定场景每帧 10 次建树的来源为入口条件。P1 的几何与渲染准备优化另立计划，不在本提案内直接实施。

保留 `Player`/`EmotePlayer` 对象、NCB 接口、脚本调用时序、事件派发和渲染入口。`MotionEvaluationPlan` 以一次调用根的 Player 为单位，不合并彼此独立的两个主 Player，也不改变各自动画的时钟、物理固定步和事件边界。目标：帧路径 `Player` 间递归为 0、未变化子动画不做最终完整求值、稳定树不重建拓扑计划、物理与脚本可观察行为一致。

基线从当前工作树开始：HEAD `d092aa1f` 上还有未提交的 motionplayer 优化（锚点绑定缓存、源几何刷新复用、`perNodeEvalData` 清理等），它们不是 P0 工作。先冻结为可追溯的源码与二进制身份（独立提交，或记录 diff 哈希与 SHA-256），再开展调查和 A/B。

## 实施进展（2026-12-19）

- 基线冻结 `a9b7dc64`；P0-0 观测/确定性修复 `451d6bc9`；A1–A4 `b5a19f90`；A5–A6 `f2f63712`。完整证据见 [实施日志](2026-12-19-motionplayer-flat-evaluation.log.md)。
- P0-0：RNG 不一致根因是 `Determinism::Enable` 前已有启动噪声写入 `TVPRandomSeedPool`，而 Enable 未重置池；修复为按 seed 重建池后，同 seed 两次真实窗口 900 帧 trace/BMP 与两次无头 1740 帧 trace/state/BMP 全部逐字节一致。`KRKR2_FRAME_STATS` 现覆盖窗口与无头，新增 `[motion-stats]` 与 `KRKR2_MOTION_TRACE`、`KRKR2_MOTION_CHILD_STATE`（子 Player 全状态）。
- P0-0 建树来源：稳定帧每帧 10 次 `onFindMotion(flags=1)` 全来自 MotionSubNode 的 10 个 type=3 子 Player（两个根各 5 个），经 init 的 2 次 reset + build 形成 20 reset/10 build/48 节点；重建后 shape 连续 180 帧不变，属于 resource 重载而非 topology 变化，满足 P0-B 入口条件。真实 Player 最大深度 4（含根），32 个 Player。
- P0-A 已落地 A1–A6：锚点/物理锚点、参数绑定、getAllplaying、calcBounds、hitTestLayer 全改显式遍历；render items prepare/append 为可挂起状态机；updateLayers/evaluateEmoteLayers/MotionSubNode/ParticleSystem 使用局部显式任务栈，保留父帧续体、子序、anchorPass 恢复与清理。380 帧无头探针 trace/state/BMP 与 P0-0 逐字节一致，调用计数相同，最大调用栈深 12→9，Player 深度仍 4；79 项 motionplayer 单测通过。
- 未做：A1–A6 拆成六个提交（本轮为 A1–A4、A5–A6 两个提交）、A 阶段新定向单测（暂复用已有 79 项与探针对拍）、P0-B 版本化拓扑计划、P0-D 锚点依赖闭包/相机预遍、P0-C 结果版本与变化跳过。真实窗口 A 阶段复跑见 `out/p0a-windowA`；其余仅 Windows x64 Debug。
- 后续补充：`PlayerRuntime` 已有 `EvaluationGeneration{topology,resource,physicsRules}` 与基于 root 子树结构与内容指纹的 `MotionEvaluationPlan` 缓存骨架；reset 递增 resource、build 后 shape 变化递增 topology、物理规则 reset 递增 physicsRules，`[motion-stats]` 增加 plan_builds/plan_hits/plan_topology_rebuilds/plan_resource_rebinds/plan_rule_updates。调度器尚未消费该计划，P0-B 仍只完成版本与缓存骨架；P0-D/P0-C 未做。

## 已核对的现状

- 生产入口 `EmotePlayer::progress` 经 `advanceByMilliseconds` 进入 `advanceEmoteFrame`；`Player.progress` 走 `progressCompatMethod`，另有 `frameProgress`、`updateLayers`、`skip` 等直接入口。[PlayerFrameProgress.cpp](../../../../cpp/plugins/motionplayer/PlayerFrameProgress.cpp) 的 `advanceEmoteFrame` 先做时间线/变量动画/控制器/眨眼/参数同步；有物理规则或相机速度时先执行预遍 `evaluateEmoteLayers`，再 `updateSwingPhysics` 和参数同步，最后完整执行第二遍 `evaluateEmoteLayers`。
- 预遍有两种触发来源：物理预遍 `_physicsAnchorPass` 非空；**无物理但相机速度非零时也会预遍**，此时 `_physicsAnchorPass` 为 `nullptr`（[PlayerFrameProgress.cpp](../../../../cpp/plugins/motionplayer/PlayerFrameProgress.cpp) 的物理/相机分支）。不能只按“有没有锚点”决定是否执行预遍。
- 物理预遍不是“只算锚点”：它仍跑 Phase1/2、相机约束、顶点、可见性、形状 AABB/几何和子 Player；只在曲面阶段对非锚点节点跳过最终网格，并让无目标锚点的已初始化子树跳过。预遍会写 `MotionNode` 的变换、曲面、可见性等运行时状态；与最终遍共用同一份节点状态。[PlayerUpdateChildMotion.cpp](../../../../cpp/plugins/motionplayer/PlayerUpdateChildMotion.cpp)、[PlayerUpdateGeometry.cpp](../../../../cpp/plugins/motionplayer/PlayerUpdateGeometry.cpp)
- 父子是交错的：emote 下父方 Phase1/2→CameraConstraint→Vertex→Visibility→CameraNode→ShapeAABB→ShapeGeometry 先完成，再在 MotionSubNode 中逐个完整执行子 Player 的 `frameProgress(0)`→`updateLayers`；所有子完成后父才做 `updateEmoteSurfaceGeometry`。子曲面链的 `appendAncestors` 还会沿 `_parentPlayer` 读取父链节点；非 emote 父在子之后还有 ParticleEmitter→ParticleSystem→AnchorNode。[PlayerUpdateLayers.cpp](../../../../cpp/plugins/motionplayer/PlayerUpdateLayers.cpp)、[PlayerUpdateChildMotion.cpp](../../../../cpp/plugins/motionplayer/PlayerUpdateChildMotion.cpp)、[PlayerUpdateGeometry.cpp](../../../../cpp/plugins/motionplayer/PlayerUpdateGeometry.cpp)
- 锚点采样 `sampleAnchors` 按父→子→孙深度优先，`nodeLabelMap` 同树最后建树者胜，跨 Player 后访问者覆盖前者；`_physics.update` 固定 60 Hz、余数跨帧保留，**即使当帧 `steps=0` 也写全部控制输出**，随后经 `writeEvalOutputValue`/`bindParameterValue` 递归写子 Player 参数。[PlayerFrameProgress.cpp](../../../../cpp/plugins/motionplayer/PlayerFrameProgress.cpp)、[PhysicsControl.h](../../../../cpp/plugins/motionplayer/PhysicsControl.h)
- 其他 `Player` 间递归：type4 粒子子 Player 的 `frameProgress`+`updateLayers`（非 emote 路径）；`hasPhysicsAnchor`；`bindParameterValue` 整树写参数；`calcBounds` 递归子 Player/粒子；`prepareRenderItems`→`appendPreparedRenderItems` 递归子 Player；`hitTestLayer`、`getAllplaying` 等查询也可递归。子 Player 的 `updateLayers` 可走自己的 emote 或非 emote 分支，不能按父方模式统一。[PlayerUpdateParticles.cpp](../../../../cpp/plugins/motionplayer/PlayerUpdateParticles.cpp)、[PlayerRenderItems.cpp](../../../../cpp/plugins/motionplayer/PlayerRenderItems.cpp)、[PlayerVariable.cpp](../../../../cpp/plugins/motionplayer/PlayerVariable.cpp)
- 现有可复用缓存包括锚点标签绑定缓存、形状/网格完整输入签名缓存、单遍内 `sourceGeometryRefreshed` 复用、线程局部曲面缓冲；它们只缓存局部结果，不能替代跨帧输入脏标记。节点 `flags`、`delta.dirty`、`accumulated.dirty` 在一遍结束即清；`_emoteDirty` 是置真后未复位的粘滞闩，不能当作“本帧输入是否变化”。[RuntimeSupport.h](../../../../cpp/plugins/motionplayer/RuntimeSupport.h)、[PlayerUpdateLayers.cpp](../../../../cpp/plugins/motionplayer/PlayerUpdateLayers.cpp)、[Player.h](../../../../cpp/plugins/motionplayer/Player.h)
- 必须顺序推进、不能因“画面没脏”跳过：时间线/控制器/混合比、眨眼（`dt=0` 也消费共享 RNG）、物理积分器/余数/风、相机约束与相机节点、粒子发射/轨迹/随机、事件队列、TJS 回调与动态 `onFindMotion`/建树/粒子增删；执行顺序会改变随机流和锚点覆盖结果。[PlayerFrameProgress.cpp](../../../../cpp/plugins/motionplayer/PlayerFrameProgress.cpp)、[PlayerUpdateParticles.cpp](../../../../cpp/plugins/motionplayer/PlayerUpdateParticles.cpp)
- 上一轮窗口统计显示，稳定场景仍每帧建树约 10 次、涉及 48 个节点；`slot.done` 会调用子树重置，换源/重建也会走 `onFindMotion`/`buildNodeTree`。[PlayerUpdateChildMotion.cpp](../../../../cpp/plugins/motionplayer/PlayerUpdateChildMotion.cpp) 的具体调用来源尚未归因，列为 P0-0 必查项；在这些建树是否改变真实拓扑之前，不能承诺 P0-B 稳定段零重建。

## 目标执行模型

- **计划与版本**：根 Player 的 `MotionEvaluationPlan` 只描述结构、阶段与顺序：条目按 DFS 记录逻辑路径、边类型（motion/粒子）、父条目、执行模式、有序子条目；规则相关的锚点索引另存。版本拆为三个，不能“任何 `buildNodeTree`/`resetNodeTreeKeepRoot` 都使全计划失效”：

  ```cpp
  struct EvaluationGeneration {
      uint64_t topology;     // 计划条目、父子边、兄弟顺序、子槽数量真正变化
      uint64_t resource;     // motion/节点内容/纹理源等资源重建；尽量只重绑条目和清内容缓存
      uint64_t physicsRules; // 物理规则变化；只失效锚点规则索引，不重建拓扑计划
  };
  ```

  `topology` 用逻辑路径或结构指纹判断：`slot.done` 清空后又建回同形树时，`resource` 变化而 `topology` 可以不变；节点数、顺序、父子关系或子槽集合变了才递增。若 P0-0 证明每帧 10 次建树确实改变真实拓扑，先修正调用来源/定义，不得带病宣称零重建。
- **显式栈**：`TaskFrame { entry, pass, phase, cursor, savedFlags }`。父在 MotionSubNode/粒子子步保存游标后压入子帧，完成弹回继续；不再调用 `child->frameProgress`/`child->updateLayers`。任务粒度细到现有阶段（Phase1、Phase2、CameraConstraint…SurfaceGeometry、物理采样/积分等），不能压成“每 Player 一个整帧任务”。
- **静态计划 + 运行期门控**：预计算顺序与依赖，但不把门控真值求死。`_physicsAnchorPass` 剪枝、`runChildStep`、`slot done`、`_noUpdateYet`、`_queuing`、是否有物理/相机速度都在执行时判断；跳过只决定任务体是否执行，不移动屏障。动态粒子子项按运行时顺序插入显式栈，不能只靠一次静态扁平列表。
- **阶段类型与结果有效性**：调度器显式区分预遍语义（物理、相机及两者组合）和最终遍，以及三种结果状态；最终遍跳过不能只看输入签名：

  ```cpp
  enum class EvaluationPass {
      PhysicsAnchor, CameraPrepass, PhysicsAnchorAndCamera, Final
  };
  enum class EvaluationResultKind { Invalid, AnchorOnly, Final };
  ```

  物理与相机速度同时存在时仍只执行一遍预遍，但必须同时满足两种语义，不能只归为 `PhysicsAnchor` 而按锚点剪枝丢掉相机需要的节点。预遍（含相机预遍）执行到或覆盖的条目，其结果降级为 `AnchorOnly`（表示非最终结果；未触碰且依赖未变者才可保留 `Final`）。最终遍可复用必须同时满足：输入版本一致、结果仍为 `Final`、本次预遍未覆盖对应结果、所有依赖仍有效。长期可把锚点采样移到独立缓冲区以减少两阶段状态污染，但不作为 P0-D 的前置条件。
- **有序边**：① 父 prelude/Phase2/几何与根变换写入 → 子 `frameProgress`/参数同步/求值；② 父链祖先状态 → 子曲面链；③ 兄弟严格按节点顺序（共享 RNG、锚点后胜、事件/粒子顺序），不并行；④ 预遍全部任务 → 根采样/固定步积分 → 参数同步 → 子最终预遍/最终完整求值 → 父方所有子之后的阶段；⑤ 非 emote 的 MotionSubNode → ParticleEmitter → ParticleSystem → AnchorNode；⑥ 求值完成 → `calcBounds`/事件派发；draw 时再准备渲染项并保持原顺序。
- **重入与生命周期**：每个调度上下文持有不可变计划快照（共享所有权）和创建时的 generation；每个恢复点核对结构版本、节点身份与子 Player 身份。TJS 回调重入若改变了 `topology`/`resource`，旧游标和节点索引可能指向新节点，**不得继续恢复外层旧任务**：在安全边界终止当前外层调度调用，逐一撤销未完成帧，RAII 恢复 `_physicsAnchorPass` 等临时状态，标记计划失效，下一次根调用重建。调度器自身在粒子增删/slot 重建时通过显式上下文 API 更新当前子项，只更新本遍已知的有序任务，不按外部失效处理。用回调重入、换源、删除子 Player 的测试证明无悬空引用、无状态泄漏，并记录该重入取消规则。
- **API 与递归口径**：公开入口签名不变，作为根调用启动独立调度上下文；内部子步统一走上下文，调度器是调用栈上的局部对象，无全局单例。TJS `onAction`/`onSync` 只在原来的求值后边界派发。递归统计覆盖帧路径的 `frameProgress`/`updateLayers`/`evaluateEmoteLayers`/`advanceEmoteFrame`、锚点采样、`calcBounds`、`prepareRenderItems`、`bindParameterValue` 及 motion/粒子子步；`NodeTree::walkTree`、曲面链求值、纯函数矩阵/Bezier 内部递归不算 Player 间调用。`hitTestLayer`、`getAllplaying` 等查询也改为迭代，避免字面口径留下例外；draw 仍消费已扁平化的 prepared items，不迁移渲染后端。

## 分阶段实施

### P0-0 基线、确定性、建树来源与观测（必须先做）

| 项 | 工作 | 通过条件 |
|---|---|---|
| 基线冻结 | 单独提交当前 dirty 优化，或同时记录源码提交、diff 哈希、构建 preset 与二进制 SHA-256 | 任一后续结果可绑定唯一源码与二进制身份 |
| RNG 确定性 | 追踪共享随机发生器按 Player/调用点的抽取序列；区分 RNG 与 GPU/时序/字体等非确定性来源，同种子重复真实窗口与无头场景 | 同种子重复运行的随机调用序列与抽取结果一致；若不一致给出根因与影响范围。未解决前不得放宽截图验收 |
| 建树来源 | 逐次记录 `buildNodeTree`/`resetNodeTreeKeepRoot`/`onFindMotion` 的 engine frame、稳定 Player id、调用阶段、slot、节点数与前后树形指纹；解释每帧 10 次建树、48 节点的全部来源 | 每次建树 100% 归因；明确哪些真正改变 `topology`、哪些只是 `resource`；给出 P0-B 零重建可行性结论 |
| 子 Player 状态采集 | 扩展现有状态导出/测试 hook，覆盖根与所有子 Player：时间线、变量、参数、物理输出与积分状态、节点变换/可见性、眨眼、事件、随机抽取 | 能逐帧比较全部 Player，不再只有根 `advanceEmoteFrame` 的参数/节点 |
| 递归深度统计 | 记录每帧调用次数、实际最大递归深度与直方图、逐 Player/逐层进入次数、同一 Player 的重复进入次数 | 给出真实树深与重复访问基线；区分“调用次数”“递归深度”“重复访问”，不把 30 个子 Player 当 30 层 |
| 现有窗口验证 | 复用既有 Vulkan 真实窗口 900 帧场景；采集统计区间 721–900 与第 720、900 帧 BMP，并在 Debug 实际场景运行；重复基线确认噪声 | 基线与脚本可复现；重复运行第 720、900 帧 BMP 逐字节一致，否则进入 RNG/确定性定位 |

P0-0 结论交审查后决定 P0-A 的具体边界；建树来源未查清前不得进入 P0-B。

### P0-A 分六步消除 Player 间递归

| 子步 | 改动 | 风险/验证 |
|---|---|---|
| A1 | `hasPhysicsAnchor`、`sampleAnchors` 改迭代/显式遍历 | 低；锚点顺序、后胜、零步输出单测 |
| A2 | `bindParameterValue`、`getAllplaying` 等查询/写回遍历 | 较低；父子参数查找与重复写语义单测 |
| A3 | `calcBounds`、`hitTestLayer` | 中；边界合并、递归查询结果与命中测试 |
| A4 | `prepareRenderItems` / `appendPreparedRenderItems` | 中；render item 顺序、stable_sort、native lifetime |
| A5 | MotionSubNode 子步改显式任务栈与续体 | 高；三级 motion 交错顺序、换源/slot done、回调重入 |
| A6 | ParticleSystem 子动画改显式任务栈 | 高；粒子增删/RNG/清理、边界与子步顺序 |

A1–A6 各自独立提交，先过定向单测/阶段 trace，再过强制窗口回归，通过后再做下一项；A1–A6 全部完成前不宣称“递归为 0”。仅替换控制流，不缓存计划、不做脏跳过；旧路径只作临时差分对照，验证后删除。A 阶段验收：阶段序列逐项等于旧路径；强制窗口 900 帧与 Debug 实际场景一致；调用计数与基线相同；递归入口计数 0；不宣称性能收益。

### P0-B 缓存执行计划与局部失效

- 入口条件：P0-0 已查清每帧 10 次建树来源。根 Player 按 `topology` 缓存计划；`resource` 变化重绑条目、清内容缓存而不重建同形拓扑；`physicsRules` 只更新锚点规则索引。`slot done` 清空后建回同形树不推高 `topology`，只有真实结构变化才重建对应子树/根计划。
- 验收：用构建/失效计数与原因证明初始树和每次真实结构变化各重建一次；P0-0 定义的所有稳定帧不再重建拓扑计划；若调查发现每帧真实拓扑变化，先记录并修正来源，不强行宣称 0。行为与 P0-A 强制窗口 900 帧结果一致。

### P0-D 分离物理锚点/相机预遍与最终求值

- 用 `EvaluationPass::{PhysicsAnchor, CameraPrepass, PhysicsAnchorAndCamera, Final}` 明确触发：有物理规则时执行 `PhysicsAnchor`（带 `_physicsAnchorPass`）；无物理但有相机速度时执行 `CameraPrepass`（`_physicsAnchorPass` 为空）；两者同时存在时执行一遍 `PhysicsAnchorAndCamera`，同时满足锚点与相机语义。锚点剪枝只属于物理语义，`CameraPrepass` 不因“无锚点”跳过，组合 pass 也不能只按锚点剪枝。覆盖三种回归：无物理有相机、有物理无相机、两者同时存在。
- 把锚点读取建成独立依赖闭包：只对规则需要的节点/子 Player 求变换、相机约束和锚点中心；锚点预遍不再顺带跑可见性、形状 AABB/最终网格、粒子和渲染数据准备，但保留原有标志清理、相机副作用与前遍顺序。`updateSwingPhysics` 仍每根 Player 每帧只调一次，固定步、余数、风、`steps=0` 输出和锚点后胜语义不变。预遍覆盖的条目降级为 `AnchorOnly`，不得供最终遍直接复用。
- 只有证明 prelude 幂等后才融合/省略锚点遍的子 `frameProgress(0)`；眨眼即使 `dt=0` 也消耗 RNG，不能因时间未变直接删。验收：强制窗口 900 帧与 Debug 实际场景一致；逐固定步锚点输入、`bust_LR/UD`、`hair_*`、`quake_*` 轨迹与最终画面同基线；图层求值/子推进次数下降并记录来源；三种预遍触发组合通过。

### P0-C 最终结果复用与变化跳过

- 在计划条目/Runtime 上增加独立于既有节点标志的脏位与版本（Timeline、Parameter、Transform、Physics、Geometry、Visibility、Structure）；在脚本 setter、时间线/控制器、眨眼、物理写回、父级传播、换源/建树处设置。记录“求值前版本”，完成后只清未再变的位；不复用粘滞 `_emoteDirty`。
- 跳过只针对**最终完整结果**，且必须同时满足：输入版本一致、`EvaluationResultKind == Final`、本次预遍/相机预遍未覆盖该结果、所有依赖仍有效。预遍触碰的条目先降级，最终遍重新写入 `Final` 后才可被下帧复用；事件、粒子、随机、物理积分、时间推进始终执行。
- 先做保守跳过：整棵子树无待处理输入且无必须推进状态（活动时间线/补间、物理余量或风、相机速度、粒子、事件、眨眼/RNG）时，才复用上次最终求值结果；随后为 `dt=0` 的变化驱动子动画做逐条目输入戳与父变量依赖跟踪。不能只按父级 dirty 粗传：父变量变了只应影响实际消费该变量的子项，依赖未知时保守全标记。
- 验收：变量、眨眼、补间/变换、物理开关、换源、粒子、事件脚本各跑强制窗口 900 帧；强制全量与跳过逐帧一致，事件顺序与 RNG 抽取次数一致；预遍覆盖/结果降级用例覆盖 `Invalid`/`AnchorOnly`/`Final` 转换；目标场景有实际 skip 命中且子推进/图层求值继续下降。命中率不足抵消维护成本时停在 P0-D，不继续 node 级 DAG。

## 验证与观测

- **两条验证轨，互不替代**：

  | 轨道 | 口径 | 用途 |
  |---|---|---|
  | 强制回归（原有） | **Vulkan 真实窗口、900 帧；只统计 721–900；第 720、900 帧 BMP 逐字节一致；Debug 也在实际场景验证** | 每个阶段与 A1–A6 子步的发布门；不得用无头、1740 帧或像素容差替换 |
  | 补充分析（新增） | 无头 seed 0、虚拟时钟每帧 1/60、`opening-late` 后 900 逻辑帧（总 1740）；逐帧计数与全量状态 | 确定性排查、长期性能与逐帧状态回归；不替代强制窗口回归 |

  截图先在两条轨都按逐字节方向处理；在 P0-0 解决 RNG 可复现性前，不得放宽强制窗口的逐字节标准，也不拿容差放行补充轨。`nekopara-vol0` 同二进制跨进程画面哈希的历史波动只作为 P0-0 调查线索，不能作为降低验收的依据。Release 测墙钟，RelWithDebInfo+Tracy 看阶段比例，Debug 实际场景验证稳定性，不把 Debug 只限在单测。
- **先补计数**：`KRKR2_FRAME_STATS=1` 目前只在窗口 `PumpFrame` 生效，无头没有输出；扩展 [FrameDiagnostics.h](../../../../cpp/core/common/FrameDiagnostics.h) 与宿主输出，使两条轨都能逐帧记录。新增：调用次数、实际最大递归深度与直方图、逐 Player 重复进入、按 pass 区分的图层求值、锚点采样、计划构建/失效（按 `topology`/`resource`/`physicsRules` 分因）、结果状态转换、任务执行/跳过、最大任务栈深。现有 `child_steps`、`zero_child_steps`、`selection_passes`、`nodes` 只能作旁证；`KRKR2_MOTION_PROFILE=1` 只覆盖 EmotePlayer 包装且按 120 次 draw 汇总，Tracy 只有 `motion.progress`/`motion.draw` 等粗 zone。统计开启时不计入干净墙钟。
- **阶段顺序 trace**：新增测试 hook 或独立 opt-in trace（记录 engine frame、稳定 Player id、pass、阶段进出、子序、结果状态）；不要改现有 `KRKR2_MOTION_STATE_DUMP` 的参考对照 schema。现有 STATE_DUMP 的 `S` 只含根 `advanceEmoteFrame` 的 params/nodes，无子 Player、label、物理积分器、眨眼/RNG；子层/物理对拍依赖 P0-0 的专用状态采集。
- **补充无头入口**：现有 [nekopara-vol0/steps.json](../../../../tests/smoke/games/nekopara-vol0/steps.json) 只有 240+480+120=840 帧，[run_steps.py](../../../../tests/smoke/core/run_steps.py) 没有追加帧/换 steps 参数；如需推进 1740 帧，新增独立补充 steps 或 `HeadlessClient` 探针，不改现有黄金 profile。商业素材不入库，另建公开双 `EmotePlayer` fixture（共享 ResourceManager、仓库 PSB、SeparateLayerAdaptor）覆盖双根、多层子动画与粒子；真实游戏的 Vulkan 窗口 900 帧仍是强制回归。
- **单测与命令**：复用 [motionplayer/CMakeLists.txt](../../../../tests/unit/plugins/motionplayer/CMakeLists.txt) 已注册的 `motionplayer_blink_tests`（物理、曲面、眨眼、时间线等）、`motionplayer_varlist_seed_tests`、`motionplayer_snapshot_tests`；[physics_control_test.cpp](../../../../tests/unit/plugins/motionplayer/physics_control_test.cpp) 已有锚点绑定失效、零步/后胜、源几何复用用例可作夹具基础，但没有计划/跳过/阶段顺序/重入测试。新增：A1–A6 顺序 trace、计划版本与局部失效、结果状态降级/复用、强制全量 vs 跳过、回调重入/换源/子 Player 销毁、三种预遍组合、固定步物理轨迹与 900 帧状态回归；登记到 CMake。CTest 名称来自 `catch_discover_tests`，直接跑可执行文件过滤 `[physics]`/`[surface]` 或用 `ctest -N` 查实际用例名，不假定 `ctest -R motionplayer` 命中。
- **阶段闸门**：P0-0——六项结论经审查确认；A1–A6——各自顺序/状态测试与强制窗口 900 帧通过，全清后递归入口 0 且调用次数与基线相同；B——按版本分别计数，拓扑计划只在真实结构变化时重建；D——三种预遍组合、固定步物理轨迹/最终状态/窗口画面与基线一致，图层求值与子推进下降，预遍结果不泄漏到最终缓存；C——强制全量与跳过逐帧一致，事件/RNG 顺序一致，结果状态有效，窗口 900 帧通过且目标场景有 skip 命中。任一阶段出现崩溃、脚本错、状态/逐字节截图越界即停，不靠扩大容差掩盖。

## 风险、备选与完成条件

- 最大风险是 MotionSubNode 与 ParticleSystem 循环在子调用前后仍持有局部状态，改成显式栈时要把续体游标和必要局部量放入 `TaskFrame`，不能只把尾调用改 `while`；动态粒子增删、TJS GC 子 Player 生命周期和回调重入比静态树更难，必须覆盖失效、身份核对与无悬空引用测试。
- 顺序副作用不能“顺手清理”：`_physicsAnchorPass` 保存/恢复、`_noUpdateYet`/`_queuing` 清理、`accumulated.dirty`/节点 flags、相机每遍副作用、RNG 抽取都影响后续帧；必须按原位置保留，不把清理挪到统一收尾，并用 RAII 保证异常/重入终止时也恢复。
- 若 P0-0 显示实际递归深度只有两三层，显式任务栈的内存/分派成本可能高于收益：先按深度统计决定是否简化调度器（如只对高开销/高深度路径保留显式续体），不预先假设收益；不得为追求“零递归”复杂度而牺牲可维护性。
- 备选：只保留递归并继续做节点级缓存，风险最低但达不到递归 0 且收益受重复遍历限制；用协程/线程或通用 DAG 引擎会引入调度和调试成本，不优先；把两个主 Player 合成全局帧计划会改变各自 API 的时钟、物理与事件边界，不做。
- 完成条件：P0-0 结论经审查通过；P0-A（A1–A6）、P0-B、P0-D、P0-C 全部满足上表与双轨验收；帧路径 `Player` 间递归入口为 0、稳定段拓扑计划按调查结论满足零重建、物理固定步与脚本观察状态/事件/画面一致、未变化子动画确有跳过且无预遍状态污染；同步更新 [MOTIONPLAYER_PROGRESS.md](../../../../cpp/plugins/motionplayer/docs/MOTIONPLAYER_PROGRESS.md)、[MOTIONPLAYER_ARCHITECTURE.md](../../../../cpp/plugins/motionplayer/docs/MOTIONPLAYER_ARCHITECTURE.md) 与 docs 指南中的计数/验收口径，把本 note 按实际结果迁移；未验证平台与场景明确列出。基线候选与历史测量入口见 [nekopara 优化后调用栈报告](../../implemented/performance/2026-12-17-nekopara-vol0-optimized-runtime-profile.md) 和 [游戏与交互测试](../../../../docs/guides/game-testing.md)。
