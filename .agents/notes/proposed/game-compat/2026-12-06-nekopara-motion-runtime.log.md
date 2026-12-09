# 2026-12-06-nekopara-motion-runtime 历史记录（.log.md）

默认不加载，只在追溯时读；当前有效结论与入口见同目录
`2026-12-06-nekopara-motion-runtime.md`。

本文件保留逐轮实验细节、被推翻的假设与回归转录。章节编号沿用拆分前的原号，
所以主 note 里出现的 `§N` 指针若不在主 note 中，就在这里按原号查找。

## 作废结论索引（原文都保留在下面，不删）

| 结论 | 处置与原因 | 位置 |
|---|---|---|
| 「原版这段剧情不走 E-mote（`emote.xp3` 读取 0）」 | **作废**：那次运行截图前已退回标题、根本没到场景，用"没到场景"证明"场景里没有"是逻辑错误 | §12 勘误 |
| 「D3D 路径崩溃有 `hwexcept.log` + 11.4 MB dump 为证」 | **降级为未验证观察**：产物在清理 `savedata/` 时被误删，盘上已无；流程要求改为先把崩溃产物移出 | §12 勘误 |
| 「`play` 0 次 = 钩子缺口，可判原版未调用」 | **作废、改判"未测量"**：两条通道都不覆盖实例方法 | §12 勘误 / §9.3 |
| 「原版多出 `バニラb`，资产选择策略不同」 | **作废、改判检查点差异**：同 `cur=362` 两侧 6 文件同名同序，`バニラb` 只在 `cur≈820` | §12 勘误 / §9.1 |
| 「`nod3d3` 的调用计数可作对拍基线」 | **作废**：未对齐 `cur`，且含被禁止的 `initPlayer()` | §12 勘误 |
| 「主 clip 参数表只剩 1 条 → 姿势僵直/重影」 | **作废**：`params=1` 只出现在自建 `out/tween-scene`（`motionKey` 设存储路径后 `play(标签)`），游戏侧 3422 次 init / 0 次 SKIP / 恒 9 条 | §21.3 勘误 |
| 「posZ 参与 Y 位移是缺陷、应拆掉 z→Y」 | **作废**：原版 `emoteplayer.dll` 确有 `posZ*zf+posY` 加法；错的是生效系数（本作非 D3D 路径运行时恒 0） | §21.5 勘误 |
| 「paintBox Δ=23 比顶点 Δ=13 多出 10px」 | **作废**：23 = 13 × dam 1.8 的口径差，`ΔpaintBox == dam_scale × Δvertex` | §21.5 |
| 「`_zFactor` 全量默认 0」 | **已被窄修取代**：基类 `Player` 保持 1.0，只有 `EmotePlayer` 内层设 0、D3D 显式回 1.0 | §21.7 / §22 |

## 历史正文（原 note §环境–§22.4，按原编号）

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
| 构建 | `out/windows/tracy`（`windows-tracy`，RelWithDebInfo，`KRKR2_ENABLE_TRACY=ON`） |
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
  后续 `_zFactor` 生效值改 0，实测基线变为 `e7006b51…`（§21.7），`563a04d2…` 依旧未改、依旧不符
  ——这是既有问题，不能记成该改动引入的回归。
- 同一步骤的 `text` 恒报 `start.ks:18`（KAGEnvPlayer 位置字段不随编译剧本推进），
  不能拿它当本作进度判据；这一点与 §8.7「用 `player.cur`」的旧结论冲突，尚未定论。

## 18. 绘制与提交链路（2026-12-08 追查）

§16 只回答了"哪一层最慢"，本节回答"这些时间具体怎么花掉的"。结论：motionplayer 是
**逐贴片子图层 + Layer API 写像素**，合成交给引擎；不是整张立绘一次提交。

### 18.1 调用链（文件:行号）

| # | 位置 | 动作 |
|---|---|---|
| 1 | `EmotePlayer::draw` (`EmotePlayer.cpp:874`) → `Player::draw` → `drawCompat` (`PlayerDrawDispatch.cpp:127`) | 收到 TJS `draw(adaptor)`；目标是 `SeparateLayerAdaptor` 时进 SLA 分支 |
| 2 | `renderToSeparateLayerAdaptor` (`PlayerRenderTargets.cpp:1451`) | `isAccurateSlaRenderEnabled()` (`PlayerRenderInternal.cpp:570`) 在软件渲染器下**恒真**，因此固定走 accurate SLA；这是 `render.cmd.execute` 零命中的原因 |
| 3 | `prepareRenderItems` (`PlayerRenderItems.cpp:993`) / `applyPreparedRenderItemTranslateOffsets` | 遍历节点树求矩阵与 progress，产出 232 个 render item |
| 4 | `renderAccurateSlaLike_0x6C9CA8` (`PlayerRenderTargets.cpp:805`) | 逐 item：`shouldRender…` 过滤 → `computeAccurateSlaClip…` 算 clip → 建/取该 item 专属子 Layer → 取源位图 → 写像素 → `SetPosition/SetType/SetVisible/SetOpacity` |
| 5 | `Layer::AffineCopy` (`LayerIntf.cpp:4767`) → `AffineBlt` → `OperateTriangles` (`RenderManager.cpp:3486`) | 软件重采样 + alpha 混合，即 0.40 ms/片的来源 |
| 6 | 引擎层树合成 | 子层挂在 target layer 下，由引擎渲染时再合成一遍；**不在插件 draw 内**，落在 `engine.frame` 的 self time 里（尚未单独插桩，属推断） |

### 18.2 每帧重写（关键事实）

`SeparateLayerAdaptor::resolveLayerNodeLike_0x6C6B48`（`SeparateLayerAdaptor.cpp:329`，
函数自 `:326` 起）开头即 `createdOrChanged = true;`，注释说明原版 `sub_6DCB2C` 在发行版里恒返回 1。
因为 `renderAccurateSlaLike_0x6C9CA8` 用 `if(itemLayerResult.createdOrChanged)` 决定是否重新
`AffineCopy`，所以**画面完全静止时每帧仍会重算全部可见贴片的像素**，没有"层未变则复用位图"的短路。

⚠ 这是**对齐原版的结果**，不是本仓库的疏漏。要改必须先确认原版是否真的每帧重写，否则属于偏离 oracle。

### 18.3 一次 draw 的实际分解

采集：`KRKR2_MOTION_DEBUG_RECT=1` + `KRKR2_MOTION_PROFILE=1`，同场景同构建无头跑
`out/tracy-run-rect/engine.err.log`（聚合输出，非逐帧刷屏）。该开关会改帧相位
（见 §10.3），故本表只取**条数与面积**，不当作帧哈希基线。

| 阶段 | 数量 | 说明 |
|---|---:|---|
| 候选 item | 191 | 232 items 中 160 个为 `blank/`、`motion/`、`layout` 结构节点 |
| `skipClip` | 66~98 | clip 判空（paintBox 与 viewport 求交后为空） |
| `skipNoSource` | 70~96 | 结构节点无 MainImage，取不到源位图 |
| **实际写像素** | **23~29** | 与 Tracy 的 `97,631 / 3,320 = 29.4` 片/draw 吻合，两个独立来源互证 |

面积（31 个源各取一次 clip 记录累加，**单帧样本不是全帧平均**）：约 **1.53 Mpx/次 draw**，
≈ 1.66 个 1280×720 画面。前 5 个源占 **68%**：

| 源 | clip 面积 | 占单轮合计 |
|---|---:|---:|
| `src/#custom/5` | 434,910 px | 28% |
| `src/head_parts/前髪00` | 187,956 px | 12% |
| `src/#custom/1` | 185,686 px | 12% |
| `src/head_parts/後ろ髪00` | 130,220 px | 9% |
| `src/body_parts/胴体00_腰上` | 103,459 px | 7% |

### 18.4 单位成本反推（三条独立算法自洽）

- 按帧：`OperateTriangles` 19.1 ms/帧 ÷ 2.49 Mpx/帧（1.53 Mpx × 1.63 draw/帧）≈ **7.7 ns/px**
  （`AffineBlt` 为 20.4 ms/帧，含其外层壳）
- 按片：0.42 ms/片 ÷ 约 49k px/片 ≈ **8.5 ns/px**
- 按 draw：29.4 片 × 0.42 ms = 12.3 ms，× 1.63 = 20.1 ms/帧，对上 `AffineBlt` 的 20.4 ms

⇒ 成本**由面积决定**，与贴片数只是一次线性关系；7~8 ns/px 是 `stNearest`（默认，
`PlayerRenderInternal.h:15`，线性需 `KRKR2_MOTION_LINEAR=1`）下的 alpha 混合，不是双线性开销。

### 18.5 口径澄清

§16 的"26 ms 花在贴片混合"是 `motion.draw` 的**总**时间；其中纯像素部分 20.4 ms（77.6%），
其余约 5.8 ms 是 `render.cmd.build`、`render.items.prepare` 与子层管理（§16 第 2 条记的约 7 ms 是同量级的独立估法）。

### 18.6 优化空间（按可省量排序，均未实施）

1. **面积**：前 5 个源占 68%。先查 `#custom/5`（800×720 级别的背层）能否收紧 clip 或被完全遮挡时剔除。
2. **每帧重写**：见 §18.2。若能按"变换与内容未变"跳过，静态镜头收益接近全部；但需先验原版行为。
3. **采样与分支**：7~8 ns/px 对 nearest + alpha 偏慢，需确认 `OperateTriangles` 是否走了轴对齐快路径
   （`RenderManager.cpp:3511` 的 `isSrcRect && isDstRect` 分支；Quad 路径自 `:3571` 起）以及 tvpgl SIMD 特化是否命中。
4. **引擎侧合成**：子层还要合成到父层，面积同量级，目前只在 `engine.frame` self time 里，未证实。

### 18.7 下一轮 zone（已定位到行，未加）

- `tvp.op.rect` / `tvp.op.quad`：`RenderManager.cpp:3511`（轴对齐快路径）与 `:3571`（Quad/imageops 路径）
- 每帧 plot：贴片数、写入像素量、`render.layer.new`
- `renderAccurateSlaLike_0x6C9CA8`（`PlayerRenderTargets.cpp:805`）与
  `ensureReusableLayerObject`（`PlayerRenderInternal.cpp:307`），分工 §16 的 SLA 2.14 ms/次

