# Linux/Windows 纯 SDL3 运行时的依赖闭包

Status: implemented

## 问题

正式 Window/Layer/KAG 运行时仍无条件查找并链接 Cocos：`core`/`environ` 的 CMake 必需
`find_package(cocos2dx)`，语言、配置与平台服务经 Cocos 类型和 AppDelegate 提供。
目标是让 Windows/Linux 的正式应用在配置、编译、链接和运行上都不依赖 Cocos，同时保持脚本可观察行为。

## 决定

- 独立开关 `KRKR2_SDL3_ONLY`（Linux 旧名 `KRKR2_COCOS_FREE` 作兼容别名），配套 vcpkg feature
  `engine-sdl3` 与 Linux 的 `native-dialogs`；公共 `engine` feature 不再含 Cocos。
- 语言/配置/资源入口去 Cocos 化：`LocaleConfigManager` 经 `PackagedAsset.h` 读取，配置改用 LibXml2，
  `ConfigManager/PreferenceStorage` 引入显式宿主提供器与作用域恢复；未安装提供器时报错，不静默回退。
- 宿主服务在 CLI 归档校验之前安装（`DesktopLaunch` 的可选准备回调），作用域覆盖归档校验、
  游戏运行与 `TVPSystemUninit`，AppDelegate 只在未安装时补装。
- 平台服务按平台编译：Linux GTK3 菜单/输入/消息/文件选择，Windows 原生 Win32 实现；
  `NativeDialogs.h` 统一声明轮询与关闭入口，公共帧循环不再判断操作系统。
- PVRTC 统一为两平台共享的 `visual/image/PVRTCDecoder.cpp`（来源与许可见[上游参考](../../../../docs/reference/upstream.md)），
  删除 Linux 早期试用的现代 PowerVR 解码器与两套算法并存。
- 打包只接受通过闭包检查的普通 Release，按资源清单输出文件哈希、源码身份、动态依赖与压缩包哈希。

## 结果与证据入口

- Linux 独立闭包：365 编译单元、162 SDK ports、资源 21/91，无 Cocos/FMOD/GLFW；通用测试 113→115 项通过。
- Windows 同步后 367 编译单元、162 ports、114 项测试；CLI 默认与 `--host=sdl3` 各 15 项。
- 原生探针（真实窗口/输入/关闭否决/菜单/文件对话框）、软件图像操作、KAG 菜单与存读档、
  生成音视频均退出 0、无强停。
- Windows 首个真实游戏验收见[独立宿主记录](../testing/2026-11-24-windows-sdl3-independent.md)。
- 构建与运行说明已归入[桌面运行时](../../../../docs/subsystems/native-runtime.md)与
  [Windows 桌面宿主](../../../../docs/subsystems/windows-sdl3.md)；本记录只保留决定与证据。
- 日志与报告在 `out/native-independent/`、`out/native-host-validation/`（本机与云工作区各一轮）。

## 完成条件

- 独立安装目录下不安装、不查找、不链接 Cocos，`scripts/check_native_runtime.py` 与
  `scripts/check_core_module_deps.py` 通过，且通用测试、原生交互、图像、KAG 存读档与音视频探针各自有证据。
- 接口拆分或单元测试通过都不构成里程碑完成；商业游戏兼容另行验收。

## 未验证与边界

Wayland、物理高 DPI、实体 GPU、真实商业游戏完整剧情与移动平台生命周期都不在本记录的验收范围内；
后续删除 Cocos 与平台收敛见[桌面收敛记录](2026-11-25-desktop-only-cocos-removal.md)。
