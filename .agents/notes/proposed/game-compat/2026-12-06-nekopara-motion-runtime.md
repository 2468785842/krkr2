# NEKOPARA Vol.0 / Vol.1：立绘缩放、锯齿、贴片位置、每帧成本与两条 E-mote 路径

Status: proposed（重影、tween、initPhysics 脚本规则、时间线启动集合、首帧根旋转单位、
loop2 控制采样已修并回归；仍开放：t33 场景推进（cur=18 点击等待）、位置偏移/锯齿、
Vol.1 落地、TJS 字节码兼容、D3D 路径与相机端到端）

> 历史过程（逐轮实验、被推翻的假设、Tracy 明细、回归转录）在同目录
> `2026-12-06-nekopara-motion-runtime.log.md`，默认不加载。本文只留当前有效结论与入口；
> 章节号沿用原编号——本文没有的 `§N` 一律到 log 里按原号查找，作废结论在 log 顶部有索引。

## 28. re30：首帧根旋转单位 + loop2 控制采样（2026-12-10，已修并回归）

**定位方法（已写入 `AGENTS.md`「与原版行为差异的定位顺序」）**：先读游戏 TJS 调用的入参，
再用原版 C++ hook 取入参/出参和内存前后值，同一入参下比对；四项（函数、入参、内存字段、
原版值/我方值）齐全才算定位完成。

**28.1 首帧“我方直立、原版斜”——根旋转单位混用**
- 脚本证据 `system/MotionAffineSourceLayer.tjs:899`：
  `_player.setRotate(- +src._imagerotate * Math.PI * 2 / 360)` ⇒ API 入参是**弧度**；
  零售实采 `setRotate(±0.3490658503988659 rad)` 后根角 `±20.000°`。
- 我方把弧度直接写进按度消费的 `root.delta.angle`（消费点
  `PlayerUpdateLayersInternal.h:289-303` 的 `angle*2π/360`），20° 只转 0.349°。
- 参考语义 `krkrsdl3@78ed499 plugins/emoteplayer/emoteplayerclass.cpp:1055-1061`
  （`rotate = glm::degrees(rotate)`）与 `:842-868`（根节点用度、physics 用
  `glm::radians(currAngle)`）。

| 改动点 | 内容 |
|---|---|
| `PlayerCore.cpp:1941-1959` | `setRotate` 入口 `×180/π`；tween 与根 delta 用度；`_rotateAngle` 仍存弧度 |
| `PlayerFrameProgress.cpp:929-941` | tween 值按度写 `root.delta.angle`，同时 `_rotateAngle=deg*π/180` 回喂 physics |
| `PlayerMotionLoad.cpp:287-288` | 重建时 `_emoteRotState.value ×180/π` |
| `tests/.../emote_root_rotation_test.cpp` | 新增；修前 `0.3490658503988659 == Approx(20.0)` 失败 |

修后首帧：ショコラ `rootDeltaDeg=20.0000`、バニラ `−20.0000`，根矩阵
`[0.46985, ∓0.17101, ±0.17101, 0.46985]`（= `0.5×R(∓20°)`，与零售逐位相同），
dam 单位阵、rootPos(0,0)、非根局部角 0。`getAngleRad/getAngleDeg` 口径未变。

**28.2 loop2 控制轨道采样 off-by-one（G02）**
`PlayerFrameProgress.cpp:662-695` 原先把“时间点之后第一个有内容帧”当 animator 目标，
loop2 的首段（`head_slant/body_slant −5`、`body_LR +10`）被整段跳过并反向。改为
`cursor`（`time<=tick` 最后一帧）+ `previous` 回填，首段从差值初值 0 起；flags/blend 未动。
合成夹具 `out/re30-synth/run.ps1`：311 点三参数最大偏差 **0.007 tick**
（修前 head 6.548@48、body_slant 7.255@106、body_LR 12.350@108）。

**28.3 本轮推翻的旧结论**
- **t33 不是阻塞**：`(int)1 to Object` 只在 `TJS_TRACE_EXEC` 武装时出现；无 trace 时
  逐点无差异、`doExtractDelay` 的 `delayQueue` 恒为 Object、因果干预 0 次触发
  （`out/re30-tjs/proof.md`）。`00_01.ks cur=18/line43` 是 click 等待，不是死锁。