这三项加完后，下一次采集就能直接区分"面积大 / 走了慢分支 / 混合函数本身慢"，不必再靠反推。

## 19. 脚本变换过渡（setCoord/setScale/setRotate）已实现（2026-12-08）

### 19.1 缺陷

`Player::setEmoteScale`（`PlayerCore.cpp:1562`）、`Player::setRotate`（`:1584`）都显式
`(void)transition; (void)ease;`——**过渡时间与缓动被直接丢弃**，脚本 `setScale(1.2, 200)`
会瞬间跳变。`setEmoteCoord` 把两者存进 `_emoteCoordState`，但该结构全仓只有写入、没有读取。
参考实现三者都是"`xxx.set(curr, target, tick, time, easing)` + 每 tick 采样"
（`out/upstream/krkrsdl3/plugins/emoteplayer/emoteplayerclass.cpp:1041-1061, 840-844`）。

`_emoteRotState` 也只在建树时被读一次（`PlayerMotionLoad.cpp:293`），运行期不起作用。

### 19.2 实现

| 位置 | 内容 |
|---|---|
| `cpp/plugins/motionplayer/EmoteTween.h`（新增） | `emoteEase()` 与 `EmoteTween`，逐行对齐参考 `emotephysics.h:23-44`：`exponent = easing>=0 ? 1+easing : 1/(1-easing)`；`duration<=0` 时 `value()` 直接返回目标；`armed` 区分"从未设置"与"设为 0" |
| `Player.h` | 五个 tween 成员（coordX/coordY/scaleX/scaleY/rotation），与参考同构 |
| `PlayerCore.cpp` | 三个 setter 改为 `set(current, target, _frameTickCount, transition, ease)`；**只有 `transition <= 0` 才立即写根 delta**，与参考 `if (time <= 0)` 一致 |
| `PlayerFrameProgress.cpp` | `applyTransformTweens()` 在 `progressEmoteLike_sdl3`（updateLayers 之前）与 `frameProgress`（tick 推进之后）各调一次；`skip()` 按参考把五个 duration 归零；`resetTransformTweens()` 在 `loadFromSnapshot` 清空，避免切换 motion 后旧 tween 继续覆盖根 delta |
| `EmotePlayer.cpp` | `getAnimating()` 由 `allplaying()` 改为 `allplaying() \|\| hasActiveTransformTweens()`，对齐参考 `:824` 把"过渡未结束"也算作 animating |

tween 结束后仍每帧采样，但值不变时 `if (a != b)` 守卫不置 dirty，开销只是几次比较。

### 19.3 验收

单元测试 `tests/unit-tests/plugins/motionplayer/emote_tween_test.cpp`（新增，登记进
`motionplayer_blink_tests`）：6 用例 / 35 断言，覆盖起点=当前值、线性中点、端点与越界钳制、
`duration<=0`（含负数/NaN/∞）、缓动符号方向、飞行中重设从当前值续接、`armed` 生命周期。

数值端到端（自建最小场景 `out/tween-scene/`，`Motion.Player.setCoord` + `x` 取值，
`out/tween-scene.log`）：60 帧线性 0→600 的逐帧值为

```
f1=10.0002  f10=100.002  f30=300.006  f50=500.01  f59=590.0118  f60=600
```

即精确线性；`easing=+2` 中点 75.0（加速、落后）、`easing=-2` 中点 476.2（减速、领先）；
`transition=0` 时 `zero_before=0 → zero_after=600` 立即生效。

回归证据（同一构建、同一场景）：

| 项 | 结果 |
|---|---|
| `motionplayer_blink_tests` | 448 断言 / 43 用例全过（改动前 413/37，新增即 tween 的 35/6） |
| `motionplayer_snapshot_tests` | 4/4 |
| 正篇首场景检查点 | `8a8e508f…`，与改动前**逐位相同**（该场景脚本用 `transition=0`，走立即分支）。**注：这是旧基线**，`_zFactor` 生效值改 0 后已变为 `e7006b51…`（§21.7） |

`out/tween-scene/` 与 `out/tween-*` 日志均在忽略的 `out/` 下，未入库。

### 19.4 未验证 / 遗留

- **`setScale` 的过渡没有数值证据**：`EmotePlayer` 不注册 scale getter，`Motion.Player` 也没有；
  实现与 coord 同构（同一 `EmoteTween`），但只到"代码对称 + 无回归"这一级。
- **`skip()` 的收敛未端到端验证**：`skip` 只在 `EmotePlayer` 上注册，而 `EmotePlayer` 无 `x`，
  没有可读回量；已按参考 `:1137-1139` 实现 duration 归零。
- `_emoteCoordState` / `_emoteRotState` 现在只作为"目标值记录"保留（`PlayerMotionLoad.cpp:289-295`
  建树时用、`PlayerRenderTargets.cpp:912` 调试日志用），运行期已由 tween 驱动；
  若要清理需先确认这两处消费者。
- 参考的 `scale` / `scaleY` 是两个独立 tween，当前几何上两者恒等（脚本一次只传一个标量），
  已按参考保留两份，未合并。

## 20. initPhysics 的脚本规则分支（2026-12-08）

原实现对对象参数直接 `(void)metadata`（`PlayerCore.cpp` 旧注释自认"a rule object is ignored"），
只从 motion 文件重建积分器。参考是两分支
（`emoteplayerclass.cpp:1041-1085`）：非对象 → 用文件默认值；对象 → 逐字段读脚本规则。

实现：新增 `readPhysicsRulesFromObject()`，按参考同一套读取器读 `bustControl` / `hairControl` /
`partsControl`（`commonRule` 取 baseLayer/label/var_lr/var_ud/enabled/gravity，`param.{op,p,pv,ofs}`，
链式另外取 `b_rate/bend_spd/bend_vol/friction_x/friction_y/ud_eft/v_bound` 与
`length/scale_x/scale_y/bp/p/pv` 并行数组、段数取最短），复位积分器并打一条 debug 日志。
脚本规则生效后置 `_physicsRulesFromScript`，`updateSwingPhysics()` 不再用 motion 自己的规则覆盖它
（参考里同样是脚本规则覆盖文件规则，但那边没有"每帧按 motion 变更重建"的逻辑）。

偏差（有意）：对象存在但三个数组都读不出内容时，回退到文件规则而不是把物理清空，避免
metadata 结构变化导致揺れ静默消失。

验证：编译通过；正篇首场景帧哈希 `8a8e508f…` 与改动前逐位相同（该帧物理未产生位移，
见 §19.3 同一基线）。**该哈希是旧基线**：`_zFactor` 生效值改 0 后变为 `e7006b51…`（§21.7），
本节结论不依赖具体哈希。

## 21. 重影：目前已排除与未排除的（2026-12-08）

### 21.1 已排除：不是"多画了贴片"

新增诊断开关 `KRKR2_MOTION_SKIP_SRC=<逗号分隔源前缀>`（`PlayerRenderTargets.cpp`
`shouldRenderAccurateSlaItemLike_0x6C9CA8` 内），用于按来源前缀剔除渲染项做 A/B。

`KRKR2_MOTION_SKIP_SRC=src/#custom` 跑正篇首场景：**33.51% 像素变化、bbox 覆盖整屏**
（`out/frame_diff.py`，基线 `out/ghost-base`、对照 `out/ghost-nocustom`）。
⇒ `src/#custom/*` 是大块真实内容（`#custom/5` 单块 800×720 级），**删掉不是修复**，
"贴片被多枚举"这条假设作废。

### 21.2 已确认的数据事实

- 头发节点共 10 个，成对出现：`■前髪`(`src/head_parts/前髪00`)、`■後髪`(`後ろ髪00`)、
  `■髪揺れ_前髪`(`#custom/1`)、`■髪揺れ_後髪`(`#custom/4`)、`■髪揺れ_後髪`(`#custom/5`)，
  外加各自的 `_le` 布局节点。**两个 `■髪揺れ_後髪` 同名不同源**，都参与绘制。
- 头发节点的 `parameterize` **全部为 null**；而倾斜/摆动由带 `parameterize` 的布局节点驱动：
  `move_UD`(p0)、`move_LR`(p1)、`胴体回転中心`(p2, `angle` ±6°)、`首傾き設定`(p6, `angle` ±8°)、
  `act_sp`(p3)。这些正是"整个人斜着"和"头发偏移"的来源。
- `dam`（`setDrawAffineTranslateMatrix` 的入参）实测为 `[1.8,0,0,1.8,190,594]`——**纯缩放+平移，
  不含旋转**，所以倾斜不可能由 `dam` 产生。

### 21.3 【已作废】主 clip 的参数表只剩 1 条

> **勘误（2026-12-08，t1 插桩定案）：本节结论错误，不得再作为依据。**
> `params=1` 只出现在自建场景 `out/tween-scene`（`motionKey` 设成存储路径后 `play(标签)`）：
> 第一次 init 选中 `目L`（该 clip 的 `parameter` 只有 `face_eye_open`）装入 1 条，随后
> `play("全体構造")` 因**同一 motion 路径**使 `motionChanged=0`，而装载被
> `if(parameterEntries.empty())` 挡住，于是表停留在这 1 条。
> **真实游戏侧从未发生**：600 帧内 3422 次 init、**0 次 SKIP**，主 player 首次 init 即
> `clip=全体構造 → 9 条`，diag 恒为 `params=9 paramOOR=0`；历史日志（`out/ghost-base`、
> `out/impl-vol1/*`、`out/review-vol1`）也全是 9 条。
> 另：`bindParameterEntriesLike_0x6C4668` 只改写 value 不建条目，唯一建条目路径是
> `appendParameterEntryLike_0x6B1718` ← `parseParameterListLike_0x6B202C`；"打印标签不一致"也不成立。
>
> 参数表**不是**重影/僵直的根因。真正的机制见 §21.5。
> 下面保留原文以便追溯错误判断的形成过程。

`emote init diag` 增加 `paramKind/parameterizeKind/paramListCount/paramListDicts` 字段后实测：

| clip | PSB `parameter` | 解析出的条目 | paramNodes | oor |
|---|---:|---:|---:|---:|
| 全体構造 | list, 9 dict | **1** | 11 | **10** |
| 頭部変形基礎 | list, 15 dict | 15 | 81 | 0 |
| 全身変形基礎 | list, 11 dict | 11 | 42 | 0 |

