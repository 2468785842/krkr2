# NEKOPARA Vol.0 / Vol.1：立绘缩放、锯齿、贴片位置、每帧成本与两条 E-mote 路径

Status: proposed（Vol.0 缩放已修并验证，位置偏移与动画未实现仍待做；Vol.1 见 §7 起）

> **为什么 Vol.1 的内容落在这里而不是 `out/`**：本轮 Vol.1 的取证与报告全在 `out/re-vol1/`、
> `out/verify-vol1/`、`out/impl-vol1/`，而 `out/` 被 `.gitignore:6:/**/out/` 忽略——
> 清理一次就全没了。本节把可复现事实固化进版本库；原始 trace 仍只在 `out/` 下（引用时标注文件名）。
>
> Vol.0 各节为历史内容，**保留原样未改动**；被后续实测推翻的结论统一在 §12 勘误，不删原文。

## 环境

- 引擎 `out\windows\debug\bin\krkr2\krkr2.exe`，SHA256 `4614592C77CAF77E8C5D8E822F8978E33964BAA89D5C3177103A6A316B720B19`，
  Debug、`KRKR2_TEST_SCOPE=full`、Ninja + MSVC 14.44，seed 0，1280×720 软件帧。
- 游戏 `games-local/NEKOPARA-Vol.0`，`data.xp3` SHA256 `382fd335…`（与 manifest 一致）。
- 参照 `<REF_ROOT>\krkrsdl3-main`（Debug 构建 + 自带官方
  `plugin/emoteplayer.dll` 1,515,008 字节），同机同场景窗口抓帧。
- 证据目录 `out/mp-2026-12-06/`（截图、stderr、profile、参照抓帧、A/B 裁片）。

## 0. 复现前提：副本必须带 `plugin/`

`run_game.py` 原先只复制 XP3 与 `patch.tjs`。KAG 的 `CanLoadPlugin("emoteplayer.dll")`
按文件存在判定（`Initialize.tjs:281`），缺 `plugin/` 时：

1. `motion.tjs` 不加载，`extSourceMap[".PSB"]` 为空；
2. `.psb` 落到 `AffineSourceImage.loadImages` → `Image Load Error /Invalid image`；
3. 立绘层（`ショコラ`/`バニラ`）存在但为空，画面 87 层、无人物。

补齐 `plugin/` 后：423 层、每帧 232 个渲染项、立绘出现。已给 `run_game.prepare_copy`
增加 manifest `copy_dirs`，`nekopara-vol0` 声明 `["plugin"]`；整条 `run_game` 复跑通过，
副本内 52 个插件文件，检查点 `opening-room` 新哈希
`563a04d24ce692ea33d32b7cbafd249c4b256ac5fcd346886bf514a0fc35fa29`
（帧哈希 `7712730441705685072`，与独立复跑一致）。

## 1. 人物整体缩小（已修）

**根因**：`Player::setDrawAffineTranslateMatrixCompat` 对传入矩阵的 2×2 线性部分取逆。
游戏传入的是「层→屏幕」仿射，本作 stand zoom 为 1.8（日志里 `dam` 已反转成 0.5556），
再乘 root 0.5 → 0.278×；参照实现直接把它乘进根矩阵 → 0.5×1.8 = 0.9×。差
`1/0.5556² = 3.24`。

**数值**：clip 宽 476 的贴片 `paintBox` 宽 134 px（0.28×）；参照同帧立绘约为 3.2 倍，
krkrsdl3 画面人物占满 1280×720。修复前 180 帧 7.1 fps，修复后 240 帧 1.3~1.5 fps
（成本随贴片面积增长）。

**修复**：`PlayerDrawDispatch.cpp` 直接保存并使用矩阵，不再取逆。语义与
`krkrsdl3 emoteplayerclass.cpp:673-686, 963-973` 一致。同帧截图
`scenes/fixed-0001.png` 与 `ref/krkrsdl3-scene1.png` 构图一致（参照窗口 0.8 缩放）。

## 2. 锯齿

- 13 处贴片拷贝原本全部 `stNearest`（`PlayerRenderTargets.cpp`、`PlayerRenderExecute.cpp`），
  0.9× 采样约每 10 个纹素取 1；参照用 `GL_LINEAR` + `CLAMP_TO_EDGE`
  （`emotefile.cpp:637-650`），同样没有 mip。
- 新增 `KRKR2_MOTION_LINEAR=1` 走 `stFastLinear` 做同帧 A/B：303,820 px 变化，
  强边像素 19,452 → 15,605（-20%），中间灰阶 68,263 → 71,371；帧率不变（1.41 fps，
  Debug 下每贴片开销远大于插值本身）。
- 用户看到的主要锯齿来自第 1 条的 0.28× 最近邻缩小；修缩放后已大幅减轻。窗口模式
  另有 `SDL_SCALEMODE_NEAREST` 放大（`SdlHost.cpp:728-731`），不进入 headless 帧。
- 默认仍为 nearest，避免改变像素输出；线性开关保留待窗口验收后再定。

## 3. 贴片位置差异（未定位）

缩放修复后人物大小与参照一致，但仍有整体偏移（叠加对照可见重影）。待查：
`dam` 平移语义、子 motion 合并时 dam 复制（`PlayerRenderItems.cpp:350-359`）、
`posZ` 当 Y 偏移（`PlayerUpdateGeometry.cpp:271`）、帧 `ox/oy` 选择。
`src/#custom/1` 的 8 px 偏移已排除「#custom 回退」路径（两侧查找逻辑相同）。

## 4. 每帧 C++ 成本（`KRKR2_MOTION_PROFILE=1`）

- 120 次 `draw`：progress 平均 41.3 ms，draw 平均 570.7 ms；1.54 fps；
  232 items → 约 2.5 ms/item（Debug + 软件渲染，1280×720）。
