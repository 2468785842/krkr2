#include "TVPLog.h"
#include "TVPFileLog.h"
#include "TVPInitLog.h"
#include "TVPLogLevelConfig.h"

#include <cstring>
#include <memory>
#include <mutex>
#include <string_view>
#include <vector>

#include <spdlog/details/log_msg_buffer.h>
#include <spdlog/sinks/ringbuffer_sink.h>

namespace {

    struct CategoryEntry {
        const char *name;
        TVPLogColor color;
    };

    std::mutex &CategoryMutex() {
        static std::mutex mutex;
        return mutex;
    }

    std::vector<CategoryEntry> &Categories() {
        static std::vector<CategoryEntry> categories;
        return categories;
    }

    constexpr TVPLogColor kUnknownCategoryColor = TVPLogColor::Magenta;

    std::vector<std::unique_ptr<ITVPSink>> &TVPLogSinks() {
        static std::vector<std::unique_ptr<ITVPSink>> sinks;
        return sinks;
    }

    constexpr std::size_t kMemoryLogCapacity = 2048;

    struct MemoryLogHistory {
        std::mutex mutex;
        std::unique_ptr<spdlog::sinks::ringbuffer_sink_mt> recent;
        std::unique_ptr<spdlog::sinks::ringbuffer_sink_mt> important;

        MemoryLogHistory() { Reset(); }

        void Reset() {
            recent = std::make_unique<spdlog::sinks::ringbuffer_sink_mt>(
                kMemoryLogCapacity);
            important = std::make_unique<spdlog::sinks::ringbuffer_sink_mt>(
                kMemoryLogCapacity);
            recent->set_pattern(TVPDefaultLogPattern());
            important->set_pattern(TVPDefaultLogPattern());
        }
    };

    MemoryLogHistory &LogHistory() {
        // 进程生命周期内常驻，避免静态析构后仍有 TVPLog 调用。
        static auto *history = new MemoryLogHistory;
        return *history;
    }

    spdlog::level::level_enum ToSpdlogLevel(const TVPLogLevel level) {
        switch(level) {
            case TVPLogLevel::Trace:
                return spdlog::level::trace;
            case TVPLogLevel::Debug:
                return spdlog::level::debug;
            case TVPLogLevel::Info:
                return spdlog::level::info;
            case TVPLogLevel::Warn:
                return spdlog::level::warn;
            case TVPLogLevel::Error:
                return spdlog::level::err;
            case TVPLogLevel::Fatal:
                return spdlog::level::critical;
        }
        return spdlog::level::info;
    }

    void RecordLogHistory(const TVPLogLevel level, const char *category,
                          const std::string &message) {
        if(!category)
            category = "core";
        spdlog::details::log_msg record(
            spdlog::string_view_t(category, std::strlen(category)),
            ToSpdlogLevel(level),
            spdlog::string_view_t(message.data(), message.size()));
        auto &history = LogHistory();
        std::lock_guard<std::mutex> lock(history.mutex);
        history.recent->log(record);
        if(level >= TVPLogLevel::Warn)
            history.important->log(record);
    }

    std::string JoinFormattedLines(const std::vector<std::string> &lines) {
        std::string text;
        for(const auto &line : lines)
            text += line;
        return text;
    }

    bool SameRecord(const spdlog::details::log_msg_buffer &left,
                    const spdlog::details::log_msg_buffer &right) {
        return left.time == right.time && left.thread_id == right.thread_id &&
            left.level == right.level &&
            left.logger_name == right.logger_name &&
            left.payload == right.payload;
    }

} // namespace

void TVPRegisterLogCategory(const char *name, const TVPLogColor color) {
    if(!name || !*name)
        return;
    std::lock_guard<std::mutex> lock(CategoryMutex());
    for(const auto &entry : Categories()) {
        if(std::strcmp(entry.name, name) == 0)
            return;
    }
    Categories().push_back({ name, color });
}

TVPLogColor TVPLogCategoryColor(const std::string_view name) {
    std::lock_guard<std::mutex> lock(CategoryMutex());
    for(const auto &entry : Categories()) {
        if(name == entry.name)
            return entry.color;
    }
    return kUnknownCategoryColor;
}

void TVPLog(TVPLogLevel level, const char *category, const std::string &message,
            bool preserveDebugFile) {
    if(!category)
        category = "core";
    const bool enabled = TVPIsLogEnabled(level, category);
    if(enabled || preserveDebugFile) {
        RecordLogHistory(level, category, message);
        TVPWriteFileLog(level, category, message);
    }
    if(!enabled)
        return;

    for(const auto &sink : TVPLogSinks()) {
        if(sink)
            sink->write(level, category, message);
    }
}

void TVPRegisterLogSink(std::unique_ptr<ITVPSink> sink) {
    if(sink)
        TVPLogSinks().push_back(std::move(sink));
}

void TVPUnregisterAllLogSinks() { TVPLogSinks().clear(); }

std::string TVPGetRecentLogText(const std::size_t maxCount) {
    if(maxCount == 0)
        return {};
    std::vector<std::string> lines;
    {
        auto &history = LogHistory();
        std::lock_guard<std::mutex> lock(history.mutex);
        lines = history.recent->last_formatted(maxCount);
    }
    return JoinFormattedLines(lines);
}

std::string TVPGetImportantLogText() {
    std::vector<std::string> lines;
    {
        auto &history = LogHistory();
        std::lock_guard<std::mutex> lock(history.mutex);
        lines = history.important->last_formatted();
    }
    return JoinFormattedLines(lines);
}

void TVPReplayLogHistoryToFile(const std::size_t recentCount) {
    std::vector<spdlog::details::log_msg_buffer> records;
    {
        auto &history = LogHistory();
        std::lock_guard<std::mutex> lock(history.mutex);
        const auto important = history.important->last_raw();
        const auto recent = recentCount == 0
            ? std::vector<spdlog::details::log_msg_buffer>{}
            : history.recent->last_raw(recentCount);
        std::size_t importantIndex = 0;
        std::size_t recentIndex = 0;
        while(importantIndex < important.size() ||
              recentIndex < recent.size()) {
            if(recentIndex >= recent.size()) {
                records.push_back(important[importantIndex++]);
            } else if(importantIndex >= important.size()) {
                records.push_back(recent[recentIndex++]);
            } else if(SameRecord(important[importantIndex],
                                 recent[recentIndex])) {
                records.push_back(recent[recentIndex++]);
                ++importantIndex;
            } else if(important[importantIndex].time <
                      recent[recentIndex].time) {
                records.push_back(important[importantIndex++]);
            } else {
                records.push_back(recent[recentIndex++]);
            }
        }
    }
    for(const auto &record : records)
        TVPWriteFileLogRecord(record);
}

void TVPClearLogHistory() {
    auto &history = LogHistory();
    std::lock_guard<std::mutex> lock(history.mutex);
    history.Reset();
}
