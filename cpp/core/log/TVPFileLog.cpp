#include "TVPFileLog.h"
#include "TVPInitLog.h"
#include <krkr2/BuildInfo.hpp>
#include <krkr2/Version.hpp>
#include <nlohmann/json.hpp>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/details/periodic_worker.h>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <string_view>
#include <utility>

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

    std::string jsonField(const nlohmann::json &info, const char *key) {
        if(!info.is_object())
            return {};
        const auto it = info.find(key);
        if(it == info.end() || it->is_null())
            return {};
        if(it->is_string())
            return it->get<std::string>();
        if(it->is_primitive())
            return it->dump();
        return {};
    }

    void appendPart(std::string &result, std::string_view part) {
        if(part.empty())
            return;
        if(!result.empty())
            result.push_back(' ');
        result.append(part.data(), part.size());
    }

    void appendHeaderRow(std::string &header, std::string_view label,
                         std::string_view value) {
        header.append(label.data(), label.size());
        if(label.size() < 17)
            header.append(17 - label.size(), ' ');
        else
            header.push_back(' ');
        header.append(value.data(), value.size());
        header.push_back('\n');
    }

    std::string buildLogHeader() {
        const auto info =
            nlohmann::json::parse(krkr2::build::Json(), nullptr, false);
        const auto field = [&info](const char *key) {
            return jsonField(info, key);
        };
        std::string version(krkr2::build::Version);
        if(version.empty())
            version = field("version");
        const auto commit = field("commit");
        const auto buildId = field("build_id");
        const auto configuration = field("configuration");
        std::string target;
        appendPart(target, field("target_os"));
        appendPart(target, field("target_arch"));
        std::string host;
        appendPart(host, field("host_os"));
        appendPart(host, field("host_arch"));
        std::string compiler;
        appendPart(compiler, field("compiler"));
        appendPart(compiler, field("compiler_version"));
        std::string standard = field("cpp_standard");
        if(!standard.empty() && standard.front() >= '0' &&
           standard.front() <= '9') {
            std::string digits;
            for(const char value : standard) {
                if(value < '0' || value > '9') {
                    digits.clear();
                    break;
                }
                digits.push_back(value);
            }
            if(!digits.empty())
                standard = "C++" + digits;
        }
        const auto cmake = field("cmake_version");
        const auto ndk = field("ndk_version");

        std::string header = "================ KRKR2 ================\n";
        appendHeaderRow(header, "Version",
                        version.empty() ? "unknown" : version);
        appendHeaderRow(header, "Git Commit",
                        commit.empty() ? "unknown" : commit);
        appendHeaderRow(header, "Build ID",
                        buildId.empty() ? "unknown" : buildId);
        appendHeaderRow(header, "Configuration",
                        configuration.empty() ? "unknown" : configuration);
        header.push_back('\n');
        if(!target.empty())
            appendHeaderRow(header, "Target", target);
        if(!host.empty())
            appendHeaderRow(header, "Build Host", host);
        if(!compiler.empty())
            appendHeaderRow(header, "Compiler", compiler);
        if(!standard.empty())
            appendHeaderRow(header, "C++ Standard", standard);
        if(!cmake.empty())
            appendHeaderRow(header, "CMake", cmake);
        if(!ndk.empty())
            appendHeaderRow(header, "NDK", ndk);
        header += "=======================================\n";
        return header;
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
        {
            std::ofstream header(path, std::ios::binary | std::ios::app);
            header.exceptions(std::ios::failbit | std::ios::badbit);
            const auto text = buildLogHeader();
            header.write(text.data(),
                         static_cast<std::streamsize>(text.size()));
            header.close();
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