- 无立绘场景约 900~1000 fps；0.28× 立绘 7 fps；成本随贴片面积与数量增长。
- 结构原因：每个 item 建独立子层并 `AffineBlt`；参照用 GL FBO 渲染一次再 1:1 读回。
- 下一步：Release/ETW 复核，并把相邻小贴片合并到 scratch 后再合成。

## 5. 人物动画：当前完全静止

稳定帧后间隔 80 帧抓两张图，两个人物区域变化像素为 0，只有消息框图标在变。
对照 krkrsdl3，缺口按影响排序：

1. **时间线标志位**：本地把 bit0 当 Force 并先清空其它时间线，bit1 当 Chain；
   参考忽略 flags（`emoteplayerclass.cpp:731`）。游戏实际调用
   `playTimeline(name,1)` 与 `(name,3)`（`AffineSourceMotion.tjs:487-519`）。
2. **眨眼**：`advanceEyeBlink` 只在 legacy `frameProgress` 调用
   （`PlayerFrameProgress.cpp:982`），emote 路径（`:1035-1078`）不调用、不推进 tick。
3. `setVariable` 的 transition 会排队，但 emote 路径不步进 `_variableAnimators`。
4. `setTimelineBlendRatio` 丢弃 time/easing（`PlayerTimeline.cpp:294-307`）。
5. 粒子/锚点未接入 emote 链（`PlayerUpdateLayers.cpp:13-37`）。
6. 帧级网格 `bp` 未解析（`RuntimeSupport.cpp:1537` 只读节点静态控制网）。
7. 参考自身 `initPhysics`/`startWind` 是 TODO（krkrsdl3 `krkr_err4.log`），不能照抄。

## 6. 实现顺序与约定（草案）

顺序：flags 重解 → emote 路径步进动画器 → 眨眼 → blendRatio 过渡 → 粒子/锚点 →
帧 `bp` 网格。每步都用固定场景的帧哈希/计数验收。

约定：

- 常量：`EmotePlayer.TimelinePlayFlagParallel=1`、`TimelinePlayFlagDifference=2`；
  `Motion.Player.PlayFlagForce/Chain` 独立枚举，不复用 bit0。
- 时间：Player 内部统一帧（60 fps）；TJS 毫秒 → 帧 ×0.06；脚本 transition 已是帧；
  `blendRatio` 只乘差分时间线贡献。
- 每帧顺序：时间线推进 → 动画器步进 → 后处理（差分/夹取）→ 参数同步 → 眼控 →
  updateLayers → 物理 → draw。
- 开关：沿用 `KRKR2_MOTION_DEBUG_RECT`；已加 `KRKR2_MOTION_PROFILE`、
  `KRKR2_MOTION_LINEAR`；后续 `KRKR2_MOTION_DEBUG_TIMELINE/BLINK` 用聚合输出。
- 验收：固定场景 checkpoint + `playingTimelines` 计数 + 眨眼计数 + 参数值序列。

## 验证

- 构建：`cmake --build out\windows\debug --target krkr2`。
- 测试：`motionplayer_snapshot_tests` 4/4、`motionplayer_blink_tests` 37/37（413 断言）。
- 游戏：`python tools/game-smoke/core/run_game.py nekopara-vol0 --source games-local/NEKOPARA-Vol.0 --engine out\windows\debug\bin\krkr2\krkr2.exe`。
- 未验证：Release 构建、窗口/原生渲染、00_02 之后的章节（`start.ks` 强制 00_01，
  无头下没有章节跳转入口）、与参照的像素级对拍（窗口抓帧带缩放）。

## 风险与未决

- 缩放修复会改变所有 E-mote 立绘的实际尺寸，需要窗口验收后再定是否作为默认。
- 线性采样默认关闭，避免改变既有像素输出。
- `copy_dirs` 只对声明该键的游戏生效（当前仅 nekopara-vol0）。

---

# Vol.1 部分（2026-12-08 轮）

以下全部为实测结论，来源标注 `文件:行号` 或具体产物名。产物目录 `out/re-vol1/`（被忽略，不随仓库留存）。

## 7. 两条 E-mote 路径（**本轮最有价值的发现**）

### 7.1 分流与两个 DLL

游戏有 D3D 与非 D3D 两条 E-mote 路径，由 `isD3D` 分流。**两者用不同的 DLL、不同的播放器类、不同的资产**。

| | D3D 路径（原版默认） | 非 D3D 路径 |
|---|---|---|
| 判定 | `MainWindow.tjs:465` `isD3D` = `drawDevice instanceof "DrawDeviceD3D"` | 否则 |
| 分流点 | `MainWindow.tjs:1711` `if (d3dMode && ismain && typeof global.DrawDeviceD3D == "Object")` → `:1712` `new DrawDeviceD3D(...)` | 否则 |
| 图像源类 | `D3DAffineSourceEmote`（`D3D.tjs:791` `new D3DAffineSourceEmote(this)`） | `MotionAffineSourceLayer` |
| 播放器类 | `D3DEmotePlayer` | `Motion.EmotePlayer`（`MotionAffineSourceLayer.tjs:75`） |
| 资产 | `dx_` 前缀，来自 `emotewin.xp3` | 普通名 + `_中` 变体，来自 `emote.xp3` |
| 类来自 | **`drawdeviceD3DZ.dll`** | **`emoteplayer.dll`** |
| 模式开关 | `d3dMode`（默认 `true`，`Config.tjs` `DefaultD3DMode`） | `-d3dmode=no`（`MainWindow.tjs:1700` `System.getArgument("-d3dmode")` → `:1705` `d3dMode=false`） |

**字串实测**（`out/re-vol1/game/plugin/*.dll` 原始字节扫 ascii 与 utf-16le）：

