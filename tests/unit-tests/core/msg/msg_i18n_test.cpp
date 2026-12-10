#include <catch2/catch_test_macros.hpp>

#include "msg/MsgIntf.h"
#include "tjs2/tjsError.h"

TEST_CASE("i18n formats embedded translations with fmt") {
    tvp::i18n::SetLanguage("zh-CN");
    REQUIRE(tvp::i18n::Language() == "zh_cn");
    REQUIRE(tvp::i18n::Format("err.storage.open_failed", "data.xp3") ==
            "无法打开存储 \"data.xp3\"");
    REQUIRE(tvp::i18n::Format("err.archive.storage_not_found", "a", "b.xp3") ==
            "在归档 \"b.xp3\" 中找不到存储 \"a\"");
}

TEST_CASE("i18n accepts common language code spellings") {
    for(const char *code : { "zh_cn", "zh-CN", "zh_CN.UTF-8", "zh" }) {
        tvp::i18n::SetLanguage(code);
        REQUIRE(tvp::i18n::Language() == "zh_cn");
    }
}

TEST_CASE("i18n falls back to English and then the key") {
    tvp::i18n::SetLanguage("ja_jp");
    REQUIRE(tvp::i18n::Language() == "en_us");
    REQUIRE(tvp::i18n::Get("err.storage.read_failed") == "Read failed");
    REQUIRE(tvp::i18n::Get("missing.key.value") == "missing.key.value");
}

TEST_CASE("i18n format errors fall back without crashing") {
    tvp::i18n::SetLanguage("zh_cn");
    REQUIRE(tvp::i18n::Format("err.storage.open_failed") ==
            "无法打开存储 \"{0}\"");
}

TEST_CASE("message holders resolve the active language") {
    tvp::i18n::SetLanguage("zh_cn");
    try {
        TVPThrowExceptionMessage(TVPReadError);
        FAIL("expected eTJSError");
    } catch(const TJS::eTJSError &error) {
        REQUIRE(error.getMessage().AsU8String() == "读取失败");
    }
}

TEST_CASE("message holders format the active language") {
    tvp::i18n::SetLanguage("zh_cn");
    try {
        TVPThrowExceptionMessage(TVPCannotOpenStorage, ttstr("data.xp3"));
        FAIL("expected eTJSError");
    } catch(const TJS::eTJSError &error) {
        REQUIRE(error.getMessage().AsU8String() == "无法打开存储 \"data.xp3\"");
    }
}

TEST_CASE("generated holders stay reachable through TJSAssignMessage") {
    REQUIRE(
        TJS::TJSAssignMessage(TJS_W("err.core.internal"), TJS_W("overridden")));
    tvp::i18n::SetLanguage("en_us");
    try {
        TVPThrowExceptionMessage(TVPInternalError);
        FAIL("expected eTJSError");
    } catch(const TJS::eTJSError &error) {
        REQUIRE(error.getMessage().AsU8String() == "overridden");
    }
    // Leave the holder in its original English text for later tests.
    REQUIRE(TJS::TJSAssignMessage(TJS_W("err.core.internal"),
                                  TJS_W("Internal error")));
}

TEST_CASE("key-based TJS formatter converts ttstr arguments") {
    tvp::i18n::SetLanguage("zh_cn");
    REQUIRE(TVPFormatMessageByKey("err.storage.open_failed", ttstr("data.xp3"))
                .AsU8String() == "无法打开存储 \"data.xp3\"");
}

TEST_CASE("key-based TJS formatter accepts std::string arguments") {
    tvp::i18n::SetLanguage("zh_cn");
    const std::string value = "data.xp3";
    REQUIRE(
        TVPFormatMessageByKey("err.storage.open_failed", value).AsU8String() ==
        "无法打开存储 \"data.xp3\"");
}