PSB 数据完好（`list=9 dicts=9`），子 motion 也都对，**只有主 clip 的表被换成了 1 条
`face_eye_open`**（那是眼睛眨眼的参数，来自 metadata 的 eyeControl，不是姿势表）。
后果：11 个姿势驱动节点里 10 个 `parameterEntry` 缺失 → 帧时间取不到 → 头部/身体旋转与
`move_UD/move_LR` 偏移都不生效 → 人物僵直；头发也没被推开，于是 `#custom` 揺れ图层与基础头发
几乎重合，表现为重影。

已核对与"数据形状"无关：加载器接受的就是 `PSBList`（`paramKind=list`），元素也都是
`PSBDictionary`（`dicts=9`）。

### 21.4 下一步（已于 §21.5 取代）

1. **本地定向**：找出是谁把主 clip 的表改成 1 条。候选是 `bindParameterEntriesLike_0x6C4668`
   在找不到条目时新建，或主 player 的 `activeClip` 与打印标签不一致。只需再插一条
   "谁 append 了什么"的日志即可定案，改动与验证都在本仓库内。
2. **原版对照**（`<GAME_ROOT>` + `tools/reference-exe/`）：hook `emoteplayer.dll`
   观察头发/参数相关函数的入参出参，或用 Ghidra 反汇编定位算法。注意本仓库既有约束：
   只用副本、原目录只读；对 `emoteplayer.dll` 取 oracle **必须 `-d3dmode=no`**（§7.1）；
   布局与签名从 `external/krkrz` 读，不手填。工作量远大于第 1 条。

§21.3 那条还没定案前，不建议按"跳过/隐藏某个部件"的方向改渲染。

### 21.5 【结论已修正】`posZ` 参与 Y 位移是**忠实复刻**，不是缺陷

> **勘误（2026-12-08，t3 静态反汇编定案）：本节原先把它判为"根因/应拆掉"是错的。**
> 原版 vol1 `emoteplayer.dll`（PE32 x86，1,142,784 B，sha256 `53636122…6779541`，ImageBase
> 0x10000000）**默认就把 `posZ` 乘 `player[+0x268]` 加进 `posY`**，系数是 double、构造置 **1.0**、
> 改值递归下发子 player、**没有布尔开关**。决定性指令（函数 `0x100254F0..0x100272xx`）：
> ```
> 10025BE1  fld  [ebx+4D8h]   ; posX
> 10025BE7  fld  [ecx+268h]   ; 系数
> 10025BF1  fmul [ebx+4E8h]   ; posZ
> 10025BFD  fadd [ebx+4E0h]   ; posY
> ```
> 系数三点交叉印证：ctor `0x1001058A fld1` → `0x10010619 fst [ebx+268h]`；setter `0x10015C60`；
> 子 motion `0x10029918-26` 把父 `[edi+268h]` 写进子 `[esi+268h]`（= 本仓库
> `PlayerUpdateChildMotion.cpp:519-520`）。
> ⇒ 本仓库 `PlayerUpdateGeometry.cpp:271-272` **与 oracle 一致，不得为了"修重影"拆掉它**。
> t2 的"z 只进深度"只对 krkrsdl3 的 golang/GL 参考源码成立，对本作 DLL 不成立。
> 因此"13/23 px 的 Y 差"本身不一定错，**要查的是我们的 `_zFactor` 或逐节点 z 是否与原版不同**。
> 证据：`out/oracle/emoteplayer-zgeometry.md`、`out/oracle/emoteplayer.disasm.txt`、
> `out/oracle/z-y-formula.txt`。未测量项：`libkrkr2.so 0x6BC4F0` 本体不在本机；
> `+0x268` 的 TJS 属性名尚未逐位绑定（注册表 `0x10048xxx` 逐条内联，按字面邻接会自相矛盾）。

`PlayerUpdateGeometry.cpp:271-272` 的 `posY += posZ * _zFactor`（基类 `Player.h` 默认 1.0，
TJS 侧只有 `Motion.Player` 注册了 `zFactor`，`main.cpp:252`；子 player 继承）。
**这条加法是原版行为，但原版非 D3D 路径的生效系数是 0**，所以本仓库要把"生效 1.0"改成"生效 0"
（注意：不是改基类默认值）——具体落点与证据见 **§21.6**（结论）与 **§21.7**（实现与回归）。
以下保留实验数据作为"偏移量"的事实记录，不再当作缺陷描述：

**实测**（`out/hair-scene2`，同步推进，只差 `_zFactor`）：两片前发同位置、同尺寸
（476×500，`org=(238,250)`，`ox=oy=0`，父 `_le` 都是 `(-7,-129)`），只有 `z=19` vs `32`：
`zf=1` 时顶点 y 差 **+13**（`-360` vs `-347`，恰等于 Δz）；`zf=0` 时**逐位相同**。
正篇实机同尺寸同位置的 `前髪00 [-18,36,414,490]` 与 `#custom/1 [-18,59,414,513]` 差 **23 画布 px**。
**23 与 13 的差已由 t7 解释清楚：不存在"多出来的 10px"**——顶点在 `dam` 之前（Δ=13），
`paintBox` 是四角经 `dam` 变换后的 min/max（`PlayerRenderItems.cpp:400-405`、`:661-668`、
取整 `:723-729`），而实机 `dam` 线性部分恒为 1.8，13×1.8=23.4 → `floor/ceil` 后 23 或 24。
逐项其余来源均为 0：`totalOY`（`:207-208`、`:275-281`）、四角（`:569-582`）、相机 ofs
（`:1222-1275`）、clip 求交与重基（`PlayerRenderTargets.cpp:284-327`、`:1099-1110`）。
26 个同角色配对的 `dTop` 只取 `{23,24}`，用 `dam` 反算回 `dam` 之前只取 `{12.778,13.333}`
（步长 1/1.8）——若数据真多 10px，会稳定落在 33/34。

两节点**同帧**：`parameterize` 均为 null，`frameSelectionTimeLike_0x6B7E44`
（`PlayerUpdateLayerEval.cpp:313-346`）对非参数化节点返回时间轴 `currentTime`，两者帧表逐一相同；
揺れ链独有的 `act_sp`(p13) 5 处各 4 帧**只有 ox/oy=0、无 coord**，任何 tick 都不产生平移。
`posZ` 在 `coordinateMode=0` 时按 1:1 累加（`:927`，两个 `_le` 的 `coordinate` 都是 0），
若被祖先 0.5 缩放乘过，`dam` 前 Δ 会是 ≈6.5、框上 ≈11.8，实测 23/24 反证是 1:1。

**测量口径（后续回归必须遵守）**：`ΔpaintBox == dam 线性缩放 × Δvertex`（允许取整 ±1）。
不要直接拿 `paintBox` 与 `dam` 之前的顶点相减，否则实机 1.8 的 `dam` 会凭空多出
`(1.8−1)×13 ≈ 10.4px`——本轮的"10px"就是这么来的。`dam` 随场景/缩放变化，不要记死 1.8。
首场景同时画两个角色、各一份 `dam`，同一 flush 会混批（35 个 flush 中 9 个 MIX），
成对比较前先按 x 区间确认同一角色。

已逐项排除：`ox/oy`、`paintBox/clip`、`mask/inheritMask`、`joinTarget`（两库 grep 均 0 命中，
字段不存在）、`dam`（实测纯缩放平移）、参数表（§21.3 已作废）。

**两个同名 `■髪揺れ_後髪` 是合法的**：参考按节点对象建树、不按 label 去重
（`emotefile.cpp:342-441` 逐节点入 `nodeList`、`:456-502` 只按 priority 重排、
`emoterunner.cpp:783-879` 全量枚举并按 `getCurrentRenderZ()` 排序），`getNodeByName` 只用于
stencil 与脚本路径（`emotefile.cpp:593-604`、`emoterunner.cpp:491`）。实测 `#custom/4` 在
`x=-453`、`#custom/5` 在 `x=+490`，box 不重叠，是左右各一片后发。

**结论见 §21.6**：原版两层都画，但非 D3D 路径运行时生效系数为 0，所以两片矩形逐位重合；
本地**生效系数曾是 1.0**（基类默认值，EmotePlayer 也未覆盖）才是重影来源，最终按 §21.7 的窄修
把它设为 0。下面保留实验数据作为"偏移量"的事实记录。

证据与脚本：`out/hair-ghost-evidence.md`、`out/hair_icon_probe.py`、`out/hair_chain_probe.py`、
`out/hair-scene`、`out/hair-scene2`、`out/oracle/*`（均在忽略目录）。

### 21.6 定案：两片前发原版都画，但运行时 z 系数为 0（2026-12-09，t8 运行时 oracle）

在 vol.1 副本上用 `"--argv=-d3dmode=no"`（实测 `kag.isD3D=0`，场景 `01_01.ks`，`cur` 259/357/364）
挂最小探针，采到运行时数据（`out/oracle/vol1-runtime-hair.md`、`vol1-geo.jsonl`、`vol1-geo3.jsonl`）：

| 项 | 原版运行时 |
|---|---|
| 两片前发是否绘制 | **都画**，同帧 `vis=1`，且都到达顶点计算 RVA `0x25BDE`（在 player emote 位掩码与 node visible 两道门之后） |
| 各自 z | 相差 **13**（22 vs 35、21 vs 34；缩放段 11 vs 17.5） |
| posX/posY、origin、clip、矩阵 | **逐位相同** |
| **生效 z 系数 `player+0x268`** | **恒为 0**（geo1 3241 次 + geo3 27801 次顶点遍历，非 0 样本 0 个；唯一写入是父→子继承复制，值也是 0；全程未见写 1.0） |
| 两节点最终矩形 | **逐位重合**：`[-232,-656,244,-155]` / `[-243,-656,233,-156]` |

