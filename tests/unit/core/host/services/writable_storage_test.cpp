#include "services/WritableStorage.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <stdexcept>

using namespace krkr::host;

TEST_CASE("writable storage normalizes the directory and reports failures") {
    const auto root = std::filesystem::temp_directory_path() /
        ("krkr-host-" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directory(root);
    LocalWritableStorage storage(root.u8string());
    REQUIRE(storage.WritableDirectory() == root.u8string() + "/");
    REQUIRE_FALSE(std::filesystem::exists(root / ".preference"));
    std::filesystem::remove(root);
}

TEST_CASE("writable storage scope restores the previous provider") {
    SetWritableStorage(nullptr);
    REQUIRE_FALSE(CurrentWritableStorage());
    REQUIRE_THROWS_AS(RequireWritableStorage(), std::logic_error);
    auto first = std::make_shared<LocalWritableStorage>("a");
    {
        ScopedWritableStorage scope(first);
        REQUIRE(CurrentWritableStorage() == first);
        auto second = std::make_shared<LocalWritableStorage>("b");
        {
            ScopedWritableStorage nested(second);
            REQUIRE(CurrentWritableStorage() == second);
        }
        REQUIRE(CurrentWritableStorage() == first);
    }
    REQUIRE_FALSE(CurrentWritableStorage());
}

TEST_CASE("Linux writable path preserves legacy environment rules") {
    REQUIRE(LinuxWritableDirectory("/opt/games/krkr2", "/custom",
                                   "/home/user") == "/custom/krkr2/");
    REQUIRE(
        LinuxWritableDirectory("/opt/renamed", std::nullopt, "/home/user") ==
        "/home/user/.config/renamed/");
    REQUIRE(LinuxWritableDirectory("/opt/krkr2", "", std::nullopt) ==
            "/krkr2/");
    REQUIRE_THROWS_AS(
        LinuxWritableDirectory("/opt/krkr2", std::nullopt, std::nullopt),
        std::invalid_argument);
}
