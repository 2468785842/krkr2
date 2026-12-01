# KrKr2 模拟器

<p align="center">
  <a href="https://github.com/2468785842/krkr2/actions/workflows/ci.yml"><img src="https://github.com/2468785842/krkr2/actions/workflows/ci.yml/badge.svg?branch=main" alt="CI 状态"></a>
  <a href="https://github.com/2468785842/krkr2/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/2468785842/krkr2/ci.yml?branch=main&label=format-check&logo=githubactions" alt="格式检查"></a>
  <a href="https://github.com/2468785842/krkr2/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/2468785842/krkr2/ci.yml?branch=main&label=linux&logo=githubactions" alt="Linux 构建"></a>
  <a href="https://github.com/2468785842/krkr2/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/2468785842/krkr2/ci.yml?branch=main&label=windows&logo=githubactions" alt="Windows 构建"></a>
  <a href="https://github.com/2468785842/krkr2/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/2468785842/krkr2/ci.yml?branch=main&label=macos&logo=githubactions" alt="macOS 构建"></a>
  <a href="https://github.com/2468785842/krkr2/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/2468785842/krkr2/ci.yml?branch=main&label=android&logo=githubactions" alt="Android 构建"></a>
</p>

KrKr2 是 C++17 的吉里吉里运行环境，用于运行使用吉里吉里引擎（T Visual Presenter）制作的游戏。
当前 Windows x64、Linux x64 和 macOS arm64 使用 SDL3 与软件呈现；Android 使用 SDL3 和原生
Material 3 启动器；iOS 暂停构建。

**语言 / Language**: 中文 | [English](README.md)

开发与 AI 协作入口：[开发约定](AGENTS.md) · [文档索引](docs/README.md) · [当前架构](docs/architecture.md) ·
[构建与验证](docs/guides/building.md) · [桌面运行时](docs/subsystems/native-runtime.md)。

---

## 目录

