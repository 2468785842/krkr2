#include "TVPPlatform.h"

#include <catch2/catch_test_macros.hpp>

#include "TVPFileLog.h"
#include "TVPInitLog.h"
#include "TVPLog.h"
#include "TVPLogLevelConfig.h"

#include <spdlog/details/log_msg.h>
#include <spdlog/pattern_formatter.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <regex>
#include <string>

namespace {
    namespace fs = std::filesystem;

    struct LogSession {
        fs::path root = fs::temp_directory_path() /
            ("krkr-log-history-" +
             std::to_string(
                 std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::path file = root / "krkr.console.log";
        LogSession() { fs::create_directories(root); }
        ~LogSession() {
            TVPFinishFileLog();
            std::error_code ec;
            fs::remove_all(root, ec);
        }
    };

    std::string read(const fs::path &path) {
        std::ifstream input(path, std::ios::binary);
        return { std::istreambuf_iterator<char>(input), {} };
    }
} // namespace

TEST_CASE(
    "memory history stores spdlog records and formats the default pattern",
    "[log][history]") {
    TVPApplyLogLevelSpec("info", TVPLogLevel::Info);
    TVPClearLogHistory();

    TVPLog(TVPLogLevel::Info, "engine", "plain line");
    TVPLog(TVPLogLevel::Warn, "plugin", "important line");

    const std::string recent = TVPGetRecentLogText(10);
    const std::size_t firstEnd = recent.find('\n');
    REQUIRE(firstEnd != std::string::npos);
    const std::string firstLine = recent.substr(0, firstEnd);
    CHECK(std::regex_match(
        firstLine,
        std::regex("^\\d{4}-\\d{2}-\\d{2}T\\d{2}:\\d{2}:\\d{2}\\.\\d{3}"
                   "[+-]\\d{2}:\\d{2} I {5}\\d+ --- \\[engine\\] : plain line"
                   "\\r?$")));
    CHECK(recent.find(" --- [plugin] : important line") != std::string::npos);

    const std::string important = TVPGetImportantLogText();
    CHECK(important.find("plain line") == std::string::npos);
    CHECK(important.find(" --- [plugin] : important line") !=
          std::string::npos);
    CHECK(important.find(" W     ") != std::string::npos);

    const std::string last = TVPGetRecentLogText(1);
    CHECK(last.find("important line") != std::string::npos);
    CHECK(last.find("plain line") == std::string::npos);
    CHECK(TVPGetRecentLogText(0).empty());
}

TEST_CASE("memory history keeps filtered Debug captures and important levels",
          "[log][history]") {
    TVPClearLogHistory();
    TVPApplyLogLevelSpec("engine:error", TVPLogLevel::Info);

    TVPLog(TVPLogLevel::Info, "engine", "hidden direct");
    TVPLog(TVPLogLevel::Info, "engine", "debug capture", true);
    TVPLog(TVPLogLevel::Warn, "engine", "important", true);

    const std::string recent = TVPGetRecentLogText(10);
    CHECK(recent.find("hidden direct") == std::string::npos);
    CHECK(recent.find("debug capture") != std::string::npos);
    CHECK(recent.find("important") != std::string::npos);

    const std::string important = TVPGetImportantLogText();
    CHECK(important.find("debug capture") == std::string::npos);
    CHECK(important.find("important") != std::string::npos);

    TVPApplyLogLevelSpec("info", TVPLogLevel::Info);
}

TEST_CASE("memory history bounds both recent and important records",
          "[log][history]") {
    TVPApplyLogLevelSpec("engine:off", TVPLogLevel::Info);
    TVPClearLogHistory();

    for(int i = 0; i < 2050; ++i)
        TVPLog(TVPLogLevel::Info, "engine", std::to_string(i), true);
    for(int i = 0; i < 2050; ++i)
        TVPLog(TVPLogLevel::Warn, "engine", std::to_string(i), true);

    const std::string recent = TVPGetRecentLogText(5000);
    const std::string important = TVPGetImportantLogText();
    CHECK(std::count(recent.begin(), recent.end(), '\n') == 2048);
    CHECK(std::count(important.begin(), important.end(), '\n') == 2048);
    CHECK(recent.find(" : 2049") != std::string::npos);
    CHECK(important.find(" : 2049") != std::string::npos);

    TVPApplyLogLevelSpec("info", TVPLogLevel::Info);
    TVPClearLogHistory();
    CHECK(TVPGetRecentLogText(10).empty());
    CHECK(TVPGetImportantLogText().empty());
}

TEST_CASE("file replay keeps record metadata and avoids duplicate lines",
          "[log][history]") {
    LogSession session;
    TVPApplyLogLevelSpec("info", TVPLogLevel::Info);
    TVPClearLogHistory();

    TVPLog(TVPLogLevel::Info, "engine", "before file");
    TVPLog(TVPLogLevel::Warn, "engine", "warn before file");
    REQUIRE(TVPStartFileLog(session.root, false));
    TVPReplayLogHistoryToFile(100);
    TVPStopFileLog();

    std::string replayed = read(session.file);
    const std::string bannerEnd = "=======================================\n";
    const auto bannerEndPos = replayed.find(bannerEnd);
    REQUIRE(bannerEndPos != std::string::npos);
    replayed.erase(0, bannerEndPos + bannerEnd.size());
    CHECK(std::count(replayed.begin(), replayed.end(), '\n') == 2);
    CHECK(replayed.find(" --- [engine] : before file") != std::string::npos);
    const std::size_t warn = replayed.find(" --- [engine] : warn before file");
    REQUIRE(warn != std::string::npos);
    CHECK(replayed.find(" --- [engine] : warn before file", warn + 1) ==
          std::string::npos);

    REQUIRE(TVPStartFileLog(session.root, true));
    spdlog::details::log_msg message(spdlog::string_view_t("plugin", 6),
                                     spdlog::level::warn,
                                     spdlog::string_view_t("fixed stamp", 11));
    message.time = std::chrono::system_clock::from_time_t(1'765'000'000);
    message.thread_id = 4242;
    spdlog::pattern_formatter formatter(TVPDefaultLogPattern());
    spdlog::memory_buf_t expected;
    formatter.format(message, expected);
    TVPWriteFileLogRecord(message);
    TVPStopFileLog();

    const std::string written = read(session.file);
    const auto writtenBannerEnd = written.find(bannerEnd);
    REQUIRE(writtenBannerEnd != std::string::npos);
    CHECK(written.substr(writtenBannerEnd + bannerEnd.size()) ==
          std::string(expected.data(), expected.data() + expected.size()));
}
