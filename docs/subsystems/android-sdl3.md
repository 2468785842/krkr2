# Android SDL3 宿主

Android 应用使用 Kotlin、Jetpack Compose 和 Material 3 构建游戏库，设置页按引擎参数分组，游戏由独立进程中的 SDL3 Activity
运行。SDL3 宿主合成只走 SDL_GPU；Android 窗口走 SDL_GPU 的 Vulkan swapchain 呈现
（所有平台统一走 SDL_GPU 呈现并已删除平台选择开关；呈现初始化失败直接非零退出，没有
SDL_Renderer 回退）。
SDL 的 Android
Surface、触摸、物理键盘、IME 和手柄事件接入共享宿主。

## 游戏库

[LibraryScreen.kt](../../platforms/android/app/src/main/java/org/github/krkr2/LibraryScreen.kt)
提供游戏库、收藏和设置三个页面。主题在同目录的 `ui/theme/Color.kt` 和 `Theme.kt`
定义亮色与深色，设置页可选择跟随系统、浅色或深色（默认跟随系统）。
启动器使用 Android 字符串资源，支持英语、简体中文、日语和韩语；
设置页的「应用语言」可跟随系统或显式选择，并通过
`res/xml/locales_config.xml` 与系统每应用语言设置互通。
启动游戏时引擎语言跟随当前应用语言，按规范区域码映射为 `--user-language`
（中文统一传 `zh_cn`，英语传 `en_us`，日语/韩语传 `ja_jp`/`ko_kr`）；
核心内嵌 `en_us`、`zh_cn`、`ja_jp`、`ko_kr` 文案表，其余语言回退英语。
游戏进程的 `GameActivity` 会按应用语言与主题覆盖资源配置，加载页和原生对话框
因此与启动器使用同一语言及亮色/深色主题。启动器处理 locale/layoutDirection 配置变化，
不为应用内语言切换重建 Activity。LauncherActivity 将资源配置的副本传给 Compose 的
`LocalConfiguration`，使 AppCompat 原地更新资源时，标题、内容和导航栏一起刷新并保持当前页面。
API 33 及以上冷启动也会将系统「跟随系统」同步到游戏进程使用的偏好。启动器使用透明系统栏及
Compose 的安全区布局，系统栏图标随主题调整。GameActivity 的初始窗口为全屏主题，
首次布局前由 [GameActivity.kt](../../platforms/android/app/src/main/java/org/github/krkr2/GameActivity.kt)
接管系统栏，详见[沉浸式与安全区域](#沉浸式与安全区域)。
游戏库和收藏页都支持英语、简体中文、日语和韩语文案；冷启动读取索引期间显示加载指示。
收藏页为空且库中已有游戏时显示居中的收藏图标与文案；库为空时显示添加扫描路径引导。
应用使用「所有文件访问权限」（`MANAGE_EXTERNAL_STORAGE`）直接访问共享存储中的游戏目录，
不复制游戏，也不使用 SAF 或持久化 URI 授权。首次打开启动器时若尚未授权，会弹出说明对话框，
点击授权按钮跳转系统授权页；API 28–29 使用旧版外部存储读写权限与系统运行时授权对话框。
未授权时点击「添加扫描路径」、刷新文件夹或启动游戏也会提示授权。
游戏库右上角「＋」、空首页和全局设置的「添加扫描路径」都打开应用内文件夹选择器，
可在内部存储和外置存储卷之间切换并逐级浏览目录。
全局设置列出已配置的扫描路径，可多次添加。删除路径会隐藏不再属于其他扫描路径的游戏条目，
保留原目录、游戏文件和存档。重新添加同一目录需要重新扫描。

扫描时显示当前已发现的游戏数，读取元数据时显示进度和总数。首页按扫描路径分组，
重叠路径下的游戏优先归入更深的目录。文件夹右侧刷新按钮只重新扫描该来源目录。
点击文件夹名旁的下拉箭头可切换「全部」「已排除」「未排除」，默认显示未排除。
游戏名右侧的「⋮」菜单提供收藏和排除操作。排除后从收藏页和最近游玩隐藏，保留收藏标记。
可立即撤销，或在「已排除」下通过同一菜单恢复。游戏库标题旁显示总数，游戏库和收藏页顶部均可按封面筛选。
收藏页为空时只显示居中的空心收藏图标，不显示点击收藏的说明文字。

扫描结果持久化到应用私有 `files/library.json`（v2：扫描路径、游戏绝对路径、默认入口、标题和封面/背景图路径），
重启应用直接加载 JSON，不自动重扫或重新探测。封面和背景图缓存在缓存目录
`cache/probes/v3/`，缺失时仍保留标题并绘制占位图。

## 启动游戏

- **加载页**：启动游戏时 `GameActivity` 在 SDL 画面之上显示主题化加载页（游戏标题、启动动画）；
  加载页使用 Compose，通过 `ComposeView` 嵌入 SDL Activity 的旧视图层级，不再使用 XML 布局；
  主题跟随应用内设置（跟随系统、浅色、深色），不依赖 `:game` 进程的系统主题。
  共享 Surface 上任一有效前台脚本窗口的呈现 fence 完成后，通过 JNI 回调移除加载页，每个游戏会话只通知一次；
  不要求主窗口可见，主窗口的启动协议 `first_frame` 事件仍独立上报。启动阶段脚本弹出原生对话框时加载页保留在对话框下方，
  不会提前消失。加载页提供可展开的
  会话日志尾部查看（按需轮询游戏 `savedata/krkr.console.log`，不阻塞启动）。
- **添加扫描路径**记录共享存储上的文件夹绝对路径；重启时只加载持久化索引，用户点击刷新时才重扫该目录。
  扫描直接使用 Java 文件 API 递归查找含散装 `startup.tjs` 或根级候选 `*.xp3`、`*.xp` 的目录，
  跳过符号链接以及 cache、savedata、save、launcher-data、.git 目录。
- 首次发现候选时将源目录或归档传给 C++ 探针。任一候选包含根
  `startup.tjs`，或存在散装 `startup.tjs`，才认定为游戏；否则继续查找子目录。
  探针结果按所读取文件的大小和修改时间缓存在内存中；同一目录已确认游戏后不再向下收录嵌套候选。
  游戏条目直接指向源目录，不复制资源、不生成私有副本，也没有文件同步指纹。
  运行游戏时引擎直接在源目录读取资源，并在游戏目录下的 `savedata/` 写入存档与日志
  （API 30+ 由所有文件访问权限允许，API 28–29 由存储写权限允许）。
- 游戏中系统返回键映射为 ESC 键投递给游戏（IME 可见时先收起输入法），由游戏脚本处理
  返回/菜单（如 KAG 右键菜单）；关闭进程仍走脚本的退出流程。后台切换取消活动输入，由共享宿主营
  理游戏帧和音量。Android SDL3 只创建一个原生窗口，多个脚本窗口共享 Vulkan 交换链。
  最后显示或置顶的脚本窗口负责呈现和输入，隐藏或关闭后恢复上一层。
  Android 原生窗口保持全屏。每个脚本窗口的 `fullScreen` 初始为 false，边框样式单独记录。
  脚本显式进入全屏后仍执行 `WindowImpl.cpp` 的 `FullScreenGuard`，退出后恢复窗口属性设置。

[GameScanner.kt](../../platforms/android/app/src/main/java/org/github/krkr2/GameScanner.kt)
通过 [Settings.cpp](../../platforms/android/cpp/Settings.cpp) 调用与[桌面启动器](offline-launcher.md#引擎协议-v1)
相同的 `krkr::launch::Probe`。不执行脚本。每次调用只检查传入的目录或单个归档。Android 优先传入含散装 `startup.tjs` 的目录，
其次按 `data.xp3` 优先、文件名排序尝试根级 `.xp3` 和 `.xp`，跳过 patch、savedata、bgm 等资源包及其数字分卷。
归档候选图片通过一次 `EngineSettings.probeImages` JNI 调用在单次归档索引解析中批量提取，不重复解压和哈希脚本内容。
选中首个根含 `startup.tjs` 的目标后，用同一目标提取图片并作为默认启动项。找不到入口就跳过该目录。
搜索、列表和最近游玩使用探针从入口/Config 脚本提取的静态标题，缺失时用路径末段兜底。
合并 XP3 候选和游戏根、bgimage、image、system、title 下的 PNG、JPEG、WebP，
按桌面命名规则和面积分别选择横图和竖图。最近游玩优先横图，无竖图时列表也使用横图。
常规候选都无法读取时尝试 title 图片，仍无图片时绘制山景。缓存位于应用缓存目录 `probes/v3/`，按路径、大小和修改时间区分，
标记 `confirmed`；标题同时写入 `library.json` 供重启后直接显示。探针直接读取游戏源目录或归档，不经过暂存副本。
XP3 分层标题按同组背景、角色和标志顺序合成。Android 暂不采集运行时标题。单图限制为 16 MiB、3200 万像素。

「继续游戏」按当前设置重新启动最近路径，进度由游戏自身的存读档机制恢复。

## 沉浸式与安全区域

游戏进程的共享原生窗口始终全屏。GameActivity 在 `sendCommand` 中接管 SDL 的窗口样式请求，
包括 SDLActivity 启动时的非全屏请求，避免 SDL 3.4.8 旧样式处理在 API 30–34 清零安全区。
启动、回到前台、弹窗关闭后重新取得焦点和输入法收起时，通过 `WindowInsetsControllerCompat`
请求隐藏系统栏。边缘滑动仍可临时显示系统栏，由系统自动收起。

[GameSurface.kt](../../platforms/android/app/src/main/java/org/github/krkr2/GameSurface.kt)
在 Insets 或布局变化时逐边取可见系统栏、刘海或挖孔、输入法的最大遮挡量，扣除窗口布局已让出的部分，
再通过 SDL 的 `onNativeInsetsChanged` 上报 Surface 内的遮挡。手势识别区本身不缩小游戏画面。
[SdlHost.cpp](../../cpp/core/host/sdl3/SdlHost.cpp) 从 SDL 窗口安全区计算交换链内的等比例呈现矩形，
触摸和光标使用相同映射。加载页、悬浮球和展开的侧栏另避开手势区域，不给 SDL 画面追加内边距。

回归时将[四角测试场景](../../tests/smoke/repros/fixtures/window-safe-area/startup.tjs)所在目录
复制到测试设备并从游戏库启动。确认四边白框完整，四角橙块分别可点亮为绿色，点击中央蓝块切换
16∶9 和 4∶3。按 F2 切换输入法，按 F3 打开弹窗，也可分别发送 `adb shell input keyevent 132`
和 `adb shell input keyevent 133`。轮换正反横屏、手势与三键导航、切后台、临时调出系统栏后复测。
`adb logcat` 中的 `[SafeArea]` 记录系统栏可见性、各类 Insets 与窗口、Surface 尺寸，
游戏日志中同一标记记录交换链、安全区、目标矩形及输入映射。等比缩放产生的黑边属于预期。

## win32dialog 原生弹窗

默认的 `--dialog=auto` 由 [GameActivity](../../platforms/android/app/src/main/java/org/github/krkr2/GameActivity.kt)
在游戏窗口上挂载 [Compose 对话框](../../platforms/android/app/src/main/java/org/github/krkr2/GameDialogHost.kt)。
Core 消息框和输入框、插件 `messageBox`、`chooseColor`、模板窗口及属性页均复用
[对话框 v1](dialog-host.md#gpui-和-android) 的数据与输入规则。
引擎线程通过 `postDialogFrame` 提交完整事件，通过 `pollDialogCommand` 读取输入，
UI 线程只操作[值快照](../../platforms/android/app/src/main/java/org/github/krkr2/GameDialogProtocol.kt)。
Activity 暂停或销毁时终止仍打开的会话。启动诊断、文件选择和系统菜单保留 Android 平台路径。

[布局](../../platforms/android/app/src/main/java/org/github/krkr2/GameDialogLayout.kt)
沿用应用的 Material 3 明暗主题。Core 提示按可用宽度重排按钮。插件模板按逻辑像素布局，
Compose 在显示时换算一次屏幕密度，避免重复放大。内容超出安全区或可用高度时可滚动，
编辑时按软键盘占用的区域重新计算。可用高度不足 120 dp 时暂时隐藏标题栏并去掉上下留白，
给输入框留出空间。多选列表可点按切换选中项，扩展选择支持长按。

### 显式原生后端

通过 `--dialog=native` 选择以下兼容路径。

[win32dialog](../../platforms/android/win32dialog/) 是独立的 Android Library 模块。
`settings.gradle` 登记 `:win32dialog`，`app/build.gradle` 通过项目依赖引入。
`GameActivity.createWin32Dialog` 为每个模板创建一个会话，`consumer-rules.pro` 保留 JNI 查找的名称。

[原生适配器](../../cpp/core/host/dialog/Win32DialogBackend_android.cpp)在 SDL 引擎线程读取模板、
设置控件和处理 TJS 回调。Java 在 UI 线程显示 `AlertDialog`，按模板排布原生控件，
内容超过可视范围时可滚动。截图预览将非预乘 RGBA8 转成 `Bitmap.Config.ARGB_8888`。
编辑、按钮和选择事件进入会话队列，模态调用等待队列，非模态调用每帧取出至多 64 条。
返回键、Activity 暂停或销毁时关闭弹窗并唤醒等待者，避免 SDL 退出时卡住。
该模式下普通消息框复用宿主的 `showEngineDialog`。

在仓库根执行 `bash platforms/android/gradlew -p platforms/android :win32dialog:assembleDebug :win32dialog:testDebugUnitTest`
可单独构建 AAR 并检查颜色通道、透明度、行序和无效尺寸。完整应用构建见[构建 APK](#构建-apk)。

## 游戏内悬浮球与脚本菜单

游戏前台窗口完成首帧呈现、加载页收起后，可拖动 48 dp 悬浮球。松手后吸附到左右边缘，
按安全区域恢复位置。折叠时只有球本身拦截触摸，不申请系统悬浮权限。隐藏后切到后台再返回即可恢复。
点击展开侧栏，返回键先退回上级或收起侧栏。打开时宿主取消已按下的输入，展开期间拦截游戏输入，
SDL 仍推进脚本和绘制。工具包括虚拟键盘和会话日志。「返回游戏库」请求正常关闭窗口，脚本可以拒绝退出。

`GameMenuOverlay.kt` 只显示快照。引擎线程通过 `cpp/core/host/sdl3/MenuBridge.cpp` 与
`sdl3/android/NativeHost.cpp` 选择当前脚本窗口的 `Window.menu`，模态窗口优先。
展开时同步一次，此后仅在菜单或窗口变更时更新。菜单项由脚本注册，可嵌套、勾选、单选、禁用或隐藏。
脚本通过 `Window.menu.visible = false` 隐藏菜单栏后，仍可从悬浮球操作已注册的可见项，
包括游戏提供的恢复菜单栏命令。脚本单独隐藏的子项和子菜单不会显示，禁用项仍不可点击。
点击携带会话、窗口、版本和菜单项 ID，在引擎输入队列交付前复核。切换窗口或销毁菜单后旧点击失效。

侧栏复用启动器设置及游戏独立配置。FPS 显示、帧率上限、常亮、虚拟鼠标和光标大小可由
`SdlHost.cpp` 在引擎线程更新。其余引擎选项标明重启游戏后生效。
保存先原子写入当前游戏配置，再向引擎提交即时设置。失败时恢复更新前的配置，恢复跟随全局时批量应用。

## 设置与命令行

设置页通过 JNI 读取 [桌面 CLI](desktop-cli.md) `--list-settings` 的同一份参数 schema，
显示开关、枚举、数值、路径与语言。应用私有目录 `files/settings.json` 与桌面共用 v1 的
`{"version":1,"favorites_only":false}`，切换收藏或游戏库会更新筛选偏好。
Android 专有的 `setting_<id>` 字符串和 `engineArguments` 保存在可选的 `android` 对象中。
文件不存在时从旧偏好迁移，保存保留未知字段，拒绝覆盖损坏或未知版本的文件。
收藏、排除和最近路径仍在应用私有偏好中。启动时将设置转为一级 CLI 参数。
游戏库中点击游戏名旁的「⋮」并选择「游戏设置」打开单款设置。默认跟随全局配置，首次保存实际改动时将全局引擎选项复制到
`files/launcher-data/games/<id>/config.json`。恢复跟随全局会删除独立配置。
「启动文件」可选择游戏根目录的 TJS、XP3 或 XP，自动模式优先散装 `startup.tjs`，其次含
`startup.tjs` 的 `data.xp3`，再按文件名选择其他含 `startup.tjs` 的根级 XP3。
卡片和「继续游戏」使用同一份配置。

设置页只展示仍有消费者的引擎设置（`software_draw_thread` 与 `software_compress_tex`
已从共享 schema 删除）；`user_language` 不在设置页单独编辑，由应用语言自动生成。
数值项使用预设选项（帧率上限、虚拟光标大小、超分锐化、补帧目标帧率）；画面与显示分组
新增超分辨率（关/FSR1/Lanczos）和视频补帧（关/混合/运动补偿）设置，默认关闭。
游戏级设置不再显示应用语言与主题。
设置页的「引擎参数」使用和桌面 `-- -name=value`
相同的解析规则，每行一个参数。以空格分隔的内容仍属于同一个值。
游戏进程使用与桌面共用的目标解析、归档校验和参数入口。

## 关于、诊断与反馈

设置页的「关于与反馈」与桌面启动器保持相同入口：显示统一产品版本
（与 APK `versionName` 同源，来自 `vcpkg.json` 的生成版本）；「构建信息」通过 JNI `nativeGetBuildInfo`
读取 `krkr2::build::Json()`。「更新日志」打开仓库 Releases 页。

「更新设置」保存稳定版或含预览版的渠道，以及 GitHub 直链或自定义 HTTPS 代理前缀。
「检查更新」直接请求 GitHub 官方 Releases API，稳定版读 latest，预览渠道在最近 100 项中
比较稳定版、RC 与 preview，忽略草稿、无效标签和不高于本机的版本。
全局设置默认开启「自动检查更新」：启动器进入前台时最多每 24 小时尝试一次，
时间戳持久化（包括请求失败），手动检查不受限制；自动检查只有找到可用新版才提示，
不会在启动时显示进度或请求失败弹窗，也不会自动下载安装。版本提示展示 GitHub Release
更新日志（纯文本、最多 16384 字符）。关闭自动检查不影响手动入口。
按设备 ABI 选择对应 APK，点击「下载并安装」后在应用内下载，可查看进度和取消。
自定义前缀只用于下载，格式为前缀加斜杠再接完整 GitHub APK 网址。

`UpdateRelease.kt` 与 `UpdateModel.kt` 校验资产网址、长度、GitHub 提供的 SHA-256、
包名、版本号和当前签名证书。调试签名不能直接覆盖为官方签名。验证通过后，通过仅共享
更新缓存子目录的 `FileProvider` 交给系统安装器。若未允许此来源安装，先在系统设置中授权，
返回应用后继续安装，最终由用户在系统安装界面确认。

诊断入口包括查看日志、导出诊断报告和复制环境信息：

- 日志保存在游戏自身的 `savedata/krkr.console.log` 和轮转文件，与桌面/引擎默认路径统一。
  启动器在验证启动参数前记住最近尝试的游戏，通过 `--log-dir` 指向 `savedata/`；核心在启动时
  （GPU 初始化前）自动打开滚动日志，写入构建信息头与平台/Android 设备信息，并应用
  `-log-max-size` / `-log-max-files`。启动参数中的 `-log-dir=` 与 `-forcelog=` 不覆盖
  启动器的保存位置，也不清除之前日志。启动器只在引擎未能启动的本地失败时追加错误行，
  正常运行日志由核心写入；查看/导出读取同一目录，包括启动失败的游戏，不遍历全盘或另建
  应用私有会话目录。
- 「导出诊断报告」先显示隐私提示，再通过系统文件选择器保存 ZIP；原生
  `nativeExportDiagnostics` 只打包所选游戏 savedata 目录内规范的 `krkr.console.log` /
  `krkr.console.N.log`（非递归、跳过符号链接及其他文件），`manifest.json` 携带
  `build` 构建信息对象、设备型号/系统及可用的 `ApplicationExitInfo` 退出摘要；
  没有控制台日志时也允许导出仅含 manifest 的 ZIP。APK 不自动上传报告。
- 异常退出后的原因由 API 30+ 的 `ApplicationExitInfo` 读取（崩溃、原生崩溃、ANR、
  低内存、信号、用户请求等）；旧系统不提供该信息。已有磁盘日志无需等待退出流程即可导出。
- 复制环境信息与三类反馈链接均使用英语字段和模板标题前缀；链接预填英语正文与环境摘要，
  并提示分享前检查日志。应用界面文案继续支持英语、简体中文、日语和韩语。

诊断信息只在本机保存，由用户主动打开 Issue 或分享 ZIP，不会自动上传。

## 构建 APK

设备回归使用英文系统、竖屏、全新安装的测试包（首屏可见扫描路径、应用语言及显示分组）。
解锁后运行 `python tests/smoke/repros/android_launcher_locale.py --serial <设备序列号>`，
独立调试包另加 `--package <应用ID>`。测试依次切换简中、日语、跟随系统，检查页面各区域及 Activity 身份。

准备 JDK 17、Android SDK 35、Build Tools 35.0.0、NDK 28.0.13004108、
Android SDK CMake 3.31.1 和已 bootstrap 的 vcpkg。Linux 依赖包括 Python、Bison、
Yasm、NASM、Autoconf、Automake、Libtool 和 pkg-config。设置 `ANDROID_HOME` 与
`VCPKG_ROOT` 后在仓库根目录运行：

```sh
bash platforms/android/gradlew -p platforms/android :app:assembleDebug
# 仅构建一个 ABI，例如供 x86_64 模拟器使用。
bash platforms/android/gradlew -p platforms/android -Pkrkr2.androidAbis=x86_64 :app:assembleDebug
adb install -r platforms/android/app/build/outputs/apk/debug/app-debug.apk
```

默认 APK 包含 arm64-v8a 与 x86_64，最低 Android 9（API 28）。清单声明
`MANAGE_EXTERNAL_STORAGE`（API 30+）及仅用于 API 28–29 的 `READ/WRITE_EXTERNAL_STORAGE`，
并为 API 29 设置 `requestLegacyExternalStorage="true"`。该应用不以上架 Google Play 为前提，
因此使用「所有文件访问权限」直接访问共享存储。Gradle 校验 SDL
发布包的 SHA-512 并提取与原生库版本匹配的 Java 层。APK 不再打包字体或语言 JSON：
界面文案来自内嵌消息表，默认字体从 `/system/fonts` 的 Noto Sans CJK / Droid Sans Fallback /
Roboto 候选读取（见[系统字体](host-resources.md#系统字体)）。GitHub Actions 的 **Android runtime**
可分别构建并检查两个 ABI。

Android 构建要求宿主 `glslangValidator`；着色器只生成 SPIR-V，跳过 Metal 的 `spirv-cross`
转换。工具缺失或任一着色器编译失败会直接中止构建，不再生成 `KRKR2_SDLGPU_SHADERS_AVAILABLE=0`
的空桩头文件。宿主 `glslang` 从 vcpkg 宿主工具目录查找（manifest 模式未导出宿主三元组时枚举
`vcpkg_installed/*/tools`），不在目标三元组（如 Android）下查找 `spirv-cross`。
Windows/Linux 构建同样使用 SPIR-V-only，只有 macOS 需要宿主 `spirv-cross` 生成 MSL。

旧输入与存储实现参考仓库 `c494ea0` 中的
`platforms/android/app/java/org/tvp/kirikiri2/` 和
`cpp/core/environ/android/AndroidUtils.cpp`。启动图标沿用同一提交中的
`platforms/android/app/res/mipmap-*/ic_launcher.png`，版权与许可随本仓库分发。

### Android Vulkan 兼容性与诊断

所有平台统一使用 SDL 3.4.8 的 `SDL_CreateGPUDeviceWithProperties`，不请求当前
2D 后端未使用的 shaderClipDistance、depthClamp、drawIndirectFirstInstance 和 samplerAnisotropy；
所有平台的 2D 管线统一设置 depth clip，保持实际使用的 stencil/混合等能力检查。
着色器格式由实际构建产物决定（Vulkan SPIR-V / Metal MSL），不按操作系统改变能力契约，
仍不回落 CPU 合成。所有平台及 CPU 架构共享 SDL_GPU 诊断：核心启动时记录平台与系统信息；
SDL GPU 实际创建设备时转发真实创建过程的 SDL 日志与错误，成功时读取实际 GPU 名称、
后端、驱动版本。
不额外加载 Vulkan 动态库、创建探测实例或枚举设备；创建失败不等于设备没有 GPU。
旧 Mali 机型是否兼容仍须以真机首帧和渲染验收为准。
