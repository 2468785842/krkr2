# MotionPlayer 扁平化求值实施日志（2026-12-19）

本日志记录 [提案正文](2026-12-19-motionplayer-flat-evaluation.md) 的 P0-0 与 P0-A 执行证据。
日期为本轮实施日期；原始日志、trace、CSV、BMP 均在忽略的 `out/`。

## 提交与二进制身份

| 步骤 | 提交 | 说明 |
|---|---|---|
| 基线冻结 | `a9b7dc64` | 冻结 d092aa1f 上既有锚点缓存/源几何复用/perNodeEvalData 清理与提案；Windows Debug `windows-debug` 二进制 SHA-256 `9FEE9EBA0905…` |
| P0-0 | `451d6bc9` | 确定性随机池修复、FrameDiagnostics 扩展、建树/随机 trace、子 Player 状态、RNG 单测 |
| P0-A1–A4 | `b5a19f90` | 锚点/物理锚点、bindParameterValue/getAllplaying、calcBounds/hitTestLayer、prepare/append render items 显式栈 |
| P0-A5–A6 | `f2f63712` | updateLayers/evaluateEmoteLayers/MotionSubNode/ParticleSystem 显式任务栈 |

## P0-0：RNG 确定性

- 现象：修复前相同 seed 0 的两次进程中，`System.createUUID()` 输出不同；游戏上下文 `new Math.RandomGenerator()` 首个随机数 0.628421899624068 / 0.48499995230381，blink 日志帧号也不同。`Math.random` 已由 `TJSSetRandomSeed` 固定，跨进程一致。
- 根因：`TVPRandomSeedPool` 在 `Determinism::Enable` 调用前已被主机/启动期 `TVPPushEnvironNoise` 写入含墙钟/地址噪声的数据；`Enable` 只抑制之后的噪声、没有重置池。`(new Math.RandomGenerator()).random()` 与 `System.createUUID()` 都经 `TVPGetRandomBits128` 读这个池，于是跨进程不同；每个 Player 构造时创建 Math.RandomGenerator，故共享给子 Player 的 blink/粒子抽取序列也随之分叉。
- 修复：`Determinism::Enable(seed)` 调用 `TVPResetRandomSeedPool(seed)`，用 SplitMix64 按 seed 重建池并清零位置/原子状态；之后 `TVPPushEnvironNoise` 仍忽略噪声。显式 seed 构造的 RandomGenerator 原本一致，未改语义。
- 修复后验证（Debug、Vulkan、seed 0）：
  - 真实窗口 900 帧连续两次（`p00-traceA`/`p00-traceB`，`KRKR2_FRAME_STATS=1`、`KRKR2_MOTION_TRACE`、随机 trace）：两份 trace SHA-256 同为 `164353A5…`；第 720、900 帧 BMP 逐字节相同且与旧基线同哈希（`14AE884E…` / `AE5ADC05…`）；blink tick 均为 170.88、336.96，各两次。
  - 无头 1740 帧连续两次（`p00-hA`/`p00-hB`，frame 721–900 子状态 dump）：trace `B1D89A1F…` 相同、state `9C52F226…` 相同、opening-late `C91C0C81…` 相同、late `53C82C49…` 相同；每帧 32 个 Player、180 帧共 5760 条状态。
  - `random_determinism_tests` 5 断言通过；旧 79 项 motionplayer unit 通过。
- 新单测 fixture 复现方式：`krkr::determinism::Enable(7)` 前后推噪声、两次取随机 bits 应与重启用同 seed 相同、seed 8 不同；实现见 `tests/unit/core/utils/random_determinism_test.cpp`。

## P0-0：建树来源与递归深度

稳定段窗口 frame 721–900（`p00-traceA`，与 `p00-traceB` 完全一致）：

