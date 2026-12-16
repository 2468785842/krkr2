# motionplayer 对照 krkrsdl3 的行为修复

Status: implemented

## 问题

`cpp/plugins/motionplayer`（约 2.7 万行，从 libkrkr2.so 反编译重建）与参考实现
`out/upstream/krkrsdl3/plugins/emoteplayer`（原版 M2 EmotePlayer 源码的 SDL3 移植）
存在行为差异，其中若干条会让 E-mote 立绘功能整体失效。本轮只修有明确代码证据的条目，
验收只用单元测试与构建，未做真实游戏验证。

## 已修

1. **控制列表读取层级错误（最关键）**
   - 现象：`variableLabels`、`timelineControlByLabel`、`instantVariableLabels`、
     `eyeControl`/`hairControl`/`mouthControl` 等全部为空，`isEmoteLikeMotion()` 恒 false，
     时间线总帧数算成 0。
   - 原因：`RuntimeSupport.cpp` 的 `collectControlMetadata` 只导航到 `metadata/base`，
     而 e-mote 3 把这些列表直接放在 `metadata` 下，`metadata/base` 只有 `chara`/`motion`。
   - 证据：参考 `emotefile.cpp:979-981`（base 只取 chara/motion）与
     `emotefile.cpp:732,1043,1052,1076`（variableList/timelineControl/eyeControl 取自 metadata）；
     样本 `tests/unit/data/emote/e-mote3.0バニラパジャマa.json` 的 `metadata.base` 仅 `chara`/`motion`，
     `metadata.variableList` 有 24 项。
   - 修复：新增 `motion::detail::resolveControlMetadataSource(metadata, base)`，
     按“metadata 是否带控制列表”选层级，缺列表时回退 `metadata/base`。
2. **`transformOrder` 未校验**
   - 参考 `emotefile.cpp:364-372`：要求列表长度恰为 4，每项 0..3；越界项保留默认。
   - 原实现允许长度 < 4，且对 Float/Double 用 `getValue<tjs_int64>()` 按字节重解释。
   - 修复：`NodeTree.cpp` 按类型分别取数值、逐项范围校验。
3. **timeline `lastTime` 被末帧时间覆盖**
   - 参考 `emotefile.cpp:719-741`：PSB 显式 `lastTime` 优先；仅在缺省（<0）且无循环区间时
     用 `ceil(frame.time) - 1` 推导。
   - 修复：`RuntimeSupport.cpp` 改为显式值优先，推导值用 `ceil - 1`。
4. **`blendMode & 0xF == 6`（不绘制）未被过滤**
   - 参考 `emoterunner.cpp:697-698` 直接 return false。
   - 修复：`PlayerRenderInternal.cpp` 的直绘判定与 `PlayerRenderTargets.cpp` 的 SLA 判定
     都排除 6。
5. **API 面补齐（additive）**
   - `Motion.getD3DAvailable()`、`Motion.enableD3D`（参考 `emoteplayerclass.h:45-50`、
     `emoteplayer.cpp:207-208`）。
   - `ResourceManager.unloadAll()`（参考 `emoteplayerclass.cpp:117-125`）。
   - `TimelinePlayFlagDifference` 常量名（与既有 `TimelinePlayFlagSequential` 同值），
     补到 `EmotePlayer` 与 `D3DEmoteModule`。
   - `EmotePlayer` 上补 `queuing` 别名（原仅 `queing`）。

## 验证

```
cmd /c ""D:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul && cmake --build out\windows\debug --target motionplayer_snapshot_tests -- -j 2"
out\windows\debug\tests\unit\plugins\motionplayer\motionplayer_snapshot_tests.exe
```

结果：`All tests passed (4 assertions in 4 test cases)`。
用例覆盖 `resolveControlMetadataSource` 的四种取值组合（metadata 优先、base 回退、
metadata 无列表时仍取 base、缺 metadata 返回空）。

`cmake --build out\windows\debug --target motionplayer` 成功。

## 未修（证据不足或改动过大，留给后续）

- **物理/摆动完全没跑**：`initPhysics` 为空、`startWind`/`setOuterForce` 只写不读；
  参考 `emotephysics.h:248-348` 有完整积分。需要按参考重写，属独立任务。
- **diff 时间线累加漂移、main 时间线不乘 blendRatio、instant 变量被缓动**
  （参考 `emoterunner.cpp:1162-1188,1186,1044-1046`）。与本地“帧跨越→排队动画器”
  模型耦合，改动面大。
- **自动眨眼**（`updateEyeControl`）缺失，`eyeControl` 只登记不驱动。
- **meshTransform=1 的网格**：没有解析帧数据 `bp`，且已求值网格被当 4×4 控制网二次细分
  （`PlayerUpdateGeometry.cpp:334-446`）。需要先确认样本是否使用该特性。
- **`layerExMovie` 之外的 `speed` 类型**：本地 `_speed` 是 bool，参考是 `tjs_real` 倍率；
  改变它会影响既有时间推进，未动。
- **`Player`（MTN 类）缺 `setCoord`/`setScale`/`setColor`/`hitTest`/`clear`/`skip` 等**：
  `Motion.EmotePlayer` 已有对应实现，`Player` 未注册；补齐需要先确定两类的合并策略。

## 已知数据问题

`tests/unit/data/emote/e-mote3.0バニラパジャマa.psb`（5.3 MB，PSB version 2）当前
`psbfile` 解析失败：`failed to load psb stream: PSB array count width exceeds 32 bits`
（`cpp/plugins/psbfile/PSBValue.h:204-207`）。因此未能用该样本做快照级回归，
单测改为直接构造 `PSBDictionary` 验证层级策略。该 PSB 是否需要 E-mote 解密种子、
或 psbfile 对 version 2 某段解析有误，尚未定位。

参考基线：`out/upstream/krkrsdl3` 提交 `c774f5e`（2026-11-24），`plugins/emoteplayer/`。
