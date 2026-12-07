# tools/game-smoke

Role: 对自身黄金输出的回归——用真实引擎跑生成脚本、真实游戏副本与原生窗口，检查可观察行为。
Lifecycle: 长期；随引擎接口变化同步维护。
Platform: 桌面（Windows/Linux/macOS）+ Android 的独立构建；无头部分不需要显示服务。
Needs: Python 3.11+、按平台构建出的 `krkr2`；原生窗口/对话框探针要显示服务与真实输入；
真实游戏校验另需一个游戏安装目录（`run_game.py --source`）。

## 目录

| 目录 | 内容 |
|---|---|
| `core/` | 通用：无头客户端、私有副本、启动、截图、帧差分、报告、`run_game.py`、`run_steps.py` |
| `drivers/` | 平台输入与窗口捕获：`win32/`、`x11/`、`macos/`，以及 SDL 手柄/触摸契约驱动 |
| `repros/` | 按 bug 或能力的最小复现，只用生成脚本，不含商业素材 |
| `games/<id>/` | 游戏专属**数据**：`manifest.json`（归档哈希）、`steps.json`（输入与检查点）、README |

数据与代码分开：游戏只写数据，路径由 `--game-root` / `--games-dir` 显式给出
（`KRKR_GAMES_DIR` 仅作兜底），归档哈希不符时跳过而不是失败。
公共部分（观测格式、比较器、steps 执行器）只在 `core/` 保留一份。

## 常用入口

```sh
python tools/trace/headless_probe.py --engine <krkr2> --output-dir out/headless
python tools/game-smoke/core/run_game.py tslm --source /path/to/tslm      # 准备副本 + 跑 + PNG
python tools/game-smoke/repros/imageops_repro.py <krkr2> out/imageops-01 --renderer software
```

`run_game.py` 是真实游戏调试的入口：自动把 XP3 与 `patch.tjs` 建进独立副本
（素材硬链接、脚本与配置真复制）、用 `games/<id>/steps.json` 驱动无头宿主、
把 BMP 帧转成 PNG 并打印剧情位置与帧哈希。
`run_steps.py` 只接受 `prepare` 出来的副本（缺 `smoke-manifest.json` 就 `refused`），
因为引擎会把 `savedata/` 写进游戏目录；确实要跑原目录时设 `KRKR2_ALLOW_ORIGINAL_GAME=1`。

测试方法、能力边界与失败判据见 [游戏与交互测试](../../docs/guides/game-testing.md)。