| DLL | `D3DEmotePlayer` | `EmotePlayer` |
|---|---:|---:|
| `emoteplayer.dll` | ascii **0** / utf16 **0** | ascii 31 / utf16 1 |
| `drawdeviceD3DZ.dll` | ascii 29 / utf16 **2** | ascii 29 / utf16 2 |

⇒ **`emoteplayer.dll` 里根本没有 `D3DEmotePlayer` 这个类。**

**对本项目的硬含义**：任务目标是让 `cpp/plugins/motionplayer` 与原版 **`emoteplayer.dll`** 行为相等，
而本插件注册的是 `Motion.EmotePlayer`。所以

> **要用原版做 `emoteplayer.dll` 的 oracle，必须走 `-d3dmode=no`。**
> 默认口径采到的是 `D3DEmotePlayer`，比的是另一个 DLL 里的另一个类，方向错误。

`-d3dmode=no` 的三项验证：`kag.isD3D` = `0`、`dx_` 资产出现 **0** 次、`emoteplayer.dll` 回调被调用（3831 次那次）。

### 7.2 E-mote PSB 解密 seed（**本作必需，Vol.0 不需要**）

`Motion.ResourceManager.setEmotePSBDecryptSeed(742877301)` 必须在加载 E-mote PSB 之前调用。

**不设的表象极易误判**：立绘层照样建立、`visible=true`、图层树完整，**但画面里没有人**。
日志报 `PSB array count width exceeds 32 bits`（PSB 头被当成明文解，数值宽度爆掉）。

⇒ 这是典型的**"空层陷阱"**：只查图层存在/可见性会得出"两侧都没人所以一致"的反向错误结论。
判断"人物真的出现"必须看像素，或用子层统计（本作 `バニラ` 根层 `hasImage=false`，
E-mote 走 separate adaptor，根层判据不成立）。

**为什么算部署前提差异而不是实现缺陷**：
- 原版 DLL **自带 key，且没有这个 API**——`emoteplayer.dll` 里该名字的 ascii/utf-16le 字串均为 **0** 次，
  `typeof Motion.ResourceManager.setEmotePSBDecryptSeed` 在零售游戏里是 `undefined`；
- 本仓库把 key 外置成显式 API，属于部署/配置层面的差异；
- 因此**不能拿"原版没有这个调用"去要求本实现删除该 API**，也不能要求原版侧设 seed（它做不到）。

### 7.3 `patch.tjs` 与 seed 的关系（易混淆，结论：无关）

- `patch.tjs` 在归档内与游戏安装目录**都不存在**；
- `补丁/解密补丁/patch.tjs` 是给模拟器/第三方运行器准备的，**原版 exe 不加载它**；
- 加载 `patch.tjs` 的代码只在 krkr2 侧：`cpp/core/script/ScriptMgnIntf.cpp:876`
  （`TVPGetAppPath() + "patch.tjs"`）；`external/krkrz` 全树零命中；
- 实测原版在无 `patch.tjs`、无 seed 的情况下**正常解码 E-mote PSB**（见 §9.1）。

⇒ **不要为了"对称"往原版副本里拷 `patch.tjs`**，那是无效动作；也不要声称"原版已设 seed"，
那是假采集条件。

## 8. 采集口径硬约束（不照做必定采错或采空）

### 8.1 `--argv` 必须用等号形式

`run.py --argv` 是 `nargs="*"`，`--argv -d3dmode=no` 会被 argparse 当成选项吞掉。
**必须 `"--argv=-d3dmode=no"`**（等号 + 整体加引号）。

### 8.2 `quietProps:true` 是 `--eval-late` 的硬前置

挂 `r1_surface.js` 时，`prop_get`/`prop_set` 单轮可达 **49.9 万条**。逐条落盘会把 JS 线程饿死，
`setTimeout` 跑不动，`--eval-late` 的定时器**根本不触发**（`probe_late_armed` 不出现）。

```
# 实测：full1 就是因此失败（无 probe_late_armed）；加 quietProps 后 full2 起正常
--cfg '{"quietProps":true,...}'
```

`quietProps` 只影响这两类事件是否落盘，不影响调用面 / PSB 采集。

### 8.3 检查点锚点只能用 `evalLateList`

`probe_eval.ts` 的 `evalList` 是**一次性早执行**——armed 后第一次消息泵入口全部跑完，
之后不再触发。场景要 90~200 秒才到，放进去必然读到场景之前的状态。

`--eval-late` 走独立批次 + 独立定时器，**仍在消息泵线程执行**（不能从 timer 线程直接调
`TVPExecuteExpression`）。事件用 `phase` 区分 `early`/`late`。

顺带修掉一个旧 bug：`--eval-delay` 早前被硬编码 7000ms 盖掉，现已生效。

### 8.4 点数必须按"是否挂 storage 钩子"重新标定

同样到 `player.cur=362`：

| 配置 | 点击数 → `cur` |
|---|---|
| 只挂 `probe_eval.js` | `220→357`、**`223→362`**、`240→396` |
| 挂 `m1_storage.js` | `223→312`、**`226→362`**、`230→379`、`255→402`、`270→416` |

⇒ **带 storage 钩子到 362 需要 226，不是 223**；直接套无钩子的点数会停在 312。

**通用教训**：任何"带钩子 + 需精确到达某检查点"的采集，都必须重新标定，不能复用无钩子参数。
这一条本轮因此多跑了两轮。

### 8.5 禁止手动 `world_object.initPlayer()`

`player` 由游戏自己在 `scenestart` 里建（`world.tjs:4120-4121`
`function scenestart(elm) { initPlayer(); ... }`；`_initPlayer()` 在 `world.tjs:4077-4081`）。

