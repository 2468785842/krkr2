# motionplayer E-mote 眨眼/口型/摆动与下半身：运行时复现与分层

Status: proposed（四类症状已在 windows-debug 真实运行中分层：眨眼未复现；口型/身体静止归因于脚本未
启动时间线；下半身未进入画面、type=12 蒙版差异只到静态假设，仍待 A/B 定位）

> 2026-12-15 接续。`dev@47dbe61` 已包含变量默认值修复（`efc9991`）。本轮按
> `krkrsdl3@c774f5e` 对齐控制轨逐帧采样、主轨终值和差分叠加，并补充空节点帧行为。
> 第 4 项的 0 值实现已存在，完整引擎复验及真实立绘的蒙版 A/B 仍待进行。下面保留原采集结果。
>
> 证据目录 `out/motion-repro/`（忽略，不入库）。采集脚本 `probe.py`，引擎侧只读开关
> `KRKR2_MOTION_TRACE_TL/TLST/NODES`，脚本侧每帧 TJS eval 读 `EmotePlayer`。
> 前置与采集口径见 [nekopara-motion-runtime](2026-12-06-nekopara-motion-runtime.md)。

## 构建身份

- `cmake --preset windows-debug -DENABLE_TESTS=ON` + `cmake --build --preset windows-debug`，
  `BUILD-EXIT=0`（`out/motion-repro/build.out`）。本机 shell 无 MSVC 环境，必须先 `vcvars64.bat`。
- 源码 `dev@0609a157`，`cpp/plugins/motionplayer` 与其单测目录无未提交改动；
  `krkr2.exe` 2026-12-11 14:44 链接；参照 `out/ref/krkrsdl3@c774f5e`。
- Debug 构建跑 Vol.0 约 1~1.5 s/帧：`run_game.py nekopara-vol0` 840 帧约 20 分钟，**必须后台跑**。
- 基线 smoke：passed，`frame_hash=9158217391996747287`，与原 note 一致 ⇒ 身份核对通过。

## 采集口径（本次踩到的坑）

- `kag.conductor.trigger("click")` 能越过 `cur=18` 的点击等待，但**第一次就把立绘清出画面**：
  `cur` 24→26→29→33→35 的截图都是空房间背景。空房间上「连续 N 帧帧哈希不变」**不能**当作动画失效证据。
- 检查点：`cur=18`（两角色在画面内、点击等待）与 `cur≥24`（无立绘）必须分开下结论。
- Vol.0 的 envobject 是 `EnvLayerObject`：立绘层在 `world_object.envobjects["ショコラ"].targetLayer`，
  不是 `layer`；遍历全部 envobject 时 `bgm` 没有 `targetLayer`，要逐个 try。
- 脚本推进链：`MainWindow.updateFlipLayers` → `AffineLayer.updateFlip(now)` → `isFlip()`（emote 恒真）
  → `AffineSourceMotion.updateFlip` 置 `_interval = now - _lastTick` → `drawAffine` 里
  `_player.progress(_interval)`。即 emote 每次层更新都会 `progress(>0)`。
- `tlparam` 日志打印的是**归一化刻度** `(clamp(raw) - rangeBegin) * scale`：`全体構造` 的参数范围
  `[-30,30]/division 60`，所以 `30.000` = raw 0；`face_eye_open` 范围 `[-10,50]`，`10.000` = raw 0
  （「通常」）。**不要把 30/10 读成"变量卡在最大值"**。

## 运行时数据（同一检查点连续 120 帧）

| 检查点 | 帧哈希 | 在播时间线 | 眨眼事件 | 结论 |
|---|---|---|---|---|
| `cur=18`（立绘在画面内） | 两次独立运行一致：17 个不同值。第 2–33 帧同一值，34–95 每帧变且**对称往返**（哈希序列 36↔93、38↔91 … 逐对相同），96 起回到与 2–33 **完全相同**的值 | `playing=[]` 全程（426 条 `tlstate`） | `tick=64.32 / 200.64 / 269.76`，`blinkFrameCount=16` | 帧变化与眨眼事件时间吻合、往返对称、终态复原，符合眨眼而非漂移；但第 40 帧截图双眼仍睁开，未截到闭合瞬间 ⇒ ② 记为「未复现，眨眼证据为帧哈希而非闭合截图」。`body_UD` raw 恒 0 ⇒ 无身体摆动是因为**脚本此时没有 playTimeline** |
| `cur=24~35`（空房间） | 空房间段 41 帧不变 | 脚本 `playTimeline(差分用_waiting_loop, 3)`，`ct` 5.76→109.44，`body_UD` raw 0→+9.3→−9.7，`胴体同期UD.tick` 同步跟随 | — | **引擎推进且变量/节点 tick 一致**；但立绘已不在画面内，无法据此判定渲染是否生效 |

