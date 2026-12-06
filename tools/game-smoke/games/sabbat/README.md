# sabbat（サノバウィッチ）

只放数据，不放游戏文件、截图或对白：`manifest.json` 是 4 个关键文件哈希（解包树没有 XP3）
与分辨率；`steps.json` 是标题 → START → 推进到 `*chapter11` 立绘场景的输入序列与区域检查点。

```sh
python tools/game-smoke/core/run_game.py sabbat --source games-local/sabbat
python tools/game-smoke/core/run_steps.py sabbat --engine <krkr2> \
    --game-root out/game-smoke/sabbat/games/sabbat
```

判据与限制：

- `kag.conductor.curStorage/curLine` 恒为 `start.ks:43`，不能用；位置看报告里 `eval` 记录的
  `world_object.player.curStorage/curLabel/cur`。
- `steps.json` 的 `engine_args` 固定了 `-readencoding=Shift_JIS`：自动识别会误判本作的文本素材，
  立绘图层存在（`visible`/`hasImage=true`）却不绘制。判立绘只看截图，不能只看图层树。
- 标题的 `continue` 是禁用态（`opacity=128`），只能点 `start`；`[trans]` 期间吞点击，故有 settle。
- 只覆盖「启动 → 标题 → 第一章 1-1 立绘」：存读档、标签页、音频、E-mote、002–008 号剧本未覆盖。
- 检查点哈希在 Windows Debug + 干净副本采集；换构建或渲染后端先置回 `null` 重采。
