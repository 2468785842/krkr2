#include "TVPLogFormatter.h"

#include "Colorizer.h"
#include "TVPLog.h"

#include <spdlog/details/os.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace {

    using Buffer = spdlog::memory_buf_t;
    using View = spdlog::string_view_t;

    void AppendPlain(Buffer &dest, const View text) {
        dest.append(text.data(), text.data() + text.size());
    }

    void AppendColored(Buffer &dest, const View text,
                       const TVPLogColor foreground) {
        if(!TVPLogColorEnabled()) {
            AppendPlain(dest, text);
            return;
        }
        char escape[8] = { '\x1b', '[' };
        const int length = std::snprintf(escape + 2, sizeof(escape) - 2, "%dm",
                                         static_cast<int>(foreground));
        AppendPlain(dest, View(escape, 2 + static_cast<size_t>(length)));
        AppendPlain(dest, text);
        AppendPlain(dest, View("\x1b[0m", 4));
    }

    void AppendColored(Buffer &dest, const View text,
                       const TVPLogColor foreground,
                       const TVPLogColor background) {
        if(!TVPLogColorEnabled()) {
            AppendPlain(dest, text);
            return;
        }
        char escape[16] = { '\x1b', '[' };
        const int length = std::snprintf(escape + 2, sizeof(escape) - 2,
                                         "%d;%dm", static_cast<int>(foreground),
                                         static_cast<int>(background) + 10);
        AppendPlain(dest, View(escape, 2 + static_cast<size_t>(length)));
        AppendPlain(dest, text);
        AppendPlain(dest, View("\x1b[0m", 4));
    }

    TVPLogColor LevelColor(const spdlog::level::level_enum level) {
        switch(level) {
            case spdlog::level::trace:
                return TVPLogColor::BrightBlack;
            case spdlog::level::debug:
                return TVPLogColor::Cyan;
            case spdlog::level::info:
                return TVPLogColor::Green;
            case spdlog::level::warn:
                return TVPLogColor::BrightYellow;
            case spdlog::level::err:
                return TVPLogColor::BrightRed;
            case spdlog::level::critical:
                return TVPLogColor::BrightWhite;
            case spdlog::level::off:
                break;
        }
        return TVPLogColor::White;
    }

    // 与 pattern 的 %Y-%m-%dT%H:%M:%S.%e%z 逐字节一致：本地时间、3 位毫秒、
    // 带冒号的时区偏移。
    void AppendTimestamp(Buffer &dest,
                         const spdlog::log_clock::time_point &now) {
        char base[32];
        const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
        const std::tm tm = spdlog::details::os::localtime(seconds);
        const size_t baseLength =
            std::strftime(base, sizeof(base), "%Y-%m-%dT%H:%M:%S", &tm);

        long long millis =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                now.time_since_epoch())
                .count() %
            1000;
        if(millis < 0)
            millis += 1000;
        const int offset = spdlog::details::os::utc_minutes_offset(tm);
        const int absolute = std::abs(offset);

        char text[64];
        const int length = std::snprintf(
            text, sizeof(text), "%.*s.%03d%c%02d:%02d",
            static_cast<int>(baseLength), base, static_cast<int>(millis),
            offset < 0 ? '-' : '+', absolute / 60, absolute % 60);
        if(length <= 0)
            return;
        AppendColored(
            dest,
            View(text,
                 std::min<size_t>(static_cast<size_t>(length), sizeof(text))),
            TVPLogColor::BrightBlack);
    }

    void AppendLevel(Buffer &dest, const spdlog::level::level_enum level) {
        // %L 是短名（T/D/I/W/E/C）；%l 才是全名。
        const char *name = spdlog::level::to_short_c_str(level);
        char text[16] = {};
        size_t length = std::min(std::strlen(name), sizeof(text));
        std::memcpy(text, name, length);
        // %-5L：左对齐、最少 5 列，更长的级别名不截断。
        while(length < 5)
            text[length++] = ' ';
        const View padded(text, length);
        if(level == spdlog::level::critical)
            AppendColored(dest, padded, TVPLogColor::BrightWhite,
                          TVPLogColor::Red);
        else
            AppendColored(dest, padded, LevelColor(level));
    }

    void AppendThread(Buffer &dest, const size_t threadId) {
        char text[24];
        const int length = std::snprintf(text, sizeof(text), "%zu", threadId);
        if(length <= 0)
            return;
        AppendColored(dest, View(text, static_cast<size_t>(length)),
                      TVPLogColor::Cyan);
    }

} // namespace

std::unique_ptr<spdlog::formatter> TVPLogFormatter::clone() const {
    return std::make_unique<TVPLogFormatter>();
}

void TVPLogFormatter::format(const spdlog::details::log_msg &msg,
                             spdlog::memory_buf_t &dest) {
    AppendTimestamp(dest, msg.time);
    dest.push_back(' ');
    AppendLevel(dest, msg.level);
    dest.push_back(' ');
    AppendThread(dest, msg.thread_id);
    AppendPlain(dest, View(" --- [", 6));
    if(TVPLogColorEnabled())
        AppendColored(dest, msg.logger_name,
                      TVPLogCategoryColor(std::string_view(
                          msg.logger_name.data(), msg.logger_name.size())));
    else
        AppendPlain(dest, msg.logger_name);
    AppendPlain(dest, View("] : ", 4));
    AppendPlain(dest, msg.payload);
    // 与 pattern_formatter 一致：Windows 是 CRLF，其余平台是 LF。
    const std::string_view eol = spdlog::details::os::default_eol;
    AppendPlain(dest, View(eol.data(), eol.size()));
}
