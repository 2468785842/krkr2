# 日志输出

统一日志从 `TVPLog` 分发到 `ITVPSink`，默认的 `SpdlogSink` 再按类别写进 spdlog
logger（`core` / `tjs2` / `plugin` / `engine` / `exception`，以及首次写入时懒创建的
自定义类别）。控制台 sink 由 `TVPInitLog.cpp` 创建；Android 控制台使用 Logcat。启用文件记录后，所有经过 `TVPLog` 的分类共用独立的 spdlog 轮转文件 sink。

## 行格式

默认行由 `TVPLogFormatter` 渲染，与 `TVPDefaultLogPattern()` 的 pattern 文本逐字节
一致（Windows 是 CRLF）：

```
2026-12-06T15:14:35.123+08:00 I     4242 --- [core] : opened data.xp3
```

字段依次是本地时间（含 3 位毫秒与时区偏移）、单字符级别（`%-5L`）、线程 id、类别、
消息。`--loglevel=LEVEL` / `-loglevel LEVEL` 只改级别过滤，标题栏与命令行的其它
写法见[桌面命令行](desktop-cli.md)。

## 多色

`TVPLogFormatter` 给时间（灰）、级别、线程 id（青）、类别分别上色，消息保持
默认色。级别色：trace 灰、debug 青、info 绿、warn 亮黄、error 亮红、critical 白字红底。
类别颜色由 `TVP_DEFINE_LOG_CATEGORY` 声明并在首次使用时登记：

| 类别 | 颜色 |
|---|---|
| `core` | 亮青 |
| `tjs2` | 亮蓝 |
| `plugin` | 亮品红 |
| `engine` | 亮绿 |
| `exception` | 亮红 |
| 未登记的类别 | 品红 |

新增模块按同一形状声明，颜色只影响类别字段：

```cpp
TVP_DEFINE_LOG_CATEGORY(Movie, "movie", TVPLogColor::BrightYellow);
```

spdlog 自带的 pattern 只能包一个 `%^...%$` 色段且颜色固定为级别色，所以这里不用
pattern，而是由 formatter 自己写 ANSI 转义。类别颜色在格式化时查表，因此
`TVPInitLogging()` 之后才首次使用的类别也能拿到自己的颜色；关闭上色时不做这次查询。

上色由 `Colorizer.cpp` 判定，`TVPDetectLogColor(useStderr)` 每次按目标流重新计算：

- 环境变量 `NO_COLOR` 非空（见 <https://no-color.org>）时关闭。
- 目标流不是 TTY 时关闭；日志被重定向到文件或管道（smoke 脚本、CI、`--rpc=stdio`
  的协议流）时因此自动退化为纯文本。
- Windows 还要能打开 `ENABLE_VIRTUAL_TERMINAL_PROCESSING`；老控制台打不开就保持
  纯文本，不会把转义序列原样打出来。Linux/macOS 另外要求 `TERM` 非空且不是 `dumb`。

`TVPRedirectLogsToStderr()` 把日志移到 stderr 时会重新判定，避免按 stdout 的结论
给管道写转义序列。`TVPColorize()` 在关闭上色时原样返回，调用点可以无条件拼接：

```cpp
G_CoreLog.warn("missing {} ({})", TVPColorize(name, TVPLogColor::Yellow), reason);
```

宿主如果通过 `TVPLoggingOptions::pattern` 指定了自己的 pattern（例如 `tools/xp3`
的 `"%^%v%$"`），日志改回 spdlog 的 pattern 渲染，此时只有一个色段（级别色），
消息级上色关闭，避免 ANSI 落进 pattern sink。

## 文件日志

桌面运行时默认开启文件记录；`--log-file` 作为显式开关保留。诊断一次问题时，建议指定一个新的空目录，
避免把以前运行的日志一起打包。

```sh
krkr2 --game /games/example --log-dir ./logs/run-01 --export-logs ./run-01.zip
krkr2 --game /games/example --headless --frames 600 --log-max-size 20 --log-max-files 3
```

