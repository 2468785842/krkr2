# 日志输出

统一日志从 `TVPLog` 分发到 `ITVPSink`，默认的 `SpdlogSink` 再按类别写进 spdlog
logger（`core` / `tjs2` / `plugin` / `engine` / `exception`，以及首次写入时懒创建的
自定义类别）。控制台 sink 由 `TVPInitLog.cpp` 创建；Android 只有 logcat sink。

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

## 验证

`tests/unit-tests/core/log/log_format_test.cpp` 用 `pattern_formatter` 对照纯文本、
检查剥掉转义后文本不变、各级别与类别色码。终端里的实际观感需要人工在控制台跑一次；
CTest 的 stdout 是管道，只覆盖纯文本路径。
