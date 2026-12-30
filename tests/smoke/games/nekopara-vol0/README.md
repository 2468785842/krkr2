# nekopara-vol0（ネコぱら Vol.0）

只放数据，不放游戏文件、截图或对白：

- `manifest.json`：识别版本用的归档哈希（`data.xp3`、`patch.xp3`）、预期引擎/分辨率。
- `steps.json`：启动后进入正篇首场景，再点击推进到七人立绘同框段落（`00_02.ks:348`）并截图。

**不需要复制 `plugin/`**：内建插件（`emoteplayer.dll`、`psbfile.dll` 等）以虚拟条目注册进
存储层，`CanLoadPlugin()` 的 `Storages.isExistentStorage("plugin/<id>")` 检查由引擎自身满足。
磁盘上的 `plugin/` 只有跑参照实现（原版 exe）时才需要。

运行（Python 3.11+；`prepare` 需要 `hashlib.file_digest`）。**必须先准备独立副本**：
引擎会把 `savedata/` 写进游戏目录，不能对着原始安装跑。

```sh
# 一条命令：准备副本 → 无头跑到首场景 → PNG + 剧情位置 + 帧哈希
python tests/smoke/core/run_game.py nekopara-vol0 --source /path/to/NEKOPARA-Vol.0

# 已有副本、只想重跑步骤
python tests/smoke/core/run_steps.py nekopara-vol0 --engine <krkr2> \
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
- 标题页、语言选择页、存读档、音频都没被这组步骤覆盖；只证明「进入正篇首场景、推进到七人同框并渲染立绘」。步骤 10–14 通过 `click(x=640,y=600,times=132,frames=8)` 推进剧情，再等 180 帧稳定，`eval` 记录 `kag.getCurrentInfo()` 为 `00_02.ks:348`，截图名为 `seven-characters`。
- `checkpoint.hash`（`opening-room`）2026-12-23 在 **Windows Debug + GPU 唯一后端**（Vulkan，
  GTX 1650，`cb7aee2a` 上方 P0 工作树）重采为 `6958fd36…`；两次独立干净副本运行的检查点与
  `opening` BMP 均逐字节一致（`max_delta=0`）。上一版 `c3856cfc…` 采自 2026-12-06 迁移期软件
  渲染，已作废；与迁移 SDL_GPU 计算前的 2026-12-22 帧 `1e069bec…` 相比有 72/921600 像素差、
  `max_delta=85`（集中在立绘边缘，见 `.agents/reports/2026-12-23-windows-gpu-p0.json`）。
  2026-12-23 重建后的 Windows Release + GPU 唯一后端无头复跑（`run_steps.py --hash-set hash`）
  同样得到 `6958fd36…`（10/10 通过），与 Debug 一致；此前一次 Release 构建得到的 `1f712a53…`
  在重建后未复现，不再作为有效值登记。换平台、换构建或换渲染实现时先重采。
- macOS 值单独登记在 `hash_mac`（2026-12-30，macOS arm64 Release，`0357cfaf…`，分级视觉采样默认
  12 Hz、小规则集 CPU 物理路径），用 `--hash-set hash_mac` 选。该值会随默认降频/物理精度策略和
  构建变化而改变；需要逐帧精确对照时设置 `KRKR2_MOTION_VISUAL_HZ=0` 并重采。
  Windows 侧用默认的 `hash`（2026-12-23 已按 GPU-only 重采；macOS 侧该字段不再适用）。
- 带 `plugin/` 的副本在首场景就会显示ショコラ・バニラ立绘（423 层、232 个渲染项）；
  当前立绘尺寸/位置/动画的调查记录见
  [2026-12-06 note](../../../../.agents/notes/implemented/game-compat/2026-12-06-nekopara-motion-runtime.md)。
- 完整的立绘需要在 `emote.xp3` 存在时才有；本 manifest 未登记它的哈希。
