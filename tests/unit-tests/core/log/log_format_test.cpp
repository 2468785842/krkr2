#include <catch2/catch_test_macros.hpp>

#include "Colorizer.h"
#include "TVPInitLog.h"
#include "TVPLog.h"
#include "TVPLogFormatter.h"

#include <spdlog/details/log_msg.h>
#include <spdlog/pattern_formatter.h>

#include <chrono>
#include <ctime>
#include <string>
#include <string_view>

namespace {

    std::string render(spdlog::formatter &formatter,
                       spdlog::details::log_msg &msg) {
        spdlog::memory_buf_t buffer;
        formatter.format(msg, buffer);
        return std::string(buffer.data(), buffer.size());
    }

    spdlog::details::log_msg makeMessage(const spdlog::level::level_enum level,
                                         const std::string_view category,
                                         const std::string_view payload,
                                         const std::time_t seconds) {
        spdlog::details::log_msg msg(
            spdlog::string_view_t(category.data(), category.size()), level,
            spdlog::string_view_t(payload.data(), payload.size()));
        msg.thread_id = 4242;
        msg.time = std::chrono::system_clock::from_time_t(seconds);
        return msg;
    }

    std::string stripEscapes(const std::string &text) {
        std::string result;
        result.reserve(text.size());
        for(size_t i = 0; i < text.size();) {
            if(text[i] == '\x1b' && i + 1 < text.size() && text[i + 1] == '[') {
                i += 2;
                while(i < text.size() && text[i] != 'm')
                    ++i;
                ++i;
                continue;
            }
            result.push_back(text[i++]);
        }
        return result;
    }

    // 全局颜色开关是进程级状态，用例之间必须恢复。
    struct ColorScope {
        bool previous{ TVPLogColorEnabled() };
        explicit ColorScope(const bool enabled) {
            TVPSetLogColorEnabled(enabled);
        }
        ~ColorScope() { TVPSetLogColorEnabled(previous); }
    };

} // namespace

TEST_CASE("plain log line matches the default pattern", "[log][format]") {
    const ColorScope color(false);
    const std::time_t seconds = 1'765'000'000;

    for(const auto level :
        { spdlog::level::trace, spdlog::level::debug, spdlog::level::info,
          spdlog::level::warn, spdlog::level::err, spdlog::level::critical }) {
        INFO("level " << static_cast<int>(level));
        auto msg =
            makeMessage(level, "tjs2", "script failed: line 12", seconds);
        spdlog::pattern_formatter reference(TVPDefaultLogPattern());
        TVPLogFormatter formatter;

        const std::string ours = render(formatter, msg);
        const std::string expected = render(reference, msg);
        CHECK(ours == expected);
    }
}

TEST_CASE("colour disabled leaves every escape out of the line",
          "[log][format]") {
    const ColorScope color(false);
    auto msg =
        makeMessage(spdlog::level::warn, "core", "retry 2 of 3", 1'765'000'000);
    TVPLogFormatter formatter;

    const std::string line = render(formatter, msg);
    CHECK(line.find('\x1b') == std::string::npos);
    CHECK(line.find(" --- [core] : retry 2 of 3") != std::string::npos);
}

TEST_CASE("colour enabled decorates fields without changing the text",
          "[log][format]") {
    const ColorScope color(true);
    TVPRegisterLogCategory("logtest-plugin", TVPLogColor::BrightMagenta);
    auto msg = makeMessage(spdlog::level::err, "logtest-plugin", "load aborted",
                           1'765'000'000);
    TVPLogFormatter formatter;
    spdlog::pattern_formatter reference(TVPDefaultLogPattern());

    const std::string colored = render(formatter, msg);
    const std::string plain = render(reference, msg);

    CHECK(stripEscapes(colored) == plain);
    CHECK(colored.find("\x1b[90m") != std::string::npos); // timestamp
    CHECK(colored.find("\x1b[91m") != std::string::npos); // error level
    CHECK(colored.find("\x1b[36m") != std::string::npos); // thread id
    CHECK(colored.find("--- [\x1b[95mlogtest-plugin\x1b[0m] : ") !=
          std::string::npos); // category
}

TEST_CASE("categories render with their registered colours", "[log][color]") {
    const ColorScope color(true);
    TVPRegisterLogCategory("logtest-core", TVPLogColor::BrightCyan);
    TVPRegisterLogCategory("logtest-tjs2", TVPLogColor::BrightBlue);
    TVPLogFormatter formatter;

    auto core =
        makeMessage(spdlog::level::info, "logtest-core", "x", 1'765'000'000);
    auto tjs2 =
        makeMessage(spdlog::level::info, "logtest-tjs2", "x", 1'765'000'000);
    auto unknown =
        makeMessage(spdlog::level::info, "logtest-unknown", "x", 1'765'000'000);

    CHECK(render(formatter, core).find("--- [\x1b[96mlogtest-core\x1b[0m]") !=
          std::string::npos);
    CHECK(render(formatter, tjs2).find("--- [\x1b[94mlogtest-tjs2\x1b[0m]") !=
          std::string::npos);
    CHECK(render(formatter, unknown)
              .find("--- [\x1b[35mlogtest-unknown\x1b[0m]") !=
          std::string::npos);
}

TEST_CASE("critical level uses a background colour", "[log][format]") {
    const ColorScope color(true);
    auto msg =
        makeMessage(spdlog::level::critical, "core", "fatal", 1'765'000'000);
    TVPLogFormatter formatter;

    CHECK(render(formatter, msg).find("\x1b[97;41mC    \x1b[0m") !=
          std::string::npos);
}

TEST_CASE("colorize follows the global switch", "[log][color]") {
    {
        const ColorScope color(false);
        CHECK(TVPColorize("error", TVPLogColor::Red) == "error");
    }
    {
        const ColorScope color(true);
        CHECK(TVPColorize("error", TVPLogColor::Red) == "\x1b[31merror\x1b[0m");
        CHECK(TVPColorize("fatal", TVPLogColor::BrightWhite,
                          TVPLogColor::Red) == "\x1b[97;41mfatal\x1b[0m");
    }
}
