# tools/game-smoke

Role: 对自身黄金输出的回归——用真实引擎跑生成脚本、真实游戏副本与原生窗口，检查可观察行为。
Lifecycle: 长期；随引擎接口变化同步维护。
Platform: 桌面（Windows/Linux/macOS）+ Android 的独立构建；无头部分不需要显示服务。
Needs: Python 3.11+、按平台构建出的 `krkr2`；原生窗口/对话框探针要显示服务与真实输入；
真实游戏校验另需 `KRKR_GAMES_DIR`。

## 目录

| 目录 | 内容 |
|---|---|
| `core/` | 通用：无头客户端、私有副本、启动、截图、帧差分、报告、`run_steps.py` |
| `drivers/` | 平台输入与窗口捕获：`win32/`、`x11/`、`macos/`，以及 SDL 手柄/触摸契约驱动 |
| `repros/` | 按 bug 或能力的最小复现，只用生成脚本，不含商业素材 |
| `games/<id>/` | 游戏专属**数据**：`manifest.json`（归档哈希）、`steps.json`（输入与检查点）、README |

数据与代码分开：游戏只写数据，路径由 `KRKR_GAMES_DIR` 提供，哈希不符时跳过而不是失败。
公共部分（观测格式、比较器、steps 执行器）只在 `core/` 保留一份。

## 常用入口

```sh
python tools/game-smoke/core/headless_probe.py --engine <krkr2> --output-dir out/headless
python tools/game-smoke/core/run_steps.py tslm --engine <krkr2>
python tools/game-smoke/repros/imageops_repro.py <krkr2> out/imageops-01 --renderer software
```

测试方法、能力边界与失败判据见 [游戏与交互测试](../../docs/guides/game-testing.md)。
