#include "locale/LocaleFormat.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

using namespace krkr::locale;

TEST_CASE("locale JSON reads string dictionaries and rejects other shapes") {
    REQUIRE(ReadLocale(R"({"ok":"确定 & <OK>","empty":""})") ==
            Values{ { "ok", "确定 & <OK>" }, { "empty", "" } });
    REQUIRE(ReadLocale(R"({"ok":12})").empty());
    REQUIRE(ReadLocale("[]").empty());
    REQUIRE(ReadLocale("").empty());
}

TEST_CASE("shipped locale JSON files cover the same keys") {
    const auto localeDir = std::filesystem::path(KRKR2_ASSET_DIR) / "locale";
    std::set<std::string> reference;
    for(const auto *name : { "en_us", "zh_cn" }) {
        std::ifstream file(localeDir / (std::string(name) + ".json"),
                           std::ios::binary);
        REQUIRE(file.good());
        const std::string json{ std::istreambuf_iterator<char>(file), {} };
        const auto values = ReadLocale(json);
        REQUIRE(values.count("preference_title") == 1);
        std::set<std::string> keys;
        for(const auto &[key, value] : values)
            keys.insert(key);
        if(reference.empty())
            reference = keys;
        else
            REQUIRE(keys == reference);
    }
    REQUIRE_FALSE(reference.empty());
}