| 参数 | 行为 |
|---|---|
| `--log-file` | 兼容保留的显式开关；桌面默认已开启，无需传入 |
| `--log-dir DIR` | 指定本地目录并开启写入，相对路径按启动时工作目录解析 |
| `--log-max-size MB` | 每个文件的轮转阈值，单位 MiB，默认 10，范围 1–1024 |
| `--log-max-files N` | 保留的历史文件数，默认 5，范围 1–100，不含当前文件 |
| `--export-logs FILE.zip` | 开启记录，退出时创建新的诊断包，目标文件不能已存在 |

桌面入口默认向引擎传入 `-forcelog=yes`；单独设置大小或份数只调整已开启日志的轮转参数。
原有 `-forcelog=yes` 追加到现有文件，
`-forcelog=clear` 清除当前文件与配置范围内的轮转文件后开始写入。
显式使用脚本 `Debug.startLogToFile()` 或错误处理仍可触发/恢复写入。可用 `-logerror=no` 禁止错误时自动开启，
或用 `-logerror=clear` 在因错误首次开启时清理。已在记录时重复调用不会再次截断。

内存日志历史由 `cpp/core/log/TVPLog.cpp` 用 spdlog 的 `log_msg` 与
`ringbuffer_sink` 记录最近 2048 条日志，并按 `TVPDefaultLogPattern()` 格式化后提供给 `Debug.getLastLog()`
与 `System.getAboutString()` 的附加日志；Warn 及以上级别单独保留最近 2048 条
作为重要日志。`cpp/core/utils/DebugIntf.cpp` 只保留脚本回调、宿主控制台事件和
`Debug.logLocation`，不再自行拼时间或级别标记。开启文件时按记录自身的时间、
线程、级别和类别回放重要日志与最近 100 条记录，同一记录只写一次，回放不会再次
触发脚本事件。普通分类遵循 `--loglevel` 过滤，脚本 Debug 消息即使被控制台过滤
仍写入已开启的文件和历史。直接写 stdout、stderr 或 Logcat 的第三方输出不在
收集范围内。

`cpp/core/log/TVPFileLog.cpp` 用 UTF-8 纯文本写入 `krkr.console.log`，
轮转文件从 `krkr.console.1.log` 开始编号。追加时遇到旧版 UTF-16LE BOM，
先将旧文件改名为 `krkr.console.log.utf16`，同名时追加序号。
常规记录每 3 秒刷新，错误、致命消息、引擎错误处理及关闭时立即刷新。
Windows 的 x64 静态库配置启用 `SPDLOG_WCHAR_FILENAMES`，使用自定义 triplet
时也需让 spdlog 库和调用方采用一致的宽路径 ABI。

## 诊断包

桌面 SDL3 和 headless 在运行结束或通过 `TVPExitApplication` 退出时关闭文件，
再由 `TVPLogArchive.cpp` 用 libarchive 分块写入临时 ZIP，成功后重命名。
压缩同步发生在退出阶段。导出失败向 stderr 报错并保留已有非零退出码，
原退出码为 0 时改为 1。进程被强杀或引擎尚未开启日志就失败时无法保证生成诊断包。

- `manifest.json` 记录引擎版本、配置时的 Git 修订、平台与架构、构建配置、
  SDL 版本、宿主模式、耗时、退出码和日志等级参数。设备或窗口已创建时还记录
  GPU 名称、驱动、后端以及可用的窗口和显示器像素尺寸。
- `logs/` 只收录最后一个日志目录下的当前文件和配置范围内的轮转文件，
  不扫描其他文件，不包含旧 UTF-16 备份、存档或游戏资源。

**分享前请检查日志正文。** 脚本和引擎输出可能含本机路径、用户名或游戏文本。
运行时不会自动上传诊断包。Android 保留原有脚本和引擎选项入口，桌面导出参数不属于 Android 设置页。

## 验证

`tests/unit/core/log/log_format_test.cpp` 用 `pattern_formatter` 对照纯文本、
检查剥掉转义后文本不变、各级别与类别色码。终端里的实际观感需要人工在控制台跑一次；
CTest 的 stdout 是管道，只覆盖纯文本路径。

`tests/unit/core/log/file_log_test.cpp` 覆盖多线程写入、级别过滤、旧文件迁移、
打开失败后重试、轮转与 ZIP 解压核对。桌面参数边界见
`tests/unit/core/host/launch/launch_parser_test.cpp`。