- `[motion-stats]` 每帧固定：entries 2618、frameProgress 34、updateLayers 34、evaluateEmoteLayers 38、advanceEmoteFrame 2、anchorSample 32、calcBounds 2、prepareRenderItems 32、appendPreparedRenderItems 32、bindParameterValue 2330、updateSwingPhysics 2、hasPhysicsAnchor 30、motionChildStep 50、particleChildStep 0；eval final 32 / physicsAnchor 6 / cameraPrepass 0 / combined 0；treeResets 20、findMotion 10、findMotionReloads 10；max depth 12、player max depth 4（含根）、distinctPlayers 32、maxPlayerEntries 178。
- 逐次建树 trace（frame 900 共 40 条 tree 事件）：10 次 `onFindMotion` 全是 `slot=瞳R/涙R/瞳L/涙L/口_基礎`（各两次，两个根各 5 个 type=3 子 Player），`phase=layers.motionSubNode`、`flags=1 (PlayFlagForce)`、`detail=reloaded`；每次 reload 走 `initEmoteMotion → resetNodeTreeForBuild(reset) → buildNodeTree(reset + build)`，对应 20 次 reset、10 次 build、48 个 built_nodes（7+4+7+4+2 每根 24，两个根）。`onFindMotion` 的 `motionNode.flags & 0x01` 初始化闩与 `motionFlags|parameterMode` 每帧强制重载；`flags=1` 为 force。
- 每次 build 后 `shape_after` 在同一 Player 上跨帧不变（例如 7 节点子 Player 固定 `04339963…`），build 前 shape 是刚 reset 的根-only `eb15088e…`；因此稳定段真实 topology 未变，全部是 resource/init 重载。结论：P0-B 的“稳定段不重建拓扑计划”入口条件满足，但不应把 `onFindMotion` 强行改成跳过，因为 A 阶段要求调用计数不变。
- 子 Player 状态 hook：`KRKR2_MOTION_CHILD_STATE=<file>`（`..._FROM`/`..._TO` 限帧，1 基 engine frame）逐 Player 输出 frame、稳定 id、parent、depth、motion path、时间/时钟、随机 draws+hash+last、variables/evalResults 排序表、parameters、timelines（时间/混合/轨道/animator）、physics 积分器（anchors/busts/chains/remainder/wind/gusts）、节点 accumulated/delta/surface、blink 状态、pending events、camera/物理标志。已有 `KRKR2_MOTION_STATE_DUMP` schema 未改。
- `KRKR2_MOTION_TRACE=<file>` 写 JSONL：tree 事件含 frame/what/player/parent/phase/slot/flags/nodes_before/after/shape_before/after/clip/detail；`KRKR2_MOTION_TRACE_RANDOM=1` 追加每次 random 抽取（player/site/index/value）。`KRKR2_FRAME_STATS=1` 的 `[frame-stats]` 字段名/顺序保持不变，新增独立 `[motion-stats]` 行，窗口与无头宿主共用 `ReportCounters`。

## P0-A：显式栈结果

- A1：`sampleAnchors` 与 `hasPhysicsAnchor` 改为前序 DFS 的显式 vector 栈，子序按 `motionSubNodeIndices` 正序、锚点仍后访问者覆盖。
- A2：`bindParameterValue` visit（含 motion type3 与 particle type4 子 Player）与 `getAllplaying` 改为显式栈；保持父条目先、子节点原序。
- A3：`calcBounds` post-order 帧栈保存 haveBounds/粒子游标，保持 `gActivePrepareRenderPlayers` 生命周期与粒子 child 也参与合并的旧语义；`hitTestLayer` 显式 DFS（按 label map 命中顺序）。
- A4：`prepareRenderItems`/`appendPreparedRenderItems` 拆为可挂起帧：`PlayerRuntime::renderPrepareState` 保存 requiredGroupNodeIndices、nodeIndex、particle cursor、pending child、saved child affine；父帧挂起后由调度器压入子 full prepare 帧，恢复时先还原 child affine、合并 child items/debug note、再继续本节点 own entry；最终 sort/parentItem/childItems 链接与 inherited flag 恢复保持原顺序。
- A5–A6：`updateLayers`/`evaluateEmoteLayers` 只建一个局部 `LayerTaskFrame` 栈；emote-like 的 updateLayers guard 委托 Evaluate guard；`advanceMotionSubNodeStep`/`advanceParticleSystemStep` 保存 nodeIndex、particle cursor/count、pending child、saved anchorPass；子 `frameProgress` 调用后把 `updateLayers` 压入同一栈，完成后恢复 anchorPass 再继续父帧后段（emote 的 updateEmoteSurfaceGeometry、非 emote 的 ParticleEmitter→ParticleSystem→AnchorNode/cleanup）。
- 回归：`out/p00-stateprobe`（380 帧、玩家创建前后）与 `out/p0a-stateprobe`、`out/p0a4-stateprobe2`、`out/p0a5-stateprobe`、`out/p0a6-stateprobe` 的 trace/state 字节相同（trace SHA-256 `3FB456CF…` 等），state`6937078D…`；帧 hash 14300119487310364590 一致；motion-stats 调用计数逐项相同，max_depth 12→9（A5/A6 去递归后），player_max_depth 仍 4（1280×720 帧），distinctPlayers 32。
- 79 项 motionplayer unit 通过；`out/p0a56-test-build.log` 构建 exit 0。
- 真实窗口 900 帧 A 阶段复跑（`out/p0a-windowA`，Windows x64 Debug、Vulkan、seed 0）：trace 与 `p00-traceA` 逐项相同（7369258 字节、SHA-256 `164353A5…`），第 720、900 帧 BMP 与基线同哈希（`14AE884E…`/`AE5ADC05…`），motion-stats 调用计数逐项相同，最大调用栈深 12→9，Player 深度仍 4。

## 未实施与边界

