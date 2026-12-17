#include "TVPLog.h"
#include "TVPFileLog.h"
#include "TVPLogLevelConfig.h"

#include <cstring>
#include <mutex>
#include <string_view>
#include <vector>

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
    if(enabled || preserveDebugFile)
        TVPWriteFileLog(level, category, message);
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