⇒ **重影的渲染侧根因是本仓库 `_zFactor` 的生效值是 1.0**：它把 Δz=13 变成 13 画布 px 的
Y 偏移（经 `dam` 1.8 在 `paintBox` 上表现为 23px），而原版非 D3D 路径的系数是 0，等于
**z 不参与平面位移**。落点是**窄修**，不是"全量把基类默认改成 0"：基类 `Player` 保留 `1.0`
（静态里唯一初始化器 `0x100103B0` 仍写 `1.0` 且类归属未定；`Motion.Player` 是公开类、
被非 emote 作品使用），只在 `EmotePlayer::EmotePlayer` 构造里把内层 `_player` 设 0；
`D3DEmotePlayer` 未测前保持 `1.0`。`PlayerUpdateGeometry.cpp:271-272` 那条加法**保留**
（原版代码里存在，§21.5 的 4 条指令），z 对**排序/深度**的作用也不动
（`entry.sortKey = accumulated.posZ`，`PlayerRenderItems.cpp:630`、`:1041-1047`）。

**相机 ofs 必须同批改**：本地 `PlayerUpdateGeometry.cpp:809-811` 原为
`dy = -((camY*_zFactor + camZ) - (rootY*_zFactor + rootZ))`，系数乘在 **posY** 上；retail
`emoteplayer.dll 0x1002B62B..0x1002B660` 是 `dy = (rootY + rootZ*_zFactor) - (camY + camZ*_zFactor)`，
系数乘在 **posZ** 上。两式只在 `_zFactor == 1` 时相等；系数为 0 后旧式会丢掉相机 Y 偏移、改吃
Z 差，含相机节点的场景构图会变（vol0 首场景没有 camera 节点，A/B 抓不到）。`dx` 不含系数，不动。

**要不要"防重复计入 `posZ*_zFactor`"**：不需要额外扣一次。顶点侧 `posY + posZ*_zFactor`
每个节点只加一次；相机 ofs 是**整帧统一平移**（`applyPreparedRenderItemTranslateOffsets`
给所有 prepared item 的 corners/paintBox 加同一个 `ofsY`，`PlayerRenderItems.cpp:1222-1259`），
不是逐节点再乘系数。只要两处用同一个映射 `screenY = posY + posZ*_zFactor`，相机差值就是
`(rootY+rootZ*zf)-(camY+camZ*zf)`，与顶点口径天然一致。重复只可能出现在"既留旧
`posY*zf` 式子又叠新式子"，或把 `_zFactor` 再乘到 item 平移上——两种都不要做。

**"脚本可设 `zFactor=1` 回到旧行为"不成立**（照实写）：`zFactor` 属性只注册在 `Motion.Player`
（`main.cpp:252`），`EmotePlayer` 与 `D3DEmotePlayer` 都没有注册或转发，`EmotePlayer` 也没有该
成员。现状是**只有 `Motion.Player` 脚本可控**，Emote 两类的系数由构造路径决定；若要开放，
属于后续决定（注册转发），不能在 note 里当成已有逃生门。

**t3 措辞修正**：静态反汇编里 ctor（`0x100103B0`，其所属类尚未定案）确实写 `1.0`，
但**本作非 D3D 路径运行时实测恒为 0**。两句话都成立：代码里有那条加法，
系数由别处被置 0 ⇒ 行为等价于 z 不参与 Y。以运行时实测为准。

未测量（照实记，不填空）：`+0x268` 的 TJS 属性名未逐位绑定；`0x100103B0` 的类归属未定案；
渲染项列表入口未定位（用顶点输入/输出矩形替代）；屏幕坐标未乘 `dam`、未截图；
采样为 3 次 × ~128 s，不是逐帧全覆盖；**没有含 `type=5` 相机节点的 PSB/场景**（样例 PSB 的
节点类型只有 2/0/3/1/12，`camera`/`カメラ` 标签 0 命中），所以相机 ofs 只能用纯函数单测验收，
端到端相机场景仍缺（§21.7）。

### 21.7 回归与收口（2026-12-09）

**最终改动（窄修，不是"全量默认 0"）**

| 文件 | 改动 |
|---|---|
| `cpp/plugins/motionplayer/EmotePlayer.cpp`（ctor） | `_player.setZFactor(0.0)`——只有非 D3D EmotePlayer 的内层 player 生效 |
| `cpp/plugins/motionplayer/EmotePlayer.h`（`D3DEmotePlayer` ctor） | 显式 `getPlayer().setZFactor(1.0)`：D3D 路径未测，保持旧值 |
| `cpp/plugins/motionplayer/Player.h` | `_zFactor` 基类默认仍是 **1.0**（`Motion.Player` 等非 emote 用法不受影响） |
| `cpp/plugins/motionplayer/CameraOffset.h`（新增）+ `PlayerUpdateGeometry.cpp:809-811` | 相机 ofs 改用 retail 式子 `dy=(rootY+rootZ*zf)-(camY+camZ*zf)`（§21.6） |
| `PlayerUpdateGeometry.cpp:271-272` | 加法**保留**；`sortKey`/深度不变 |

**相机 ofs 的验收方式**：仓库里**没有**含 `type=5` 相机节点的场景（样例 PSB 节点类型只有
2/0/3/1/12，`camera`/`カメラ` 0 命中；也没有第二份可用于运动树的 PSB），所以用**纯函数单测**
验收 `cameraOffsetDeltaY`：`zf=0/1/1.8` 与 retail 式子逐点相等、与旧 `Y*zf` 式在 `zf≠1` 时
必然分叉、且 z 项只计入一次（`camera_offset_test.cpp` 3 个 case）。**端到端相机场景仍缺**，
不能写成"相机路径已实测"。

**环境**：Windows x64、`windows-tracy` preset（RelWithDebInfo）、dirty 树、1280×720 软件帧、
seed 0；副本 `nekopara-vol0`（`data.xp3` `382fd335…`、`patch.xp3` `da6950f5…` 与 manifest 一致）；
标准 7 步，`KRKR2_MOTION_DEBUG_RECT=1 KRKR2_MOTION_DUMP_PARAMS=1`（tracy 构建 exit 0）。

| 项 | 修前（生效系数 1） | 修后（本任务独立实测） |
|---|---|---|
| 节点 dump 头的 `zFactor` | 32/32 = `1.000000` | 32/32 = `0.000000` |
| 检查点 `opening-room` | `8a8e508f…9626bc2`（旧基线） | `e7006b51d81c040d10c2df45bef92d9c38e54adad9033699bd82e537958f0916` |
| step4–6 帧哈希 | `308383097502790013` | `15011341350200146197` |
| 前发两片 `paintBox` | `[-18,36,414,490]` / `[-18,59,414,513]`（Δ23） | **都是 `[-18,1,414,456]`（Δ0）** |
| 前发两片 `vtx` | `-309.95` / `-296.95`（Δ13＝Δz 19/32） | **都是 `-114.00,-328.95,124.00,-327.50,…`（逐位相同）** |
| 节点级 vtx | — | 该时刻算出几何的 14 个节点 `dx==0`、`pre−post==+z`，0 例外 |

**哈希变化来源**：生效系数 0 让每个节点 y 丢掉自身 `z`（`pre.vtx − post.vtx == +z`），所以
整帧都有几 px 位移、不是刘海局部；两片前发因此从 Δ13 变成 Δ0。与 t9 的"全量默认 0"构建逐位
一致（帧哈希、`paintBox`、`vtx` 全同）——窄修在 vol0 上与全量 0 渲染等价，因为该场景的玩家
都是 EmotePlayer。**`steps.json` 期望 `563a04d2…` 未改、仍不符**：该不符在本轮之前就存在
（§17/§0），不是这次改动引入的回归。

**门禁**：`motionplayer_blink_tests` **465 assertions / 49 cases**、`motionplayer_snapshot_tests`
4 assertions / 4 cases 全过（debug preset，改后重编；比 t9 的 448/43 多出的 6 个 case 即
`camera_offset_test.cpp` 3 个 + `player_zfactor_test.cpp` 3 个，覆盖 `Motion.Player` 默认 1.0、
EmotePlayer 内层 0、D3DEmotePlayer 1.0、相机式 `zf=0/1/1.8` 与"z 只计一次"）。
视觉：同一检查点头部裁片，修前刘海有一道 13px 平行重边，修后单层（`out/zcheck/`，不进库）。

**未验证面（不得写成已通过）**

1. **D3D 路径未测**：retail 的 D3D 走另一个 DLL/类（`drawdeviceD3DZ.dll` 的 `D3DEmotePlayer`，§7.1），
   其 `+0x268` 从未采过；本次依据是非 D3D 路径运行时恒 0（§21.6，`-d3dmode=no`），所以 D3D 类
   在代码里保留 1.0。
2. **改动面**：基类 `Player` 的默认值**没有再动**（`Motion.Player`、非 emote 作品保持 1.0），
   生效 0 只落在 `EmotePlayer` 内层 player（D3D 子类显式回 1.0）。同时 `zFactor` 属性**只注册在
   `Motion.Player`**（`main.cpp:252`），`EmotePlayer`/`D3DEmotePlayer` 都没有注册或转发——所以
   **"脚本可设 `zFactor=1` 回到旧行为"不成立**，改回旧行为需要改代码或后续补注册。
3. **Vol.1 我方引擎 smoke 未跑通**：该 case 需解包目录作源，本轮源是打包安装，引擎报
   `No startup.tjs`；Vol.1 的语义结论只来自 §21.6 的 retail 运行时数据，**不是**"Vol.1 已回归通过"。
4. **`:869` 与 `_zFactor` 复制路径未单独实测**：nodeType=7 Shape AABB 的
   `pzs = posZ*zf + py`（`PlayerUpdateGeometry.cpp:869`）与粒子/子 player 的 `_zFactor`
   复制（`PlayerUpdateParticles.cpp:585/966`、`PlayerUpdateChildMotion.cpp:520`）公式与 `:273`
   相同，但**没有对应数据、未单独实测**；vol0 无 type=7 节点，shapeAABB/clip 路径未被 A/B 覆盖。

仍未测量：`+0x268` 的 TJS 属性名、`0x100103B0` 的类归属（§21.6）、`libkrkr2.so` 对应函数本体
（不在本机，§21.5）、含相机节点的端到端场景（上文已说明原因）。回归判据与逐节点转录见同目录
`<同名>.log.md`。

## 22. t10：相机 ofs 对齐 retail + 诊断开关收敛（2026-12-09）

R2/R3 已并入 §21.7；本节记 t5 审查的 blocker（R1）与 R4/R6。

### 22.1 R1 相机 ofs 公式（blocker）

- retail `emoteplayer.dll 0x1002B62B..0x1002B660`：`dy=(rootY+rootZ*zf)-(camY+camZ*zf)`、
  `dx=rootX-camX`；本地原式把系数乘在 posY（`(rootY*zf+rootZ)-(camY*zf+camZ)`），只在 zf=1 时相等。
