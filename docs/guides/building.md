# 构建、验证与测量

本页补充依赖约束、独立测试范围与排错；最短可执行命令、环境变量和格式化要求见
[CONTRIBUTING.md](../../CONTRIBUTING.md)。实际预设见 `CMakePresets.json`，CI 命令见 `.github/workflows/`。
本页命令用于仓库根目录，不依赖个人绝对路径。

## 桌面构建

当前支持 Windows/Linux/macOS/Android，正式应用统一使用 SDL3 宿主；渲染后端只有 SDL_GPU（`hardware`），
CPU 只做命令提交、资源供给与按需读像素。所有平台的窗口呈现统一走 SDL_GPU swapchain（失败硬退出，无
SDL_Renderer 回退；平台选择开关已删除）；Windows/Linux/Android 的当前树运行验证仍见
[纹理呈现](../subsystems/render-presentation.md)。着色器构建需要宿主 glslang；非 macOS 只生成 SPIR-V
并跳过 `spirv-cross`，只有 macOS 需要宿主 `spirv-cross` 生成 MSL。工具缺失或着色器编译失败会直接中止构建。

工具链清单见 [CONTRIBUTING.md 的前置条件](../../CONTRIBUTING.md#prerequisites)，环境变量见
[同一文档的环境变量表](../../CONTRIBUTING.md#environment-variables)。
vcpkg 基线与 overlay 已记录在配置文件中，不为修复局部问题随意升级全仓依赖。

桌面配置/构建/ctest 命令表见 [CONTRIBUTING.md](../../CONTRIBUTING.md#build-and-test)，本页不重复。
`cmake --list-presets` 列出全部预设；Release 预设将 Debug 替换为 Release。
Linux Release 构建的系统依赖、FFmpeg 安装和实际运行验收见
[桌面运行时](../subsystems/native-runtime.md)。
根开关为 `KRKR2_BUILD_APP`、`ENABLE_TESTS`、`BUILD_TOOLS`，默认均开启。CMake 在 `project()` 前按开关选择 vcpkg 的 foundation/engine/tests/tools/imageops 等 features；关闭测试不会再因根直接依赖而安装 Catch2。默认 full 测试仍依赖完整引擎；strings 范围可独立构建。
选择目标可用 `cmake --build --preset "windows-debug" --target xp3`；仅选择目标不会缩小根配置范围。

桌面应用和 `full` 测试默认开启 `KRKR2_ENABLE_TGUI_DIALOG`，为
[Core 提示框和 WIN32Dialog 模板](../subsystems/dialog-host.md)选择 `tgui-dialog` feature。
运行时默认复用 SDL_GPU 设备，`--dialog=native` 可切换到平台适配器。
用 `-DKRKR2_ENABLE_TGUI_DIALOG=OFF` 可在配置时关闭。Android、仅构建工具或关闭应用后
单独构建轻量测试范围时，CMake 自动跳过此依赖。
[TGUI overlay](../../vcpkg/ports/tgui/portfile.cmake) 固定 1.13.0，使用项目的 SDL3 和
vcpkg 基线的 SDL3_ttf 3.2.2，只编译 SDL_GPU 后端。检查 SDK 的 `include/TGUI/Config.hpp`
时，`TGUI_HAS_BACKEND_SDL_GPU` 应为 1，SDL_Renderer、OpenGL 和 SFML 后端均为 0。
发布时[打包脚本](../../scripts/package_native_runtime.py)从 SDK 收集各包的 `copyright`，
其中 TGUI 的许可文件包含内嵌字体与随附头文件的声明。

检出 `external/Ciallang` 子模块后，桌面构建会把 Ciallang 与 TJS2 一起编入同一二进制
（`KRKR2_ENABLE_CIALLLANG`，桌面默认 ON、Android 默认 OFF），运行时用
`--script-backend=ciallang` 切换，不需要为换后端重新配置或重建。子模块未检出时 CMake 给出警告并
只构建 TJS2；全新克隆用 `git submodule update --init external/Ciallang`。
两者共用的 fmt、oniguruma、frozen、utf8proc 已在 foundation feature 中。

`KRKR2_ENABLE_PCH` 默认 ON，为能包含 `tjsCommHead.h` 的 C++ core/plugin 目标启用共享预编译头；混合 C/C++ 和 Objective-C++ 目标暂不启用。若某平台编译器对 PCH 有兼容问题，可用 `-DKRKR2_ENABLE_PCH=OFF` 回退。

`KRKR2_TEST_SCOPE=config` 可单独构建可写目录与宿主服务的 5 项测试，只选择 Catch2 依赖。
完整命令见[宿主可写目录、语言与字体](../subsystems/host-resources.md#独立验证)。

Windows 应用使用 `windows-debug` 或 `windows-release`；
原生交互、真实游戏验收和打包见[Windows 桌面宿主](../subsystems/windows-sdl3.md)。
仅保留这一套应用预设，不再提供带 SDL3 名称的平行预设。

标准预设显式设置 `VCPKG_MANIFEST_INSTALL=ON`，覆盖旧构建目录里缓存的 `OFF`。
因此直接重新运行 `cmake --preset "windows-debug"` 即会按当前 manifest 补齐新增依赖。
显式传入 `-DVCPKG_MANIFEST_INSTALL=OFF` 仍可用于已准备好 SDK 的特殊验证，
此时新增的 nlohmann-json 等不会自动安装，缺包不能靠设置查找路径代替安装。

构建不再同步或清理程序旁的 `Resources/`；旧输出目录里可能残留已删除的 `assets/` 副本，
运行时不读取它们，发布打包也只用平台图标与 `licenses/`。发布包名称统一为
`krkr2-<平台>-<架构>`。

若全新环境报 `find_package(FFMPEG)` 找不到包，先检查是否设置了 `VCPKG_ROOT` 或显式指定
`CMAKE_TOOLCHAIN_FILE`，并保持 `VCPKG_MANIFEST_INSTALL=ON`（默认）。未接入 vcpkg 时，
CMake 只查找依赖，不会根据本仓库清单自动安装。仅安装 `ffmpeg` 命令行程序也不能提供所需开发包。
本项目使用 `vcpkg/ports/ffmpeg` 中的 FFmpeg 3.3.9 与配套补丁/查找模块，应按清单构建，
不要直接替换为系统最新版的头文件和库。Linux 还需要 Yasm、Bison、Autoconf/Automake、
Libtool 和窗口系统开发文件；系统依赖清单写在 `.github/actions/setup-toolchain/action.yml`，
由 `.github/workflows/build-android.yml` 与 `.github/workflows/tests.yml` 共用。

macOS 的 `.app` 资源布局、Metal 呈现和 AppKit 接线见 [macOS 桌面宿主](../subsystems/macos-sdl3.md)。

### MotionPlayer 的 GPU 计算与网格

[MotionPlayer 的着色器](../../cpp/plugins/motionplayer/shaders/) 统一由插件维护。
`cpp/core/host/CMakeLists.txt` 把引擎与插件源码目录分别传给 `gen_shaders.py` 的
`--source` 和 `--motion-source`，两份清单都参与增量构建。引擎的通用网格与遮罩仍复用生成的字节码。
动画补间、物理积分和曲面网格变形使用引擎共享 `SDL_GPUDevice` 上的 Compute Shader
（`gpu_motion_tween.comp`、`gpu_motion_physics.comp`、`gpu_motion_mesh.comp`），随
`sdlgpu_shaders` 目标一起构建，不需要 OpenCL SDK、额外 CMake 开关或 SDL3 源码补丁。
非 macOS 平台内嵌 SPIR-V，macOS 同时生成 MSL。

在 MSVC x64 开发环境中运行以下 PowerShell 命令。两个 REQUIRE 变量只用于验收。

```powershell
cmake --preset windows-debug -DENABLE_TESTS=ON
cmake --build --preset windows-debug --target sdlgpu_tests motionplayer_blink_tests
$env:KRKR2_REQUIRE_GPU_MESH = "1"
$env:KRKR2_REQUIRE_MOTION_GPU = "1"
ctest --test-dir out/windows/debug -R "motion surface GPU|mesh geometry cache|motion compute|queued motion" --output-on-failure --no-tests=error
```

运行时 `KRKR2_GPU_MESH=0` 可关闭网格计算路径作对照，退回 CPU 生成顶点后上传。
计算使用 GPU float 运算，现有单测与 CPU double 路径按容差/像素比较；真实游戏像素一致性和
macOS Metal 等平台尚未验证。[模块架构](../../cpp/plugins/motionplayer/docs/MOTIONPLAYER_ARCHITECTURE.md#sdl_gpu-compute-计算动画物理与网格)
列出了仍需同步读取的结果和网格回退边界。

## 产品版本与构建信息

产品版本唯一来源是仓库根 `vcpkg.json` 的 `version-string`。CMake、C++ Core、Android Gradle、Rust Launcher 与发布工作流都从该来源读取。Rust Cargo 包保留自身包版本，对外展示统一取自这里。

- **版本生成**：`python tools/generate_version.py --output-dir DIR` 读取 `vcpkg.json`，在 `DIR` 下生成 `version.json`、`Version.cmake`、`Version.hpp`、`krkr2/Version.hpp`。它们都是构建期生成物，不提交 Git；内容未变时不重写，避免无意义重配置与增量构建失效。
- **版本校验与渠道**：版本串为 `major.minor.patch` 加可选 `-<prerelease>`，`minor` 与 `patch` 限制在 0–99，数字标识不允许前导零。`version.json` 固定提供：`version`（完整产品版本串）、`version_code`（由版本推导并限制在 `2026123124..2100000000` 的整数，供 Android `versionCode` 与更新比较；同一基线正式版大于预发布版，预发布序号递增）、`channel`（由后缀推导：无后缀为 `stable`，`preview.N` 为 `preview`，`rc.N` 为 `rc`，`N` 为 1–1999，未知后缀校验失败）、`tag`（发布标签，严格等于 `v<version>`，如 `v2.0.0-preview.1`，CI 校验 tag 与版本一致）。`Version.cmake` 供 CMake 读取，`Version.hpp` 供 C++ Core 使用，Android Gradle 与 Rust Launcher 读取 `version.json`。
- **编译信息**：编译环境不进入 Python 版本生成。CMake 在构建目录配置生成 `generated/krkr2/BuildInfo.hpp`（由 `cmake/BuildInfo.hpp.in` 渲染）并由 `cmake/generate_build_info.py` 生成 `BuildInfoGit.hpp`；自定义目标 `krkr2_build_info_refresh` 在每次构建时刷新 Git commit 与 dirty 标记，内容未变时不重写文件。构建配置与 LTO 通过目标范围的编译宏传入，其余字段来自 CMake 配置期采集：宿主/目标 OS 与架构、ABI、编译器与版本、CMake 版本与生成器、C++ 标准与标准库、Android NDK/API、MSVC 工具集与 Windows SDK、Apple SDK/部署目标、CI build ID/run attempt，以及 Sanitizer/SIMD 等编译特性。未采集构建时间。
- **隐私与生成物**：生成头文件只包含白名单字段，不得嵌入机器名、用户名、源码路径、完整编译参数或环境变量；生成物全部留在构建目录，不入库。

### 版本文件生成

产品版本唯一来源是根 `vcpkg.json` 的 `version-string`。生成工具为 `tools/generate_version.py`：

```sh
python tools/generate_version.py --output-dir <DIR>
```

`--output-dir` 指定生成目录；`--manifest` 可覆盖默认的根 `vcpkg.json`。工具在目标目录生成 `version.json`（字段为 `version`、`version_code`、`channel`、`tag`）、`Version.cmake`、`Version.hpp` 与 `krkr2/Version.hpp`；内容未变化时不会重写文件，生成物不提交 Git。

CMake 配置阶段生成 `BuildInfo.hpp`，每次构建刷新 `BuildInfoGit.hpp`。版本与构建信息只携带产品版本和经过白名单筛选的构建配置，不嵌入机器名、用户名、源码绝对路径、完整编译参数或环境变量。

### 版本与构建信息查询

运行时可显式查询版本和构建信息：

```sh
<krkr2-executable> --version
<krkr2-executable> --build-info
```

`--version` 输出版本信息，`--build-info` 输出构建信息。两者在启动早期解析，输出后立即以成功状态退出，不进入窗口创建、游戏加载或正常运行时初始化流程；输出同样遵守上述隐私约束。


## 仅构建 XP3 解包工具

在 MSVC x64 开发环境执行（Linux 去掉 WINDOWS 并选择对应 triplet）：

```sh
cmake -S . -B out/windows/xp3 -G Ninja -DWINDOWS=ON -DVCPKG_TARGET_TRIPLET=x64-windows-static-md -DCMAKE_BUILD_TYPE=Debug -DKRKR2_BUILD_APP=OFF -DENABLE_TESTS=OFF -DBUILD_TOOLS=ON
cmake --build out/windows/xp3 --target xp3
python tools/xp3/smoke_test.py tools/bin/win/dbg/xp3.exe
```

使用新的构建目录可核实独立依赖安装；不要复用全量引擎的安装目录来证明最小闭包。此模式只添加日志、TJS2、消息、IO、XP3 和共享归档基础层，不配置 OpenCV/FFmpeg，也不需要 libarchive/unrar。Boost.Locale、fmt、spdlog、Oniguruma、zlib 和 argparse 等依赖仍存在。直接使用 vcpkg 命令时默认安装 foundation；完整引擎还需选择 `--x-feature=engine` 等能力。若同时指定 `--x-no-default-features`，则必须显式加入所需的 foundation。CMake 会自动按构建开关选择。
工具仅解包本地 XP3；工具专用 `TVPCreateStream` 通过文件后端重开只读归档句柄，不支持引擎存储介质、嵌套归档或写入，错误会抛出异常。共享引擎存储实现未改变。smoke 脚本生成原始及 zlib 索引/数据段，验证解包内容并检查无效签名行为；不等于全游戏兼容测试。

首批本机测试与当时的配置问题见 [XP3 验证记录](../../.agents/notes/implemented/testing/2026-11-01-xp3-build-validation.md)。

Android 的 Gradle、SDK 与 ABI 命令见 [Android SDL3 宿主](../subsystems/android-sdl3.md#构建-apk)。

## 独立字符串测试与可选能力

Windows 还提供 `windows-xp3`、`windows-strings`、`windows-lean-debug` 三组预设，以及选开的 `windows-tracy`（见[性能剖析](#性能剖析tracy-可选构建)）。Lean 构建应用但关闭工具、测试和 PSD；依赖 PSD 的游戏应使用默认完整预设或重新开启 PSD。新预设名称和 JSON 已由 `cmake --list-presets` 核对，Lean 的全新依赖安装尚未实测。

```sh
cmake -S . -B out/windows/strings -G Ninja -DWINDOWS=ON -DVCPKG_TARGET_TRIPLET=x64-windows-static-md -DCMAKE_BUILD_TYPE=Debug -DKRKR2_BUILD_APP=OFF -DBUILD_TOOLS=OFF -DENABLE_TESTS=ON -DKRKR2_TEST_SCOPE=strings
cmake --build out/windows/strings --target tjs_string_tests
ctest --test-dir out/windows/strings --output-on-failure --no-tests=error
```

此范围仅配置日志、TJS2 和 Catch2 测试，不配置存储、图像、音视频及插件。测试宿主提供键名回退的 locale 回调，不代表游戏本地化系统。默认 `KRKR2_TEST_SCOPE=full` 保留原测试范围。
`KRKR2_ENABLE_PSD=OFF` 可排除 PSD 插件及 Boost.Spirit/Phoenix/Iostreams（Boost.Locale 仍存在）。
`KRKR2_ENABLE_CRASH_UPLOAD` 默认 OFF，保留本地崩溃文件；开启时同时选择 crash-upload manifest feature 并编译上报代码。其开关不控制 Android 的本地 Breakpad 捕获。
管理 UI 使用现有 C++ 工厂。插件实现只编译在自己的静态库中，krkr2plugin 接口通过 WHOLE_ARCHIVE 保留静态注册对象，不能用普通静态链接替代而丢失注册。

## 独立归档测试

```sh
cmake -S . -B out/archive-tests -G Ninja -DCMAKE_BUILD_TYPE=Debug -DKRKR2_BUILD_APP=OFF -DBUILD_TOOLS=OFF -DENABLE_TESTS=ON -DKRKR2_TEST_SCOPE=archives
cmake --build out/archive-tests --target archive_tests
ctest --test-dir out/archive-tests -N
ctest --test-dir out/archive-tests --output-on-failure --no-tests=error
```

该模式配置日志、TJS2、消息、IO、共享归档、ZIP/TAR 和 Catch2，不添加 XP3、完整存储、插件或图像/媒体目标。
vcpkg 选择 foundation/tests/archives features；基础依赖仍含 Boost.Locale、fmt、spdlog 和 Oniguruma，archives 提供 zlib。
启用 `BUILD_TOOLS=ON` 并构建 `archive_tests xp3` 时，再添加 XP3 所有权回归及解包 smoke。
独立归档测试也登记在默认 full 测试中；它们提供测试宿主回调，不能证明完整引擎事件或 UI 已隔离。

测试语料由 `tests/unit/core/archive/make_fixtures.py` 在构建期生成，覆盖存储/deflate、UTF-8 名称、
小文件的 ZIP64 本地头、TAR、随机访问、归档持有、拒绝/异常输入释放和退出后归还句柄。
这不是大于 4 GiB、全部 ZIP 压缩方法、CP932、加密或真实游戏验收。
非法名称会报告错误并抛异常，修复了原转换长度查询只截断前缀的问题；没有替换 TJS 编码转换器。

根 CMake 尊重显式 `CMAKE_TOOLCHAIN_FILE`；未指定工具链且设置 `VCPKG_ROOT` 时才自动选 vcpkg。
也可用 `CMAKE_PREFIX_PATH` 提供已安装的真实依赖，Linux 验证使用此方式，未修改全局工具链。
三平台无窗口 CI 见 `.github/workflows/headless-tests.yml`，保留 CTest、编译清单和 vcpkg status 附件。

## 独立图像测试

使用新目录及 `-DKRKR2_BUILD_APP=OFF -DBUILD_TOOLS=OFF -DENABLE_TESTS=ON -DKRKR2_TEST_SCOPE=imageops`，构建 `image_ops_tests` 后运行 CTest。该范围仅需 Catch2 和系统线程库，不查找或链接 OpenCV，也不配置 TJS、日志、存储或 cocos。完整命令、像素对照和可选微基准见 [ImageOps](../subsystems/imageops.md)。

## 按改动选择验证

Desktop 启动层另有 `KRKR2_TEST_SCOPE=launch`，只构建 C++17 参数/路径解析与 Catch2，
无需 Bison、TJS 或图形/媒体依赖。完整命令、真实进程错误检查和游戏回归见
[Desktop CLI](../subsystems/desktop-cli.md#自动验证)。

| 改动 | 最低相关验证 |
|---|---|
| 文档 | 本地链接/路径、代码块中的预设与开关、`git diff --check` |
| 基础库/工具 | 受影响目标构建，相关 Catch2 |
| TJS/插件 | 相关测试、最小脚本及宿主回调；记录异常与对象释放行为 |
| 图像算法 | 合成像素用例、旧实现对照、裁剪/非紧密 pitch/alpha/边界；约定精确或容差比较 |
| 平台/渲染 | 目标平台窗口、DPI、输入、IME、缩放、全屏、暂停恢复及关闭；截图和事件序列对照 |
| 音视频 | 播放/暂停/seek/结束、音画同步、异常文件、线程及资源释放 |

新增测试要在对应子目录 CMakeLists 中用 `krkr2_add_catch2_tests` 登记，目录与 scope 的对应关系见 [tests/README.md](../../tests/README.md)。先 `ctest -N` 确认注册，再运行；`core/imageops` 已登记 `image_ops_test.cpp` 的像素对照用例。CI 部分构建关闭测试，构建徽章不代表全量测试通过。

`krkr2_add_catch2_tests` 经 `catch_discover_tests` 一例一进程，进程级状态与用例之间的顺序问题会被
掩盖。有进程级资源的目标因此另注册一条"单进程、随机顺序"的用例：目前 `sdlgpu_tests` 的
`sdlgpu_single_process` 就是这个口径（固定 `--rng-seed`，可复现），覆盖共享 `SDL_GPUDevice`、
快照池与静态缓存的生命周期。改渲染后端或设备生命周期后可手动换种子复跑：

```sh
ctest --test-dir out/macos/debug -R '^sdlgpu_single_process$' --output-on-failure --no-tests=error
out/macos/debug/tests/unit/core/visual/backend/sdlgpu/sdlgpu_tests --order rand --rng-seed 7
```

full 范围的 `ffmpeg` 目标测试真实 FFmpeg 初始化、codec/demuxer/filter 注册及重复调用，
不创建窗口或播放媒体。先构建目标，再检查和运行用例：

```sh
cmake --build out/windows/debug --target movie_ffmpeg_tests
ctest --test-dir out/windows/debug -N -R "^init ffmpeg$"
ctest --test-dir out/windows/debug -R "^init ffmpeg$" --output-on-failure --no-tests=error
```

这是 full 配置内的定向测试，并非独立的最小 FFmpeg 配置，也不能替代播放集成验证。
链接边界与本地结果见[初始化测试记录](../../.agents/notes/implemented/testing/2026-11-03-ffmpeg-test-link-closure.md)。
后端改动还需实际游戏或可分发的自制 TJS/KAG fixture。报告资源版本/哈希、输入步骤、平台和结果；不把仅能启动当作兼容完成。

## 独立平台契约与 SDL3 原型

输入状态、主线程消息、帧推进与模态节流可以用 `platform` 范围独立配置，只需 Catch2，不配置 TJS、Cocos、OpenCV 或 FFmpeg：

```powershell
cmake -S . -B out/platform-tests -G Ninja -DWINDOWS=ON -DCMAKE_BUILD_TYPE=Debug -DKRKR2_BUILD_APP=OFF -DBUILD_TOOLS=OFF -DENABLE_TESTS=ON -DKRKR2_TEST_SCOPE=platform -DVCPKG_TARGET_TRIPLET=x64-windows-static-md
cmake --build out/platform-tests --target input_state_tests frame_hook_tests texture_presentation_tests main_thread_message_tests
ctest --test-dir out/platform-tests -N
ctest --test-dir out/platform-tests --output-on-failure --no-tests=error
```

预期 10 个输入状态、3 个修饰键快照、3 个指针坐标、3 个取消分类、4 个触摸按钮、8 个提交文本、3 个帧钩子、5 个帧推进与模态节流、5 个主线程消息、4 个呈现行布局/引用寿命和 4 个渲染配置用例（共 52 项），三平台无窗口 CI 只运行这些用例，不再核对实际数量、编译源或依赖闭包；
不能替代窗口、IME 或设备交互验收。
Linux CI 的原生窗口/对话框 X11 验收脚本（切焦、XTest 虚拟键鼠、窗口外拖动、关闭否决）已移除；
这些场景不再由公共 CI 覆盖，也不能用 CTest 结果替代物理设备、IME 或窗口交互验收。

推送和 PR 共用 `ci.yml`，通过一次格式检查后并行运行三套桌面作业和 Android 双 ABI 构建。
桌面作业在 `tests.yml` 内只编译一次 Release，先用 `package_native_runtime.py` 审计并暂存干净的发布包，
再用同一构建执行全部测试。仅当该平台通过时上传发布包，测试证据在失败时也上传。
手动分发 `gh workflow run ci.yml --ref dev -f platform=macos` 可选单平台，默认全部。
只测不打包可用 `gh workflow run tests.yml --ref dev -f platform=linux`。
Linux job 用 Xvfb 运行 CTest 与 GPU 唯一后端下的 `imageops_repro` 探针（lavapipe；不再传 `--renderer`）；
Windows job 检查原生窗口交互；macOS job 只做构建、CTest 与 CLI 校验，
窗口与 AppKit 对话框验收仍需本机执行，范围见 [macOS 桌面宿主](../subsystems/macos-sdl3.md)。
`platform`、`config`、`imageops`、`launch`、`archives` 等隔离范围仍由 `headless-tests.yml` 单独触发，见下文各独立范围。
构建与测试 job 用 vcpkg 自带的 NuGet 二进制缓存（`VCPKG_BINARY_SOURCES` 指向
GitHub Packages 的 `nuget.pkg.github.com` 源）复用已编译依赖；仓库未配置
`NUGET_API_KEY` 时整段缓存配置被跳过，直接按源码构建。

PR 只读 NuGet。推送默认读写，桌面 triplet 的小包探测若明确返回计费限额，当前作业改为只读以保留部分命中并避免重复上传。
仓库变量 `VCPKG_NUGET_MODE` 可设为 `readwrite`、`read` 或 `off`。额度耗尽时可用 `off` 避免等待下载，恢复后再启用。
此开关只控制二进制源，已有源码下载缓存不变。

有独立 Redis 存储时，在仓库机密 `SCCACHE_REDIS` 中设置受信任的 Redis 连接地址，
再设置仓库变量 `CI_SCCACHE=true`。只有桌面推送作业会启用 sccache，编译对象不写入 Actions Cache。
未配置时直接编译。检查作业末尾的 sccache 统计，确认命中率。

`nuget-review.yml` 只输出关联仓库的版本统计。用有读包权限的 gh 账户执行
`python scripts/nuget_inventory.py "$(gh repo view --json nameWithOwner --jq .nameWithOwner)"`
可在本地列出复核候选。每包保留最近三个 vcpkg 版本和最近 30 天创建的版本，忽略未关联包和其他仓库。
创建时间不能证明最近没有使用，清理前还需核对 main、dev 和发布分支各 triplet 使用的 ABI。工具只读。

## 编译提速的基线

分开记录：依赖首次安装、配置、冷编译、缓存编译、无改动构建、修改公共头后重建和链接。
每次记录提交、操作系统/CPU、编译器、构建类型、并发数、vcpkg 基线、缓存是否命中、耗时及产物大小。
同机相同配置比较；不要把缓存命中与换库收益混为一谈，不为测冷构建清除用户全局缓存。

TJS 的 Bison、日期词表以及消息头统一在构建期生成；日期词表显式依赖脚本与 dp_word_table.txt，消息头依赖脚本、catalog.json 与 locales。配置不再重写这些输出。

## 性能剖析（Tracy 可选构建）

`KRKR2_ENABLE_TRACY=ON` 才把 Tracy 客户端链进运行时，默认构建与 CI 不受影响。插桩点用
`cpp/core/common/Krkr2Profile.h` 的 `KRKR2_ZONE` / `KRKR2_FRAME_END`，未开启时展开为空语句，
因此插桩长期留在树里。

macOS 用同名预设 `macos-tracy`（`out/macos/tracy`）。`profile` 的 tracy 依赖带
`cli-tools`，因此 `vcpkg_installed/<triplet>/tools/tracy/` 下就有 `tracy-capture`
与 `tracy-csvexport`，不需要额外装 GUI 或源码单目标：

```sh
T=out/macos/tracy/vcpkg_installed/arm64-osx/tools/tracy
$T/tracy-capture -f -o out/tracy/x.tracy -s 60 &
python tests/smoke/core/run_steps.py <id> --engine out/macos/tracy/bin/krkr2/krkr2.app/Contents/MacOS/krkr2 \
    --game-root out/game-smoke/<id>/games/<dir>
pkill -f tracy-capture
$T/tracy-csvexport out/tracy/x.tracy > out/tracy/x.csv
```

```sh
# 1) profile 构建（vcpkg manifest feature `profile` 引入 tracy 客户端）
cmake --preset "windows-tracy"      # out/windows/tracy，RelWithDebInfo
cmake --build --preset "windows-tracy"

# 2) GUI 必须与客户端同版本（协议不兼容会连不上）；vcpkg 端口当前为 0.13.1
vcpkg install "tracy[gui-tools]:x64-windows" --x-install-root=out/tracy-vcpkg

# 3) 先开 GUI 再启动引擎；采集优先走无头定帧，避免窗口事件等待污染帧时间
out\windows\tracy\bin\krkr2\krkr2.exe --game <副本> --headless --frames 600 --seed 0
```

不开 GUI 也能拿到函数级数据；只想看统计时用源码单目标构建 `capture` + `csvexport`，
比装 `gui-tools`（连带 glfw/freetype 一整套）快得多。完整源码的 `import/` 与 `update/` 两个
子目录需要 nlohmann_json 等包，只做采集可在副本里把它们注释掉，并让 capstone/zstd 的 DLL 在 PATH 上：

```sh
cmake -S <tracy-src> -B out/tracy-tools-build -G Ninja -DVCPKG_CLI_TOOLS=ON -DLEGACY=ON \
      -DTRACY_STATIC=ON -DTRACY_NO_CRASH_HANDLER=ON
cmake --build out/tracy-tools-build --target tracy-capture tracy-csvexport
# 先起 capture，再启动引擎；trace 在客户端断开时落盘
tracy-capture -f -o out/tracy/mp.tracy -s 150
tracy-csvexport out/tracy/mp.tracy > out/tracy/mp-total.csv      # 含子时间
tracy-csvexport -e out/tracy/mp.tracy > out/tracy/mp-self.csv     # 只算 self time
```

当前有 49 个 `KRKR2_ZONE` 调用点、36 个名称（另有 `KRKR2_FRAME_END` 一处）：
`engine.frame`（每帧，同时发 `FrameMark`）、`engine.present.gpu`、
`render.gpu.{blend2,copyrect,fill,filter,upload,warp,colormap,univtrans,readback,resample,snapshot,pipeline,supply_upload}`、
`tvp.AffineBlt`、`motion.progress/draw`、`motion.draw.{dispatch,canvas,sla,sla.prepare,sla.commands,sla.update}`、
`motion.{logic,plan,prepass,final,finish,find,bind,selection,geometry}`（逻辑、计划、预遍、最终求值、边界与事件、动作查找、变量绑定、节点选择与曲面几何）、
`render.items.prepare`、`render.cmd.{build,execute}`。判读顺序是先看 `tvp.*` 与 `render.*`
的占比，分清引擎栅格化与插件代码，再用调用次数换算每次调用的毫秒成本；这些 zone 都是
CPU 调用线程墙钟，不是 GPU 硬件时间。完整位置、统计口径与盲区见
[渲染后端架构与演进路线](../subsystems/render-backend-architecture.md)。

MSVC 的采样栈依赖 exe 旁的 PDB，profile 构建已把 `COMPILE_PDB_OUTPUT_DIRECTORY` 与
`PDB_OUTPUT_DIRECTORY` 指向 `bin/krkr2`。原始 trace 与 PDB 放 `out/`，不入库。不要用 Debug
采集：无内联与检查开销会改变各步骤的比例。

## 无法完成验证时

保留命令、退出码和最早的有效错误，区分依赖安装/配置/编译/链接/测试/游戏回归阶段。
不要把“环境缺库”写成源码测试失败，也不要把未运行写成通过。每次验证的具体结果记录到对应 note，不能从本指南推断全平台已通过。

## 桌面启动与设置

桌面构建需要通过命令行提供游戏目标，使用 `krkr2 --list-settings` 查看设置项和可接受的值。
Android 启动器从同一份设置清单生成 Material 界面，详见 [Android SDL3 宿主](../subsystems/android-sdl3.md)。
[桌面命令行](../subsystems/desktop-cli.md) · [管理界面资源边界](../subsystems/management-ui.md) · [视频覆盖层像素探针](../subsystems/render-presentation.md#视频覆盖层)

## 发布工作流（仅手动）

`.github/workflows/release.yml` 仅通过 GitHub Actions 的手动 `workflow_dispatch` 触发，不配置 `push`、`pull_request`、`schedule` 或标签推送自动触发。并发组为 `release-${{ github.ref }}` 且 `cancel-in-progress: false`。

每次发布统一构建 Windows x86_64、Linux x86_64、macOS arm64、Android arm64-v8a 和 Android x86_64。
桌面端复用 `.github/workflows/tests.yml` 的原生测试，以及 `.github/actions/build-launcher` 的 Rust 构建与测试。
压缩包包含配套的 GPUI 启动器、引擎和许可文件。macOS 使用本地签名，未经过 Apple 公证。
Android 使用两个独立签名 APK。任一平台构建或验证失败时不发布。

### 手动输入

| 输入 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `publish` | boolean | 否 | `false` | 所有构建与测试通过后是否发布 GitHub Release |
| `confirm_tag` | string | 否 | 空字符串 | `publish` 为 `true` 时必须填写，且必须与 `version.json` 生成的 tag 完全一致 |

### 依赖、secrets 与权限

- 只有 `publish: true`、`confirm_tag` 与生成 tag 一致、Android APK 已签名且仓库为 workflow 指定的 canonical repository（当前为 `2468785842/krkr2`）时，发布任务才会运行；任一条件不满足会跳过或失败。
- `publish: true` 时以下 Android 签名 secrets 必须齐全：`ANDROID_KEYSTORE_BASE64`、`ANDROID_KEYSTORE_PASSWORD`、`ANDROID_KEY_ALIAS`、`ANDROID_KEY_PASSWORD`。`publish: false` 且未配置这些 secret 时会生成未签名 APK 作为 dry-run，并记录警告。
- `KRKR2_SYMBOL_ARCHIVE_KEY` 无论是否发布都必须配置。它用于加密各平台的调试符号包，桌面包同时保存引擎与启动器的符号。
- `NUGET_API_KEY` 非空时启用 Mono/NuGet 相关安装路径；`VCPKG_NUGET_MODE` 是工作流引用的仓库变量，传给打包步骤的 `nuget_mode`。
- `GITHUB_TOKEN` 由 GitHub Actions 自动提供。顶层权限为 `contents: read`；发布任务提升为 `contents: write` 与 `actions: read`。仓库策略或分支保护若进一步限制，相关步骤会失败。
- 运行器为 `ubuntu-24.04`、`windows-2022` 和 `macos-15`。

### 注意事项

- 触发前先将待发布提交推送到 GitHub 上的目标 ref；本地未提交或未推送的改动不会进入运行。
- 发布前检查三份桌面包、两份 APK、`SHA256SUMS.txt` 与 `release-notes.md`，校验下载文件的 SHA-256，并拒绝公开私有符号。已有同名 tag 或 GitHub Release 时停止。由发布任务创建 tag，预览版标为 Pre-release，保留当前稳定版入口。
- 发布工作流不替代本地构建、测试与代码审查；触发前先完成对应验证，发布后不要把 secret 值写入输入、提交记录或公开日志。

### 发布资产工具

`tools/release_assets.py` 由工作流分阶段调用，子命令包括 `validate`、`asset-name`、`android-symbols`、`encrypt-dir` 与 `collect`；具体参数以 `.github/workflows/release.yml` 为准。该工具负责发布版本/标签校验、资产命名、符号包预处理与发布资产汇集，不负责编译、测试或 secret 管理。

发布说明优先取自 `.github/release-notes/<version>.md`，`collect` 在其后追加提交、下载、SHA-256、私有符号与反馈说明；没有对应文件时使用通用说明。
