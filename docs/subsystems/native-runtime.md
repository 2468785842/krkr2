# 桌面运行时

默认构建正式的 Linux SDL3 应用。它使用生产 TJS、Window/Layer、
存储、插件、音频和 FFmpeg 视频模块；配置、编译、链接和运行均不需要 Cocos。
Windows 使用相同宿主，见[Windows 桌面宿主](windows-sdl3.md)；macOS 接入相同 SDL3 宿主，见 [macOS 桌面宿主](macos-sdl3.md)；Android 见 [移动宿主](android-sdl3.md)。

## 构建与运行

先安装 CMake 3.28 以上、Ninja、C++17 编译器、Python、Bison、Yasm、Autotools、
pkg-config，以及 Linux X11/Wayland、GTK3 的系统开发依赖。可执行的 Ubuntu 安装清单见
[共享构建工具链动作](../../.github/actions/setup-toolchain/action.yml)。设置 `VCPKG_ROOT`，
保持 manifest 安装开启，由仓库 overlay 构建 FFmpeg 开发库等依赖。

```sh
cmake --preset "linux-release"
cmake --build --preset "linux-release" --parallel 2
out/linux/release/bin/krkr2/krkr2 --game /path/to/game
```

标准预设默认开启完整通用测试和工具，UI 测试驱动默认关闭。
CI 显式设置 `BUILD_TOOLS=OFF`、`KRKR2_ENABLE_SCRIPT_SMOKE=ON` 运行普通应用及脚本验收。
桌面只有一个 SDL3 宿主，不再提供 `--host`；传入 `--host=...` 按未知参数退出 2。
使用独立安装目录可确认未复用旧 Cocos SDK。
公共 `engine` feature 不含 Cocos；Linux 额外选择 `native-dialogs` 引入 GTK3。旧宿主和网络崩溃上传已删除。

## 宿主实现与边界

- 启动入口 `platforms/linux/main.cpp` 经`sdl3/linux/HostServices.cpp` 工厂，在归档校验之前安装可写目录服务，
  SDL3 宿主驱动生产帧循环、窗口、键盘、鼠标、文本输入和视频呈现。
- **渲染后端只有 GPU**（SDL_GPU `hardware`）：SDL3 宿主注册唯一工厂，`settings::Renderer` 与
  `--renderer` 已删除，软件渲染管理器与 `SoftwarePassthrough` 已删除；CPU 只做命令提交、资源供给
  （解码/上传/参数/矩形）与按需读像素，未接管算子显式拒绝。GPU 不可用时启动期报错并以退出码 1
  终止，不回落 CPU 合成。所有平台统一走 SDL_GPU swapchain（Windows/Linux/Android 为 Vulkan，
  macOS 为 Metal）；窗口 `SDL_Renderer` 呈现路径与 `KRKR2_GPU_PRESENT` 开关已删除，呈现初始化
  失败 stderr+exit 1、无回退。Windows/Linux 当前树尚未重新验收（不能写成 GPU 呈现已验证）。
  开关、能力与计数口径见 [纹理呈现](render-presentation.md)。着色器生成要求
  宿主 glslang，非 macOS 只生成 SPIR-V，macOS 另需 spirv-cross 生成 MSL；工具缺失或生成失败直接
  中止构建，不再生成为空的降级头。旧 OpenGL 渲染器、`visual/gl/`+`visual/ogl/` 与 GL 链接依赖、`ogl_*`/`GL_*`
  设置已全部删除。
- GTK3 提供菜单窗口、嵌套菜单、输入框、任意按钮消息框和文件选择。
  菜单保留脚本对象，选择结果经引擎输入事件队列返回；普通按钮、勾选、可见性和禁用状态均由真实控件处理。
- 控制台经统一日志输出（格式、级别与颜色见[日志输出](logging.md)）；Windows 另外安装原生调试器日志观察器。
  文件复制、外部 URL 打开和 PVRTC 解码也有独立实现，不依赖空桩或旧宿主单例。
- 两平台共享 `visual/image/PVRTCDecoder.cpp` 的原有 2/4 bpp 解码算法和许可，保留既有像素行为。
  来源见[上游参考](../reference/upstream.md)。Linux 早期试用的现代 PowerVR 解码器已移除，
  不再保留两套算法或已发现的低位颜色差异。
