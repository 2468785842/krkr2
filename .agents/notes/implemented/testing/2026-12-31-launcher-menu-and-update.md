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

## 隐藏菜单栏与 Windows 控制台复验

- 基线为 `2cdea57c` 上的 dirty working tree。使用 `tests/smoke/repros/fixtures/menu-item`
  点击隐藏命令，旧版 `MenuBridge.cpp` 的 `Poll` 在 `Window.menu.visible = false` 时
  返回空 `items`，子项仍在。独立面板改为只忽略根的可见性，点击入队和交付使用相同规则。
  重建 Windows Debug 后 `ctest --test-dir out/windows/debug -R menu-item-runtime` 通过，
  验证七个顶层项、子项 ID 与隐藏状态、禁用祖先、恢复命令和回调次数。
- Android x86_64 的 `:app:testDebugUnitTest` 通过 27 项，`:app:assembleDebug` 成功。
  Android 11 模拟器用同一脚本从悬浮球隐藏菜单栏，重新展开可见恢复命令。进入子菜单切换
  开关后确认值变化，点击恢复并重开，重新看到隐藏命令。
- Windows 启动器 PE 子系统从 3 变为 2，隔离数据目录启动后确认 GPUI 主窗口创建并正常关闭。
  临时目录改到 `out/` 后，`cargo test --locked --workspace` 通过 21 项，
  另用本轮引擎跑 `--test library -- --ignored --test-threads=1` 通过 3 项。

## 桌面启动页与加载动画

- 同一 dirty working tree 中，创建会话至首帧之间可能收到空菜单，旧版直接展示空快照。
  `launcher/desktop/src/home.rs` 现在按启动阶段控制动画，按窗口和实际命令控制面板，
  保留首帧前模态窗口的可用命令。
- Windows Debug 复用本轮引擎，设置 `KRKR2_SKIP_ENGINE_BUILD=1`。
  `cargo test --locked --workspace` 通过 23 项，含新增的阶段切换、空快照和无窗口测试。
  设置 `KRKR_ENGINE` 后单独运行 3 项集成测试，全部通过。
- 隔离游戏库在 125% 缩放下检查浅色、深色、空库、管理页、设置页与日文最小窗口。
  仅抓取测试窗口时设置 `GPUI_DISABLE_DIRECT_COMPOSITION=1`。用延迟发送首帧事件的
  测试进程验证加载时相隔约 320 毫秒的两帧，仅转圈区域有变化。收到首帧、菜单和退出
  事件后分别检查动画与菜单区域。另用实际引擎运行带定时退出逻辑的自制菜单脚本副本，
  确认启动页从「启动脚本」转到「运行中」并显示菜单，历史记录为 `first_frame`、`exited`。

## 右侧背景与实时日志

- 原来横图以启动卡片为边界，弹出菜单会改变取景。原图和面板下的模糊纹理现以
  右侧内容区为边界，见 `launcher/desktop/src/glass.rs` 与 `home.rs`。
  侧栏贴边贯通，导航和状态栏使用实色。切换封面前后逐像素比对两栏与侧栏空白区，
  均未变化。深浅主题下日志、菜单交替显示时，右侧未被控件或阴影覆盖的背景采样区保持一致。
- `launcher/core/src/run.rs` 中的 stderr 读取线程原本只在退出时交回末尾数据。
  改为发布有界快照，`launcher/desktop/src/logs.rs` 管理各游戏的显示状态。
- Windows Debug 同一套环境下 `cargo test --locked --workspace` 通过 26 项。
  新增覆盖模糊副本宽高比与边缘、日志可见性和错误恢复、UTF-8 分块与容量。
  单独执行 `--test library -- --ignored --test-threads=1` 通过 3 项。
- 125% 缩放下用隔离库验证深浅主题、最小窗口、空库和切换封面。模拟进程持续输出中文，
  首帧后展示菜单，异常退出时日志自动展开并显示最后一条错误。实际引擎运行同一自制脚本，
  加载期间可见平台与 GPU 初始化日志，正常退出后可通过「日志」重新查看并收起。

## 后续验收

仍需在 Android 真机验证旋转、输入法与脚本对话框交替、持续游戏中的设置效果，
并以同签名的连续版本走通安装授权及系统确认。验证时保留游戏配置和存档。
Linux 与 macOS 需另跑桌面集成用例。本轮未验证真实游戏兼容性。
