#include "services/LocalHostServices.h"
#include "services/WritableStorage.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <stdexcept>

namespace {
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    };
} // namespace

TEST_CASE("native host services install and restore writable storage") {
    const auto previousStorage = krkr::host::CurrentWritableStorage();
    const auto root = std::filesystem::temp_directory_path() /
        ("krkr-services-" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()));
    Cleanup cleanup{ root };
    {
        krkr::host::LocalServices services((root / "settings").u8string());
        REQUIRE(krkr::host::RequireWritableStorage()->WritableDirectory() ==
                (root / "settings").u8string() + "/");
        REQUIRE_FALSE(std::filesystem::exists(root / "settings/.preference"));
        {
            krkr::host::LocalServices nested((root / "nested").u8string());
            REQUIRE(krkr::host::RequireWritableStorage()->WritableDirectory() ==
                    (root / "nested").u8string() + "/");
            REQUIRE_FALSE(std::filesystem::exists(root / "nested"));
        }
        REQUIRE(krkr::host::CurrentWritableStorage());
        REQUIRE(krkr::host::RequireWritableStorage()->WritableDirectory() ==
                (root / "settings").u8string() + "/");
    }
    REQUIRE(krkr::host::CurrentWritableStorage() == previousStorage);
}

TEST_CASE("failed native service construction restores previous providers") {
    const auto previousStorage = krkr::host::CurrentWritableStorage();
    REQUIRE_THROWS_AS((krkr::host::LocalServices(std::string())),
                      std::invalid_argument);
    REQUIRE(krkr::host::CurrentWritableStorage() == previousStorage);
}
