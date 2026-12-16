#include "PackagedAsset.h"
#include "services/LocalHostServices.h"
#include "resources/LocalAssetReader.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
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

TEST_CASE("native host services cover resources and writable storage") {
    const auto previousReader = krkr::assets::CurrentReader();
    const auto previousStorage = krkr::host::CurrentWritableStorage();
    const auto root = std::filesystem::temp_directory_path() /
        ("krkr-services-" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()));
    Cleanup cleanup{ root };
    std::filesystem::create_directories(root / "Resources");
    {
        std::ofstream file(root / "Resources/font.bin", std::ios::binary);
        file.write("A\0B", 3);
    }
    {
        krkr::host::LocalServices services(root / "Resources",
                                           (root / "settings").u8string());
        REQUIRE(TVPHostFileExists("font.bin"));
        std::string bytes;
        REQUIRE(TVPReadPackagedAsset(
            "font.bin", [&](const unsigned char *data, std::size_t size) {
                bytes.assign(reinterpret_cast<const char *>(data), size);
            }));
        REQUIRE(bytes == std::string("A\0B", 3));
        REQUIRE(krkr::host::RequireWritableStorage()->WritableDirectory() ==
                (root / "settings").u8string() + "/");
        REQUIRE_FALSE(std::filesystem::exists(root / "settings/.preference"));
        {
            krkr::host::LocalServices nested(root / "empty",
                                             (root / "nested").u8string());
            REQUIRE_FALSE(TVPHostFileExists("font.bin"));
        }
        REQUIRE(krkr::host::CurrentWritableStorage());
        REQUIRE(TVPHostFileExists("font.bin"));
    }
    REQUIRE(krkr::assets::CurrentReader() == previousReader);
    REQUIRE(krkr::host::CurrentWritableStorage() == previousStorage);
}

TEST_CASE("failed native service construction restores previous providers") {
    const auto previousReader = krkr::assets::CurrentReader();
    const auto previousStorage = krkr::host::CurrentWritableStorage();
    REQUIRE_THROWS_AS(
        (krkr::host::LocalServices(std::filesystem::temp_directory_path(), "")),
        std::invalid_argument);
    REQUIRE(krkr::assets::CurrentReader() == previousReader);
    REQUIRE(krkr::host::CurrentWritableStorage() == previousStorage);
}
