# nekopara-vol1（ネコぱら Vol.1 ソレイユ開店しました！）

只放数据，不放游戏文件、截图或对白：

- `manifest.json`：版本与运行前提（`archives` 为空，因为输入是**解包目录**，没有归档可校验）。
- `steps.json`：标题检查点 + 进入正篇后推进到ショコラ・バニラ登场的输入序列与区域哈希。

## 运行

游戏根用 `--source` 指到**解包目录**（顶层没有 `*.xp3`）。副本由 `run_game.py` 建整树链接并排除
`savedata/`：

```sh
python tools/game-smoke/core/run_game.py nekopara-vol1 --source <GAME_ROOT>
```

已有副本、只重跑步骤：

```sh
python tools/game-smoke/core/run_steps.py nekopara-vol1 --engine <krkr2> \
    --game-root out/game-smoke/nekopara-vol1/games/NEKOPARA-Vol.1
```

产物在 `out/game-smoke/nekopara-vol1/`：`shot-*.png`、`steps-report.json`。

## 解包目录能跑（与 vol0 相反）

vol0 必须从归档启动，因为它的 `main/Config.tjs` 用 `inXP3archivePacked` 决定
`envPlayerConvertEnabled`。本作 `main/Config.tjs:70` 无条件写成 `= true`，实测解包目录下
`inXP3archivePacked=0` 但 `world_object.playerExecMode` 仍是 `1`，`scn/*.ks.scn` 走
`KAGEnvPlayer` 正常解析，从标题一路推到 01_01.ks。

## 必须补 E-mote 的 PSB 解密种子

`emote/` 下的立绘 `.psb` 与 `plugin/emoteplayer.dll` 配套加密。不设种子时引擎日志出现：

```
failed to load psb stream: PSB array count width exceeds 32 bits
motion load file: … .psb failed
```

表现是**立绘层照样建立、`visible=true`、但画面里没有人**。补一行就恢复正常：

```tjs
Motion.ResourceManager.setEmotePSBDecryptSeed(742877301);
```

`steps.json` 用 `eval` 在 `kag.process("start.ks","*start")` 之前设置它。

### 两条等效途径（都实测过）

**途径 A（数据条目用）：`steps.json` 的 `eval`。** 不依赖源目录里有任何额外文件，所以别人拿一个干净的松目录也能跑。

**途径 B（真实玩家形态）：把 `patch.tjs` 放进源目录。** 安装目录**根部**没有 `patch.tjs`，但官方把它放在
`补丁/解密补丁/patch.tjs`（供非原版引擎使用），内容就是这个种子 + UI 语言名置空。
本仓库会从 app 路径加载 `patch.tjs`（`cpp/core/script/ScriptMgnIntf.cpp:876`），
而原版 exe 不加载它（`external/krkrz` 零命中）——所以这是本仓库的扩展点。

实测（把该补丁放进松目录后）：引擎启动日志出现 `setEmotePSBDecryptSeed: 742877301`，
固定场景**帧哈希仍为 `15174033055113005081`，与不放假 patch 时逐位相同**，19/19 通过。
⇒ `patch.tjs` 里的 UI 语言覆盖**不影响渲染**，可以放心使用。

两者同时存在也无害（同值重复设置）。

### 运行期判据：何时才真的画出人物

日志出现 **`load psb file: e-mote3.0*.psb`** 才是 motionplayer 真正接手绘制立绘的时刻。
注意与 `load psb file: 01_01.ks.scn` 区分——后者是**剧本**被读入，与人物无关。
该行出现前，立绘层可能已 `visible=true` 但画面无人。

## 检查点

| 名字 | 内容 |
|---|---|
| `title-band` | 标题画面中部（角色群像）区域哈希；240 帧后已静止 |
| `char-scene-background` | 人物场景左侧书架区域哈希；人物是动画，只有背景可稳定断言 |
| `characters-area` | 人物区域，`hash: null` 只记录——立绘会眨眼/呼吸，逐帧不同 |

`characters-area` 故意留 `hash: null`：`emoteplayer` 的动画相位逐帧变化，60 帧内实测三个不同哈希，
填死值会让下一次运行必失败。判断「人物在不在」要看图层树与下面的 `eval` 返回值。

## 推进到人物登场的最短稳定序列

`step 240`（等标题稳定）→ `eval` 设种子 → `eval kag.process("start.ks","*start")` →
`step 360` → `click(640,620) ×150`（每次跟 20 帧）→ `step 120` 收尾。

- 点击起点是消息框位置，`player.cur` 从 10 走到 362（`01_01.ks:625`）。
- 实测第 142 次点击人物层首次出现（`裏-背景/ショコラ`，转场中）；第 148 次点击后
  `表-背景/ショコラ` 的 `hasImage` 变为 true。留 150 次点击是给转场留余量。
- 中途不能改用 `player.skipToLine()` 跳行：跳行会跳过 `envupdate`，人物环境对象根本不会创建
  （实测跳到 325 行后 `envobjects` 里只有 `bgm`）。

## 判定「人物真的出现」

不要看 `env.layerList`（regenerate 模式下它是空的）也不是 `env.objects`（只装 bgm/se）。有效判据：

1. 窗口图层树里 `表-背景/ショコラ`、`表-背景/バニラ` 存在且 `visible=true`；
2. 这两个层的**子层**里有可见且 `hasImage=true` 的项（217 / 179 个子层，其中 36 个可见且有图）；
3. A/B：把两个 `targetLayer.visible` 置 false 后同区域哈希改变，置回后哈希复原。

## 限制

- 只覆盖「标题 → 01_01.ks 人物登场」这一段；标题按钮、存读档、语音、章节跳转都没覆盖。
- 区域哈希采自 Windows Debug + 迁移期软件渲染、干净副本（历史值）；换平台、换构建或换渲染实现要
  置回 `null` 重采。软件后端已删除，当前 GPU-only 未在 Windows 复跑。
- `plugin/` 里另有 `AlphaMovie.dll`、`wuvorbis.dll` 等本仓库未内建的插件，加载失败只记日志
  （实测 `layerExImage.dll`、`drawdeviceD3D.dll`、`krkrsteam.dll` 等均 `Failed`），不影响本序列。
- 曾有偶发引擎崩溃（`click` 步 `engine closed the channel`，退出码 `0xFFFFFFFF`，无 dump），
  同一序列之后连续 6 次通过且哈希逐字节一致；重跑一次即可，不要据此判定数据条目有问题。
