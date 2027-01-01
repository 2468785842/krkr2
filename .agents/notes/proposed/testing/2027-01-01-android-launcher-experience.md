# Android 启动器体验优化与验收

Status: proposed

决定已锁定、实施进行中；基线 dev `6ade278067b975b1f9b8ad80adcdd70d16853a80`，候选改动在独立 PR 分支，未合并。

## 问题与决策

- 语言切换触发 AppCompat 资源配置更新；LauncherActivity 声明 locale/layoutDirection 并保留 Compose 页面状态，
  不把 Activity 重建当作语言刷新的必要步骤。
- SDL 3.4.8 在 onCreate 先排队申请非全屏后才由原生窗口申请全屏；主体原生窗口本来始终全屏。
  GameActivity 使用全屏起始主题，生成的 SDL Java 层复用现有窗口样式 handler，在 UI 线程首次布局前同步应用全屏，
  避免等待自身的 surfaceChanged。后续 SDL 消息、IME、共享 Surface 首帧门仍走原路径。
- 启动器使用透明系统栏与 Compose safe insets，禁止系统导航栏对比度色块并同步图标深浅。
- 更新模型从关于页面提升到启动器级别，默认开启、持久化 24 小时请求时间戳；静默检查只弹可用更新。
  手动检查可绕过闸门或接管正在进行的后台请求；渠道切换及禁用取消旧的后台请求。
  同一 GitHub release 元数据保留有长度限制的正文，显示为不可执行的文字，签名、SHA-256、ABI 和用户确认安装规则不变。

## 本机证据（dirty working tree）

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
   验证返回、旋转、通知栏临时出现、IME、虚拟键盘及 #76 副窗口先显示不退化。
4. 亮/暗主题验证库、设置、独立详情及关于页面的系统导航区颜色和图标可见性。
5. 冷启动、重复启动、关闭后手动检查、网络失败、切换渠道、检测新版、更新日志与安装确认；不发送诊断或自动安装。

## 语言回归复验（dirty working tree）

- 基线 `4f806c05` 在 API 30 x86_64 模拟器由英文切换简中、日语后，仅应用选项刷新。
  AppCompat 原地更新资源后显式向 Compose 发布配置快照，避免其他区域继续显示旧文案。
- 使用独立包名、复用本机 x86_64 调试原生库的 APK，Gradle `:app:testDebugUnitTest` 31 项通过。
  `tests/smoke/repros/android_launcher_locale.py` 验证简中、日语、跟随系统三个步骤通过，
  标题、导航、扫描路径与显示分组一致，Activity 身份不变。尚未覆盖其余设备及首帧、安装流程。
