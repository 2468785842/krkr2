# core

Role: 通用观测与执行：无头客户端、私有副本准备、启动、截图、帧差分、报告与 `steps.json` 执行器。
Lifecycle: 长期；协议或 `krkr2_headless` 变化时同步维护。
Platform: 全平台（无头模式不需要显示服务与音频设备）。
Needs: Python 3.11+；除 `--engine` 指定的 `krkr2` 外无第三方包。
游戏目录一律命令行给出（`--game-root` / `--source`），环境变量只作兜底。

| 文件 | 用途 |
|---|---|
| `krkr2_headless/` | 协议客户端：`step`/`state`/`text`/`hit`/`click`/`key`/`screenshot`/`eval`/`locator`/录制回放；默认加 `--headless`，`windowed=True` 驱动真实窗口 |
| `krkr2_mcp.py` | stdio MCP 服务，把 MCP 调用翻译成引擎协议 |
| `run_game.py` | 一条命令入口：准备副本 → 跑 steps → BMP 转 PNG → 剧情位置与帧哈希；`--diff` 逐步对拍另一引擎 |
| `run_steps.py` | 按 `games/<id>/steps.json` 驱动引擎，记录帧哈希、区域哈希与剧情位置 |
| `private_copy.py` | 独立副本判定（`smoke-manifest.json`），六个入口共用 |
| `bmp_image.py` | BMP→PNG（纯标准库，3.9 可用） |
| `game_smoke.py` / `headless_game_smoke.py` | 真实游戏隔离副本的有头 / 无头冒烟 |
| `headless_probe.py` 等验收探针、`headless_diff.py` / `diff_exec_trace.py` 对拍 | 都在 [tools/trace](../../../tools/trace/README.md)，不在本目录 |
| `cli_smoke.py` | CLI 契约（错误码、帮助、设置列表） |
| `frame_pixels.py` | 读 BMP/PNG 像素，供检查点与图像探针复用 |
| `AfterStartup.tjs` / `delay_worker_threads.c` | 有头钩子 / 首次音频缓冲的测试用延迟库 |

路径约定：脚本用 `__file__` 定位同目录资源；跨目录导入靠文件头的 `Path bootstrap`，
新增脚本照抄那段即可。
