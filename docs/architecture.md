# 当前架构与代码导航

核对日期：2026-12-19。当前支持 Windows/Linux/macOS/Android。
渲染后端是 GPU 唯一后端（SDL_GPU `hardware`；软件渲染管理器已删除），见[纹理呈现](subsystems/render-presentation.md#架构决定gpu-唯一渲染后端)；
分层、CPU/GPU 算子边界、插装与演进路线见[渲染后端架构与演进路线](subsystems/render-backend-architecture.md)。
恢复其他平台需接入新的宿主实现，见[桌面运行时](subsystems/native-runtime.md)。
历史实现可查 Git 基线 `c494ea0`，不能作为当前构建说明。

## 运行链路

```text
Windows/Linux/macOS/Android 入口 → SDL3 宿主 / 原生平台服务
                         ↓
          script 脚本管理 / KAG → TJS2
                         ↓
     visual 图层与 GPU 渲染 / sound / movie / 原生插件
                         ↓
     io 文件后端 / storage / archive / message
```

`platforms/windows/main.cpp`、`platforms/linux/main.cpp` 和 `platforms/macos/main.cpp` 经
`cpp/core/host/launch/DesktopLaunch.cpp` 解析命令行，在归档校验前通过
`cpp/core/host/sdl3/<平台>/HostServices.cpp`（macOS 为 `.mm`） 安装可写目录与平台服务，
再进入 `cpp/core/host/sdl3/SdlHost.cpp`。
无目标时显示错误；`--help` 和 `--list-settings` 不创建游戏窗口。
Android 的 Material 启动器使用同一参数和配置接口，游戏在独立 SDL3 进程内运行。
详见 [Android SDL3 宿主](subsystems/android-sdl3.md)。

## 目录职责

- `cpp/core/`：可复用引擎库；顶层模块为 `archive/`、`common/`、`event/`、`host/`、`imageops/`、`input/`、
  `io/`、`log/`、`message/`、`movie/`、`plugin/`、`script/`、`sound/`、`storage/`、`system/`、`tjs2/`、
  `utils/`、`visual/`。
- `cpp/plugins/`：内建插件；`cpp/third_party/`：随仓库编译的第三方源码（当前为 libbpg）。
- `external/`：上游 Git 子模块；当前为 `external/Ciallang`，检出后由 `tjs2` 的 CMake 直接构建，
  与 TJS2 一起链入同一二进制，运行时用 `--script-backend=ciallang` 选择（见 [桌面命令行](subsystems/desktop-cli.md)）。
- `platforms/`：各平台应用入口、平台图标/清单和 Android 工程；不属于 `cpp/` 库源码。

## 模块与依赖

- 根 CMake 使用 C++17；`cpp/core/CMakeLists.txt` 的 `krkr2core` 是 INTERFACE 聚合目标，
  domain 静态库仍有互依赖，不表示已经完成单向分层；`host/`（`core_environ_module`）是组合根，
  PUBLIC 链齐 foundation 与 domain 模块，`common/` 以 INTERFACE 形式导出跨模块声明与 PCH。
- `tjs2/` 提供编译与执行；`script/ScriptMgnIntf.*` 处理源码、表达式、字节码及存储加载；
  `script/kag/KAGParserEx.*` 承担 KAG 标签解析。
- `system/` 提供系统初始化、`System` 接口与 CPU 检测；`message/` 保存消息目录、本地化资源与版本信息；
  `utils/` 与 `log/` 提供通用工具和日志实现。
- `input/` 保存共享虚拟键、修饰键、坐标和文本状态；OS 输入、IME 与事件排队由 SDL3 宿主负责。
- `visual/window/WindowLayer.h` 是窗口接口；`host/sdl3/SdlHost.cpp` 实现生产窗口、输入、帧循环和视频呈现
  （Windows/Linux/macOS/Android 统一走 SDL_GPU swapchain；窗口 `SDL_Renderer` 回退与
  `KRKR2_GPU_PRESENT` 开关已删除；Windows/Linux/Android 当前树尚未重新验证）。
- 唯一渲染后端是 SDL_GPU 的 `hardware` 工厂（`cpp/core/visual/backend/sdlgpu/SdlGpuRenderManager.cpp` 注册，
  `cpp/core/host/app/RenderHost.cpp` 启动时注册并固定返回 `"hardware"`）；`cpp/core/visual/render/RenderManager.cpp`
  保留纹理/渲染管理器基类、方法缓存与注册表（软件渲染管理器、`--renderer` 与 `settings::Renderer`
  已删除，见[纹理呈现](subsystems/render-presentation.md#架构决定gpu-唯一渲染后端)；残留 `#if 0` 与未使用
  include 的清理见[渲染后端架构与演进路线](subsystems/render-backend-architecture.md)）。
  `visual/render/TexturePresentation.h` 描述借用的像素和行布局。旧 OpenGL 渲染器与 `visual/gl/`、`visual/ogl/`
  目录已移除/改名：CPU 混合算法在 `visual/render/blend/`，纹理编解码在 `visual/image/texturecodec/`，
  SDL_GPU 实现与着色器在 `visual/backend/sdlgpu/`。motionplayer 经渲染管理器合成。
- `imageops/` 使用独立 CPU 图像算法与标准 C++17 行任务，生产依赖不含 OpenCV；GPU 后端复用其
  轴系数、Cubic warp 表与单应求解，整像素 Resize/BoxBlur/Warp 当前是独立库/测试 oracle
  （见[ImageOps](subsystems/imageops.md)）。
- `event/FrameStep.*` 与 `MainThreadMessageQueue.*` 处理共享帧推进和消息；队列由宿主持有并驱动。
- `host/` 集中 SDL3 宿主与平台服务：`host/settings/` 保存唯一组合式设置对象，
  `host/launch/` 与 `host/launch/cli/` 解析命令行并用 argparse 构造设置，
  `host/services/` 提供可写目录与宿主服务安装；`host/app/` 负责启动与帧生命周期，
  `host/platform/` 保存各平台系统接口，`host/control/` 与 `host/headless/` 承载控制通道与无头宿主。
- 界面和引擎文案全部来自 `message/` 的内嵌语言表；字体由 `visual/font/SystemFonts_*` 发现系统字体，
  运行时不读取 `Resources/` 或随包 `assets/`（见[宿主可写目录、语言与字体](subsystems/host-resources.md)）。
- Windows 使用 Win32 原生菜单/文件对话框与 SDL3 消息框，Linux 使用 GTK3，macOS 使用 AppKit；没有旧游戏管理器 UI。
- `sound/` 和 `movie/ffmpeg/` 保留正式音视频实现；`plugin/`、`cpp/plugins/` 保留原生插件注册与行为。
- `io/`（`local/`、`packaged/`）、`storage/`（`text/`、`impl/`）和 `archive/` 保持文件后端、存储介质和归档职责；
  XP3 工具只配置必要基础层。

## 头文件与声明

- 一方头文件（`cpp/`、`platforms/`、`tests/`、`tools/` 下）统一用 `#pragma once`，不再写
  `#ifndef`/`#define`/`#endif` 组合。三方源码（`cpp/third_party/`、`cpp/plugins/psdfile/psdparse/`、
  `cpp/core/utils/md5.*`）和 C 头保持原样，含 `platforms/windows/resource.h` 这类资源编译器输入。
- 共享预编译头是 `cpp/core/common/pch_core.h`，只聚合稳定、无生成头、无平台服务头的内容
  （当前为 `tjsCommHead.h`）。不要为了省编译时间把 `MsgIntf.h`、`StorageIntf.h` 之类塞进去：
  `_USE_MATH_DEFINES`、`NOMINMAX`、`TVPPS_USE_OVERLAY_TABLE` 依赖"定义在首个 include 之前"，
  进入 PCH 后这些定义会静默失效。
- PCH 适用于链接 `tjs2` 的纯 C++ target。`core_utils_module`（含 C 源）、`core_environ_module`
  （Objective-C++）和不依赖引擎的叶子 target（`core_input`、`core_log`、`core_imageops`）不启用。
- 函数声明放在拥有实现的模块头里，调用方 include 该头，不在 `.cpp` 里写 `extern`。
  只有调用方无法包含实现方头（会造成模块反向依赖）时才放进 `cpp/core/common/HostDecls.h`，
  并在该头注释里写明原因。`common/` 由 `krkr2core` 以 INTERFACE 形式导出，插件与 `tools/` 同样可见。
- 平台检测统一使用 `cpp/core/common/TVPPlatform.h` 的 `TVP_PLATFORM_*` 宏（Windows、macOS、Linux、
  Android、iOS、POSIX、BSD），不在各模块直接判断编译器平台宏。当前不提供 WASM/Emscripten 目标，
  已移除相关条件分支与 `WASMTIME` 诊断代码。
- 本地重声明会掩盖签名漂移：未编译的 `visual/legacy/TVPSysFont.cpp` 里 `TVPGetDefaultFontName`
  返回 `const tjs_char *`，与 `visual/font/FontImpl.h` 的 `const ttstr &` 不一致。

## 构建与验证边界

Windows/Linux/macOS 应用统一使用 Debug/Release 预设，不再区分宿主专用预设。
构建 feature 只覆盖当前依赖；不存在的旧 feature 不要写回。
基础模块检查只覆盖显式依赖和指定源码约束，不证明 domain 无环。
构建、脚本与游戏验收分别报告，见[构建指南](guides/building.md)、
[桌面运行时](subsystems/native-runtime.md)和[Windows 宿主](subsystems/windows-sdl3.md)。
