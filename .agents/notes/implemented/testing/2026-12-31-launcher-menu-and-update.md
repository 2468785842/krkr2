# 启动器、游戏菜单与 Android 更新验证

Status: implemented

## 范围与决定

桌面启动器和 Android 游戏进程都不能持有另一个线程上的脚本对象。两端共用
`cpp/core/host/sdl3/MenuBridge.cpp` 的窗口菜单快照和输入队列校验。
桌面使用子进程标准输入输出，Android 使用 JNI。菜单显示位置、设置范围与更新入口见
[桌面启动器](../../../../docs/subsystems/offline-launcher.md)和
[Android 宿主](../../../../docs/subsystems/android-sdl3.md)。

## 已验证

- 验证对象为提交前工作树，对应 `02cc6033`、`d70d5f33` 和 `536fcb3d`。
  Windows x64 Debug 使用 `ctest --test-dir out/windows/menu-check -R menu-item-runtime`
  验证无头脚本和窗口会话。覆盖根菜单、属性与快捷键、动态重排、模态窗口切换、
  过期点击、回调中销毁节点和回调次数。首轮发现窗口根缺少 HMENU，改用完整原生类后复测通过。
- 跳过重复构建引擎，设置 `KRKR2_SKIP_ENGINE_BUILD=1`，在 `launcher/` 运行
  `cargo test --locked --workspace`，19 项通过。设置 `KRKR_ENGINE` 指向上述引擎后运行
  `cargo test --locked -p launcher-core --test library -- --ignored --test-threads=1`，
  另 2 项通过，覆盖实际选用独立入口、菜单往返、扫描、缓存与进程退出。
  使用隔离数据目录和合成条目验证 GPUI 的中文、日文窗口启动和正常关闭。
- Android `:app:testDebugUnitTest` 共 27 项通过。两个 ABI 的 `krkr2` 和 `krkr2_settings` 均已链接。
  用 Gradle 生成的资源、DEX 和原生库组装临时签名的调试 APK，检查了两套共享库与 APK 签名。
  Android 11 x86_64 模拟器上首次显示面板时发现 Compose 查找不到生命周期所有者，
  改由 `GameActivity` 在根视图提供。复测首帧后展开、点击后菜单重排、主副窗口切换、
  修改独立配置的 FPS 显示和恢复全局均通过。悬浮球可左右吸附，后台返回保持位置，
  手动隐藏后切回游戏可恢复。双 ABI 调试 APK 也已在该模拟器上安装成功。
- 从仓库 GitHub Releases 取两个 arm64-v8a 正式 APK，核对大小、SHA-256、包名、
  递增的版本号及签名证书。调试签名与官方签名不同，不能用调试安装包验证官方覆盖升级。

## 后续验收

仍需在 Android 真机验证旋转、输入法与脚本对话框交替、持续游戏中的设置效果，
并以同签名的连续版本走通安装授权及系统确认。验证时保留游戏配置和存档。
Linux 与 macOS 需另跑桌面集成用例。本轮未验证真实游戏兼容性。