手动抢先调有两个后果：
1. **到达判据失效**——`typeof player === "void"` 本是"还没到 scenestart"的有效信号，抢调后恒为 `Object`；
2. **可能改层序号**——`KAGEnvPlayer` 构造会建 `EnvObjectWorldSnap`（`KAGEnvPlayer.tjs:297-300`），
   其中 `baseLayer = new Layer(kag, kag.poolLayer)` / `.name = "EnvPlayerスナップ用"`，
   等于在本该创建之前往 `poolLayer` 插了一个层。层子项统计正是要对拍的量。

**到达判据**（两个同时成立）：`typeof world_object.player == "Object"` **且** `player.cur` 非 null。

### 8.6 截图的窗口激活与来源

- `--click-mode post` 只发 `WM_LBUTTONDOWN`，不激活窗口 → 游戏停在 `kag.currentLabel='*wait'`、
  `presents=0`，截图是固定 **20,011 B** 的白图。**见到这个尺寸即判采集失败。**
- `--shot-source screen` 抓整个桌面（会带进其他窗口内容，既有隐私问题又使像素不可比）；
  窗口级用 `--shot-source printwindow`。

### 8.7 检查点锚点取哪几个字段

用 **`world_object.player.*`** 这四个（游戏自己的 TJS 成员，不是引擎侧概念，两侧同一份脚本都能读）：

```tjs
world_object.player.cur          // 执行点（整数）
world_object.player.curLine      // 当前文本原始行号
world_object.player.curStorage   // 当前存储名
world_object.player.curTextId    // 当前文本 ID
```

定义位置：`system/Initialize.tjs:516` `kag.addPlugin(global.world_object = new KAGWorldPlugin(kag))`；
`kag` 侧 `system/world.tjs:4079` `player = new KAGEnvPlayer(this)`；
成员声明见 `system/KAGEnvPlayer.tjs:540-552`（`curSceneName` / `cur` / `curTextId` / `curText` / `curLine`，
另有 `property curStorage`、`property curLabel`）。

**不要用 `kag.conductor` 定位**：`KAGEnvPlayer` 接管执行后，`kag.conductor` 在两侧都恒停 `start.ks:18`，
不随剧情推进，用它当锚点会得出"两侧一直在同一位置"的假结论。

**不要用 `getNextTag` 次数当位置**：同一命令三次运行到 `cur=362` 附近，`getNextTag` 分别是
2218 / 2135 / 2386（差 168 步）；而某次 `cur=362` 的 A 档采集是 3149。**它不是位置量。**

## 9. Vol.1 本轮实测结论与缺口

### 9.1 正面结论：同一检查点下 PSB 加载**同名同序**

检查点 `cur=362 / curLine=625 / curStorage=01_01.ks / curTextId=101`（A 档，两侧一致）。
原版 `storage_open`（`out/re-vol1/full7.jsonl`）与引擎侧 `ResourceManager::load emote/psb`
（`out/smoke-vol1/run-f/engine.err.log`）逐项相同：

| # | PSB |
|---|---|
| 1 | `e-mote3.0ショコラ私服a_鈴なし.psb` |
| 2 | `e-mote3.0バニラ私服a_鈴なし.psb` |
| 3 | `e-mote3.0ショコラ私服a_鈴なし中.psb` |
| 4 | `e-mote3.0バニラ私服a_鈴なし中.psb` |
| 5 | `e-mote3.0ショコラ私服b_鈴なし.psb` |
| 6 | `e-mote3.0ショコラ私服b_鈴なし中.psb` |

两侧都是 6 条、**集合相同 + 顺序相同 + 每文件各 1 次**，都是非 `dx_` 资产、都含 `_中` 变体。
⇒ 原版"多出 `バニラb`"是**检查点差异**（那批在 `cur=820`，8 文件 / 25 次），不是资产选择差异。

**排除"钩子造成读取延迟假象"**：同配置三检查点 `cur=312`→0 次、`cur=362`→6 次、`cur=820`→25 次；
钩子在 362 与 820 都捕到了，且 312→362 之间存在 0→6 的变化 ⇒ 加载确实发生在该区间，非钩子失效。

### 9.2 对齐后的调用面（`full7.jsonl`，`cur=362`）

`setCoord` / `setRotate` / `setScale` 各 761、`setVariable` 60、`getTimelinePlaying` 15、
`setTimelineBlendRatio` 12、`playTimeline` 6、`Motion`(构造) 4、`fadeOutTimeline` 3、`setColor` 0。

参数形状：`n=1 [5]`×1522、`n=2 [4,4]`×761、`n=4 [2,5,5,4]`×51、`n=4 [2,4,5,4]`×15、
`n=1 [2]`×15、`n=2 [2,4]`×6、`n=4 [2,4,4,4]`×6、`n=0 []`×4、`n=3 [2,5,4]`×3。

**引用规则**：这些计数与 `cur` 强绑定，**只能与同类同检查点数据作量级对照**。
旧值（`setCoord=1145` 那批，`nod3d1/2/3`）**未对齐 `cur`**，且 `nod3d3` 还含一次被禁止的
`initPlayer()`（层统计不可用），引用时必须注明来源。

### 9.3 诚实缺口（**不得**把"未采到"写成"没有"或"一致"）

