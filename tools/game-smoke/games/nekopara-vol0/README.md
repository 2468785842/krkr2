# nekopara-vol0（ネコぱら Vol.0）

只放数据，不放游戏文件、截图或对白：

- `manifest.json`：识别版本用的归档哈希（`data.xp3`、`patch.xp3`）、预期引擎/分辨率，
  以及 `copy_dirs: ["plugin"]`。
- `steps.json`：启动后进入正篇首场景的输入序列与一个区域哈希检查点。

`plugin/` 必须随副本复制：KAG 的 `CanLoadPlugin("emoteplayer.dll")` 按文件是否存在判定，
缺该目录时 `motion.tjs` 不加载，`.psb` 会被当成普通图片读取并失败，立绘层为空。
`run_game.py` 依据 manifest 的 `copy_dirs` 复制它。

运行（Python 3.11+；`prepare` 需要 `hashlib.file_digest`）。**必须先准备独立副本**：
引擎会把 `savedata/` 写进游戏目录，不能对着原始安装跑。

```sh
# 一条命令：准备副本 → 无头跑到首场景 → PNG + 剧情位置 + 帧哈希
python tools/game-smoke/core/run_game.py nekopara-vol0 --source /path/to/NEKOPARA-Vol.0

# 已有副本、只想重跑步骤
python tools/game-smoke/core/run_steps.py nekopara-vol0 --engine <krkr2> \
    --game-root out/game-smoke/nekopara-vol0/games/NEKOPARA-Vol.0
```

产物在 `out/game-smoke/nekopara-vol0/`：`shot-*.png`、`steps-report.json`。

## 为什么需要 `eval` 步骤

本作的剧本是编译过的 `scn/*.ks.scn`，由 `KAGEnvPlayer` 读取；`system/Initialize.tjs` 用
`inXP3archivePacked` 判定是否打包，而 `main/Config.tjs` 才把它转成
`global.envPlayerConvertEnabled`。`world.tjs` 的 `restoreSystemVariables()` 在这之前执行，
所以 `world_object.playerExecMode` 落地为 0，`scn/start.ks` 会退回
`[next storage=00_01.ks]` 开发路径并报 `Cannot open storage 00_01.ks`。

因此 `steps.json` 里用两个 `eval` 补齐：

1. `world_object.playerExecMode=1`；
2. `kag.process("start.ks","*start")` —— 与标题页 GAME START 走同一个 `[scenestart]` 入口。

副作用是这台机器上不需要点击标题页（标题按钮由 `uipsd` 面板绘制，无头下没有可命中的图层）。

## 限制

- **必须用归档目录启动**（`--game` 指向含 `data.xp3` 的目录）。把 `data.xp3` 解包成目录运行
  会让 `inXP3archivePacked=0`，正篇起不来。
- 标题页、语言选择页、存读档、音频都没被这组步骤覆盖；只证明「进入正篇首场景并渲染立绘」。
- `checkpoint.hash`（`opening-room`）2026-12-06 在 **Windows Debug + 软件渲染**、干净副本上重采
  （原值采自 macOS Debug，两侧字节不同：区域是纯背景，属平台/构建差异），两次独立运行一致；
  换平台、换构建或换渲染后端时先置回 `null` 重采。
- 带 `plugin/` 的副本在首场景就会显示ショコラ・バニラ立绘（423 层、232 个渲染项）；
  当前立绘尺寸/位置/动画的调查记录见
  [2026-12-06 note](../../../../.agents/notes/proposed/game-compat/2026-12-06-nekopara-motion-runtime.md)。
- 完整的立绘需要在 `emote.xp3` 存在时才有；本 manifest 未登记它的哈希。
