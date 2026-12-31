# 管理界面

Android 原生 Material 界面提供游戏导入、启动、引擎设置和应用内更新。游戏内悬浮球可打开
脚本菜单、引擎设置、虚拟键盘和日志。见 [Android SDL3 宿主](android-sdl3.md)。

Windows、Linux 和 macOS 可用 [Rust 离线启动器](offline-launcher.md) 管理游戏库、保存全局和
单游戏配置，运行时从启动页访问当前窗口的脚本菜单。更新入口打开 GitHub Releases 网页。
直接使用[桌面命令行](desktop-cli.md)时，参数只在本次运行生效。

两端从引擎读取各自平台支持的设置和取值范围。脚本调用的弹出菜单、消息框、输入框及文件选择
由宿主的原生平台服务提供。

旧 Cocos 管理界面及 `assets/img/`、`assets/out_ui/` 可在 Git 基线 `c494ea0` 查阅。