- 修法：纯函数 `motion::detail::cameraOffsetDeltaX/Y`（`cpp/plugins/motionplayer/CameraOffset.h`），
  `PlayerUpdateGeometry.cpp:809-814` 调用；dx 同义改写、数值不变。
- 重复计入定案：`accumulated.posY` **没有**在 271-273 被加 `posZ*zf` —— 那里是局部
  `const double posY = ...`，只写 `vertexPosY`；`accumulated.posY` 的写入只有 layer-eval 的
  delta 累加、anchor、粒子与 groundCorrection 结果（`grep accumulated.posY` 可复核），没有一处
  含 `posZ*zf`。相机相位因此直接读 raw `accumulated.posY/posZ`，与 retail 读 `node+0x4E0/0x4E8`
  同口径，系数只作用一次。顶点 `:273` 与 nodeType=7 Shape AABB `:869` 是同一映射的两处、
  各自只加一次，本轮未动。
- **未单独实测**：`:869`（Shape AABB 同一映射）与粒子/子 player 的 `_zFactor` 复制路径
  （`PlayerUpdateParticles.cpp:585/966`、`PlayerUpdateChildMotion.cpp:520`）没有对应数据；
  vol0 无 type=7 节点，shapeAABB clip 路径未被 A/B 覆盖（公式同 `:273`）。
- **端到端未验证**：仓库无 `type=5` 相机节点数据（样例 PSB 节点类型 2/0/3/1/12；`camera`/
  `カメラ` 标签 0 命中；`tools/psbfile/smoke.py` 只造 `pixel.tjs` 夹具；vol0 首场景无相机）。
  相机公式只有纯函数单测（zf=0/1/1.8 + "posY 已含 z" 的重复计入用例），**没有**相机场景截图。

### 22.2 R6 `KRKR2_MOTION_SKIP_SRC` 收敛

- `SkipSourceEnv{prefixes,active}` 进程内解析一次（`PlayerRenderTargets.cpp:247`）；prepare 循环
  前快照（`:1052`），逐 item 只判预计算 `active`，不再每 item 走旧 `skipSourceByEnv`。
- 登记到 `docs/MOTIONPLAYER_DRAW_VISIBILITY.md` 两张诊断开关表（并补 `KRKR2_MOTION_PROFILE`/
  `KRKR2_MOTION_LINEAR`；原文"只有三个"已不准确）。
- 功能自证：`KRKR2_MOTION_SKIP_SRC=src/#custom/1` 重跑 vol0 → 哈希 `e7006b51…`→`d252e86d…`，
  与重构前同值（开关照旧生效）。

### 22.3 R4 新单测 + t10 门禁

- 新增 `camera_offset_test.cpp`（3 cases：retail 三组系数、与旧式分歧、系数只作用于 z 且不重复）
  与 `player_zfactor_test.cpp`（3 cases：Player 默认 1.0/往返、EmotePlayer 内层 0、D3D 1.0），
  登记进 `motionplayer_blink_tests`。
- 数字：blink **465 assertions / 49 cases**（原 448/43，+17/+6）全过；snapshot 4/4；
  `windows-tracy` 构建 exit 0。
- vol0：`zFactor` 32/32 = 0；成对前发 paintBox 两边 `[-18,1,414,456]`（Δ0）；检查点
  `e7006b51d81c040d10c2df45bef92d9c38e54adad9033699bd82e537958f0916`（期望 `563a04d2…`
  未改、仍不符）。

### 22.4 clone 的 `_zFactor` 溢出（2026-12-09，t11 复审发现）

- 缺陷：`EmotePlayer::clone()` 总是 `new EmotePlayer`（内层 0）且不复制系数；`D3DEmotePlayer`
  继承该 clone，克隆 D3D player 会静默变成 0，与 §21.7 的"D3D 保持 1.0"矛盾（t10 之前基类默认
  1.0 时该路径是 1.0）。
- 修法：把 clone 的状态复制拆成 `EmotePlayer::createDetachedCopy()`（clone 唯一生产调用方），
  复制完 `_player` 属性后 `copy->_player.setZFactor(_player.getZFactor())`；`clone()` 只负责
  包装 adaptor。单测用 `createDetachedCopy()` 断言（测试宿主没有 TJS 引擎，adaptor 建不出来），
  两个用例：EmotePlayer 源 → 0、D3DEmotePlayer 源 → 1.0。负控制实测：删掉复制行后 D3D 用例
  以 `0.0 == 1.0` 失败，恢复后通过。
- 门禁：blink **471 assertions / 51 cases**（+6/+2）、snapshot 4/4、`windows-tracy` exit 0；
  vol0 检查点不变（clone 在该场景未触发）。

---

# 下方为 2026-12-09 回归转录（原 .log.md 内容）

## 2026-12-09 `_zFactor` 窄修 + 相机 ofs 的回归转录

### 最终形态（与正文 §21.7 对应）

- `EmotePlayer::EmotePlayer`：`_player.setZFactor(0.0)`（非 D3D EmotePlayer 生效 0）。
- `D3DEmotePlayer::D3DEmotePlayer`：`getPlayer().setZFactor(1.0)`（D3D 未测，保持旧值）。
- `Player.h`：基类 `_zFactor` 默认 **1.0**（`Motion.Player`/非 emote 不变）。
- `CameraOffset.h`（新增）：`cameraOffsetDeltaX/Y` 纯函数，
  `dy = (rootY + rootZ*zf) - (camY + camZ*zf)`；`PlayerUpdateGeometry.cpp:809-811` 改用它。
- `PlayerUpdateGeometry.cpp:271-272` 的 `posY + posZ*_zFactor` 保留。

### 环境与命令

- 构建：`out/windows/tracy`（RelWithDebInfo，`cmake --build out/windows/tracy --target krkr2`，exit 0）；
  测试：`out/windows/debug` 的 `motionplayer_{blink,snapshot}_tests` 目标。
- 游戏副本：`nekopara-vol0`，`data.xp3` sha256 `382fd335…38617a`、`patch.xp3` `da6950f5…0ae30f`
  与 manifest 一致（源目录以 `<GAME_ROOT>` 占位）。
- 跑法：`python tools/game-smoke/core/run_steps.py nekopara-vol0
  --engine out\windows\tracy\bin\krkr2\krkr2.exe --game-root <副本> --output-dir out/zcheck/final`，
  环境变量 `KRKR2_MOTION_DEBUG_RECT=1 KRKR2_MOTION_DUMP_PARAMS=1`。
- 该 preset 没在 ctest 里登记 motionplayer 目标（`ctest -R motionplayer` 取不到），直接运行 exe。

### 独立实测数字（本轮 t6 自己跑，非引用 t9/t10）

| 项 | 修前（生效系数 1） | 本次最终树 |
|---|---|---|
| `motion debug nodes:` 头 `zFactor` | 32/32 `1.000000` | 32/32 `0.000000` |
| step1–3 帧哈希 | `3138479428462004246` | `3138479428462004246` |
| step4–6 帧哈希 | `308383097502790013` | `15011341350200146197` |
| 检查点 `opening-room` | `8a8e508f…9626bc2` | `e7006b51d81c040d10c2df45bef92d9c38e54adad9033699bd82e537958f0916` |
| 前发两片 `paintBox` | `[-18,36,414,490]` / `[-18,59,414,513]`（Δ23） | 都是 `[-18,1,414,456]`（Δ0） |

`steps.json` 期望 `563a04d2…0fc35fa29` 未改，修前修后都不符（既有问题，§17）。

### 节点级对照（`out/regress_zcmp.py`）

判据：dump 的 `pos=(x,y,z)` 是折叠 `posZ*_zFactor` **之前**的 `accumulated`，两版相同；
真正带系数的是 `vtx=`（最终四边形）。所以用 `pre.vtx − post.vtx == +z` 且 `dx == 0` 判定。
`active=0`/`src=blank/…` 的节点 `vtx` 全 0，不参与比较。

- 32 个 motion path dump、238 个可比节点（按 `(path, node index)` 取首次），其中在该时刻
  算出几何的 14 个：`dx!=0` 0 个、`pre−post != +z` 0 个。
- 两片前发（同一 motion `e-mote3.0ショコラパジャマa.psb`，同一 `_le` 父节点）：

```
修前 node[29] src=src/head_parts/前髪00  z=19  vtx=[-114.00,-309.95,124.00,-308.50,122.47,-58.01,-115.52,-59.46]
修前 node[53] src=src/#custom/1          z=32  vtx=[-114.00,-296.95,124.00,-295.50,122.47,-45.01,-115.52,-46.46]
最终 node[29] 同上 z=19                       vtx=[-114.00,-328.95,124.00,-327.50,122.47,-77.01,-115.52,-78.46]
最终 node[53] 同上 z=32                       vtx=[-114.00,-328.95,124.00,-327.50,122.47,-77.01,-115.52,-78.46]
```

`paintBox` 修前 Δ=23 = ⌊13×1.8⌋、修后 Δ=0，与 §21.5 的 `ΔpaintBox == dam_scale × Δvertex` 一致。

### 与 t9（全量默认 0）交叉核对

同一脚本再比 `out/zcheck/vol0-z0`（t9 构建）与本轮 `out/zcheck/final`：帧哈希、成对 `paintBox`、
`vtx` 全部逐位相同，`dy` 全 0——即窄修在 vol0 上与"全量默认 0"渲染等价（该场景玩家都是
EmotePlayer，且无相机节点）。

### 单元测试（debug preset，改后重编）

```
motionplayer_blink_tests.exe     All tests passed (465 assertions in 49 test cases)
motionplayer_snapshot_tests.exe  All tests passed (4 assertions in 4 test cases)
```

比 t9 的 448/43 多的 6 个 case：`camera_offset_test.cpp`（`dy` 对齐 retail 的 `zf=0/1/1.8`、
与旧 `Y*zf` 式在 `zf≠1` 分叉、z 只计一次）+ `player_zfactor_test.cpp`
（`Motion.Player` 默认 1.0、EmotePlayer 内层 0、D3DEmotePlayer 1.0）。

### 帧差与截图

