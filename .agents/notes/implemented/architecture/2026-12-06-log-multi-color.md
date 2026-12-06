多色日志行与颜色判定

Status: implemented

## 问题

引擎默认日志行只有一个色段（级别），其余字段（时间、线程、类别）无法区分。原因是
spdlog 的 pattern 每行只能表达一个 `%^...%$` 色段，颜色固定取该条日志的级别色；
直接往消息里塞 ANSI 又会在 Windows 控制台和重定向输出里变成乱码。

## 证据

- spdlog 1.17 的 `log_msg` 只有一对 `color_range_start`/`color_range_end`
  （`out/windows/debug/vcpkg_installed/x64-windows-static-md/include/spdlog/details/
  log_msg.h:29-30`），pattern formatter 的 `%^`/`%$` 分别写这两个字段
  （同目录 `pattern_formatter-inl.h:636-652`），没有第二个色段的语法。
- Windows 的 `stdout_color_sink_mt` 是 `wincolor_sink`，用
  `SetConsoleTextAttribute` 上色并原样写出字节（`wincolor_sink-inl.h:51-74`、
  `133-151`），不解析 ANSI；`color_mode::automatic` 下非控制台时连级别色也不写
  （`101-111`）。
- 参考实现对拍：`external/Ciallang/src/common/Colorizer.cpp` 的做法是全局开关 +
  `isatty`/`NO_COLOR` 判定，只在可上色时把转义拼进字符串。
- 默认 pattern 的 `%z` 在 spdlog 1.17 输出 `+08:00`（带冒号，
  `pattern_formatter-inl.h:525-549`），Windows 行尾是 CRLF（`SPDLOG_EOL`）。

## 决定

- 新增 `cpp/core/log/Colorizer.{h,cpp}`：`TVPLogColor`（16 色 SGR，背景码 +10）、
  `TVPDetectLogColor(useStderr)`（`NO_COLOR`、TTY、Windows 尝试打开
  `ENABLE_VIRTUAL_TERMINAL_PROCESSING`）、`TVPColorize()`。
- 新增 `cpp/core/log/TVPLogFormatter.{h,cpp}`：默认行由它渲染，时间（灰）、级别
  （trace 灰 / debug 青 / info 绿 / warn 亮黄 / error 亮红 / critical 白字红底）、
  线程 id（青）、类别（按登记颜色）分别上色；不可上色时输出与
  `TVPDefaultLogPattern()` 逐字节相同的纯文本（含 CRLF 与 `%z` 写法）。
- 类别颜色跟着定义走：`TVP_DEFINE_LOG_CATEGORY(Name, "name", TVPLogColor::X)` 三参，
  首次构造时经 `TVPRegisterLogCategory()` 登记；`TVPLogCategoryColor()` 在格式化
  时查表（关闭上色时跳过），未登记类别用品红。内建配色 core 亮青、tjs2 亮蓝、
  plugin 亮品红、engine 亮绿、exception 亮红。
- `TVPInitLog.cpp`：默认走普通 sink + `TVPLogFormatter`；宿主给了
  `TVPLoggingOptions::pattern`（`tools/xp3` 用 `%^%v%$`）时保留 spdlog pattern 路径
  并关闭消息级上色。`TVPRedirectLogsToStderr()` 换 sink 后按 stderr 重新判定颜色，
  管道场景因此仍是纯文本。
- 不再维护类别名单：初始化只保证默认 logger `core` 存在，其余类别首次写入时懒创建；
  重定向与级别同步改用 `spdlog::apply_all`，因此重定向前已创建的插件/自定义类别
  也会跟着换 sink、跟着应用 `-loglevel` 的类别级别。两者都在 `apply_all` 回调里
  直接操作传入的 logger，不回调 `spdlog::get`（注册表锁不可重入）。
- 关闭上色时 `TVPColorize` 原样返回，调用点可以无条件拼接消息片段。

## 验证

- `cmake --build --preset "Windows Debug Build"`：通过（应用、工具与全部测试目标）。
- `ctest --test-dir out/windows/debug --output-on-failure --no-tests=error`：
  207 项通过；`tests/unit-tests/core/log/log_format_test.cpp` 6 个用例，用
  `pattern_formatter` 对照 trace..critical 的纯文本、校验剥掉转义后文本不变、
  critical 背景色、`TVPColorize` 开关，以及按类别取色与未登记类别的默认色。
- `-loglevel=engine:error` 的 headless 实跑里 `[engine]` 行全部被过滤、`[core]`
  行保留，说明懒创建后类别级别仍生效；同次实跑 stderr 无 ESC 字节。
- 既有消费者不变：应用与 5 个测试宿主仍通过 `TVPInitLogging()`，`xp3.exe` 仍用
  pattern 模式。

## 未验证

- 终端里的实际观感：CTest 的 stdout 是管道，只覆盖纯文本路径；Windows 控制台打开
  VT 后的真实颜色、Linux/macOS 的 `TERM` 分支都需要人工跑一次。
- Android 只走 logcat sink，本次未编译验证。

## 备选

- 只调 pattern（单色段）零代码，但无法给多个字段上色。
- 消息里直接写 ANSI 会让重定向日志和 `--rpc=stdio` 的协议流带转义，已排除。
