# tests/smoke

Role: 对自身黄金输出的回归——用真实引擎跑生成脚本、真实游戏副本与原生窗口，检查可观察行为。
Lifecycle: 长期；随引擎接口变化同步维护。
Platform: 桌面（Windows/Linux/macOS）+ Android 的独立构建；无头部分不需要显示服务。
Needs: Python 3.11+、按平台构建出的 `krkr2`；原生窗口/对话框探针要显示服务与真实输入；
真实游戏校验另需一个游戏安装目录（`run_game.py --source`）。

## 目录

| 目录 | 内容 |
|---|---|
| `core/` | 通用：无头客户端、私有副本、启动、截图、帧差分、报告、`run_game.py`、`run_steps.py` |
| `drivers/` | 平台输入与窗口捕获：`win32/`、`x11/`、`macos/`，以及 SDL 手柄/触摸契约驱动和外部对话框示例 |
| `repros/` | 按 bug 或能力的最小复现，只用生成脚本，不含商业素材 |
| `games/<id>/` | 游戏专属**数据**：`manifest.json`（归档哈希）、`steps.json`（输入与检查点）、README |

数据与代码分开：游戏只写数据，路径由 `--game-root` / `--games-dir` 显式给出
（`KRKR_GAMES_DIR` 仅作兜底），归档哈希不符时跳过而不是失败。
公共部分（观测格式、比较器、steps 执行器）只在 `core/` 保留一份。

## 常用入口

```sh
python tools/trace/headless_probe.py --engine <krkr2> --output-dir out/headless
python tests/smoke/core/run_game.py tslm --source /path/to/tslm      # 准备副本 + 跑 + PNG
python tests/smoke/repros/imageops_repro.py <krkr2> out/imageops-01
```

`run_game.py` 是真实游戏调试的入口：自动把 XP3 与 `patch.tjs` 建进独立副本
（素材硬链接、脚本与配置真复制）、用 `games/<id>/steps.json` 驱动无头宿主、
把 BMP 帧转成 PNG 并打印剧情位置与帧哈希。
`run_steps.py` 只接受 `prepare` 出来的副本（缺 `smoke-manifest.json` 就 `refused`），
因为引擎会把 `savedata/` 写进游戏目录；确实要跑原目录时设 `KRKR2_ALLOW_ORIGINAL_GAME=1`。

测试方法、能力边界与失败判据见 [游戏与交互测试](../../docs/guides/game-testing.md)。

## 外部对话框示例

[dialog_client.py](drivers/dialog_client.py) 演示如何启动带窗口的引擎并通过
[`--dialog=stdio` 协议](../../docs/subsystems/dialog-host.md)显示模板对话框。
需要桌面显示服务、Python 3.11+、`tkinter` 和 Tk 8.6。

```sh
python tests/smoke/drivers/dialog_client.py --engine out/windows/debug/bin/krkr2/krkr2.exe
```

默认将[截图对话框夹具](../unit/data/dialog_host/startup.tjs)复制到 `out/` 下的临时目录，
退出后删除副本。检查预览左红右蓝，清空文件名后保存按钮应禁用，输入中文或日文后应恢复可用。
点击保存应返回 `57`，夹具只记录文件名，不写图片。再次启动后点击取消或按 Esc 应返回 `2`。
终端打印引擎回传的对话框标识和结果。传入 `--game <副本目录>` 可改跑自制场景或已隔离的游戏副本，
该参数直接使用指定目录，游戏会写入存档和日志。

示例在工作线程读写管道，在 Tk 主线程处理界面。支持多个非模态窗口、单行和多行编辑、按钮、
RGBA 预览、多选与扩展选择、可编辑组合框、标签页、进度条和基础 ListView。
[Tk 自绘](drivers/dialog_drawing.py)按快照顺序合成图片、线条和矩形。
[可变高度列表](drivers/dialog_rows.py)按每行测量高度计算滚动范围和点击位置，
用于自绘 ListBox、组合框和报表 ListView。示例测试见[高级控件](repros/README.md#高级控件)。Core 消息框、输入框及颜色选择也使用相同模板协议。
该示例不验证平台原生对话框、系统输入法或全屏切换。
