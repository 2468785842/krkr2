#include "TVPPlatform.h"
#include <catch2/catch_test_macros.hpp>
#include "TVPFileLog.h"
#include "TVPLogLevelConfig.h"
#include "TVPLogArchive.h"
#include <krkr2/BuildInfo.hpp>
#include <krkr2/Version.hpp>
#include <archive.h>
#include <archive_entry.h>
#include <chrono>
#include <fstream>
#include <thread>
#include <map>
#include <algorithm>

namespace {
    namespace fs = std::filesystem;
    struct LogSession {
        fs::path root = fs::temp_directory_path() /
            ("krkr-log-" +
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

TEST_CASE("file logging handles migration, append, clear and retries",
          "[log]") {
    LogSession s;
    std::ofstream(s.file, std::ios::binary) << "\xff\xfe";
    REQUIRE_FALSE(TVPStartFileLog(s.file, false));
    REQUIRE(TVPStartFileLog(s.root, false));
    REQUIRE(read(s.root / "krkr.console.log.utf16") == "\xff\xfe");
    TVPLog(TVPLogLevel::Error, "custom", "\033[31m测试 日本語\033[0m");
    const auto first = read(s.file);
    REQUIRE(first.find("[custom] : 测试 日本語") != std::string::npos);
    REQUIRE(first.find('\033') == std::string::npos);
    REQUIRE(TVPStartFileLog(s.root, false));
    TVPWriteFileLog(TVPLogLevel::Info, "engine", "second");
    TVPStopFileLog();
    REQUIRE_FALSE(TVPIsFileLogEnabled());
    REQUIRE(read(s.file).find(first) == 0);
    REQUIRE(read(s.file).find("second") != std::string::npos);
    REQUIRE(TVPStartFileLog(s.root, true));
    const auto cleared = read(s.file);
    REQUIRE(cleared.rfind("================ KRKR2", 0) == 0);
    REQUIRE(cleared.find("second") == std::string::npos);
    REQUIRE(cleared.find("测试 日本語") == std::string::npos);
}

TEST_CASE("file logging serializes concurrent writers and bounds rotations",
          "[log]") {
    LogSession s;
    REQUIRE(TVPStartFileLog(s.root, false));
    const auto initial = read(s.file);
    const auto headerLines = std::count(initial.begin(), initial.end(), '\n');
    std::vector<std::thread> producers;
    for(int i = 0; i < 4; ++i)
        producers.emplace_back([] {
            for(int j = 0; j < 100; ++j)
                TVPWriteFileLog(TVPLogLevel::Info, "engine", "line");
        });
    for(auto &thread : producers)
        thread.join();
    TVPFlushFileLog();
    auto text = read(s.file);
    REQUIRE(std::count(text.begin(), text.end(), '\n') == headerLines + 400);
    REQUIRE(TVPStartFileLog(s.root, true, { 256, 2 }));
    for(int j = 0; j < 30; ++j)
        TVPWriteFileLog(TVPLogLevel::Info, "engine", std::to_string(j));
    TVPStopFileLog();
    REQUIRE(fs::exists(s.root / "krkr.console.2.log"));
    REQUIRE_FALSE(fs::exists(s.root / "krkr.console.3.log"));
    REQUIRE(read(s.file).find(" : 29") != std::string::npos);
}

TEST_CASE("diagnostic ZIP includes only closed logs and the manifest",
          "[log]") {
    LogSession s;
    REQUIRE(TVPStartFileLog(s.root, false));
    std::ofstream(s.root / "private.txt") << "private";
    TVPWriteFileLog(TVPLogLevel::Info, "engine", "example");
    auto files = TVPFinishFileLog();
    auto zip = s.root / "export.zip";
    const std::string manifest =
        R"({"schema":2,"build":{"version":"test","compiler":"Clang","compiler_version":"19.0.0"}})";
    TVPExportLogArchive(zip, files, manifest);
    REQUIRE_THROWS(TVPExportLogArchive(zip, files, manifest));
    REQUIRE_FALSE(fs::exists(s.root / "export.zip.tmp"));
    std::unique_ptr<archive, decltype(&archive_read_free)> reader(
        archive_read_new(), archive_read_free);
    auto *r = reader.get();
    archive_read_support_format_zip(r);
#if defined(TVP_PLATFORM_WINDOWS)
    REQUIRE(archive_read_open_filename_w(r, zip.c_str(), 10240) == ARCHIVE_OK);
#else
    REQUIRE(archive_read_open_filename(r, zip.c_str(), 10240) == ARCHIVE_OK);
#endif
    archive_entry *entry = nullptr;
    std::map<std::string, std::string> content;
    int status;
    while((status = archive_read_next_header(r, &entry)) == ARCHIVE_OK) {
        auto &data = content[archive_entry_pathname(entry)];
        data.resize(static_cast<size_t>(archive_entry_size(entry)));
        REQUIRE(archive_read_data(r, data.data(), data.size()) ==
                static_cast<la_ssize_t>(data.size()));
    }
    REQUIRE(status == ARCHIVE_EOF);
    REQUIRE(content.size() == 2);
    REQUIRE(content.at("manifest.json") == manifest);
    REQUIRE(content.at("logs/krkr.console.log") == read(s.file));
}

TEST_CASE("Android diagnostic export can contain only a manifest", "[log]") {
    LogSession s;
    const auto zip = s.root / "manifest-only.zip";
    const std::string manifest = R"({"logs_available":false})";
    REQUIRE_THROWS(TVPExportLogArchive(zip, {}, manifest));
    TVPExportLogArchive(zip, {}, manifest, true);
    std::unique_ptr<archive, decltype(&archive_read_free)> reader(
        archive_read_new(), archive_read_free);
    auto *r = reader.get();
    archive_read_support_format_zip(r);
#if defined(TVP_PLATFORM_WINDOWS)
    REQUIRE(archive_read_open_filename_w(r, zip.c_str(), 10240) == ARCHIVE_OK);
#else
    REQUIRE(archive_read_open_filename(r, zip.c_str(), 10240) == ARCHIVE_OK);
#endif
    archive_entry *entry = nullptr;
    REQUIRE(archive_read_next_header(r, &entry) == ARCHIVE_OK);
    REQUIRE(std::string(archive_entry_pathname(entry)) == "manifest.json");
    std::string data(static_cast<size_t>(archive_entry_size(entry)), '\0');
    REQUIRE(archive_read_data(r, data.data(), data.size()) ==
            static_cast<la_ssize_t>(data.size()));
    REQUIRE(data == manifest);
    REQUIRE(archive_read_next_header(r, &entry) == ARCHIVE_EOF);
}

TEST_CASE("file log header records generated build metadata", "[log]") {
    LogSession s;
    REQUIRE(TVPStartFileLog(s.root, true));
    TVPStopFileLog();
    const auto content = read(s.file);
    REQUIRE(content.rfind("================ KRKR2 ================\n", 0) == 0);
    REQUIRE(content.find("Version          " +
                         std::string(krkr2::build::Version)) !=
            std::string::npos);
    for(const char *label :
        { "Git Commit       ", "Build ID         ", "Configuration    ",
          "Target           ", "Build Host       ", "Compiler         ",
          "C++ Standard     ", "CMake            " })
        CHECK(content.find(label) != std::string::npos);
    CHECK(content.find("Compiler         unknown") == std::string::npos);
    CHECK(content.find("=======================================\n") !=
          std::string::npos);
    const auto info = krkr2::build::Json();
    CHECK(info.front() == '{');
    CHECK(info.back() == '}');
}

TEST_CASE("Debug capture survives filtering without duplicate lines", "[log]") {
    LogSession s;
    const auto location = s.root / fs::u8path("日志");
    REQUIRE(TVPStartFileLog(location, false));
    TVPApplyLogLevelSpec("engine:warn", TVPLogLevel::Info);
    TVPLog(TVPLogLevel::Info, "engine", "hidden");
    TVPLog(TVPLogLevel::Info, "engine", "debug capture", true);
    TVPLog(TVPLogLevel::Warn, "engine", "important", true);
    TVPApplyLogLevelSpec("info", TVPLogLevel::Info);
    TVPStopFileLog();
    const auto text = read(location / "krkr.console.log");
    REQUIRE(text.find("hidden") == std::string::npos);
    REQUIRE(text.find("debug capture") != std::string::npos);
    REQUIRE(text.find("important") != std::string::npos);
    const std::string bannerEnd = "=======================================\n";
    const auto bannerEndPos = text.find(bannerEnd);
    REQUIRE(bannerEndPos != std::string::npos);
    const auto payload = text.substr(bannerEndPos + bannerEnd.size());
    REQUIRE(std::count(payload.begin(), payload.end(), '\n') == 2);
}