- 对照 krkrsdl3：`progress`（`emoteplayerclass.cpp:832-873`）无条件 `controlTick += frames`，
  `updateTimelineControl`（`emoterunner.cpp:1154`）每帧 `controlVariables = baseVariables` 再叠加
  `currTimeline`；`updateEyeControl`（`:1078`）只在 `current <= endFrame` 时眨眼。我方
  `progressEmoteLike_sdl3`（`PlayerFrameProgress.cpp:1179-1255`）顺序一致：控制器 → `applyEyeBlink`
  → `syncParameterEntries` → `updateLayers` → `updateSwingPhysics`。
- 四类症状分层：
  - ② 眨眼：**未复现**。引擎 `applyEyeBlink` 在 `tick=64/200/269` 触发，帧哈希随之对称往返并复原；
    但没截到闭眼帧，闭合画面本身仍**未直接确认**。
  - ③ 口型、④ 身体/头发/胸部摆动：在 `cur=18` 属于**脚本没启动时间线**（`face_talk=0`、`playing=[]`）；
    `cur≥24` 时间线启动后变量与节点 tick 正确推进，渲染是否生效**未验证**（立绘不在画面内）。
  - ① 下半身：未在本轮截图出现（开场与后续检查点都只到胸部以上或无立绘），见下节。
- 物理：`updateSwingPhysics` 在 `progressEmoteLike_sdl3` 中被调用（同一函数体，无独立日志）。
  锚点取 `node.accumulated.posX/posY`（`PlayerFrameProgress.cpp:1006-1016`）；参照在投影前的模型空间
  取曲面中心且 `root.currZx = 1/modelScale`（`emoterunner.cpp:1222-1230`、`emoteplayerclass.cpp:862-873`）。
  本轮**没有**得到能区分两者差异的运行时数据（`bust_UD/hair_*` 未进 TRACE_NODES，且立绘离屏）。

## 单测复现（独立目标，已知失败）

`tests/unit-tests/plugins/motionplayer/emote_varlist_seed_test.cpp`（`[varlist-zero-seed]`）：
真实夹具 `e-mote3.0バニラパジャマa.psb`，`Player::loadFromSnapshot` 后断言 14 个 `variableList`
标签 `getVariable == 0`。参照 `emotefile.cpp:1050-1062` 把 `_varList` 每个 key 插成 `0.0f`；
我方 `seedEmoteVariableDefaultsLike_sdl3`（`PlayerCore.cpp:946-963`）用 `variableFrames.front().value`
（`RuntimeSupport.cpp:394-453` 把带标签的量程表 `[-30 左, 0 正面, 30 右]` 当成帧列表）。
结果 `-30.0 == Approx(0.0)`，12/14 标签失败。

**已知失败：`_varList` 语义差异。** 用例登记在独立目标 `motionplayer_varlist_seed_tests`
（不并入 `motionplayer_blink_tests`，不 SKIP），修复前保持红灯；`motionplayer_blink_tests`
回到 53/53、`motionplayer_snapshot_tests` 4/4，修种子逻辑时不得让这两个套件回归。

**注意**：这条差异在真实运行里**不是**「画面不动」的原因——运行时参数表读数是刻度 30（raw 0），
`initialParameterRawValueLike_0x6B1ABC` 先查 `_evalResultValues/_variableValues`，首帧前已被时间线/脚本
覆盖为 0。它是「`_varList` 语义与参照不一致」的独立缺陷，修复时按上面证据单独验证，不要挂到动画症状上。

## type=12 蒙版路径（静态，未做 A/B）

- 夹具 `下半身変形基礎`：type=12、`stencilType=5`、`stencilCompositeMaskLayerList=["下半身変形基礎"]`，
  子节点 `□下半身マスク配置_le`。运行日志确认子 motion 已建树（`buildNodeTree: clipLabel='下半身変形基礎' … 11 nodes`）。
- 参照 `emoterunner.cpp:305-316`：type=12 自身 `isLayout`、不绘制；`:485-493` 把蒙版列表节点挂到
  `renderMethod[0].layerNode`；`:649-669` 先把蒙版层画进 `maskTarget`，再 `SetMask(maskTarget)` 裁剪**整棵子树**。
- 我方 `PlayerRenderItems.cpp:512-524/606-628`：`(stencilType & 4)` 的 type=12 作为合成父项；
  `PlayerRenderExecute.cpp:829-849` 对每个子项调 `applyMotionAlphaMaskLike_0x6AF104`；
  `PlayerRenderInternal.cpp:706-746` 的 `switch(itemFlags) case 5/6` 在 `MaskModeAlpha` 下执行
  `dstAlpha = srcAlpha + (255-srcAlpha)*dstAlpha/255`（并集/提亮），而参照语义是按蒙版 alpha **裁剪**。