| 项 | 状态 | 原因 |
|---|---|---|
| `play` 调用序列 | **未测量** | 回调通道 71 个成员只挂到 13 个（`play` 不在其中）；按名分派通道全局只产出 3 条事件，对实例方法基本不触发。两条通道都不覆盖 ⇒ 既不能判"有"也不能判"无" |
| 立绘子层统计（`getLayerGetterList`） | 未采 | 同上，需实例句柄 |
| 渲染项条数与顺序 | 未采 | 同上 |
| 眨眼 | 未采 | — |
| 像素对拍 | **不可比** | 非 D3D 路径渲染后端仍不同（`PassThroughDrawDevice`/`BasicDrawDevice` vs SDL3 软件帧）。且截图含窗口 chrome，非 client-rect |
| 帧级 `bp` 网格 | **未确立** | 原版侧未验，见 §5 第 6 条。代码侧事实：`readMeshControlNet()`（`RuntimeSupport.cpp:1553`，读静态 `mesh.bp` 与逐帧 `frameList[].content.mesh.bp`）**全仓库零调用者** ⇒ PSB 的 `bp` 控制网从未进渲染路径；即便接入也只取第一个可解析帧、只支持 32 float(4×4)。离线数据显示自带样例（sd101 95 层 / m2logo 63 层）的 `meshTransform` 值分布均为 `{0:N}`、`"bp"` 出现 0 次——但**角色模型是加密的、未测**，故只能说"未确立是否适用"，**不能断言"本作不需要"** |

### 9.4 E-mote 真正开始绘制的日志信号（比"层 visible"更准）

日志里出现下面这一行，才是 **motionplayer 真正接手并按 PSB 绘制人物**的时刻：

```
[plugin] : load psb file: e-mote3.0ショコラ私服a_鈴なし.psb
```

它是 `psbfile` 插件完成 PSB 解析的那一步，紧跟在 `ResourceManager::load emote/psb: <同名>` 之后、
时间戳相同。实测该行出现前，立绘层可以已经 `visible=true` 但画面里没有人（见 §9.3 与 §7.2 的"空层"陷阱）。

**注意区分两种 `load psb file:`**：
- `load psb file: 01_01.ks.scn` —— 这是**剧本**（PSB 容器）被读入，发生在进入场景时，与人物无关；
- `load psb file: e-mote3.0*.psb` —— 这才是 **E-mote 立绘**被解析。

⇒ 判"人物是否真的被 motionplayer 画出来"，比数层数更可靠的判据是
**该检查点之后是否出现过 `load psb file: e-mote3.0*.psb`**，且之后无
`failed to load psb stream` / `モーションファイルの読み込みに失敗しました`。

## 10. 工程陷阱（会误导判断，逐条记）

1. **`ctest -R` 大小写敏感，而且本机 regex 引擎不支持 `(?i)`**。
   - `-R "blink|snapshot|emote|psb"` 会静默漏掉 `PSB control lists become swing rules`
     （用例名里是 `PSB`，大写；它的 tags `[motionplayer][physics]` 也不含这四个词）⇒ 只覆盖 11 条。
   - 想大小写不敏感而写 `(?i)` 会**直接报错**：
     `RegularExpression::compile(): ?+* follows nothing.` / `No tests were found!!!` **exit 8**。
   - 可用等价写法：`-R "[Bb]link|[Ss]napshot|[Ee]mote|[Pp][Ss][Bb]"`。
   - **覆盖数**：含 `blink`/`snapshot`/`emote`/`psb`（不分大小写）的全部用例共 **12 条**，
     其中原小写写法只覆盖 11 条。
   - **用例编号不是稳定标识**（CTest 按发现顺序分配，重建、增删用例、并行发现顺序变化都会重排，
     本轮已在三个时点看到三个不同编号）⇒ **一律按用例名称引用，不写编号**。
     若必须记时点事实，应写成"采集时点（t13）共 12 条，按名称见 `out/verify-vol1/V2-report.md`"。
   - 另外 `ctest -R motionplayer` 恒 0 条（用例名里没有该词，只有 tag 有）。
   ⇒ 这是**验收命令的缺陷，不是实现的缺陷**。
2. **二进制 sha256 不能当构建身份**：重建即变（实测 `699FA227…` → `CB236CF1…`，**源码零改动**）。
   身份应以「源码状态 + 固定场景帧哈希」表述。
3. **`KRKR2_MOTION_DEBUG_RECT` 节点转储会改帧相位**：`char-scene-background` 从 `5cace2af…`
   变成 `3b929473…`。**这是探针扰动，不是回归**——所有基准数值都应在不开转储时测。
4. **引擎在点击推进阶段间歇崩溃**：约 **4/9** 次，退出码 `0xFFFFFFFF`，无 WER、无 dump；
   RSS 稳定在约 **1.39 GB**（**不是 OOM**，只是被杀前常读到这个量级）；根因未定位。
   表现为 `click` 步 `engine closed the channel`。
   ⇒ **只影响成功率，不影响正确性**：成功样本的帧哈希与检查点可复现。
   失败运行必须单独标注、给退出码，**不得混进成功样本**。
5. **`getNextTag` 不是位置量**：`cur=362` 时是 3149，而推进更深的几批反而是 2218/2135/2386。
   检查点位置只认 `world_object.player.cur`。

## 11. 复现命令（Vol.1，`out/re-vol1/full7.jsonl` 的产出命令）

```sh
python tools/reference-exe/frida/run.py \
  --game-dir out/re-vol1/game \
  --script m1_storage.js --script r1_surface.js --script probe_eval.js \
  --cfg '{"quietProps":true,"dispatchClasses":["EmotePlayer","Player","Motion","ResourceManager"]}' \
  --eval 'kag.process("start.ks","*start")' \
  --eval-late 'world_object.player.cur' --eval-late 'world_object.player.curLine' \
  --eval-late 'world_object.player.curStorage' --eval-late 'world_object.player.curTextId' \
  --eval-late-delay 101 --click-mode input \
  --clicks "<15s 起，每 0.33s，0.5:0.86，共 226 个>" \
  "--argv=-d3dmode=no" --duration 125 \
  --out out/re-vol1/full7.jsonl --no-hash
```