- **t30 的 head “1.0°” 取自影子链**：零售同 player 同帧 `head_slant=60 → 真正头节点 9.0°`
  （局部 8.0°），我方一致；不要按 1.0° 压低。
- **t=0.00 eval time 不是缺陷**：`varList` 非空时参考同样 `tick=0`。

**28.4 验证（captain 复跑，原 verifier/reviewer 因模型配额中断）**

| 项 | 结果 |
|---|---|
| blink / snapshot 单测 | 479 assertions / 53 cases、4/4 全过 |
| loop2 夹具 | 311 点 ≤0.007 tick（门槛 0.05） |
| vol0 smoke ×2 | passed，`frame_hash=9158217391996747287` 两次一致 |
| vol1 smoke | passed，`frame_hash=12273985383819581797` |
| `opening-room` golden | `563a04…`→`c3856c…`（区域含立绘，根旋转后内倾） |

**28.5 仍未修 / 未测**
1. `t33`：游戏仍停 `cur=18` 点击等待；需要点击驱动才能过（t2 的 `click+40帧/轮` 可到 cur≈152）。
2. 零售 `body_slant/head_slant=40/60` 与本地 PSB loop2 上限 35 的差异**未定**：不要用零售数值
   当本地门槛，本地以 `out/re30-synth/fixture.json` 为准。
3. D3D 路径（`D3DEmotePlayer`）未测；相机端到端仍缺场景。
4. 本轮新增诊断 `KRKR2_MOTION_TRACE_TLST`（`PlayerUpdateLayers.cpp:144-255`）默认关，
   非修复必需，后续可评估移除。

## 环境与复现入口

- 眨眼/口型/身体摆动与 type=12 下半身的运行时分层见
  [2026-12-11-motionplayer-emote-animation-repro](2026-12-11-motionplayer-emote-animation-repro.md)。
  其中两条口径修正同样适用于本文：`kag.conductor.trigger("click")` 会把立绘清出画面（空房间上的帧哈希
  不变不是动画证据）；`tlparam` 是归一化刻度（`30.000` = raw 0），不是脚本 `getVariable` 的值。

- Windows x64；游戏副本 `nekopara-vol0`（`data.xp3` `382fd335…`、`patch.xp3` `da6950f5…`，与 manifest
  一致）；1280×720 软件帧、seed 0。构建身份按「源码状态 + 固定场景帧哈希」表述，不用二进制 sha256
  （重建即变）。
- 门禁：`windows-tracy` 构建 + `out/windows/debug` 的 `motionplayer_{blink,snapshot}_tests`（该 preset
  没登记 ctest 目标，直接跑 exe；`ctest -R motionplayer` 恒 0 条，`-R` 大小写敏感且不支持 `(?i)`）。
- 副本必须带 `plugin/`，否则 `.psb` 落到 `AffineSourceImage` 报 `Invalid image`、立绘层为空。

## 一、E-mote 两条路径（原 §7）

| | D3D 路径（原版默认） | 非 D3D 路径 |
|---|---|---|
| 播放器类 | `D3DEmotePlayer`（来自 `drawdeviceD3DZ.dll`） | `Motion.EmotePlayer`（`emoteplayer.dll`） |
| 资产 | `dx_` 前缀，来自 `emotewin.xp3` | 普通名 + `_中` 变体，来自 `emote.xp3` |
| 开关 | `d3dMode`（`Config.tjs` `DefaultD3DMode=true`） | `-d3dmode=no` |

`emoteplayer.dll` 里 **没有** `D3DEmotePlayer` 字串（ascii/utf16 均 0 次），所以拿原版做 oracle
必须 `"--argv=-d3dmode=no"`（`--argv` 只能用等号形式）。本插件注册的是 `Motion.EmotePlayer`。

本作 E-mote PSB 需 `Motion.ResourceManager.setEmotePSBDecryptSeed(742877301)`：不设时报
`PSB array count width exceeds 32 bits`，且**层可见但画面无人**（"空层陷阱"，判人物要看像素或
`load psb file: e-mote3.0*.psb` 日志）。原版 DLL 自带 key、无该 API，属部署前提而非实现缺陷；
`patch.tjs` 与此无关，不要往副本里拷。

