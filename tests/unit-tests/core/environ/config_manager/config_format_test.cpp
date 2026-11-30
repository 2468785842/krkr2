#include <catch2/catch_test_macros.hpp>
#include "ConfigFormat.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

using namespace krkr::config;

TEST_CASE(
    "config JSON round trip preserves escaped whitespace and long values") {
    Preferences config;
    config.values = { { "special", "<&\"'\t\r\n中文" },
                      { "empty", "" },
                      { "long", std::string(10000, 'x') } };
    config.arguments = { { "duplicate", "1" }, { "duplicate", "2" } };
    config.keyMap = { { 1, 2 }, { -3, -4 } };
    const auto text = WritePreferences(config);
    const auto parsed = ReadPreferences(text);
    REQUIRE(parsed);
    REQUIRE(parsed->values == config.values);
    REQUIRE(parsed->arguments == config.arguments);
    REQUIRE(parsed->keyMap == config.keyMap);
}

TEST_CASE("config JSON rejects invalid schemas without partial settings") {
    for(const auto *text :
        { "", "[]", "null", "{", "{\"values\":{}}",
          R"({"version":2,"values":{}})", R"({"version":1,"values":{"x":1}})",
          R"({"version":1,"values":{},"arguments":[["x",1]]})",
          R"({"version":1,"values":{},"keyMap":[[1,9999999999999999999]]})",
          R"({"version":1,"values":{},"keyMap":[[1,-2147483649]]})",
          R"({"version":1,"values":{},"keyMap":[[1,2.0]]})" }) {
        CAPTURE(text);
        REQUIRE_FALSE(ReadPreferences(text));
    }
    REQUIRE(ReadLocale(R"({"ok":12})").empty());
    REQUIRE(ReadLocale("[]").empty());
    REQUIRE(ReadLocale(R"({"ok":"确定 & <OK>","empty":""})") ==
            Values{ { "ok", "确定 & <OK>" }, { "empty", "" } });
}

TEST_CASE("config JSON preserves duplicate arguments and first key mapping") {
    const auto parsed = ReadPreferences(R"({"version":1,"values":{},
        "arguments":[["arg","one"],["arg","two"]],
        "keyMap":[[65,66],[65,67],[0,1],[1,0],[-1,-2]]})");
    REQUIRE(parsed);
    REQUIRE(parsed->arguments ==
            std::vector<std::pair<std::string, std::string>>{
                { "arg", "one" }, { "arg", "two" } });
    REQUIRE(parsed->keyMap == std::map<int, int>{ { 65, 66 }, { -1, -2 } });
}

TEST_CASE("config shipped JSON locales cover the same keys") {
    const auto localeDir = std::filesystem::path(KRKR2_ASSET_DIR) / "locale";
    std::set<std::string> reference;
    for(const auto *name : { "en_us", "zh_cn" }) {
        std::ifstream file(localeDir / (std::string(name) + ".json"),
                           std::ios::binary);
        REQUIRE(file.good());
        const std::string json{ std::istreambuf_iterator<char>(file), {} };
        const auto values = ReadLocale(json);
        REQUIRE(values.count("preference_title") == 1);
        REQUIRE(values.count("preference_output_log") == 1);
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