前置：只用游戏副本（原目录只读）；`savedata/` 清空后从空目录起跑（引擎自动生成）。
工具侧改动见 `tools/reference-exe/frida/`：`probe_eval.ts`（`evalDelayMs` 可配置 + `evalLateList`）、
`run.py`（`--eval-late` / `--eval-late-delay`）、`r1_surface.ts`（`cfg.quietProps`）。

## 12. 勘误：本轮被推翻/需作废的结论

保留过程，不删原文。以下各项**不得再作为依据**。

| 结论 | 处置 | 实测依据 |
|---|---|---|
| 「原版这段剧情不走 E-mote（`emote.xp3` 读取 0）」 | **作废** | 那次运行在截图前已退回标题，**根本没到场景**。用"没到场景的运行"证明"场景里没有 X"是逻辑错误。到场景后实测读 6~25 个 PSB |
| 「D3D 路径崩溃，有 `hwexcept.log` + 11.4 MB dump 为证」 | **降级为未验证观察** | 两份产物在清理 `savedata/` 时被误删，盘上已无，不能作为证据引用。**但"清理 savedata 前先把崩溃产物移出"应作为流程要求** |
| 「`play` 0 次 = 钩子缺口，可判原版未调用」 | **作废，改判"未测量"** | 两条通道都不覆盖实例方法（见 §9.3）。写成"0 次"会得出反向结论 |
| 「原版多出 `バニラb`，资产选择策略不同」 | **作废，改判检查点差异** | 同一 `cur=362` 下两侧 6 文件同名同序（§9.1）；`バニラb` 只在 `cur≈820` 出现 |
| 「`nod3d3` 的调用计数可作对拍基线」 | **作废** | 未对齐 `cur`，且含被禁止的 `initPlayer()`，层统计不可用。改用 `full7.jsonl`（§9.2） |

> 说明：本轮 captain 提到四条待作废旧结论（"progress 双路径"、"卡死=全量 updateLayers"、
> "`emoteMode=0` 推断"、"`isEmoteLikeMotion` 路由"），本 note 原文中**不存在**这四条
> （`.agents/notes/**` 全量搜索无命中）。未在此代为记述，以免凭猜测造结论；若确有出处，请补路径后可另行标注。

## 13. 复核发现（R-01..R-15）的最终处置

来源：t9 复核报告（`out/review-vol1/review-report.md` §4，**该文件被 gitignore，会随 `out/` 消失**）
+ t12 修复报告（`out/impl-vol1/t12-repair.md`）。本节记的是 **t12 之后的实际状态**，不是复核原文的副本。

> **本节写的是"缺陷与处置"，不是"实现已对齐"。** 其中多数标了"已修"，但修的是 TJS 面
> 单位/互逆/注册去重/探针口径，**不等于与原版行为等价**——§13.2 那批才是行为层面的差距，
> 它们仍然存在。整份 note 的定位仍是"Vol.1 调查记录与已知缺口"。

### 13.1 已修（有可核对数值）

| 编号 | 现象 | 根因（文件:行号） | 处置 | 验收实测 |
|---|---|---|---|---|
| R-01 | `Player.angleDeg/angleRad` 单位反、`angleRad` setter 绑错 | `_rotateAngle` 语义是**弧度**（`PlayerLayerQuery.cpp:41-43` 对同一 `node.accumulated.angle` 用 `setAngleRad(angle)`+`setAngleDeg(angle*180/π)`；`setRotate()` 收的也是弧度）。新代码 `getAngleDeg` 直接返回弧度、`getAngleRad` 又乘 π/180、`setAngleDeg` 把度存进弧度字段 | `PlayerLayerQuery.cpp` 三访问器改正 + **新增 `setAngleRad`**；`Player.h` 声明；`main.cpp:394` 改绑 `setAngleRad` | `p.angleDeg=90 → p.angleRad` = `1.5707963267948966`（π/2）；`p.angleRad=π/2 → p.angleDeg` = `90.0`。修复前该路径是 `1.5708 → 0.0274`，不互逆 |
| R-02 | `Player.opacity` get/set 不互逆，且没接 `_runtime->opacity` | getter 读 `_colorWeightPacked>>24`（0..255，默认 255），setter 写 `setColorWeight(v*255)`；而 `calcViewParam`/`setOpacity` 用的是 `_runtime->opacity`（0..1，默认 1.0，`RuntimeSupport.h:298`）——两份状态不同步 | `Player.h` getter 改读 `_runtime->opacity`（缺省回落 1.0）；`PlayerLayerQuery.cpp` `setOpacityValue` → `setOpacity(v)`；`colorWeight` 独立属性保留 | 默认 `1.0`（修复前 **255.0**）；`p.opacity=0.5 → 0.5`（修复前 0.0）；`p.opacity=p.opacity` 稳定为 1.0 |
| R-03 | `Player.varibleKeys` 同名注册两次 | `main.cpp:238` 与 `:363` 重复 `NCB_PROPERTY_RO(varibleKeys,...)`；`ncbind` 不报错，且 set 去重的审计脚本检测不到 | 删掉重复那条；`surface_audit.py` **新增同名注册计数门禁** | `duplicate check: no new duplicates (17 classes, 2 known pre-existing)`。交叉核对原版：817 次注册 / 793 个 distinct，`EmotePlayer` 内唯一重复是 `fadeInTimeline`×2，**`progress` 在原版只注册一次** |
| R-04 | `LayerGetter.src/coord` 注册了但从不填值 | `buildLayerGetterVariant`（`PlayerLayerQuery.cpp:25-80`）没调用 `setSrc`/`setCoord`，全仓库这两个 setter 只有 `LayerSetter`/`EmotePlayer` 在用 ⇒ 脚本读到的恒为 `""` / `0` | `buildLayerGetterVariant` 内补 `setSrc(widen(node.sourceKey))` + `setCoord(node.coordinateMode)`（字段见 `RuntimeSupport.h:364,381`） | **已填值，但 getter 级读回未实测**——需要让脚本拿到已加载 module 的 Player 实例，属工具面工作 |
| R-08 | `surface_probe.py` 把 `undefined` 当存在，`Rect` 的 6 条是假阳性 | `probe_one()` 只在 `"does not exist"` 时判 absent；`resolve_class_path` 优先顶层名，于是 `Rect` 探到了**引擎内置**的全局 `Rect`（`cpp/core/script/ScriptMgnIntf.cpp:529`），6 个成员全 `undefined` 却被计入"存在" | ① `undefined` 归一为 `@absent`；② 新增 `TOP_LEVEL_CLASSES = {BezierPatch, Player, Motion}`，其余先探 `Motion.<name>` 再回退 | 修复后 `probed 297 members across 14 classes; absent 0`，`Rect path=Motion.Rect probed=6 absent=0`。**注意：absent 仍是 0，但这次是真的**——修复前那个 0 对 Rect 不成立，不能作为证据 |