- 这只是待验证假设。按 AGENTS.md 定位顺序，下一步必须：同一检查点截图，对 `stencilType=5` 分支做
  A/B（把 case 5 改为乘法裁剪 vs 现状），用人物区域像素差与蒙版层 `paintBox` 作证据，再改语义。

## 下一步（按顺序）

1. 找到「立绘下半身在画面内」的检查点（需要滚动/站位变化的场景，或用 `out/t26-scene` 这类自建场景），
   同时采截图 + `TRACE_NODES` 含 `bust_UD/hair_UD`，补 ④ 与 ① 的运行时证据。
2. 在该检查点对 type=12 `case 5` 做裁剪 vs 现状 A/B，记录区域哈希与像素差。
3. 物理锚点：同一帧比较「`accumulated.posX/Y`」与「投影前曲面中心」两种采样下 `bust_UD` 的写回值。
4. `_varList` 种子按参照改 0（`seedEmoteVariableDefaultsLike_sdl3` 对齐 `emotefile.cpp:1061` 的 `0.0f`）
   并让 `motionplayer_varlist_seed_tests` 转绿；同步 `MOTIONPLAYER_PSB_STRUCT.md`。
5. `probe.py` 的截图写出的是 BMP 内容配 `.png` 扩展名，入库前要先改名再 `bmp_to_png`。

## 2026-12-16 续修（GPU 遮罩 + 参考对齐）

按用户反馈“下半身部分消失、腮红短暂变浓又恢复”继续对齐 `krkrsdl3@c774f5e` 的
`emoteplayer`，本地修改（未推送 CI）：

- **遮罩 GPU 化**：`applyMotionAlphaMaskLike_0x6AF104` 主路径改走
  `iTVPRenderManager::MaskAlpha` → `Device::MaskAlpha` + `gpu_motionmask.frag`；
  复合模板（`stencilType & 4`）按参考 `SetMask`/`GLRenderBackend` 的
  `maskColor.a < 0.5` 二值裁剪（alpha < 128 → 0，否则保留 dst alpha），不再使用
  libkrkr2 的 case 5/6 union/提亮公式；非双驻留/非 RGBA 保留 CPU 兜底。
- **腮红/控制轨结束回弹**：`preProgressPlayingTimelinesLike_0x671764` 先前在
  `applyEvalResultPostProcessLike_0x67CC9C` 采样最后一帧/写回 base 之前就把结束的
  主 timeline 从 `playingTimelineLabels` 移除，导致 timeline 设过的变量（如
  `face_cheek`）在结束瞬间弹回 base。现在结束主轨保留到后处理按 `lastTime` 采样并
  按 `blend` 写回 base 后再移除。
- **时间轨/变量语义**：`emoteParameterTick` 只 clamp/线性映射，不再按
  `discretization` 截断整数；emote 的 `setVariable` 除 selectorControl 外统一走
  base tween/immediate（不再按 controllerBindings 分桶导致 `face_eye_open`/
  `face_talk`/物理变量变成无操作或二值跳变），selector 递归 option 使用同一
  time/easing；`play()` 前清空旧 timeline、变量过渡、控制器/眨眼状态并从默认变量
  重新 seed；新增 `_stopped` 停止门；`playing`/`allplaying`/`tickCount` 在
  EmotePlayer 上暴露，`playing`/`animating` 按主 clip 的 `clockPassed/_playing` 语义。
- **tick/帧选择**：只有 `metadata.variableList` 非空时 body 时间轴才冻结为 0
  （type=1 无 variableList 的 PSB 用 playback clock）；`selectEmoteNodeFrames` 的
  末尾空帧回退改为在任意 `current empty && next == null` 时保留最后 eligible
  layout/blank/shape 帧；motion 节点补 2→0 / 3→0 末尾 tick clamp。
- **物理 lane/顺序**：物理输出改走 control-only `writeEvalOutputValueLike`，不再写
  base 参与下帧 timeline 混合；先采样锚点→更新物理→重同步参数→重新求值几何，使
  摆动同帧生效。

验证：本地 `motionplayer` 三个测试目标全过（61+4+8 cases），`sdlgpu_tests` 新增
“GPU motion mask matches CPU alpha composition”“texture resize keeps the overlap
on the GPU by default”；resize 默认切到 GPU 拷贝后 tslm `hash_mac` 13/13 通过。
未验证：真实 nekopara 下半身/腮红逐帧画面（无原版逐帧对照）；#7 物理锚点 UV
中心/模型缩放、#9 Motion.Player speed/tick 类型、#12–#13 hit-test 仍待后续。
