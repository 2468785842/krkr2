# 删除桌面 `--host` 选择器

Status: implemented

## 问题

桌面构建只剩 SDL3 一个宿主，但 CLI 仍暴露 `--host NAME`（只接受 `sdl3`），
设置层和启动层还保留 `DesktopHost` 枚举、默认值字段以及按宿主类型分派的回调参数。
这些代码暗示存在可选宿主，且帮助文本、测试、smoke 脚本和 CI 仍传入 `--host=sdl3`。

## 实现

- `LaunchSettings.h` 删除 `DesktopHost`、`DefaultDesktopHost` 和 `LaunchSettings::host`。
- `LaunchParser` 删除 `--host NAME` 参数、`Parse` 的 `defaultHost` 参数及解析分支；
  `--host=...` 现在由 argparse 按未知参数拒绝，`--help` 不再列出 `--host`。
- `DesktopLaunch` 把 `PrepareHost`（参数为 `settings::DesktopHost`）收敛为无参数的
  `PrepareServices` 回调；仍在参数解析成功之后、归档校验之前调用，保留
  `--help`/`--list-settings` 不安装宿主服务的时序。Linux/macOS/Windows 入口直接创建
  SDL3 本地服务；Android 仍不需要该回调。
- `launch_parser_test.cpp` 删除宿主选择接受用例，改为断言 `--host` 各写法被拒绝且帮助文本不含
  `--host`。`tests/smoke/core/cli_smoke.py` 删除测试脚本自己的 `--host` 选项与传参；
  `audio_startup_repro.py` 和 `.github/workflows/tests.yml` 的调用去掉 `--host=sdl3`。
- 当前文档 `desktop-cli.md`、`native-runtime.md`、`window-interface.md`、`windows-sdl3.md`
  改为单 SDL3 宿主口径；历史 note 中的旧验收命令保留为历史记录。

## 验证证据

- 工作树 dirty（本任务及前序 FPS/编码/日志改动）macOS arm64 Debug：构建 `krkr2`、
  `launch_tests`、`settings_tests` 成功（只有既有 `getForm` override 警告）。
- CTest 定向复跑 34/34 通过，包含启动解析、设置、CLI smoke、文本编码与 SDL_GPU present 用例。
- 真实二进制：`krkr2 --help` 不含 `--host`；`krkr2 --host=sdl3 --game /tmp` 退出 2，
  stderr 为 `krkr2: Unknown argument: --host=sdl3`；对自制夹具执行
  `--headless --frames 1` 退出 0，验证 `PrepareServices` 回调路径正常。
- 修改的两个 Python smoke 脚本经 `ast.parse` 语法检查通过。

## 未验证与边界

- 本机只编译了 macOS 入口；Linux/Windows 入口与 Android 未在本机重建，改动仅移除回调参数并
  保持原服务创建时机，需由对应平台构建复核。CI workflow 为 YAML 文本改动，未在本机执行 GitHub Actions。
- 旧 `DesktopHost` 的历史说明仍存在于 `.agents/notes` 的历史验收记录和 archived/proposed 文档中，
  不代表当前 CLI 能力。
