#include "TextureStorageSettings.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

TEST_CASE("software texture storage names stay stable") {
    using krkr::render::StorageName;
    using krkr::render::TextureStorage;
    REQUIRE(std::string(StorageName(TextureStorage::Normal)) == "none");
    REQUIRE(std::string(StorageName(TextureStorage::HalfRows)) == "halfline");
    REQUIRE(std::string(StorageName(TextureStorage::Lz4)) == "lz4");
    REQUIRE(std::string(StorageName(TextureStorage::Lz4Tlg5)) == "lz4+tlg5");
}
