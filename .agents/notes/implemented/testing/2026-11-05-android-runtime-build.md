# 完整 Android 运行时（Cocos 期）的原生构建与 APK 验证

Status: implemented

当前 Android 已改为 SDL3 + Material 3 启动器（见 [Android SDL3 宿主](../../../../docs/subsystems/android-sdl3.md)），
本记录对应删除 Cocos 之前的完整运行时 APK，只保留构建方法与验收边界的可复用部分。

## 问题

Android 此前只验证过独立 JNI 库，完整默认功能 APK 的原生依赖、应用链接与打包闭包从未跑通；
单 ABI 构建也没有专门的构建/拆包路径。

## 决定

- 增加 `krkr2.androidAbis`（默认保留两个生产 ABI），按 ABI 复用同一配置选择构建与拆包，
  单 ABI 不再生成同内容的通用副本；Android 显式关闭桌面测试/工具并导出 `compile_commands.json`。
- 可复用工作流用完整应用（保留 PSD 与管理 UI），不使用 lean 配置或宿主空实现；
  验收脚本检查真实 CMake、JNI/文本/渲染源、完整 ports、APK 架构与每个 ELF 的动态依赖。
- Gradle 配置后先跑一次 `ninja -k 0` 一次收集所有编译失败，再由 `assembleDebug` 完成 Java/资源/原生打包。
- 依赖缓存按 `run_id`/`run_attempt` 保存并按 ABI/依赖哈希恢复，避免单个 port 失败时重复编译前面的库；
  同 ABI 运行加 concurrency 限制。

## 结果与证据入口

- 两个 ABI 均完成原生编译/链接、`assembleDebug` 与 APK/ELF 验收，各有 345 条项目编译记录，
  未用裁剪功能或空实现绕过链接：x86_64 APK SHA256 `df3ec60e2d04a34d6d80f2e270f940d03594dbfb7b33fab73ab1fde1667d4ec8`，
  arm64-v8a APK SHA256 `8b8aacf2172c299fa219bed0650c3a5020fddfb5ec68bf7dfa4fa64551817181`。
- 两包各自只含对应 ABI 的 `libkrkr2.so`、`libc++_shared.so`、`liboboe.so`、`libomp.so`，
  DT_NEEDED 均由包内库或 NDK API 29 stub 覆盖；7 个必要导出（JNI_OnLoad、Renderer、Helper、Activity）经 `readelf` 核对存在。
- 期间修掉四类真实失败：Gradle `abiFilters` 与 splits 冲突、非 Windows 缺 `unistd.h`（`StorageImpl.cpp`、
  `XP3ArchiveRepack.cpp`）、`LayerExDraw.cpp` 缺 `<cassert>`、日志管道吞掉 Gradle 失败退出码。
- 证据与完整清单在 `out/android-ci/<run-id>/`（CMakeCache、编译清单、安装记录、build-manifest.json）。

## 缓存身份漂移（保留的问题）

同一归档恢复了约 463 MB cache，但 vcpkg 日志显示 `Restored 0 packages`：两轮对 CMake 版本要求不同
（4.4.4 对 4.4.3），导致连 `vcpkg-cmake-config` 的 ABI 都变化。仅固定 ports baseline、NDK 与恢复归档
不能保证命中；后续应固定工作流专用 vcpkg 工具版本并把工具身份与包 ABI 纳入证据，不关闭 ABI 检查。

## 完成条件与边界

构建退出 0、CMake 闭包正确、APK 实含本轮 `libkrkr2.so` 与 STL、ELF 依赖闭包通过，并保留源码/ABI/NDK/开关与
APK/原生库哈希。APK 链接成功不替代安装、启动、`onKeyPress`/`onKeyDown`、IME/焦点与正常退出验收。

## 后续（未在本批实施）

完整 APK 成功后仍需真实 TJS 接线：Debug-only 测试入口经 `Android_PushEvents` 调 `startupFrom`，
由真实 DummyEdit/InputConnection 进入既有 JNI 链，严格比较 UTF-16 回调与 backspace；`System.exit`
会结束 instrumentation 进程，正常退出须由主机 adb 独立观察（含 `ApplicationExitInfo` 状态码）。
不得放开桌面 `UIContractDriver` 冒充移动验证。
