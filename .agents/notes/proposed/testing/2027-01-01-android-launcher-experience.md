# Android 启动器体验优化与验收

Status: proposed

决定已锁定、实施进行中。初版基线 dev `6ade278067b975b1f9b8ad80adcdd70d16853a80`，
首版已合并，后续安全区复核以 `a36e1216` 为基线。

## 问题与决策

- 语言切换触发 AppCompat 资源配置更新；LauncherActivity 声明 locale/layoutDirection 并保留 Compose 页面状态，
  不把 Activity 重建当作语言刷新的必要步骤。
- 初版在 UI 线程首次布局前同步调用 SDL 3.4.8 样式 handler，避免等待自身的 surfaceChanged。
  后续核实此 handler 在 API 30–34 会清零安全区，改由 GameActivity 接管样式命令并保留全屏起始主题，
  见[沉浸式与安全区域](../../../../docs/subsystems/android-sdl3.md#沉浸式与安全区域)。
- 启动器使用透明系统栏与 Compose safe insets，禁止系统导航栏对比度色块并同步图标深浅。
- 更新模型从关于页面提升到启动器级别，默认开启、持久化 24 小时请求时间戳；静默检查只弹可用更新。
  手动检查可绕过闸门或接管正在进行的后台请求；渠道切换及禁用取消旧的后台请求。
  同一 GitHub release 元数据保留有长度限制的正文，显示为不可执行的文字，签名、SHA-256、ABI 和用户确认安装规则不变。

## 初版历史证据（dirty working tree）

- Kotlin 2.1.0 JVM 编译实际 UpdateSchedule、UpdateRelease、LauncherDiagnostics 和对应测试，
  JUnit 4.13.2：8 项通过（含时间边界、禁用、时钟回拨、发布渠道、正文大小与签名下载前的资产校验）。
- Android SDK 35 / Build Tools 35.0.0：aapt2 compile --dir 编译全部应用资源成功；四语言更新 strings XML 无重名。
- 核对 SDL 官方 release-3.4.8 tarball SHA-512 与 build.gradle 一致，所有五项 Java 补丁均成功匹配；
  Kotlin 2.1.0 编译实际 KrkrTextInput，ECJ 源码级别 8 对 SDK 35 android.jar 编译全部生成 SDL Java，产出 46 个 class。
- 仅 Java/Kotlin 局部及资源编译，非完整 APK；一次隔离的 Android Gradle 单测构建及显式代理重试均未取得
  com.android.application:com.android.application.gradle.plugin:8.7.3，未进入应用 Kotlin/NDK 编译。
  PR 的现有 Android 构建任务增加 testDebugUnitTest，等待完整构建和单测结果。

## 完成条件

1. PR 双 ABI 构建与单测通过；不将资源编译成功当作完整构建通过。
2. API 28/33/35 实机或模拟器比较进入设置、内置语言切换、系统语言选择；保持标签页、滚动位置和扫描状态，不出现黑帧。
3. 同一测试游戏、同一宽高比设置：从点启动录制至首帧，比较两个方向及刘海/手势与三键导航；
   验证返回、旋转、通知栏临时出现、IME、虚拟键盘及副窗口先显示不退化。
4. 亮/暗主题验证库、设置、独立详情及关于页面的系统导航区颜色和图标可见性。
5. 冷启动、重复启动、关闭后手动检查、网络失败、切换渠道、检测新版、更新日志与安装确认；不发送诊断或自动安装。

## 语言回归复验（dirty working tree）

- 基线 `4f806c05` 在 API 30 x86_64 模拟器由英文切换简中、日语后，仅应用选项刷新。
  AppCompat 原地更新资源后显式向 Compose 发布配置快照，避免其他区域继续显示旧文案。
- 使用独立包名、复用本机 x86_64 调试原生库的 APK，Gradle `:app:testDebugUnitTest` 31 项通过。
  `tests/smoke/repros/android_launcher_locale.py` 验证简中、日语、跟随系统三个步骤通过，
  标题、导航、扫描路径与显示分组一致，Activity 身份不变。尚未覆盖其余设备及首帧、安装流程。

## Windows 画幅切换对照（2027-01-02，dirty working tree）

- `a36e1216` 工作树，Windows Debug/full，UI 测试驱动关闭，Vulkan。使用
  `python tests/smoke/repros/window_safe_area.py --engine <ENGINE>` 运行自制场景。
  修复前引擎 SHA-256 `b00d1cf29b277bfde0d2932d51bd93e80d9860d1fd0509fb2a765feca140c585`。
  直接从 960×720 开始能正确绘制。先 1280×720 再缩至 960×720 时，无头帧仍为 1280×720，
  回归退出 1。窗口截图中 (650,64) 是右侧绿块的颜色 `#30c791`，应为背景 `#182439`。
  `LayerManager::NotifyUpdateRegionFixed` 在最外层合成前缩小过大的绘制目标后，
  同一回归退出 0，窗口像素恢复背景色。两种画幅均经 RPC 点击四角、核对绿色并切回原画幅，
  `window_update_coalescing.py` 也通过。此处未验证物理触摸。
- 同机旧 Debug `2.2.0-preview.2`（`18c6a02e`，dirty working tree，SHA-256
  `bf9619a6bb4ee79f281974ae2dcde89d7c48bdaa1a476b832d840a0881d7a0f5`）
  与修复后构建（宽度比较转宽前，SHA-256
  `ff259069da4af12879481827bc6ab7ce8cf6f3dff322c8f86163542a8833cd52`）
  分别以 `--seed 7 --frames 15`、`KRKR2_CAPTURE_SIZE=1340x600`、`KRKR2_CAPTURE_FRAMES=5`
  截取未切换的场景。`pixel_diff.py --threshold 0` 比较窗口和 1280×720 源帧，最大通道差均为 0。
  旧版首次截帧完成后在 SDL 退出断言处手动终止；正式对照两侧均以 `SDL_ASSERT=ignore` 退出 0，
  均记录 `WIN_QuitDeviceNotification` 的 `s_DeviceNotificationsRequested == 0` 断言。

## 游戏安全区复验（2027-01-02，dirty working tree）

- 基线为官方 `v2.2.0-preview.3` x86_64 APK，
  SHA-256 `be74f9fe3da0ac46991223284982b39eb7db0fe922565a8b101be0d39957fd3f`。
  Android 11 x86_64 模拟器、Vulkan、手势导航、96 px 模拟刘海，
  运行 `tests/smoke/repros/fixtures/window-safe-area/startup.tjs`。1280×720 时白框从 x=0 开始，
  跨入系统报告的刘海范围。切换至 960×720 后点右上橙块 (820,61)，脚本收到 (660,61)，
  右侧两角无法点亮。缩小后沿用旧 DrawBuffer 的问题与刘海遮挡分别处理。
- `platforms/android/gradlew.bat -p platforms/android --offline :app:assembleDebug` 双 ABI 成功，
  `:app:testDebugUnitTest :win32dialog:testDebugUnitTest` 分别 34、2 项通过（后者复用缓存）。
  测试 x86_64 APK SHA-256 `c684dfdc5a1eb57c4d9494625b333f4a7ce7bde4accee842b071701cd5dba48e`。
  同机手势导航下首帧呈现矩形为 (96,27,1184×666)，切至 4∶3 后为 (208,0,960×720)，
  右上 (1106,61) 映射为 (898,61)。两画幅四角均由 `adb shell input tap` 点击并从截图核对变绿。
  1600×720 反向横屏，刘海从左侧切至右侧后，16∶9 目标 x 从 208 改为 112，两画幅四角亦均命中。
- ADB 切换三键导航 overlay 触发系统销毁 Activity，重新启动场景再验收。反向横屏两画幅各四角均命中。
  F2 打开软键盘时底部遮挡 400 px，画面变为 (468,0,568×320)，再次 F2 关闭恢复原画幅。
  若只按系统返回隐藏，脚本仍请求 `imOpen`，切换焦点后输入法可再次弹出。
  显式关闭输入法后，F3 弹窗确认、顶部滑出系统栏等待 5 秒和切后台再回原进程三项各自恢复后的截图
  均与原三键 16∶9 截图一致，SHA-256 `4f6b82ae1f79ab88659e7f0766c00d11127661330d7182c48d6fe24d6ec48030`。
- 补齐 DrawBuffer 宽度比较并格式化后再次构建双 ABI，x86_64 APK
  SHA-256 `490f0c96898efd3553d5528fefce6543dad855dee4f4cc0e40c6c976ee70c0ea`。
  1600×720 三键导航、正反横屏、两画幅共 16 次四角点击全部命中。反向横屏两画幅点击前后的
  四张截图与上次分别相同，正向横屏悬浮球展开侧栏后按返回，画面与展开前相同。
- 证据保存在 `out/android83/`。未复测 ColorOS 13 真机，不据此判断原厂商 ROM 的报告已解决。
  下一步按相同场景补 Android 13、14、15+ 模拟器和受影响设备的正反横屏、导航模式、弹窗及输入法回归。
