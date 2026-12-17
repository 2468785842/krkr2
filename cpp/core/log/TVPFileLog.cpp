#include "TVPFileLog.h"
#include "TVPInitLog.h"
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/details/periodic_worker.h>
#include <atomic>
#include <fstream>
#include <mutex>
#include <cstdio>

namespace {
    namespace fs = std::filesystem;
    using Sink = spdlog::sinks::rotating_file_sink_mt;
    std::atomic<bool> enabled{ false };
    struct FileLog {
        std::mutex mutex;
        std::unique_ptr<Sink> sink;
        std::vector<fs::path> files;
        std::unique_ptr<spdlog::details::periodic_worker> worker;

        void fail(const std::exception &error) {
            enabled.store(false);
            sink.reset();
            // 不经 TVPLog 报告自身错误，避免递归。
            std::fprintf(stderr, "krkr2 file log: %s\n", error.what());
        }
        void flush() {
            try {
                if(sink)
                    sink->flush();
            } catch(const std::exception &e) {
                fail(e);
            }
        }
    };
    FileLog &state() {
        static FileLog log;
        return log;
    }

    spdlog::filename_t filename(const fs::path &path) {
#ifdef SPDLOG_WCHAR_FILENAMES
        return path.wstring();
#else
        return path.u8string();
#endif
    }

    std::string plainText(const std::string &text) {
        std::string result;
        for(size_t i = 0; i < text.size(); ++i) {
            if(text[i] == '\033' && i + 1 < text.size() && text[i + 1] == '[') {
                i += 2;
                while(i < text.size() && (text[i] < '@' || text[i] > '~'))
                    ++i;
            } else
                result += text[i];
        }
        return result;
    }
} // namespace

bool TVPStartFileLog(const fs::path &directory, bool clear,
                     TVPFileLogOptions options) {
    auto &log = state();
    std::lock_guard lock(log.mutex);
    enabled.store(false);
    log.sink.reset();
    log.files.clear();
    if(directory.empty() || !options.maxBytes || options.backups > 100)
        return false;
    try {
        auto root = fs::absolute(directory);
        fs::create_directories(root);
        const auto path = root / "krkr.console.log";
        std::vector<fs::path> files{ path };
        for(size_t i = 1; i <= options.backups; ++i)
            files.push_back(root /
                            ("krkr.console." + std::to_string(i) + ".log"));
        for(const auto &file : files) {
            if(fs::is_symlink(file) ||
               (fs::exists(file) && !fs::is_regular_file(file)))
                throw std::runtime_error("invalid log file");
        }
        if(clear) {
            for(const auto &file : files)
                fs::remove(file);
        } else if(fs::exists(path)) {
            std::ifstream old(path, std::ios::binary);
            if(!old)
                throw std::runtime_error("cannot inspect existing log");
            // 旧 DebugIntf 输出带 BOM 的 UTF-16，不能追加 UTF-8。
            if(old.get() == 0xff && old.get() == 0xfe) {
                old.close();
                auto legacy = path;
                legacy += ".utf16";
                for(size_t i = 1; fs::exists(legacy); ++i)
                    legacy = fs::u8path(path.u8string() + ".utf16." +
                                        std::to_string(i));
                fs::rename(path, legacy);
            }
        }
        auto sink = std::make_unique<Sink>(filename(path), options.maxBytes,
                                           options.backups);
        sink->set_pattern(TVPDefaultLogPattern());
        if(!log.worker)
            log.worker = std::make_unique<spdlog::details::periodic_worker>(
                [&log] {
                    std::lock_guard guard(log.mutex);
                    log.flush();
                },
                std::chrono::seconds(3));
        log.files = std::move(files);
        log.sink = std::move(sink);
        enabled.store(true);
        return true;
    } catch(const std::exception &e) {
        log.fail(e);
        return false;
    }
}

void TVPWriteFileLog(TVPLogLevel level, const char *category,
                     const std::string &message) {
    if(!enabled.load())
        return;
    auto &log = state();
    std::lock_guard lock(log.mutex);
    if(!log.sink)
        return;
    try {
        const auto text = plainText(message);
        static constexpr spdlog::level::level_enum levels[] = {
            spdlog::level::trace, spdlog::level::debug, spdlog::level::info,
            spdlog::level::warn,  spdlog::level::err,   spdlog::level::critical
        };
        log.sink->log(spdlog::details::log_msg(
            category, levels[static_cast<size_t>(level)], text));
        if(level >= TVPLogLevel::Error)
            log.flush();
    } catch(const std::exception &e) {
        log.fail(e);
    }
}
void TVPWriteFileLogRecord(const spdlog::details::log_msg &record) {
    if(!enabled.load())
        return;
    auto &log = state();
    std::lock_guard lock(log.mutex);
    if(!log.sink)
        return;
    try {
        const auto payload =
            std::string(record.payload.data(), record.payload.size());
        const auto text = plainText(payload);
        spdlog::details::log_msg message(
            record.time, record.source, record.logger_name, record.level, text);
        message.thread_id = record.thread_id;
        log.sink->log(message);
        if(record.level >= spdlog::level::err)
            log.flush();
    } catch(const std::exception &e) {
        log.fail(e);
    }
}
void TVPFlushFileLog() {
    auto &log = state();
    std::lock_guard lock(log.mutex);
    log.flush();
}
bool TVPIsFileLogEnabled() { return enabled.load(); }

namespace {
    std::vector<fs::path> closeLog(bool takeFiles) {
        auto &log = state();
        // 在锁外等待刷新线程结束，避免与正在取锁的回调互相等待。
        std::unique_ptr<spdlog::details::periodic_worker> worker;
        std::lock_guard lock(log.mutex);
        enabled.store(false);
        worker = std::move(log.worker);
        log.flush();
        log.sink.reset();
        if(takeFiles)
            return std::move(log.files);
        return {};
    }
} // namespace

void TVPStopFileLog() { closeLog(false); }

std::vector<fs::path> TVPFinishFileLog() { return closeLog(true); }
