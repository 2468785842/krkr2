# games

Role: 游戏专属**数据**目录；每个子目录用 `<id>/`，只含 `manifest.json`、`steps.json` 与一份 ≤20 行说明。
Lifecycle: 长期；游戏换版本时改哈希，不新增日期小节。
Platform: 与运行它的平台无关；是否验证过写在各游戏说明里。
Needs: 游戏本体不入库；运行器用 `--game-root`（副本路径）或 `--games-dir`（含 `<game_dir>` 的父目录）显式指定，
`KRKR_GAMES_DIR` 只作兜底。

约束：

- 只写数据：输入序列（相对窗口的坐标）、检查点（区域哈希）、归档哈希；不放截图、对白、游戏文件。
- `manifest.json` 的 `archives[].sha256` 不符 → 执行器打印 `skipped` 并退出 0，换版本不是失败。
- 检查点哈希为 `null` 时只记录、不断言；首次本机跑通后回填。

执行：`python tools/game-smoke/core/run_game.py <id> --source <安装目录>`（准备副本 → 跑 → PNG），
或在副本上 `run_steps.py <id> --engine <krkr2> --game-root <副本路径>`。