- 整帧 diff（`out/regress_framediff.py`，`out/zcheck/vol0/checkpoint-7-opening-room.bmp` 对
  `out/zcheck/final/checkpoint-7-opening-room.bmp`）：bbox 覆盖整屏、`>8` 像素 38.70%——
  系数影响每个 `z≠0` 的节点，全屏都有几 px 位移，不是刘海局部差异。
- 头部裁片（`out/zcheck/regress-z0/head-pre.png` / `head-post.png`，同一 check point）：
  修前刘海有一道约 13px 的平行重边/亮缝，修后单层刘海。

### 未验证面 / 未测量

1. D3D 路径未测（`drawdeviceD3DZ.dll` 的 `D3DEmotePlayer`，其 `+0x268` 从未采样）；D3D 类保留 1.0。
2. `zFactor` 只在 `Motion.Player` 注册（`main.cpp:252`），Emote 两类没有注册/转发，
   **"脚本可设 zFactor=1"不成立**。
3. Vol.1 我方引擎 smoke 未跑通（该 case 需解包目录源，打包安装报 `No startup.tjs`）；
   Vol.1 语义只依赖 retail 运行时数据。
4. 没有含 `type=5` 相机节点的场景（样例 PSB 只有 type 2/0/3/1/12，`camera`/`カメラ` 0 命中），
   相机 ofs 只有纯函数单测，缺 E2E。
5. `+0x268` 的 TJS 属性名、`0x100103B0` 的类归属、`libkrkr2.so` 对应函数本体（不在本机）。

---

## 2026-12-09 时间线 blend/flags 语义核对（t20）

§5 第 1 条"参考忽略 flags（`emoteplayerclass.cpp:731`）"**不成立**，按参考源码修正：

- `EmotePlayer::playTimeline(name, flags)` → `emoteengine::startTimeline(...)`
  （`emoteplayerclass.cpp:1163-1169`），后者 `playing.flags = flags | 1 | (timeline->diff ? 2 : 0)`
  （`emoterunner.cpp:1111-1124`）。所以 **bit0 恒置 1；bit1 = 差分通道（difference）**，由脚本参数或
  `timelineControl.diff` 决定，不是"Chain"，也不是被忽略。
- 两个通道在 `updateTimelineControl`（`emoterunner.cpp:1160-1205`）里分开处理：
  主通道 `output += (value - output) * ratio`，差分通道 `output += value * ratio`；
  `ratio = playing.blend.value(tick)`，而 `PlayingTimeline::blend{1, 1}`（`emoterunner.h:156-165`）
  ⇒ **blendRatio 初值是 1**，只有 `setTimelineBlendRatio`/`fadeIn`/`fadeOut` 会改它。
- `setTimelineBlendRatio(name, ratio, time, easing, stopWhenBlendDone)` → `blendTimeline(...)`，
  是**重定向 tween**（`emoterunner.cpp:1140-1146`），`time`/`easing` 必须生效。
- 游戏侧序列（`MotionAffineSourceLayer.tjs:430-446`）：主时间线 `playTimeline(name, 1)`；
  差分时间线 `playTimeline(name, 3)` → `setTimelineBlendRatio(name, 0, 0, 0)` →
  `setTimelineBlendRatio(name, ratio, time*60/1000, easing)`，即"从 0 淡入到 ratio 并保持"。

---

## 2026-12-09 参考 play() 的时间线启动语义（t24）

- 参考 `EmotePlayer::play(name, flag)`（`emoteplayerclass.cpp:584-671`）只解析 `_mainmotion`、置
  `clockPassed=0 / _playing / _allplaying`，最后调 `emtEngine.resetControls()`
  （`emoteplayerclass.cpp:667`）→ `currTimeline.clear()`（`emoterunner.cpp:1051-1056`）。
  **play() 不启动任何时间线**。
- 进播放集合的唯一入口是 `startTimeline`（`emoterunner.cpp:1111-1124`，含
  `playing.flags = flags | 1 | (timeline->diff ? 2 : 0)`），调用者只有两处：
  脚本 `playTimeline`（`emoteplayerclass.cpp:1163-1169`）与存档恢复
  `unserializeControls`（`emoterunner.cpp:112-150`，先 `currTimeline.clear()`，只恢复序列化项）。
  主/差分没有单独列表，都进 `currTimeline`，靠 flags bit1 区分通道。
- 我方在三处**没有参考依据**地批量启动主时间线：
  `PlayerMotionLoad.cpp:109-132`（`onFindMotion` 里请求名不是时间线时，清空后把
  `mainTimelineLabels` 全部置 playing）、`PlayerTimeline.cpp:428-437`（`playMotionLike` 同名回退）、
  `PlayerCore.cpp:1798-1810`（恢复无序列化数据时用 `PlayFlagForce` 启动全部 primary）。
  游戏 `_player.play(metadata.base.motion, PlayFlagForce)`（`MotionAffineSourceLayer.tjs:441`）
  就会触发第一处 ⇒ 14+ 条主时间线以 flags=1、blend=1 进入主通道。
- 后果：主通道 `output += (trackValue - output) * ratio` 在 ratio=1 时等于"该时间线的轨道值覆盖变量"
  （同一 label 后者覆盖前者），于是 `sample_全自動_test2` 的 24.0 决定 `胴体回転中心` 的 tick（54），
  零售只有脚本点播的那条差分线（`+= trackValue*ratio`，约 −3.5）⇒ tick 26.52。

---

## 2026-12-09 时间线→参数绑定：`差分用_waiting_loop` 只有 1 条轨道是对的（t26）

直读真实游戏 PSB（`e-mote3.0ショコラ私服a_鈴なし.psb`，副本
`out/impl-vol1/smoke-final/games/NEKOPARA-Vol.1/ショコラ/`）的 `metadata.timelineControl`：

| 时间线 | diff | variableList | 有帧的轨道（label:帧数，首帧 t,value） |
|---|---:|---:|---|
| `差分用_waiting_loop` | 1 | 27 | **`body_UD`:4 (0,+10)** —— 仅此一条 |
| `差分用_waiting_loop2` | 1 | 27 | **`head_slant`:4 (0,−5)、`body_LR`:4 (0,+10)、`body_slant`:4 (0,−5)** |
| `差分用_waiting_loop3` | 1 | 23 | `body_UD`:4 (0,+10) |

- 所以我方只解析出 1 条 `body_UD` 是**数据如此**：`RuntimeSupport.cpp:590-593` 取 label、
  `:601-637` 取帧、`:639-644` 只保留有帧的轨道；参考对空帧表轨道同样不产生值
  （`timelineValue`：`if (!current) return false`，`emoterunner.cpp:1021-1048`）。
  零售 `0x508EF` 的 `body_slant×7`/`head_slant×7` 是**绑定注册次数**，不是轨道数。
- 缺的 `body_slant`/`head_slant` 在 **`差分用_waiting_loop2`** 里：首帧 −5/−5、
  `body_LR` +10；按差分通道 `+= value*ratio`，`body_slant` −3.48 ⇒ tick 26.52，
  `head_slant` −2.6 ⇒ 27.4，与 t19 零售实测一致。
- 我方日志里 `差分用_waiting_loop2` 与 `差分用_waiting_loop` 都被
  `fadeOutTimeline(...,0) → stopTimeline` 停过，最终在播集合只剩 `loop` ⇒ tick 恒 30。
  下一步是补 `playTimeline/stopTimeline` 的 label 日志（或 cur≈350 打
  `getPlayingTimelineInfoList()`），确认 `loop2` 是"没被 replay"还是"被误停"。

---

## 2026-12-09 脚本侧时间线触发条件（t32）

`MotionAffineSourceLayer.tjs`（UTF-16LE）里 `playTimeline` 只在 `_playTimeline`（`:430-448`）被调：

- 名表：`emoteMainTimeline`/`emoteDiffTimeline` 来自 `_player.getMainTimelineLabelList()` /
  `getDiffTimelineLabelList()`（`:101-102`）。
- 分支：`getTimelinePlaying(name)` 为真时——差分线只 `setTimelineBlendRatio(name,ratio,time*60/1000,easing)`，
  **不调 playTimeline**；主线上什么都不做。为假时——主线 `playTimeline(name,1)`；**else if** 差分线
  `playTimeline(name,3)` → `setTimelineBlendRatio(name,0,0,0)` → `setTimelineBlendRatio(name,ratio,time*60/1000,easing)`。
  两个表都查不到就静默什么都不做。
- 入口都在 `_setOptions`（`:490-622`）：`elm.timelines`（String/数组，**先停不在列表里的**再按顺序播）、
  `elm.timeline`（String/Array/Dict）、以及"属性名等于时间线名"经 `checkOption`（`:403-406`）翻成 timeline 选项。
  变量在时间线之前整体写入（`:495-500`）。
- 我方探针（真实 PSB，`out/t32-scene`）：`getMainTimelineLabelList()`=14 条、
  `getDiffTimelineLabelList()`=`差分用_waiting_loop/loop2/loop3`，`play()` 后三条 `getTimelinePlaying()`
  全为 0 ⇒ 表与在播判据都正常。因此"没观察到 `playTimeline(loop2,3)`"不是名表问题，而是**脚本没发出请求**
  或 loop2 已被非脚本路径置为在播（那时脚本只走 blend 分支）。
- 语料差异：我方 vol1 停在 `cur=333`，零售 loop2 的调用是在 `cur≈350` 窗口采到（t23 锚点）。差 17 cur，
  先把语料跑过 350 再判定；判据是 `playTimeline/stopTimeline` 的 label 日志或 cur≈350 的
  `getPlayingTimelineInfoList()`。

---

## 2026-12-09 原始值成员访问语义核对（t36）

- 两侧 TJS2 **完全一致**：`GetPropertyDirect`（我方 `tjsInterCodeExec.cpp:1530-1557` /
  原版 `external/krkrz/tjs2/tjsInterCodeExec.cpp:1593-1622`）只特判 string/octet，
  其余走 `AsObjectClosureNoAddRef`；非 object 抛 `TJSVariantConvertErrorToObject`
  （`tjsError.h:251-253`；原版同串在 `tjsErrorInc.h:9`）。`AsObject*`/`InstanceOf`/
  `ThrowScriptException` 也逐行相同 ⇒ **原始值成员访问抛异常是原版语义，不要改**。
- 我方实测补充：`1 instanceof "X"` **返回 0、不抛**（`out/t36-scene`）；类体
  `var delayQueue = [];` + 方法内 `delayQueue.shift()` 正常。