## 二、采集口径硬约束（原 §8，细节与命令见 log §8/§11）

- `--eval-late` 的硬前置是 `quietProps:true`（否则逐条 prop 事件饿死 JS 线程、定时器不触发）。
- 检查点锚点只能用 `evalLateList`，且只认 `world_object.player.{cur,curLine,curStorage,curTextId}`；
  `getNextTag`、`kag.conductor` 都不是位置量。
- 带 storage 钩子的点击数必须重新标定（到 `cur=362` 是 226 次，不是 223）；禁止手动
  `world_object.initPlayer()`（改变到达判据并往 `poolLayer` 插层，层统计不可用）。
- 窗口级截图用 `--shot-source printwindow`；`--click-mode post` 不激活窗口会得到 20,011 B 白图。
- 判"人物真的被画出来"：该检查点后出现过 `load psb file: e-mote3.0*.psb`（不是 `.ks.scn`）。

## 三、重影：双层前发（原 §21，已修）

**根因**：`PlayerUpdateGeometry.cpp:271-272` 的 `posY = accumulated.posY + posZ*_zFactor` 是原版行为
（retail 4 条指令），但**本作非 D3D 路径的生效系数运行时恒 0**；本地生效 1.0 把两片前发的 Δz=13
变成 13 画布 px 的 Y 偏移（经 `dam` 1.8 在 `paintBox` 上是 Δ23），基础前发与揺れ前发因此错位。

| 回归项（同一 7 步脚本） | 修前 | 修后 |
|---|---|---|
| 节点 dump 的 `zFactor` | 32/32 = 1.000000 | 32/32 = 0.000000 |
| 检查点 `opening-room` | `8a8e508f…9626bc2`（旧基线） | `e7006b51d81c040d10c2df45bef92d9c38e54adad9033699bd82e537958f0916` |
| 前发两片 `paintBox` | `[-18,36,414,490]` / `[-18,59,414,513]`（Δ23） | 都是 `[-18,1,414,456]`（Δ0） |
| 前发两片 `vtx` | 差 13（=Δz 19/32） | 逐位相同 |

**改动（窄修，不是全量默认 0）**：`EmotePlayer` ctor `_player.setZFactor(0.0)`；`D3DEmotePlayer`
ctor 显式回 1.0（D3D 未测）；基类 `Player` 默认仍 1.0；新增 `CameraOffset.h` +
`PlayerUpdateGeometry.cpp:809-814` 的相机 ofs 改成 retail `dy=(rootY+rootZ*zf)-(camY+camZ*zf)`；
`clone` 复制 `_zFactor`（`EmotePlayer::createDetachedCopy`）；`posZ*zf` 加法与 `sortKey` 深度不动。
`zFactor` 只注册在 `Motion.Player`，Emote 两类的系数由构造路径固定，**脚本改不了**。

**已排除**：不是"多画了贴片"（`KRKR2_MOTION_SKIP_SRC=src/#custom` A/B 33.51% 像素变化、bbox 整屏）；
不是参数表（游戏侧 3422 次 init / 0 次 SKIP / 恒 9 条，`params=1` 只是自建 `out/tween-scene` 工件）；
不是取帧不同（两片 `parameterize=null`、同 `currentTime`、帧表逐一相同）。当时 `steps.json` 期望
`563a04d2…` 不符，该不符早于这些改动；2026-12-10 根旋转修复后又变为 `c3856c…`，golden 已同步（见 §28.4）。

## 四、相机 ofs / 诊断开关 / TJS 面（原 §22、§13）

- **相机 ofs**：旧式把系数乘在 posY 上，只在 zf=1 时与 retail 相等；现在用纯函数
  `cameraOffsetDeltaX/Y`。`accumulated.posY` 不含 `posZ*zf`（那只是顶点相位的局部量），相机读 raw
  值、系数只作用一次，**不需要"防重复计入"**。
- **`KRKR2_MOTION_SKIP_SRC`**：进程内解析一次、prepare 前快照，逐 item 只判预计算 bool；语义不变
  （`src/#custom/1` → `d252e86d…`，与重构前同值）。开关清单见
  `../../../../cpp/plugins/motionplayer/docs/MOTIONPLAYER_DRAW_VISIBILITY.md`。
