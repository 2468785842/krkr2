#pragma once

enum class TVPLogInitLevel {
    Trace,
    Debug,
    Info,
    Warn,
    Error,
    Off,
};

struct TVPLoggingOptions {
    TVPLogInitLevel level = TVPLogInitLevel::Info;
    const char *pattern = nullptr;
    const char *log_level = nullptr;
};

// Scan argv for -loglevel / --loglevel (returns nullptr if absent).
const char *TVPExtractLogLevelFromArgv(int argc, char **argv);

// 默认日志行模式；TVPLogFormatter 在无法上色时输出与之逐字节相同的纯文本。
const char *TVPDefaultLogPattern();

// Create a named spdlog logger if it does not exist yet (also called lazily
// from SpdlogSink on first log for custom categories).
void TVPEnsureSpdlogLogger(const char *name);

// Create core / tjs2 / plugin spdlog loggers (platform-specific sinks).
void TVPEnsureSpdlogLoggers(const TVPLoggingOptions &options = {});

// Register SpdlogSink for TVPLog dispatcher.
void TVPRegisterDefaultLogSinks();

// Logger setup + default sinks (typical entry-point call).
void TVPInitLogging(const TVPLoggingOptions &options = {});

// Move every logger off stdout. Required before a host takes over stdout for a
// protocol stream, otherwise log lines corrupt it. Safe to call more than once
// and before or after TVPInitLogging.
void TVPRedirectLogsToStderr();
