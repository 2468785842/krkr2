# 宿主可写目录、语言与字体

运行时不携带 `assets/` 或程序旁的 `Resources/` 资源目录。字体、界面文案和图标分别由系统字体、
内嵌消息表与各平台原生资源提供；旧构建目录里残留的 `Resources/` 不会被读取或打包。

## 可写目录

`host/services/WritableStorage.*` 只提供存档和运行期数据所需的可写目录，不读写偏好 JSON。
驱动层用 `WritableStorage` 接口在宿主线程安装/恢复提供器；其他线程通过
`RequireWritableStorage()` 获取完整快照。未安装提供器时抛出 `logic_error`。

Linux 目录为 `$XDG_CONFIG_HOME/<实际可执行文件名>/`，未设置 XDG 时使用
`$HOME/.config/<实际可执行文件名>/`。显式为空的 XDG 沿用旧规则；两个环境变量均缺失时报错。
桌面入口在 CLI/XP3 目标校验之前通过 `host/sdl3/<平台>/HostServices.*` 安装可写目录服务，
作用域覆盖归档校验、脚本启动、主循环和引擎清理。Windows 为
`%LOCALAPPDATA%/<可执行文件名>/`，macOS 为 `Library/Application Support/krkr2`。

## 嵌入语言与消息

所有界面与引擎消息都编译进二进制，运行时不读取语言 JSON。
key/symbol 清单在 `cpp/core/message/script/catalog.json`，英文原文在
`cpp/core/message/script/locales/en_us.json`，其他语言放在同一目录；构建期由
`create_messages.py` 生成 `TVPMessages.decl.h` 与 `TVPMessages.i18n.inc`，并检查缺失键与参数个数。

`log.*` 保持英文。玩家可见的 `err.*` 与 `ui.*` 提供英语、简体中文、日语和韩语翻译，缺失时回退英文，再回退 key。
`--user-language`（别名 `--language`）或系统语言选择当前表；对话框按钮、补丁失败提示和内存不足
提示使用 `ui.dialog.*` / `ui.error.out_of_memory`，与引擎异常消息共用同一份内嵌表。

## 系统字体

`cpp/core/visual/font/FontImpl.cpp` 的 `TVPInitFontNames()` 按以下顺序取第一个能枚举出字的来源：

1. `--default-font` 指定的字体文件；
2. 程序目录下的 `default.ttf` / `default.ttc` / `default.otf` / `default.otc`（Android 还检查
   外部/内部存储的 `default.ttf`）；
3. Windows 系统字体候选：微软雅黑 `msyh.ttf` → `msyh.ttc` → 黑体 `simhei.ttf`；
4. 其他平台的系统字体发现函数 `TVPGetSystemFontFiles()`：
   - macOS（`SystemFonts_macos.cpp`，CoreText）：按系统默认面优先级解析字族文件路径，
     `PingFang SC` → `Hiragino Sans GB` → `Hiragino Sans` → `Heiti SC` → `STHeiti` →
     `Songti SC` → `Arial Unicode MS` → `Helvetica`，跳过 FreeType 打不开的候选；
   - Linux（`SystemFonts_linux.cpp`，fontconfig）：用拉丁、日文假名/汉字、中文、韩文探针字符集
     对可缩放 `sans-serif` 排序取候选，系统没有覆盖字体时追加通用 `sans-serif` 兜底；
   - Android（`SystemFonts_android.cpp`）：依次尝试 `/system/fonts`（以及 `/product/fonts`）的
     Noto Sans CJK、Droid Sans Fallback、Roboto 常规字体。
5. 最后扫描程序目录（Android 另含外部/内部存储）下的 `fonts/` 目录补充可选字体。

系统字体路径由平台 API 以原生文件系统大小写返回，枚举与后续 FreeType 打开均走 UTF-8 原生文件流
（`TVPFontNamePathInfo::NativePath`），不经过 TVP 存储层的小写归一化与大小写无关查找；因此在区分
大小写的 macOS/Linux 文件系统上也不会因路径大小写丢失字体。Windows 与 `--default-font` 等用户路径
仍沿用原存储路径规则。

FreeType 为每个 Face 使用内存镜像，字号或光栅化选项变化时清空字形度量。重新打开本地字体时，
`cpp/core/visual/font/FontImageCache.cpp` 从已打开的文件描述符取得文件身份、大小及高精度时间，
与解析后的路径和字体映射代次一起用于复用镜像。共享缓存最多 8 项、合计 64 MiB，
超限且无法淘汰时仅由当前 Face 持有。归档、虚拟流及无法取得文件版本的流只在该 Face 内复用。
已有 Face 不会因外部文件变化自动重建。Windows 的 `font-replace-runtime` 用系统字体副本验证重新打开。

找不到任何可用字体时记录错误日志并弹出提示，要求指定 `--default-font` 或安装系统字体；不再有内置
字体兜底，也不会因缺少随包字体调用 `exit(-1)`。

## 已删除的偏好配置

`GlobalPreference.json`、`Kirikiroid2Preference.json`、`--set`、`arguments`、`keyMap`
以及全部 `ogl_*` / `GL_*` 设置已删除。旧文件如果留在磁盘上不会被读取、迁移或改写。
渲染设置只来自命令行一级参数与内建默认值。

## 独立验证

```sh
cmake -S . -B out/config-tests -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DKRKR2_BUILD_APP=OFF -DBUILD_TOOLS=OFF -DENABLE_TESTS=ON \
  -DKRKR2_TEST_SCOPE=config
cmake --build out/config-tests --parallel 4
ctest --test-dir out/config-tests --output-on-failure --no-tests=error
```

该范围只构建可写目录与宿主服务（当前 5 项测试），不配置 TJS、字体、JSON、窗口、图像或媒体模块，
也不安装 nlohmann-json。字体与消息的回归分别在 `font_candidates_tests`、
`font_system_bootstrap_tests`、`msg_i18n_tests` 与脚本渲染用例中覆盖。
