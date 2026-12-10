#include "locale/LocaleConfigManager.h"
#include "resources/LocalAssetReader.h"
#include "settings/Settings.h"

#include <catch2/catch_test_macros.hpp>

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {
    std::map<std::string, std::string> assets;
    std::vector<std::string> reads;

    class MemoryAssets final : public krkr::assets::AssetReader {
    public:
        bool Exists(const std::string &name) const override {
            return assets.count(name) != 0;
        }
        bool Read(const std::string &name,
                  const krkr::assets::Reader &reader) const override {
            reads.push_back(name);
            const auto found = assets.find(name);
            if(found == assets.end())
                return false;
            const auto &data = found->second;
            reader(reinterpret_cast<const unsigned char *>(data.data()),
                   data.size());
            return true;
        }
    };

    struct LocaleFixture {
        std::shared_ptr<krkr::settings::Settings> current =
            std::make_shared<krkr::settings::Settings>();
        krkr::settings::ScopedSettings settings{ current };
        krkr::assets::ScopedReader reader{ std::make_shared<MemoryAssets>() };

        LocaleFixture() {
            assets.clear();
            reads.clear();
        }
        LocaleConfigManager &locale = *LocaleConfigManager::GetInstance();
    };
} // namespace

TEST_CASE_METHOD(LocaleFixture, "locale reads packaged UTF-8 JSON") {
    assets["locale/zh_cn.json"] = "\xEF\xBB\xBF"
                                  R"({"ok":"确定 & OK","empty":""})";
    locale.Initialize("zh_cn");
    REQUIRE(locale.GetText("ok") == "确定 & OK");
    REQUIRE(locale.GetText("empty").empty());
    REQUIRE(locale.GetText("missing-text") == "missing-text");
    REQUIRE(reads == std::vector<std::string>{ "locale/zh_cn.json" });
}

TEST_CASE_METHOD(LocaleFixture, "locale settings override system language") {
    current->locale.userLanguage = "ja_jp";
    assets["locale/ja_jp.json"] = R"({"ok":"確認"})";
    locale.Initialize("zh_cn");
    REQUIRE(locale.GetText("ok") == "確認");
    REQUIRE(reads == std::vector<std::string>{ "locale/ja_jp.json" });
}

TEST_CASE_METHOD(LocaleFixture, "locale falls back once to packaged English") {
    assets["locale/en_us.json"] = R"({"ok":"OK"})";
    locale.Initialize("unavailable");
    REQUIRE(locale.GetText("ok") == "OK");
    REQUIRE(reads ==
            std::vector<std::string>{ "locale/unavailable.json",
                                      "locale/en_us.json" });
}

TEST_CASE_METHOD(LocaleFixture,
                 "locale missing English returns key without recursion") {
    locale.Initialize("unavailable");
    REQUIRE(locale.GetText("ok") == "ok");
    REQUIRE(reads.size() == 2);
    reads.clear();
    locale.Initialize("en_us");
    REQUIRE(locale.GetText("ok") == "ok");
    REQUIRE(reads == std::vector<std::string>{ "locale/en_us.json" });
}

TEST_CASE_METHOD(LocaleFixture, "locale reload clears previous translations") {
    assets["locale/en_us.json"] =
        R"({"ok":"old","ok":"new","previous":"previous value"})";
    locale.Initialize("en_us");
    REQUIRE(locale.GetText("ok") == "new");
    assets["locale/en_us.json"] = "";
    reads.clear();
    locale.Initialize("en_us");
    REQUIRE(locale.GetText("previous") == "previous");
    REQUIRE(locale.GetText("ok") == "ok");
    REQUIRE(reads.size() == 1);
}