- 运行时不随包分发字体、语言字典或通用图标，字体来自 Linux fontconfig 找到的系统字体，文案来自内嵌
  消息表；纯引擎包保留应用入口、根 MIT `LICENSE`、`licenses/` 中的上游与第三方许可，以及
  vcpkg 依赖的 `third-party-licenses/`。本程序从命令行选择游戏，不包含旧 Cocos 管理界面。

## 验证

```sh
ctest --test-dir out/linux/release -N
xvfb-run -a ctest --test-dir out/linux/release --output-on-failure --no-tests=error
python3 tests/smoke/core/cli_smoke.py out/linux/release/bin/krkr2/krkr2
LIBGL_ALWAYS_SOFTWARE=1 ALSOFT_DRIVERS=null xvfb-run -a \
  python3 tests/smoke/repros/imageops_repro.py out/linux/release/bin/krkr2/krkr2 \
  out/native-evidence/imageops
```

完整通用测试不注册仅对 Cocos 适配器有意义的窗口及旧资源对照测试。ImageOps 自制场景由
`imageops_repro.py` 在 Xvfb 下验证：GPU-only 下只有单一 `hardware` 配置，不传 `--renderer`/
`--profiles`/`--software-texture`，`--capture` 仍需 UI 测试驱动构建；Linux CI 在 Mesa lavapipe（软件
Vulkan）下运行该探针。Linux X11 原生窗口/对话框与 KAG 存读档、音视频验收脚本已移除，这些场景
不再由公共 CI 覆盖。

删除旧宿主之前的独立应用已在 Linux X11 软件呈现下完成上述运行验收；本次删除后的 Linux 运行待新 CI，Wayland、物理高 DPI、
其他桌面和移动平台不包含在这次独立构建的运行验收结论中。

## Release 打包

```sh
python3 scripts/package_native_runtime.py out/linux/release out/native-packages
```

打包器只接受 Release 构建，不再读取资源清单或复制构建目录里残留的 `Resources/`。压缩包含程序、
根 `LICENSE`、`licenses/` 与依赖许可、每个文件的 SHA256、源码版本/dirty 状态
和动态依赖清单；旁边另有压缩包 SHA256。Linux 输出 tar.gz，Windows 和 macOS 输出 zip。
桌面应用图标随 [Rust 启动器](offline-launcher.md) 分发，纯引擎包不带图标。
系统动态库不随包分发，运行环境需安装清单中的库；Linux glibc 不能低于构建主机。
CI 在 Ubuntu 24.04 和 Windows 2022 构建两份 Release 包，商业游戏素材/存档不进入 CI 或发布包。

首次音轨另有 `audio-first-buffer-runtime` 回归：测试专用预加载库延迟工作线程启动，
通过真实 OpenAL PCM 验证首次播放不会因异步启动确认而丢失。辅助库不链接进生产程序或发布包，
正常媒体探针继续要求 BGM、SE、视频三条音轨同时存在。

## 平台实现布局

`cpp/core/host/platform/Platform.h` 保留统一系统接口，系统实现位于
`platform/Platform_windows.cpp`、`platform/Platform_linux.cpp` 和 `platform/Platform_macos.mm`（均相对 `cpp/core/host/`）。
SDL 公共窗口、输入和呈现逻辑保留在 `sdl3/SdlHost.cpp`，公共接线保留在
`sdl3/NativeServices.cpp`；平台目录 `sdl3/windows/`、`sdl3/linux/` 分别实现
`HostServices.cpp`（可执行文件路径、可写配置目录和平台日志初始化）与 `NativeHost.cpp`（菜单和文件对话框）。
macOS 的 `sdl3/macos/*.mm` 提供 AppKit 菜单、文件选择、消息框和输入框。
Linux 的 GTK 对话框实现在 `sdl3/linux/NativeDialogs.cpp`。

`NativeDialogs.h` 统一声明对话框轮询和关闭入口：Linux 驱动异步 GTK 对话框，
Windows 对话框同步返回，没有待轮询或待关闭的对话框。公共帧循环不再判断操作系统。
模块 CMake 显式选择一个平台的源文件，并将 GTK/Win32 依赖限制在对应分支；
不支持的平台直接配置失败。恢复其他平台时需补充实际实现。