### 13.2 已注册但**行为不等价**（本轮明确"不修"，逐条列）

**t6 处置表里"唯一仍缺 = LayerMeshSupport"的说法作废。** 下列成员都在 TJS 面上存在（`typeof` 得到 Object/值），
但行为与原版不同——**"注册存在"不等于"行为等价"**，这是复核抓出的核心问题。

| 成员 | 当前行为 | 与原版的差异 | 不修的理由 |
|---|---|---|---|
| `BezierPatch.calcBezierPatchList` | 返回**全 0** 的 32 元素数组（代码注释自认 value mapping 未钉死） | 原版做真实卷积/求和 | 缺 oracle：冲激网给不出唯一映射，需原版带具体输入的返回值；两个自带游戏均 0 调用 |
| `ObjSource.drawLayer` | 只校验 target + 记 debug 日志，**空操作** | 原版 blit 到目标图层 | 本实现没有"绑定到源图层的原生 bitblt 句柄" |
| `ResourceManager.bufLayer` | 返回**最近加载的模块**对象 | 原版返回解码缓冲层（Layer 家族） | 没有那层结构，新建缓冲语义成本高 |
| `converge*Control`（7 条：Pend/Hair/Parts/Bust/Eye/Loop/Clamp） | 只做名字注册 + 值记录；其中 5 条恒返回 `TJS_E_INVALIDPARAM`，Loop/Clamp 接受 ≥1 参返回 `TJS_S_OK` | 原版按参数真正驱动收敛；且 7 个名字**不共用签名**（实测 loop/clamp 接受 1 参、pend 报错） | 参数化未逆清，无 oracle 判断"收敛到什么值才对" |
| `Player.drawNitro2D` / `drawToIrrlicht` | 都**转发到 `draw()`** | 原版是两个独立渲染后端 | 本构建只有一个软件/GL 渲染器；保留名字让按后端选择的脚本能跑 |
| `Player.onAction` / `onSync` / `onGroundCorrection` | 只**记日志**，不回调脚本 | 原版是脚本可赋值的回调，由引擎在对应时机调用 | 引擎已按名分派（`PlayerFrameProgress.cpp:1030-1034`），接真实回调需先确认不双触发 |
| `Player.getLayerSetter` 返回的 `LayerSetter` | 变换成员**代理到已绑定图层**；未绑定时返回中性值 | 原版裸实例读 `x/zoomX` 会 **access violation 0x52x**（走目标指针） | 复现空指针崩溃无价值，**刻意偏离**并已在代码注释写明 |
| `Player.lastTime` | 返回 `_cachedTotalFrames` | 原版是跨时间线最大 `totalFrames` 的缓存 | 语义来源已核对，但"何时刷新缓存"未逐点对齐 |
| `LayerMeshSupport` 9 条 attach | **未注册**（`Layer` 上没有这 9 个名字） | 原版经 `NCB_ATTACH_CLASS` 挂在 `Layer` 上 | 8 名字对 5 个 C++ 签名无法映射；`debugMeshApp/debugBezierApp` 在 Layer 上 `typeof` 是 `"void"`、其余 7 条是 `"Object"`（混形，按名字猜必错）；两个自带游戏 0 调用 |
| `EmotePlayer.progress` 重复注册 | 同名注册两次（属性 + 方法，方法胜出，脚本行为正确） | 原版只注册一次 | **HEAD 就存在**的既有问题，不在 t12 授权范围；已在 `surface_audit.py` 标 known |

### 13.3 未处理（含理由）

| 编号 | 内容 | 状态 |
|---|---|---|
| R-07 | 错误信息措辞：`new BezierPatch()` 在**零售**是 frida 桥接捕获的原生异常字串 "system error"，**本地**是 TJS 错误 "Called method is not implemented"（`TJS_E_NOTIMPL`，`cpp/core/tjs2/tjsError.h:267-273`）。两者都是抛错，只是层级不同 | 注释措辞未改（不在 t12 授权清单） |
| R-10 | `LayerSetter.h` 头注释说"顶层 `LayerSetter` 也可达"，实测只有 `Motion.LayerSetter` | 未改（同上） |
| R-11 | `attribution-v2-vs-baseline.md` 与 V2 报告 §4 措辞不同步；且"`steps.json` 曾含 `engine_args`"是 mtime+报告推断，**git 无法验证**（该文件从未提交） | 属 verify 文档，未处理 |
| R-12 | V2 的"1 次成功"不能推出 F1/F2 崩溃已消失（同一默认日志配置下 `loglevel.json` 仍有 F2：6.7 s、`failedAtClick=-1`、returncode `0xFFFFFFFF`） | 属 verify 文档，未处理 |
| R-13 | t7 报告用 `isEmoteLikeMotion` 路由当结构证据 | C-2 的结论实际靠"particle=0、anchor=0"实测，不靠这条路由；措辞待改 |
| R-14 | `main.cpp` 末尾缺换行 | **已修**（恢复末尾换行） |
| R-15 | 隐私 | 本轮新增/修改的 hunk 0 命中。**但注意**：`main.cpp:2`、`EmotePlayer.cpp:2` 等处的 `// Created by <用户名> on ...` 文件头是 **HEAD 既有**，非本轮引入；若要满足 AGENTS.md 隐私规则需另开清理，不属本 diff |