- [支持平台](#支持平台)
- [依赖构建工具](#依赖构建工具)
- [编译环境配置](#编译环境配置)
  - [环境变量](#环境变量)
  - [编译步骤](#编译步骤)
- [可执行文件位置](#可执行文件位置)
- [文本脚本回归测试](#文本脚本回归测试)
- [代码格式化](#代码格式化)
- [游戏验证范围](#游戏验证范围)
- [插件资源](#插件资源)
- [许可证](#许可证)

---

## 支持平台

- **Android**：`arm64-v8a`、`x86_64`
- **Windows**：x86_64
- **Linux**：x86_64
- **macOS**：arm64

---

## 依赖构建工具

- **桌面通用**：
  - CMake 3.28+
  - Ninja
  - Python 3
  - Bison 3.8+
  - [vcpkg](https://learn.microsoft.com/en-us/vcpkg/get_started/get-started)
  - C++17 编译器
- **Windows**：
  - Visual Studio 2022，MSVC x64 开发环境
  - [winflexbison](https://github.com/lexxmark/winflexbison)（`win_bison` 加入 `PATH`）
- **Linux**：
  - GCC 或 Clang、pkg-config，以及[构建指南](docs/guides/building.md)列出的原生窗口/对话框开发包
- **macOS**：
  - Xcode / Command Line Tools
- **Android**：
  - JDK 17、Android SDK、Android NDK、Gradle
  - 具体版本与 SDK/NDK 配置见 [Android SDL3 宿主](docs/subsystems/android-sdl3.md)

---

## 编译环境配置

### 环境变量

- **Windows**：
  - `VCPKG_ROOT=D:/vcpkg`
  - 将 `winflexbison` 目录加入 `PATH`。
- **Linux / macOS**：
  - `VCPKG_ROOT=/path/to/vcpkg`
- **Android**：
  - `VCPKG_ROOT=/path/to/vcpkg`
  - `ANDROID_HOME=/path/to/android/sdk`
  - `ANDROID_NDK=/path/to/android/ndk`

> **注意**：Windows 下 CMake 路径使用 `/` 或 `\\`，不要使用单个 `\`。

### 编译步骤

**Windows（Debug，含测试）：**

```powershell
cmake --preset "Windows Debug Config" -DENABLE_TESTS=ON
cmake --build --preset "Windows Debug Build"
ctest --test-dir out/windows/debug -N
ctest --test-dir out/windows/debug --output-on-failure --no-tests=error
```

便捷脚本 `./scripts/build-windows.bat` 等价于默认 Debug 配置和构建。

**Linux：**

```bash
cmake --preset "Linux Debug Config" -DENABLE_TESTS=ON
cmake --build --preset "Linux Debug Build"
ctest --test-dir out/linux/debug --output-on-failure --no-tests=error
```

Release 使用 `Linux Release Config` / `Linux Release Build`。系统依赖、FFmpeg 和 headless
测试命令见[构建与验证](docs/guides/building.md)。便捷脚本 `./scripts/build-linux.sh`
等价于默认 Debug 配置和构建。

**macOS：**

```bash
cmake --preset "MacOS Debug Config" -DENABLE_TESTS=ON
cmake --build --preset "MacOS Debug Build"
ctest --test-dir out/macos/debug --output-on-failure --no-tests=error
```

Release 使用 `MacOS Release Config` / `MacOS Release Build`。运行方式和 .app 布局见
[macOS 桌面宿主](docs/subsystems/macos-sdl3.md)。

**Android：**

```bash
./platforms/android/gradlew -p ./platforms/android assembleDebug
```

---

## 可执行文件位置

- **Windows**：`out/windows/debug/bin/krkr2/krkr2.exe`
- **Linux**：`out/linux/debug/bin/krkr2/krkr2`
- **macOS**：`out/macos/debug/bin/krkr2/krkr2.app`
- **Android**：`platforms/android/app/build/outputs/apk/debug/app-debug.apk`

Release 构建对应 `out/<平台>/release/` 下的同一路径。

启动游戏：

```bash
krkr2 --game /path/to/game
```

`--help`、`--list-settings` 查看命令行选项和设置；退出码与校验见
[桌面命令行](docs/subsystems/desktop-cli.md)。

---

## 文本脚本回归测试

`KRKR2_ENABLE_SCRIPT_SMOKE` 默认为 `OFF`，可在已有桌面构建中单独开启，无需开启全部
`ENABLE_TESTS`。测试运行真实引擎和自动生成的脚本，检查 mode 0/1 文本读取、BOM 与读取边界、
语法错误诊断，以及渲染器构造失败后的继续执行和退出行为。测试素材由脚本生成，不包含商业游戏文件。

```bash
cmake --preset "Linux Release Config" -DENABLE_TESTS=OFF -DBUILD_TOOLS=OFF \
  -DKRKR2_ENABLE_SCRIPT_SMOKE=ON
cmake --build --preset "Linux Release Build" --target krkr2
LIBGL_ALWAYS_SOFTWARE=1 ALSOFT_DRIVERS=null xvfb-run -a \
  ctest --test-dir out/linux/release -R '^(textstream|parser-error|renderer-error)-runtime$' \
  --output-on-failure --no-tests=error
```

进程日志和 JSON 报告保存在构建目录的 `script-smoke/`。这些回归不代表全部游戏、音视频或存读档兼容性。

---

## 代码格式化

- `clang-format@20`
- **Linux**：
  ```bash
  clang-format -i --verbose $(find ./cpp ./platforms ./tests ./tools -regex ".+\.\(cpp\|cc\|h\|hpp\|inc\)")
  ```
- **macOS**：
  ```bash
  clang-format -i --verbose $(find ./cpp ./platforms ./tests ./tools -name "*.cpp" -o -name "*.cc" -o -name "*.h" -o -name "*.hpp" -o -name "*.inc")
  ```
- **Windows**：
  ```powershell
  Get-ChildItem -Path ./cpp, ./platforms, ./tests, ./tools -Recurse -File |
  Where-Object { $_.Name -match '\.(cpp|cc|h|hpp|inc)$' } |
  ForEach-Object { clang-format -i --verbose $_.FullName }
  ```

只格式化本次改动涉及的文件，不要对全仓执行格式化。

---

## 游戏验证范围

见[本地样本与验证边界](docs/reference/game-compatibility.md)。编译通过和单元测试通过不等于游戏兼容；
平台专项检查见 [Windows](docs/subsystems/windows-sdl3.md)、[macOS](docs/subsystems/macos-sdl3.md)、
[Linux](docs/subsystems/native-runtime.md) 和 [Android](docs/subsystems/android-sdl3.md)宿主文档。

---

## 插件资源

您可以在 [wamsoft 的 GitHub 仓库](https://github.com/orgs/wamsoft/repositories?type=all) 中找到相关的插件和工具库。

---

## 许可证

此项目遵循 MIT 许可证。详细信息请参阅 [LICENSE](LICENSE) 文件。