- **TJS 面**：`R-01..R-04/R-08` 已修且对渲染无影响（帧哈希同）；`§13.2` 那批（`BezierPatch.
  calcBezierPatchList` 全 0、`ObjSource.drawLayer` 空操作、`ResourceManager.bufLayer` 返回最近模块、
  `converge*Control` 只注册、`LayerMeshSupport` 未注册等）**仍不等价**，是已知差距。

## 五、已实现的其他行为（原 §1、§19、§20）

- 立绘缩放：`setDrawAffineTranslateMatrixCompat` 不再对 2×2 取逆（此前 0.278×，参照为 0.9×）。
- `setCoord/setScale/setRotate` 的过渡与缓动（`EmoteTween`，对齐参照 `emotephysics.h`）；`setScale`
  只到"代码对称 + 无回归"级别，没有数值证据。
- `initPhysics` 的脚本规则分支（`readPhysicsRulesFromObject`）；对象读不出数组时回退文件规则。

## 六、未验证 / 未测量（不得写成已通过）

1. **D3D 路径整体未测**：`D3DEmotePlayer` 的 `+0x268`、渲染行为与 clone 语义只有"保持 1.0"的静态决定。
2. **相机端到端缺场景**：仓库无 `type=5` 相机节点数据（样例 PSB 类型 2/0/3/1/12，`camera`/`カメラ`
   0 命中），相机公式只有纯函数单测，没有相机场景截图。
3. **Vol.1 我方引擎 smoke 未跑通**：case 需解包目录作源，打包安装报 `No startup.tjs`；Vol.1 的语义
   结论只来自原版运行时 oracle（`-d3dmode=no`，场景 `01_01.ks`，`cur` 259/357/364），不是本引擎实测。
4. `posZ*zf` 的其它落点（`:869` Shape AABB、粒子/子 player 的系数复制）公式相同但无数据、未单独实测；
   vol0 无 `type=7` 节点，shapeAABB/clip 路径未被 A/B 覆盖。
5. `+0x268` 的 TJS 属性名、`0x100103B0`（写 1.0 的 ctor）类归属、`libkrkr2.so` 对应函数本体未定案。

## 七、下一步

- 立绘位置偏移（原 §3，未定位）与锯齿（原 §2）按现有口径复测；每帧成本优化（log §14–§16）未实施。
- Vol.1 落地：先做出"解包目录可跑"的 case 再回归；TJS 面 §13.2 那批要逐个 oracle 才能收敛。
- 需要相机语义时，先合成带 `type=5` 的 PSB 夹具（`tools/psbfile` 目前只造 `pixel.tjs`）。

## 2026-12-12 更正：vol0 零售副本启动失败不是「TJS 字节码版本」问题

旧记录（log §26.3 与交接项 3）称零售 vol0 `startup.tjs` 是 TJS2100 字节码 `version 0x13C`、
loader 抛 `TJSByteCodeBroken`。实测更正：TJS2 头是 `"TJS2" + "100\0" + filesize`，
`0x13C = 316` 是 **filesize** 字段，loader 校验通过并执行了该字节码；失败是这份副本的
`data.xp3` 属受保护归档、明文 `startup.tjs` 是打印 `startup failed: corrupted execution file`
的 316 字节哨兵（`System.inform`），与本轮 GPU 改动无关（本轮前基线构建同样复现）。
细节与复跑命令见 [受保护归档的明文哨兵](2026-12-12-nekopara-vol0-protected-archive-startup.md)。
因此「TJS 字节码兼容」不应再作为该副本的阻塞项。

## 历史索引（详细内容见 `2026-12-06-nekopara-motion-runtime.log.md`）

§0 复现前提 · §1 缩放 · §2 锯齿 · §3 贴片位置 · §4 每帧成本 · §5 动画静止（结论已由 §21 取代）·
§6 实现顺序草案 · §7 两条路径 · §8 采集口径 · §9 Vol.1 实测与缺口 · §10 工程陷阱 · §11 复现命令 ·
§12 勘误 · §13 复核发现 R-01..R-15 · §14–§16 Tracy · §17 顺带发现 · §18 绘制链路 · §19 tween ·
§20 initPhysics · §21 重影全过程（21.1/21.3/21.5 含作废标注）· §22 相机/开关/单测/clone · 回归转录。