- 现场（`out/t33/gated-trace.err.log:5030-5058`）：异常帧是 `mainwindow.tjs(8069)` 的
  `delayQueue.shift` 成员访问（`*0="delayQueue" *1="shift"`），该帧有 `(int)43`；
  handler 帧 `initialize.tjs(66)` 里 `%3=(int)1`。`MainWindow.tjs` 明文副本
  （`out/t29-local/data/system/MainWindow.tjs`）：`:8056 var delayQueue = []`（类体成员）、
  `:8061-8065 extractDelay`、`:8067-8082 doExtractDelay`，脚本里没有任何把数字写进
  `delayQueue` 的代码 ⇒ 运行期它被当成了 int。
- `System.exceptionHandler` 链：`SystemIntf.cpp:470-476` 注册 null，游戏 `Initialize.tjs:62-88`
  赋值；引擎在 `ScriptMgnIntf.cpp` 的 `TVPProcessUnhandledException(eTJSScriptException&)`
  （`:1035-1060`）把**抛出值**直接传给 handler（所以 `throw 1` ⇒ handler 收到 int），
  `eTJSScriptError` 分支（`:1088-1112`）才用 `TJSGetExceptionObject` 造例外对象。
  日志里 handler 帧不是"二次抛出"，而是原始异常在 handler 源位置的报告。
- 下一步（不改源码）：在**副本**的 `doExtractDelay`/`extractDelay` 入口打印
  `typeof this` / `isvalid this` / `typeof delayQueue`，并打印 `:8079/8080` 的
  `typeof mainConductor`；用来区分"成员初始化/属性解析"还是"AsyncTrigger 回调传错 this"。

---

## 迁入：t17–t33 各轮正文（原主 note §23–§27，2026-12-10）

## 23. t17：变量/参数驱动链 base/control 分离（2026-12-09）

**实测先纠正 t18 的一处归因**：当前树里 `applyEvalResultPostProcessLike` 的"累加"贡献在裸场景为 **0**
（插桩实测 `contrib=0.00000`），漂移来自**时间轴主通道**：`applyTimelineControlWindowLike` /
`applyTimelineControlFrameCrossingLike` 把主通道轨道经 `setVariableResolvedWeightLike` 写进 base
（`_variableValues`），轨道值本身是一段 ramp（如 30/85 = 0.353/帧），所以 `getVariable` 逐帧跟随。
⇒ 只把后处理的起点改成 base 不够（实测 f60/f180/f600 仍 −5.63/23.88/−19.96）。

**实现（与 retail `emoteunner.cpp::updateTimelineControl` 对齐）**
- `writeEvalOutputValueLike_0x6C4668`（control lane）：只写 `_evalResultValues` + eval 槽 + 参数绑定，
  不写 `_variableValues`；
- 时间轴**所有非 instant 轨道**（主/差分）改为每帧采样进 `controlTrackValues`
  （`scheduleTimelineControlAnimatorLike`），不再经 setVariable 写 base；
- `applyEvalResultPostProcessLike` 每帧从 base/本帧已有值起算：主通道 `out += (track-out)*ratio`、
  差分通道 `out += track*ratio`（ratio = `state.blendRatio`），再写 control lane；
- 差分通道不再用旧的 `accumulateTimelineContributionLike`（已删除）；clamp 也走 control lane；
- `progressEmoteLike_sdl3` 补 `_evalResultValues.clear()`（非 emote 路径早就有；emote 路径缺，会拿
  上一帧值当本帧起点）；
- 帧键 F3：`RuntimeSupport.cpp` 变量帧同时接受 `"frame"/"f"/"value"`；
- 诊断：`KRKR2_MOTION_TRACE_NODES=label1,label2` 每 30 次 updateLayers 打印节点累积角/矩阵（零成本，
  未设置时只读一次 env）。

**验证**
- 裸场景 `out/t18-scene` 600 帧：`head_slant/head_LR/body_slant/move_LR` **全部恒 0**
  （修前 f60 −5.63、f180 23.88/−13.86、f600 −19.96）。
- `setVariable("head_slant",10,24,0)`：0 → 0.417(f1) → 2.5(f6) → 5.0(f12) → **10(f24) 后保持**
  （§19 过渡未回退）；直接跳变 −6 也生效。
- 单测：blink 471 assertions / 51 cases、snapshot 4/4；debug+tracy 构建 exit 0。
- vol0：检查点 `e7006b51…` → `c24f7f67…`（驱动值不再写 base，立绘姿态随控制量变化）。
- vol1：smoke passed，帧哈希 `16688739310136376023`。

**未达成 / 下一步（不要硬调常数）**：真实游戏 `胴体回転中心`/`首傾き設定` 的 tick 仍恒为 **30**
（角度 0°），零售约 26.5/27.4（−0.70°/−1.38°）。插桩显示携带 `head_slant/body_slant` 的时间轴在
本引擎里 `blendRatio = 0`（`applyTimelineControlFrameCrossingLike` 的 flags&4 淡出到 0 那条路径），
所以控制通道贡献被 ratio 乘成 0；t17 之前这些值经 base 全强度写入（即漂移）。⇒ 下一处嫌疑是
**时间轴 blend 语义**（flags&4 淡出/`playTimeline` 初始 blend），需要 libkrkr2.so 或 retail 运行时
才能定案；本轮未改该分支。

## 24. t22：时间线 blend/flags 修正（2026-12-09）

**F1/F2（按 t20）**：删掉 `PlayerFrameProgress.cpp` 里自造的“差分时间线首次帧穿越 → 20 帧淡出到 0”
块（含 `flags |= 4`）和“差分通道跳过非即时轨道”的 continue。补充事实：这两段所在的
`applyTimelineControlFrameCrossingLike_0x67CD20` **全仓没有调用点**（历史死代码），所以它们不是
本轮 blendRatio=0 的直接来源。

**blendRatio=0 的真因（本轮插桩定案）**：t17 把 `stepInternalRoute` 的 `flags&2` 守卫去掉后，
该函数每帧无条件下调 `stepQueuedAnimatorLike(state.blendAnimator, …)`；空闲 animator 的
`currentValue` 默认为 0，于是把 `playTimeline` 写入的 1.0 覆盖成 0。修法：只在
`blendAnimator.active || !queue.empty()` 时步进；`setTimelineBlendLike` 入队前把
`currentValue` 同步为当前 `blendRatio`（淡出从当前值开始，而不是从 0）。

**F3**：`setTimelineBlendRatio(label, ratio, time, easing, stopWhenBlended)` 全签名（`Player`/
`EmotePlayer` 两处），duration 单位=帧（游戏脚本传 `time*60/1000`），实现走
`setTimelineBlendLike_0x6735AC`，`duration<=0` 立即到位；`EmotePlayer` 包装层参数顺序已核对。

**F4**：`playTimeline` 存 `flags | 1 | (diffTimeline ? 2 : 0)`（diff 来自
`diffTimelineLabels`）；`TimelinePlayFlagDifference = 2` 并保留 `Sequential` 别名，
`main.cpp` 的 Difference 常量改绑 Difference。

**验证**
- 裸场景 600 帧仍全 0；`setVariable(head_slant,10,24,0)` 仍 f24=10（§19 未回退）。
- blink 471/51、snapshot 4/4；debug+tracy 构建 exit 0。
- vol0：`c24f7f67…` → `cad5820e…`（blend 生效后驱动姿态变化）。
- vol1：passed，frame_hash `15460641344325196879`；截图 `out/zcheck/t22-vol1/shot-16-characters.png`。
- 游戏实测（cur=333，01_01.ks）：`胴体回転中心` tick **54.0**、角 **+4.8°**；`首傾き設定`
  tick **8.33**、角 **−0.98°**。零售（cur=350）p2=26.52 → −0.696°、p6=27.42 → −1.384°。
  head 的角度符号/量级接近零售，body 明显偏大且符号相反 ⇒ 仍未达验收。

**剩余差异的新线索（下一轮）**：整局只观测到 1 次 `playTimeline`（`差分用_waiting_loop`,
flags=3, diff=1），但 `playingTimelineLabels` 里有 14+ 条主时间线，主要贡献来自
`sample_全自動_test2` 主通道值 24.0（→ tick 54）。来源是 `PlayerMotionLoad.cpp` 的
bulk-start 回退：无匹配 label 时把 `mainTimelineLabels` 全部置 playing，且 `state.flags =
flags & ~PlayFlagStealth` 没有走 `flags|1|(diff?2:0)`。零售 `startTimeline` 只启动请求的那条
⇒ 需先核对“play 无匹配 label 时零售启动哪些时间线”，再决定 bulk-start 是否保留；不要硬调。

## 25. t25：时间线启动集合修正（2026-12-09）

**M1 删 bulk-start**：按 t24/t23，`play()` 不启动任何时间线。实际删了 **4 处**（任务列 3 处，另发现
`playCompat` 的 TJS `play()` 路径也有一份，游戏 `_player.play(base.motion, PlayFlagForce)` 命中的
正是它）：`PlayerMotionLoad.cpp`（onFindMotion）、`PlayerTimeline.cpp`（playMotionLike）、
`PlayerTimeline.cpp`（playCompat）、`PlayerCore.cpp`（恢复无序列化数据）。`play()` 后
`playingTimelineLabels` 为空；`_cachedTotalFrames` 改用 `activeMotion->timelineTotalFrames`
兜底（仅在 <=0 时），时长/循环行为不变（vol0/vol1 通过）。

**M2 归一化**：新增 `Player::timelineChannelFlags(label, flags)` =
`flags | 1 | (diff?2:0)`（diff 查 `activeMotion->diffTimelineLabels`）。用于 playTimeline、
playMotionLike 的 playOne、playCompat 的 playOne、序列化恢复（原样保存的 flags 也归一化）。
motion 的 `PlayFlag*` 不再写进 `state.flags`。

**M3**：`fadeInTimeline` 的 `playTimeline(label,3)` 改为仅 diff 时间线用 3（`timelineChannelFlags(key,0)&2 ? 3 : 1`）。

**验证**
- 游戏 trace：删除后 playing 集合只剩 `差分用_waiting_loop`（flags=3, diff），**无 main 时间线**；
  该时间线的绑定只有 1 条轨道 `body_UD`（4 帧）。
