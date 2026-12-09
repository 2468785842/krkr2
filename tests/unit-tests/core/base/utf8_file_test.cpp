#include <catch2/catch_test_macros.hpp>

#include "Utf8File.h"

#include <cstdio>
#include <filesystem>
#include <string>

namespace {

    // 非 ASCII 目录：Windows 上如果 CRT 按 ANSI 代码页解释 UTF-8 路径，
    // 这里的每个用例都会失败；POSIX 上等价于普通路径。
    //
    // catch_discover_tests 把每个 TEST_CASE 注册成独立的 ctest 用例，并行执行时
    // 是多个进程，所以各用例必须落在不同子目录，否则构造/析构里的 remove_all
    // 会删掉别人正在用的目录。
    struct Utf8TempDir {
        std::filesystem::path path;

        explicit Utf8TempDir(const char *leaf) {
            path = std::filesystem::temp_directory_path() /
                std::filesystem::u8path(u8"krkr2-测试-编码") /
                std::filesystem::u8path(leaf);
            std::error_code ec;
            std::filesystem::remove_all(path, ec);
            std::filesystem::create_directories(path, ec);
        }

        ~Utf8TempDir() {
            std::error_code ec;
            std::filesystem::remove_all(path, ec);
        }

        [[nodiscard]] std::string u8() const { return path.u8string(); }
    };

    std::string readAll(const std::string &utf8Path) {
        FILE *fp = TVPOpenUtf8File(utf8Path.c_str(), "rb");
        REQUIRE(fp != nullptr);
        std::string out;
        char buf[64];
        size_t n;
        while((n = std::fread(buf, 1, sizeof(buf), fp)) > 0)
            out.append(buf, n);
        std::fclose(fp);
        return out;
    }

} // namespace

TEST_CASE("UTF-8 path creates and reads back a file") {
    const Utf8TempDir dir("create-read");
    const std::string file = dir.u8() + u8"/脚本-テスト.txt";

    const std::string payload = u8"日本語と中文";
    {
        FILE *fp = TVPOpenUtf8File(file.c_str(), "wb");
        REQUIRE(fp != nullptr);
        REQUIRE(std::fwrite(payload.data(), 1, payload.size(), fp) ==
                payload.size());
        std::fclose(fp);
    }

    REQUIRE(std::filesystem::exists(std::filesystem::u8path(file)));
    REQUIRE(readAll(file) == payload);
}

TEST_CASE("UTF-8 path removes files and empty directories") {
    const Utf8TempDir dir("remove");
    const std::string file = dir.u8() + u8"/待删- файл.bin";

    {
        FILE *fp = TVPOpenUtf8File(file.c_str(), "wb");
        REQUIRE(fp != nullptr);
        std::fclose(fp);
    }
    REQUIRE(TVPRemoveUtf8Path(file.c_str()));
    REQUIRE_FALSE(std::filesystem::exists(std::filesystem::u8path(file)));

    const std::string subdir = dir.u8() + u8"/空目录-ディレクトリ";
    REQUIRE(
        std::filesystem::create_directories(std::filesystem::u8path(subdir)));
    REQUIRE(TVPRemoveUtf8Path(subdir.c_str()));
    REQUIRE_FALSE(std::filesystem::exists(std::filesystem::u8path(subdir)));
}

TEST_CASE("missing UTF-8 path fails to open without crashing") {
    const Utf8TempDir dir("missing");
    const std::string file = dir.u8() + u8"/不存在.txt";
    REQUIRE(TVPOpenUtf8File(file.c_str(), "rb") == nullptr);
    REQUIRE_FALSE(TVPRemoveUtf8Path(file.c_str()));
}
