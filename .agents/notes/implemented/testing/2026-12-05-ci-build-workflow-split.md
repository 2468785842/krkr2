# CI 构建工作流按平台拆分与共享 setup action

Status: implemented

## 问题

`.github/workflows/build.yml` 把四个平台的构建 job 堆在一个文件里，靠 `if: inputs.platform == ...`
互斥；`tests.yml` 里又抄了一份几乎相同的 vcpkg/Mono/NuGet 准备脚本。审计时的重复计数：
vcpkg 克隆与覆盖 triplet 各 6 份、NuGet 二进制缓存步骤 7 份、Mono 安装 3 份、
kernel.org 镜像预取 2 份、macOS 降级 CMake 2 份，另有 `lukka/get-cmake@latest` 7 处。
新增平台或改 vcpkg 基线需要同时改两个文件的多个 job，平台 job 之间也无法看出归属。

## 决定

- 新增 `build-linux.yml`、`build-windows.yml`、`build-macos.yml`、`build-android.yml` 四个顶层文件，
  每个文件只有 `workflow_call` 与单一 job，不再有 `platform` 输入与互斥 `if`；删除 `build.yml`。
  初版曾放进 `.github/workflows/build/` 子目录，被 GitHub 拒绝（见下文「实跑失败与修正」），
  现已改为顶层 `build-<平台>.yml`。
- 四个入口 `linux.yml`／`windows.yml`／`macos.yml`／`android.yml` 仍留在 `workflows/` 根目录，
  只保留触发器、`concurrency` 与 job 编排，`build` job 改为 `uses: ./.github/workflows/build-<平台>.yml`。
  入口路径不变，README 徽章与外部链接无需改动。
- 新增两个本地 composite action：
  - `.github/actions/setup-toolchain/action.yml`：按 `runner.os` 安装系统依赖与 Bison，
    Windows 打开 MSVC x64 环境（`VCPKG_ROOT` 的再导出已并入该动作之后执行的 vcpkg 动作），
    macOS 安装 Homebrew Bison 并降级镜像自带 CMake，`cmake_version` 留空时跳过 `lukka/get-cmake`。
    `desktop_probes` 追加 Xvfb/X11 自动化包，`apt_packages` 供 Android 覆盖默认清单，
    `install_mono` 取代原来的 `env.NUGET_CACHE_ENABLED` 判断。
  - `.github/actions/setup-vcpkg/action.yml`：按固定基线克隆并 bootstrap vcpkg、导出 `VCPKG_ROOT`、
    生成 release 覆盖 triplet、恢复已验证源码下载缓存、按密钥配置 NuGet 二进制缓存、
    可选预取带 sha512 校验的 gperf/gettext。
- vcpkg 基线只在 `setup-vcpkg` 的 `baseline` 默认值里保存一份；仍须与
  `vcpkg-configuration.json` 的 `default-registry.baseline` 一致。
- `tests.yml` 三个平台的准备段改为调用上述动作，job 结构、`platform`／`native_interaction`
  输入和证据步骤保持不变。

## 验证

本机（macOS arm64，dirty 工作区，`out/audit/` 下的临时脚本与快照）：

- `actionlint` 1.7.7（下载到 `out/audit/`，未装全局）检查根目录 5 个入口／复用文件与
  `build-<平台>.yml` 4 个文件，零告警。它对本地 composite action 的输入校验有效：故意把
  `desktop_probes`、`triplet` 改成不存在的输入名后，两处都以 `input ... is not defined in action`
  报错退出 1，确认检查覆盖了动作输入拼写。
- `python3 out/audit/verify_ci.py` 通过：每个 `uses: ./...` 目标存在且声明 `workflow_call`、
  调用方传入的 `with` 均在目标声明内、composite 的每个 run 步骤都有 `shell`、
  构建复用文件恰为四平台单 job、无残留 `build.yml` 引用、所有 bash run 块 `bash -n` 通过。
- 命令保全检查：把改动前的 `build.yml`（HEAD）与 `tests.yml`（改前快照）拆成命令行，
  逐行要求在改动后的工作流与动作里仍能找到；仅 20 类参数化改写被列入白名单
  （克隆路径、基线表达式、triplet 文件名、apt 包清单与 Windows 路径规范化）。
- 缓存 key 未变：`native-sources-${{ runner.os }}-<baseline>-<hashFiles('vcpkg/ports/**')>`，
  源码下载缓存不会失效一次。
- 工作流规模：根目录 5 个入口／复用文件加 4 个 `build-<平台>.yml` 单 job 文件，`tests.yml` 从 35 步降到 21 步。

## 未验证

- 未在 GitHub Actions 上实跑，也没有 runner 级证据（本机只有静态检查与命令保全比对）：
  composite action 的展开时机、Windows `pwsh` 分支的 `VCPKG_ROOT` 再导出顺序、
  Android 复用 `runner.temp` 作为 vcpkg 根、`install_mono` 触发的 apt/Mono 分支都未在 runner 上确认。
- `install_mono: ${{ secrets.NUGET_API_KEY != '' }}` 只在配置了密钥的仓库生效；
  fork 上该分支与原来一样被跳过。

## 剩余问题

- `tests.yml` 与 `build-<平台>.yml` 仍各做一次完整 Release 构建（脚本冒烟开关不同），
  每个 PR 每平台约两倍构建时长；合并成单 job 会改变证据划分，未在本轮动。
- `headless-tests.yml` 仍用运行器预装的 `$VCPKG_INSTALLATION_ROOT` 与自己的 `.act/vcpkg-cache`
  （5 个 job 各一个 key），没有接入固定基线与 NuGet 缓存，与桌面流水线是两套解析口径。
- 四个入口的 `paths` 仍是同一份清单且都含 `.github/workflows/**`，改任一工作流会触发四条流水线；
  `headless-tests.yml` 的 `pull_request` 没有 `paths` 过滤、也没有 `concurrency`。
- `lukka/get-cmake@latest` 与其余第三方 action 仍只钉主版本 tag，未按 SHA 固定。

## 实跑失败与修正（b8854fe 首个 CI run）

本地静态检查通过了子目录方案，但 GitHub 在 run 创建阶段直接拒绝，四个入口工作流
（`linux.yml`／`windows.yml`／`macos.yml`／`android.yml`）全部 0 job 失败，报
`Invalid workflow file: .github/workflows/macos.yml#L58` /
`invalid value workflow reference: workflows must be defined at the top level of the .github/workflows/ directory`。
可复用工作流必须位于 `.github/workflows/` 顶层，子目录只在 `uses:` 里解析失败，actionlint 不查这条。

修正：四个复用文件改名为顶层 `build-<平台>.yml`，入口 `uses:` 同步更新；
同时删除只为绕过根 `.gitignore` 的 `/**/build/` 规则而存在的 `.github/workflows/.gitignore`（内容 `!build`）。

同一次 run 的 `headless-tests.yml` 另有真失败：`tests/python/game-smoke/test_resources.py` 三个
retirement 用例仍按旧签名调用 `assets.sync(..., retired)`，而本轮已把 `sync()` 收成四参数：
`TypeError: sync() takes 4 positional arguments but 5 were given`。retirement 功能整体下线，
三个用例随之删除，`test_resources.py` 保留 mode switch 与路径校验四个用例。