- 裸场景 600 帧仍全 0；`setVariable(head_slant,10,24,0)` f24=10 保持（§19 未回退）。
- blink 471/51、snapshot 4/4；debug+tracy 构建 exit 0。
- vol0：`cad5820e…` → **`c24f7f67…`**（不再有 bulk 主时间线贡献，回到 t17 的驱动姿态）。
- vol1：passed，frame_hash **`12559069421950756611`**；截图 `out/zcheck/t25-vol1/shot-16-characters.png`。
- 游戏 cur=333：`胴体回転中心`/`首傾き設定` tick **30.000**、角 **0°**（零售 cur=350：26.52/−0.696°、
  27.42/−1.384°）⇒ tick 验收仍未达。

**剩余差异线索**：在播集合已正确（只有 diff 线），但该 diff 线在**我们的 timelineControl 解析里只
绑定 `body_UD` 一条轨道**，没有 `body_slant/head_slant`；而 t23 的绑定表（RVA 0x508EF）列出
`body_slant×7 / head_slant×7` 等条目。⇒ 下一处嫌疑是 **timelineControl/参数控制绑定的解析**（tracks
的 label 表），而不是启动集合；需要对照 PSB `timelineControl` 的完整结构，勿按 label 硬编码。

## 26. t29：loop2 生命周期取证（2026-12-09）

只取证，未改语义；`KRKR2_MOTION_TRACE_TL` 生命周期日志已回退（树内 0 残留）。证据：`out/t29/events.md`、
`out/t29/vol0-seg.err.log`、`out/nodediff/ours-tracy.err.log`（vol1）。

结论：

1. **我方 vol0 语料从未启动任何时间线**：0 次 `playTimeline`，仅 motion init 的 2 次 `TL stop <all>`。
   场景 `00_01.ks` 停在 cur=18/line 43 不再推进（clicks/Enter/Space/layer click、600+ 帧、带与不带
   `playerExecMode=1` 均同），而零售同场景会到 cur≈141–147/line 243 并请求 loop×12 + loop2×1。
   ⇒ 第一处不一致在插件上游（场景/脚本推进），不是时间线生命周期语义。
2. **label 解析正确**：我方加载 vol0 睡衣 PSB（seed 742877301）得到 main=15、diff=3
   （`差分用_waiting_loop`/`loop2`/`loop3`），不存在"找不到 loop2"。
3. **零售 vol0 副本不可跑**：`startup.tjs` 为 TJS2100 字节码（version 0x13C），loader 抛
   `TJSByteCodeBroken`（t31）⇒ 同副本同 cur 对比不可行。
4. vol1 语料（cur=333）当前构建只 play 了 `差分用_waiting_loop`（flags=3）一次，loop2 从未 play；
   旧日志的 `fadeOutTimeline(loop2,0)` 是 t25 之前 bulk-start 把全部主线置 playing 后 `_setOptions`
   stop-sync 清场的副作用（同日志无 playTimeline(loop2)）⇒ 类型是"少启动一次（触发点未执行）"。
5. t31 的 360 帧崩溃为独立问题，未混入动画结论。

## 27. t33：vol0 场景在 00_01.ks line 43 停住（前置阻塞，独立于动画结论）

只取证，未改引擎/游戏语义；证据 `out/t33/report.md`、`out/t33/gated-trace.err.log`、`out/t29-local/data/system/MainWindow.tjs`。

- 停住状态：`kag.currentLabel=*envplay`（start.ks）、`00_01.ks` cur=18 / curLine=43、
  `inTransition=0`、`clickWaiting=1`。输入不是问题：clicks/Enter/Space/layer click 均无效；
  `kag.conductor.trigger('click')` 返回 1 且清掉 `clickWaiting`，但 cur 不动（重复 trigger 返回 0）。
- 引擎日志：`mainwindow.tjs(8069) doExtractDelay` 抛
  `Cannot convert the variable type ((int)1 to Object)`，紧接着 `Initialize.tjs(66)` 的
  `System.exceptionHandler`（debug 分支）抛同一错误，最终 `Script exception raised`。
- 最小复现（我方 TJS）：`var q = 1; q.message;` → 同一错误；`1 instanceof "ConductorException"`
  本身不抛。⇒ int（延迟 tick）在对象成员访问路径上被转换，KAG 的 delay/extract 链中断，
  场景执行器死亡，等待永远不会完成。属于引擎/TJS 兼容问题，不是 headless 时序问题。
- 未定项：`doExtractDelay` 具体 int 操作数（寄存器/反汇编窗口不足）与
  `System.exceptionHandler` 收到的 `e` 是否对象（`ScriptMgnIntf.cpp` 两个重载都
  `TJSGetExceptionObject`，但 handler 帧出现 `(int)1`）。修复另立任务；修好后才能继续 t29 的
  loop2 取证（cur≈147/line 243）。本结论与 §26 动画结论分开。

---

## 迁入：2026-12-09 团队任务交接（原主 note「交接」节；其中 t33 归因与「未观测到 loop2」已被 §28.3 推翻）

## 交接（2026-12-09，团队任务收尾）


### 已修并验证（代码在工作树，**未提交**）

| 项 | 改动 | 关键证据 |
|---|---|---|
| 双层前发重影 | `EmotePlayer` 内层 `_zFactor=0`（基类 `Player` 仍 1.0、`D3DEmotePlayer` 保持 1.0） | regular 零售运行时 `player+0x268` 恒 0；成对前发 `paintBox` 由 Δ23 收成 Δ0 |
| 相机 ofs 公式 | 新增 `CameraOffset.h`，`dy=(rootY+rootZ*zf)-(camY+camZ*zf)` | 原实现把 zf 乘在 Y 上，仅 zf=1 时偶然正确；retail `0x1002B62B-0x1002B660` |
| clone 溢出 | `createDetachedCopy()` 复制 `_zFactor`；补 clone 断言（含负控制） | 克隆 D3D player 曾静默变 0 |
| 脚本过渡 | 新增 `EmoteTween.h`，`setCoord/setScale/setRotate` 支持 `time/easing` | 60 帧线性 0→600 实测 10/100/300/500/590/600 |
| `initPhysics(metadata)` | 对象分支逐字段读 `bustControl/hairControl/partsControl` | 原实现 `(void)metadata` 直接忽略 |
| 变量漂移 | 驱动值不再写 `_variableValues`；`_evalResultValues.clear()` 时机；F3 帧键 `{frame,f,value}` | 裸场景 600 帧四变量由 −5.63/23.88/−19.96 收敛为 0 |
| blend/flags | 删除自造"首帧穿越淡出到 0"；blend 初值 1；`setTimelineBlendRatio(label,ratio,time,easing,stop)`（duration=帧）；`flags\|1\|(diff?2:0)` | 零售 `playTimeline` 只认 bit0(parallel)/bit1(diff)，无 bit4 |
| bulk-start | 删除 4 处（含 `playCompat`） | 零售 `play()` 不启动任何时间线；在播集合只有 diff 线 |
| 诊断开关 | `KRKR2_MOTION_SKIP_SRC`（已移出热路径）、`KRKR2_MOTION_TRACE_NODES` | 零成本/可关闭 |

### 未完成（**下一窗口从这里继续**）

1. **动画/姿态仍是主问题**：我们 vol1 语料到 cur=333 只观测到 `playTimeline(差分用_waiting_loop,3)`，
   **从未观测到 `loop2`**；而它才是 `head_slant/body_LR/body_slant` 的来源（t26 直读 PSB），
   插值后正好得到零售的 26.52/27.4。下一步：把 vol1 驱到 **cur≥350**，看 `playTimeline(loop2,3)`
   是否出现；若出现立即采 `t`/tick/角度；若不出现，查非脚本路径是否把 loop2 误置在播
   （导致脚本永远走"已在播只调 blendRatio"分支）。
2. **"vol0 卡死"已证伪**：`out/ghost-base` 那次运行异常计数 0、帧哈希 `3138479428462004246→308383097502790013`、
   截图有正文对白 ⇒ 场景在推进。`text` 的 `start.ks:18` 是 KAGEnvPlayer 位置字段不可靠（§17），
   **不要再用它判断进度**；判断只认帧哈希 + 画面变化。t33 的 `doExtractDelay` 异常降级为独立疑点。
3. **TJS 字节码兼容缺口**：零售 vol0 `startup.tjs` 是 TJS2100 字节码（version `0x13C`），
   我方 `tjsByteCodeLoader.cpp:181/:739` 抛 `TJSByteCodeBroken` ⇒ **零售副本无法用我方引擎跑**，
   也就无法做同 cur 数值对照。影响面大于动画，建议单独立项。
4. **数值对照基线**：vol0 参数表 11 项且顺序与 vol1 不同（`body_slant` 是索引 1、`head_slant` 是 8），
   **不要再用 p2/p6 索引**；vol0 零售 `cur≈147` 真值为 `body_slant=40/head_slant=40 → 2.0°`。
5. 未验证面：D3D 路径（`D3DEmotePlayer` 保持 1.0，未测）、`0x100103B0` 类归属、相机端到端
   （仓库无 type=5 数据）、`:869` Shape AABB 与粒子/子 player 的 zFactor 复制路径。

### 复现命令

```sh
cmake --build out/windows/tracy --target krkr2          # windows-tracy 构建
out\windows\debug\tests\unit-tests\plugins\motionplayer\motionplayer_blink_tests.exe    # 471/51
out\windows\debug\tests\unit-tests\plugins\motionplayer\motionplayer_snapshot_tests.exe # 4/4
python tools\game-smoke\core\run_steps.py nekopara-vol0 --engine out\windows\tracy\bin\krkr2\krkr2.exe \
    --game-root out\tracy-run\games\NEKOPARA-Vol.0 --output-dir out\zcheck\final
```

证据目录（均忽略）：`out/ghost-base`（重影 A/B）、`out/zcheck/*`（各轮视觉）、`out/oracle/*`（零售静态+运行时）、
`out/t15-node-diff.md`、`out/t18-variable-tick-audit.md`、`out/t26-timeline-binding-audit.md`、`out/t33/report.md`。

### 已知文档问题

本文件 254 行，仍超过 `.agents/notes/README.md` 的 150 行上限；下一窗口可把"已修并验证"表
之外的历史段落继续迁到 `.log.md`（原编号保留）。

