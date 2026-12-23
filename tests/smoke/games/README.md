# games

Role: 游戏专属**数据**目录；每个子目录用 `<id>/`，只含 `manifest.json`、`steps.json` 与一份 ≤20 行说明。
Lifecycle: 长期；游戏换版本时改哈希，不新增日期小节。
Platform: 与运行它的平台无关；是否验证过写在各游戏说明里。
Needs: 游戏本体不入库；运行器用 `--game-root`（副本路径）或 `--games-dir`（含 `<game_dir>` 的父目录）显式指定，
`KRKR_GAMES_DIR` 只作兜底。

约束：

- 只写数据：输入序列（相对窗口的坐标）、检查点（区域哈希）、归档哈希；不放截图、对白、游戏文件。
- `manifest.json` 的 `archives[].sha256` 不符 → 执行器打印 `skipped` 并退出 0，换版本不是失败；
  确认是逻辑一致的重打包变体时用 `--unstrict-archives`，实际哈希记进 `steps-report.json`。
- 检查点哈希为 `null` 时只记录、不断言；首次本机跑通后回填。

执行：`python tests/smoke/core/run_game.py <id> --source <安装目录或解包目录>`
（准备副本 → 跑 → PNG），或在副本上
`run_steps.py <id> --engine <krkr2> --game-root <副本路径>`。

## steps.json 格式

骨架与每个动作的参数写在 [`template.json`](template.json)：顶层只有 `id`、`seed`、`engine_args`、
`steps`（`_doc` 是给人读的说明，不参与执行）。动作集合和缺省值以
[`run_steps.py`](../core/run_steps.py) 的实现为准，未列出的字段会被忽略。

写 steps.json 时按这些规则（AI 与人都照此办理）：

1. **先写数据再改写**：以 `template.json` 为骨架，只保留用到的动作；不改运行器去迁就某个游戏。
2. **不新造动作**：需要新动作时先改 `run_steps.py` 并补 `tests/python/smoke` 单测，再回到数据。
3. **能断言就断言**：位置用 `expect_position`（KAG 的 `text` 端点）；游戏不暴露标准位置时用 `eval`
   记录 `world_object.player.*` 一类表达式，并在该游戏的 README 里写明判据。
4. **画面靠区域哈希**：`checkpoint` 首次 `hash: null` 只记录，跑通后回填；换构建、换渲染后端先置回 `null`
   重采，不要把旧哈希当成兼容性结论。字节哈希只在**同一合成路径**内有效：GPU 合成的舍入与
   软件定点混合不同（实测差 1~2 个灰阶），跨后端要比像素（`pixel_diff.py --threshold 1`，
   `max_delta<=1` 且超阈 0）。需要同时记录两种路径时，在同一检查点上再放一个字段（约定
   `hash_gpu`），跑 GPU 路径时用 `--hash-set hash_gpu` 选择；该字段为 `null` 表示只记录不断言，
   GPU 侧的画面回归按像素判据做。
5. **对拍与基准哈希必须用无存档副本**：`savedata/` 里的存档会让游戏读档、改变初始画面，
   哈希与帧时间随之失真且不报错（实测同一 `dialog` 检查点：含档 `3e47340c…` 失败、无档
   `8608802e…` 通过——`8608802e…` 采自 macOS 字体栈，Windows 当前值是 `dbc8d74d…`（2026-12-23 重采），
   同一检查点的取值按平台与字体面分列在该游戏的 README 里）。`run_steps.py` 默认拒绝含
   存档的副本；`--allow-savedata` 放行并在报告标注，`--purge-savedata` 只清私有副本。
   私有副本跑一次就会重新写 `savedata/`，采基准前要清。复跑前先清或换新副本。
6. **引擎侧参数进 `engine_args`**：需要固定读取编码或渲染后端时逐项写进去（例如
   `-readencoding=Shift_JIS`），不要靠命令行手工补。
7. **可复现**：固定 `seed`，输入序列不依赖人工判断；改完至少跑一次
   `run_game.py <id> --source <目录>`，通过后再更新该游戏的 README 与哈希。
