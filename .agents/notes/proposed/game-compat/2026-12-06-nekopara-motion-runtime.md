# NEKOPARA Vol.0：立绘缩放、锯齿、贴片位置与每帧成本

Status: proposed（缩放已修并验证；位置偏移与动画未实现仍待做）

## 环境

- 引擎 `out\windows\debug\bin\krkr2\krkr2.exe`，SHA256 `4614592C77CAF77E8C5D8E822F8978E33964BAA89D5C3177103A6A316B720B19`，
  Debug、`KRKR2_TEST_SCOPE=full`、Ninja + MSVC 14.44，seed 0，1280×720 软件帧。
- 游戏 `games-local/NEKOPARA-Vol.0`，`data.xp3` SHA256 `382fd335…`（与 manifest 一致）。
- 参照 `D:\Users\LiDon\CLionProjects\krkrsdl3-main`（Debug 构建 + 自带官方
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
