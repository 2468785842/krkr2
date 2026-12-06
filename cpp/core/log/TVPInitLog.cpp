#include "TVPInitLog.h"

#include "Colorizer.h"
#include "SpdlogSink.h"
#include "TVPLog.h"
#include "TVPLogFormatter.h"
#include "TVPLogLevelConfig.h"

#include <cstring>
#include <memory>
#include <string>

#include <spdlog/spdlog.h>
#if defined(ANDROID)
#include <spdlog/sinks/android_sink.h>
#else
// Provides both stdout_color_mt and stderr_color_sink_mt.
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/sinks/stdout_sinks.h>
#endif

namespace {

    constexpr auto kDefaultLogPattern =
        "%Y-%m-%dT%H:%M:%S.%e%z %^%-5L%$ %t --- [%n] : %v";

    // Set once a host takes over stdout. Loggers created afterwards must not be
    // born on stdout, or a single lazy category corrupts the protocol stream.
    bool stderrSinksOnly = false;

    // 宿主给了 pattern 时沿用 spdlog 的 pattern 渲染（只有一个色段，颜色由
    // sink 负责）；否则默认行交给 TVPLogFormatter，每个字段一个颜色。
    bool patternSinks = false;
    std::string patternText;

    spdlog::level::level_enum toSpdlogInitLevel(const TVPLogInitLevel level) {
        switch(level) {
            case TVPLogInitLevel::Trace:
                return spdlog::level::trace;
            case TVPLogInitLevel::Debug:
                return spdlog::level::debug;
            case TVPLogInitLevel::Info:
                return spdlog::level::info;
            case TVPLogInitLevel::Warn:
                return spdlog::level::warn;
            case TVPLogInitLevel::Error:
                return spdlog::level::err;
            case TVPLogInitLevel::Off:
                return spdlog::level::off;
        }
        return spdlog::level::info;
    }

#if !defined(ANDROID)
    std::shared_ptr<spdlog::sinks::sink> makeConsoleSink(const bool useStderr) {
        if(patternSinks) {
            if(useStderr)
                return std::make_shared<spdlog::sinks::stderr_color_sink_mt>();
            return std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
        }
        if(useStderr)
            return std::make_shared<spdlog::sinks::stderr_sink_mt>();
        return std::make_shared<spdlog::sinks::stdout_sink_mt>();
    }

    void applyFormatter(const std::shared_ptr<spdlog::logger> &logger) {
        if(patternSinks)
            logger->set_pattern(patternText);
        else
            logger->set_formatter(std::make_unique<TVPLogFormatter>());
    }
#endif

} // namespace

const char *TVPDefaultLogPattern() { return kDefaultLogPattern; }

#if defined(ANDROID)
// logcat tag: KrKr2 + capitalized category, e.g. core -> KrKr2Core, tjs2 ->
// KrKr2Tjs2
static std::string makeAndroidLogTag(const char *name) {
    if(!name || *name == '\0')
        return "KrKr2";
    std::string tag = "KrKr2";
    tag += static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    tag += name + 1;
    return tag;
}
#endif

void TVPEnsureSpdlogLogger(const char *name) {
    if(!name || spdlog::get(name))
        return;

#if defined(ANDROID)
    spdlog::android_logger_mt(name, makeAndroidLogTag(name));
#else
    auto logger = std::make_shared<spdlog::logger>(
        name, makeConsoleSink(stderrSinksOnly));
    applyFormatter(logger);
    spdlog::register_logger(logger);
#endif
    TVPApplySpdlogLoggerLevel(name);
}

TVPLogLevel initLevelToLogLevel(const TVPLogInitLevel level) {
    switch(level) {
        case TVPLogInitLevel::Trace:
            return TVPLogLevel::Trace;
        case TVPLogInitLevel::Debug:
            return TVPLogLevel::Debug;
        case TVPLogInitLevel::Info:
            return TVPLogLevel::Info;
        case TVPLogInitLevel::Warn:
            return TVPLogLevel::Warn;
        case TVPLogInitLevel::Error:
            return TVPLogLevel::Error;
        case TVPLogInitLevel::Off:
            return TVPLogLevel::Fatal;
    }
    return TVPLogLevel::Info;
}

const char *TVPExtractLogLevelFromArgv(const int argc, char **argv) {
    for(int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if(!arg)
            continue;
        if(std::strncmp(arg, "-loglevel=", 10) == 0)
            return arg + 10;
        if(std::strncmp(arg, "--loglevel=", 11) == 0)
            return arg + 11;
        if((std::strcmp(arg, "-loglevel") == 0 ||
            std::strcmp(arg, "--loglevel") == 0) &&
           i + 1 < argc)
            return argv[++i];
    }
    return nullptr;
}

void TVPEnsureSpdlogLoggers(const TVPLoggingOptions &options) {
    static bool initialized = false;
    if(initialized)
        return;
    initialized = true;

    spdlog::set_level(toSpdlogInitLevel(options.level));

    patternSinks = options.pattern != nullptr;
    patternText = patternSinks ? options.pattern : kDefaultLogPattern;
    if(patternSinks) {
        // 宿主自己管布局；此时消息里的 ANSI 会原样落进 pattern sink，所以在
        // pattern 模式下关闭消息级上色。
        TVPSetLogColorEnabled(false);
        spdlog::set_pattern(patternText);
    } else {
        TVPDetectLogColor(stderrSinksOnly);
    }

    // 默认 logger 必须先存在；其余类别在首次写入时创建（见 TVPLog.h），颜色与
    // 级别在创建时应用。
    TVPEnsureSpdlogLogger("core");
    spdlog::set_default_logger(spdlog::get("core"));
}

void TVPRegisterDefaultLogSinks() {
    static bool registered = false;
    if(registered)
        return;
    registered = true;

    TVPRegisterLogSink(std::make_unique<SpdlogSink>());
}

void TVPInitLogging(const TVPLoggingOptions &options) {
    TVPEnsureSpdlogLoggers(options);
    if(options.log_level)
        TVPApplyLogLevelSpec(options.log_level,
                             initLevelToLogLevel(options.level));
    TVPRegisterDefaultLogSinks();
}

void TVPRedirectLogsToStderr() {
#if defined(ANDROID)
    // Logcat is the only sink on Android; stdout is never a protocol stream.
    return;
#else
    stderrSinksOnly = true;
    if(!patternSinks)
        TVPDetectLogColor(true);

    // 遍历实际存在的 logger，而不是维护一份类别名单：插件或宿主定义的自定义
    // 类别即使已经懒创建过，也会跟着换到 stderr。apply_all 持有 spdlog 注册表
    // 锁，回调里只能改传进来的 logger，不能再调 spdlog::get。
    spdlog::apply_all([](const std::shared_ptr<spdlog::logger> &logger) {
        auto &sinks = logger->sinks();
        sinks.clear();
        sinks.push_back(makeConsoleSink(true));
        applyFormatter(logger);
    });
#endif
}