### 13.4 这批修正对渲染无影响（关键证据）

固定场景回归（`out/impl-vol1/t12-smoke-final/`）：

| 验收项 | 期望 | 实测 |
|---|---|---|
| 帧哈希 | `15174033055113005081` | **同** |
| 场景位置 | `cur=362 / 01_01.ks:625` | **同** |
| ショコラ | `kids217 / visKids36 / visImg36` | **同** |
| バニラ | `kids179 / visKids36 / visImg36` | **同** |

⇒ R-01..R-04/R-08 只动 TJS 面（getter/setter 单位、注册去重、getter 填值、探测口径），**未动渲染行为**。

---

# Tracy 剖析（2026-12-08）

回答「每帧时间到底花在哪个函数」。采集口径：RelWithDebInfo + 软件渲染 + 无头虚拟时钟，
最小可跑插桩见 [`docs/guides/building.md`](../../../../docs/guides/building.md#性能剖析tracy-可选构建)。

## 14. 采集条件

| 项 | 值 |
|---|---|
| 构建 | `out/windows/tracy`（`Windows Tracy Config`，RelWithDebInfo，`KRKR2_ENABLE_TRACY=ON`） |
| 场景 | NEKOPARA Vol.0 正篇首场景（ショコラ + バニラ 双 E-mote 立绘，1280×720，截图确认） |
| 驱动 | 无头协议，seed 0，240 帧预热 + 1800 帧稳态 |
| 采样 | `tracy-capture -s 150`，90.8 s / 2040 `engine.frame` / 3320 `draw` / 97 631 次 blit / 217 222 zones |
| 产物 | `out/tracy/{mp.tracy,mp-total.csv,mp-self.csv}`（`out/` 忽略） |
| 交叉校验 | `KRKR2_MOTION_PROFILE=1`：progress 6.09 ms/帧、draw 25.64~28.69 ms/帧 |

Tracy 与插件自带计数器一致（progress 5.57 vs 6.09、draw 26.2 vs 25.6~28.7 ms/帧），口径互证通过。

## 15. 每帧去向（2040 帧，括号内为 self time）

| zone | 总时间 | 占比 | 次数 | 每次 |
|---|---:|---:|---:|---:|
| `engine.frame` | 88.76 s | 97%（= 全帧） | 2040 | **43.5 ms** |
| `motion.draw` | 53.53 s | 58.5%（self 4.3 ms） | 3320 | 16.1 ms |
| `tvp.AffineBlt` | 41.53 s | 45.4%（self 2.51 s） | 97 631 | 0.43 ms |
| `tvp.OperateTriangles` | 39.02 s | **42.7%**（self 同理） | 97 631 | **0.40 ms** |
| `motion.progress` | 11.36 s | 12.4% | 3320 | 3.42 ms |
| `render.items.prepare` | 2.02 s | 2.2% | 3320 | 0.61 ms |
| `render.cmd.build` | 2.95 s | 3.2% | 3320 | 0.89 ms |
| `motion.draw.sla`（self） | 7.11 s | 7.8% | 3320 | 2.14 ms |

## 16. 结论

1. **慢在引擎的软件栅格化，不在插件算法。** `tvp.OperateTriangles` 占全帧 42.7%，
   占每次 draw 的 73%（11.75 / 16.1 ms）；`tvp.AffineBlt` 只是它的壳（self 仅 0.026 ms/次）。
   即：插件把 29.4 个贴片交给 TVP，每片 0.40 ms 的 alpha 混合像素成本才是主项。
2. **插件自身按 draw 分摊约 7 ms**：SLA 本体 2.14、`render.cmd.build` 0.89、
   `render.items.prepare` 0.61、`motion.draw` 壳 0.001。
3. **每帧结构**：draw 26.2 ms（1.63 次/帧）+ progress 5.6 ms + 引擎其余（脚本/合成/present）11.7 ms
   ≈ 43.5 ms → 23 fps。引擎自身 26% 的 self time 尚未细分，是下一个可查点。
4. **成本与贴片数/面积线性**：0.40 ms/片 × 29.4 片，max 单片 49 ms（大面积贴片）。
   想提速只能减少贴片数、缩小 clip 或降低每像素成本，与 CPU 端求值无关。
5. 该场景走 **SLA/accurate 路径**：`render.cmd.execute` 与 `motion.draw.canvas` **零命中**。
   下一轮 zone 应加在 `renderAccurateSlaLike_0x6C9CA8`（`PlayerRenderTargets.cpp:805`）与
   `ensureReusableLayerObject`（`PlayerRenderInternal.cpp:307`），才谈得上分工 SLA 那 2.14 ms/次。

## 17. 顺带发现（未改，需另判）

- `tools/game-smoke/games/nekopara-vol0/steps.json` 的 `opening-room` 期望哈希
  `563a04d2…` 与当前 HEAD 实测 `8a8e508f…` 不符（run_game 与 run_steps 均复现）。
  截图证明画面确实是正篇场景，故判为**期望值过期**，不是渲染回归；本轮未修改该期望值。
- 同一步骤的 `text` 恒报 `start.ks:18`（KAGEnvPlayer 位置字段不随编译剧本推进），
  不能拿它当本作进度判据；这一点与 §8.7「用 `player.cur`」的旧结论冲突，尚未定论。

