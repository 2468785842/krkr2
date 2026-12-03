# CI 平台入口统一与 macOS 工作流

Status: implemented

## 问题

桌面 CI 与 Android CI 的入口不一致，且 macOS 没有云端构建：

- `ci.yml` 只调用 `code-format-check.yml` 和 `native-desktop.yml`，而 `native-desktop.yml`
  只有 `native`（Linux）和 `windows` 两个 job，靠 `inputs.platform != 'windows'` /
  `!= 'linux'` 互斥；平台选择没有 `macos` 取值，也没有手动分发入口。
- `android-runtime.yml` 自带 `pull_request`/`push` 触发器，`push.branches` 仍是已合并的
  `codex/remove-cocos-desktop-only`，路径清单也与 `ci.yml` 各写一份。
- `build-linux.yml`、`build-windows.yml` 是同一份平台分发壳，缺 macOS 对应文件。
- macOS 宿主已在 [macOS SDL3 正式运行时恢复](../simplification/2026-11-27-macos-sdl3-runtime.md)
  本机验收，但改动只能靠人工发现破坏。

## 决定

- 触发只由 `ci.yml` 一处拥有：先 `format-check`，再调用 `native-desktop.yml`（`platform: all`）
  和 `android-runtime.yml`。`android-runtime.yml` 删除自己的 `push`/`pull_request`，
  改为 `workflow_call` + `workflow_dispatch`，不再重复运行。
- `native-desktop.yml` 的平台输入改为显式集合 `all|linux|windows|macos`，
  `workflow_dispatch` 提供同集合的 `choice`，三个 job 各自匹配一个平台。
- 新增 `build-macos.yml`，与 `build-linux.yml`/`build-windows.yml` 结构相同。
- vcpkg 基线提为工作流级 `env.VCPKG_BASELINE`，三个 job 与源码缓存 key 共用一份，
  不再在 Linux/Windows job 中各写一遍（缓存 key 前缀因此改变一次，只影响源码压缩包缓存）。
- macOS job 用 `macos-15`（arm64）+ `arm64-osx` triplet + `MacOS Release Config`，
  跑 CTest、`check_native_runtime.py`、`audit_dependencies.py`、`cli_smoke.py`，
  再用 `package_native_runtime.py` 打包上传。不跑窗口探针：`sdl_*_repro.py` 走 Xlib/XTest，
  且 Cocoa 不提供 SDL 软件呈现驱动（软件 renderer 只能在 X11 下用）。

## 本机验证（2026-11-30，macOS arm64，dirty 工作区）

- `actionlint` 1.7.12（临时下载到 `out/`，未装全局，检查后已清理）：全部 7 个工作流通过。
- PyYAML 结构检查：每个 `uses: ./.github/workflows/*.yml` 目标存在且声明 `workflow_call`，
  传入输入均已声明；平台矩阵推导 `all→{native,windows,macos}`、`linux→{native}`、
  `windows→{windows}`、`macos→{macos}`，两种触发器的 `default` 都是 `all`。
- `bash -n` 检查所有 `run` 块（表达式替换为占位符）：0 失败。
- 用本机已有 `out/macos/release`（arm64-osx，348 编译单元、107 个 SDK ports）实跑 job 命令：
  `check_native_runtime.py` 输出 `Cocos-free macOS runtime verified`；
  `audit_dependencies.py` 输出 `107 ports, 567573178 SDK file bytes, 348 compilation units`；
  `package_native_runtime.py` 生成 `krkr2-macos-arm64.zip`（30785820 字节，
  SHA256 `4b242c70e533aa1208417abf06ab0df6fe9280ad4dc2cc8c74d730a5f1b023d0`）；
  `cli_smoke.py ... --host=sdl3` 15 项退出 0。

## 未验证

- 远端 GitHub Actions 未运行：本文只说明静态检查与本机命令证据，不代表云端三平台或 Android 已通过。
- macOS job 首次执行未发生：本机 `out/macos/release` 关闭了测试，`ctest` 119 项只在
  2026-11-27 的 Debug 构建上验证过；`macos-15` 运行器能否创建 SDL/Cocoa 窗口也未验证。
- 成本未测量：`platform: all` 让每个 PR 都构建 macOS（约 10 倍分钟数），首次 vcpkg 全量编译耗时未知。

## 剩余问题

- `headless-tests.yml` 仍自带 `push`/`pull_request` 触发器，未并入 `ci.yml`；
  其 `archives` job 的 `Select Bison (macOS)` 步骤在只有 ubuntu/windows 的矩阵下是死代码。
- `tools/game-smoke/repros/fixtures/interaction/README.md` 仍描述已删除的 Windows `pointer_contracts` 输入。
- vcpkg 基线在 `native-desktop.yml` 与 `vcpkg-configuration.json` 各存一份
  （`android-runtime.yml` 读后者），改基线要同步两处。