- 验证阻塞记录：round 8–9 期间工作区并发改动使 `cpp/core/host/sdl3/SdlHost.cpp` 引用未声明的 `gpuMode`/`renderer`/`texture`（与 MotionPlayer 无关），`cmake --build --preset windows-debug --target krkr2` exit 2，MotionPlayer 测试目标无法重编译；待主机改动恢复后才继续新增验证。已有 80 项 MotionPlayer 单测与窗口/无头基线证据来自此前可构建树。

- 后续追加 P0-B 骨架：`EvaluationGeneration` 三版本、`MotionEvaluationPlan`（条目含稳定 Player id/parent/depth/edge，shape/resourceStamp/physicsStamp），`ensureMotionEvaluationPlan()` 在根 `advanceEmoteFrame` 调用；`[motion-stats]` 增 plan_* 五项。380 帧探针 trace/state/BMP 仍与基线一致；计划仅构建/计数，尚未被调度器消费，故 P0-B 未完成。
- 计划 shape 指纹只保留拓扑字段（index/parent/nodeType/label/child presence），移除会随几何阶段变化的 meshType/meshDivX/meshDivY。复测 `out/p0b2-stateprobe`：frame 375 初始 build 2，frame 376 首帧 MotionSubNode 真结构固定后 rebuild 2，frame 377–380 每帧 hits 2 / topology_rebuilds 0 / resource_rebinds 2（每帧 20 次 force reload 只计 resource）；state 与基线逐字节一致，trace 因 shape 指纹字段改变而与旧基线不同。
- 新增单测 `tree shape fingerprint tracks topology but not geometry fields`：几何运行字段变化不改 shape，label/parent 变化改 shape（3 断言通过）。
- P0-D 前置骨架：`EvaluationResultKind{Invalid,AnchorOnly,Final}` 已落到 `PlayerRuntime`，Evaluate 任务按当前 `EvaluationPass` 设置结果种类，`[motion-stats]` 增 result_invalid/anchor_only/final 转换计数（380 帧探针 frame 380 为 anchor_only 6 / final 6）；尚无输入版本与跳过。
- 并发 SdlHost 改动恢复可构建后，新增 `tree build bumps topology generation only on real shape change` 单测通过（3 断言）：reset 只增 resource，同形成树不增 topology，增加节点使 topology 递增。

- P0-B（执行计划缓存/拓扑 resource physicsRules 版本）、P0-D（锚点独立依赖闭包、相机预遍语义拆分）、P0-C（Final/AnchorOnly 结果版本与变化跳过）尚未开始；提案仍为 proposed。
- A1–A6 未按提案拆成六个独立提交（本轮合并为 A1–A4、A5–A6），且未新增 A1–A6 专用单测/阶段 trace；目前以 79 项已有单测与 380 帧无头 trace/state/BMP 对拍、无头 1740 帧对拍为证据。
- 本日志测量为 Windows x64 Debug；未验证 Release/Tracy、Linux/macOS/Android 或真实音频/完整剧情。

## 2026-12-20 续作（工作区）

工作区已有计划消费、静态叶跳过和预遍拆分，以上“尚未开始”为此前提交时的状态。
本轮在 PlayerUpdateLayers.cpp 复用 PhysicsAnchorCache 的失效边界，懒建重名锚点与相机索引，
复用 hasPhysicsAnchor 查询子树，祖先去重。新增用例覆盖重名、相机开关、换规则与重建。
Windows x64 Debug 三个 motionplayer 目标构建成功，模块 CTest 89/89 通过。
同机临时 Catch2 用例（含建树，512 层，每 64 层一个同名目标，连续计算 5000 次闭包）
优化前 2.186/2.193 s，优化后 0.106/0.105 s。临时基准已移出测试，见 out/motion-bench-body.txt。
未重跑游戏帧对拍，未测 Release/Tracy 与其他平台，不能据此估计整帧收益。

## Tracy 曲面求值复测（Windows x64）

用 windows-tracy（RelWithDebInfo，Tracy 0.13.1）和隔离副本，窗口 RPC、Vulkan、
1280×720、seed 0，推进 1020 帧。按 csvexport -u 的 engine.frame 取最后 240 帧。
out/tracy-motion/{base,batch,shared} 分别记录基线、按行四点批处理、再复用遍内共有祖先路径。
三次末帧 BMP 相同（610d5cac…）。每帧 motion.geometry 平均 10.137 → 9.365 → 8.378 ms，
engine.frame 平均 38.558 → 37.910 → 36.322 ms，中位 37.502 → 36.774 → 35.961 ms。
最终 motion.draw.sla 自身 10.077 ms，motion.selection 3.989 ms。均为 CPU 时间，
SLA 包含未细分的驱动调用与等待，后续宜拆分绘制和提交。

普通 Release 窗口 781–1260 帧各一次，17.826 → 17.298 秒，26.93 → 27.75 UPS，
末帧相同（b820e622…）。另跑无头 781–840 帧，1920 条状态逐字节相同（350D2197…），
第 840 帧 BMP 一致（c91c0c81…）。有后台构建活动，未统计长期波动，未验其他平台。
