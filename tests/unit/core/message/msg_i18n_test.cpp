#include <catch2/catch_test_macros.hpp>

#include "MsgIntf.h"
#include "tjs2/tjsError.h"

TEST_CASE("i18n formats embedded translations with fmt") {
    krkr::i18n::SetLanguage("zh-CN");
    REQUIRE(krkr::i18n::Language() == "zh_cn");
    REQUIRE(krkr::i18n::Format("err.storage.open_failed", "data.xp3") ==
            "无法打开存储 \"data.xp3\"");
    REQUIRE(krkr::i18n::Format("err.archive.storage_not_found", "a", "b.xp3") ==
            "在归档 \"b.xp3\" 中找不到存储 \"a\"");
}

TEST_CASE("i18n accepts common language code spellings") {
    for(const char *code : { "zh_cn", "zh-CN", "zh_CN.UTF-8", "zh" }) {
        krkr::i18n::SetLanguage(code);
        REQUIRE(krkr::i18n::Language() == "zh_cn");
    }
}

TEST_CASE("i18n falls back to English and then the key") {
    krkr::i18n::SetLanguage("ja_jp");
    REQUIRE(krkr::i18n::Language() == "en_us");
    REQUIRE(krkr::i18n::Get("err.storage.read_failed") == "Read failed");
    REQUIRE(krkr::i18n::Get("missing.key.value") == "missing.key.value");
}

TEST_CASE("i18n format errors fall back without crashing") {
    krkr::i18n::SetLanguage("zh_cn");
    REQUIRE(krkr::i18n::Format("err.storage.open_failed") ==
            "无法打开存储 \"{0}\"");
}

TEST_CASE("message holders resolve the active language") {
    krkr::i18n::SetLanguage("zh_cn");
    try {
        TVPThrowExceptionMessage(TVPReadError);
        FAIL("expected eTJSError");
    } catch(const TJS::eTJSError &error) {
        REQUIRE(error.getMessage().AsU8String() == "读取失败");
    }
}

TEST_CASE("message holders format the active language") {
    krkr::i18n::SetLanguage("zh_cn");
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
    krkr::i18n::SetLanguage("en_us");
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
    krkr::i18n::SetLanguage("zh_cn");
    REQUIRE(TVPFormatMessageByKey("err.storage.open_failed", ttstr("data.xp3"))
                .AsU8String() == "无法打开存储 \"data.xp3\"");
}

TEST_CASE("key-based TJS formatter accepts std::string arguments") {
    krkr::i18n::SetLanguage("zh_cn");
    const std::string value = "data.xp3";
    REQUIRE(
        TVPFormatMessageByKey("err.storage.open_failed", value).AsU8String() ==
        "无法打开存储 \"data.xp3\"");
}

TEST_CASE("embedded UI messages cover dialog labels in both languages") {
    krkr::i18n::SetLanguage("zh_cn");
    REQUIRE(krkr::i18n::Get("ui.dialog.ok") == "OK");
    REQUIRE(krkr::i18n::Get("ui.dialog.cancel") == "取消");
    REQUIRE(krkr::i18n::Get("ui.dialog.retry") == "重试");
    REQUIRE(krkr::i18n::Get("ui.dialog.yes") == "是");
    REQUIRE(krkr::i18n::Get("ui.dialog.no") == "否");
    REQUIRE(krkr::i18n::Get("ui.dialog.patch_failed") ==
            "补丁失败，请更新patch.tjs");
    REQUIRE(krkr::i18n::Get("ui.dialog.browse_patch_lib") == "浏览补丁库");
    REQUIRE(krkr::i18n::Get("ui.dialog.error_title") == "发生错误");
    REQUIRE(krkr::i18n::Get("ui.error.out_of_memory") ==
            "内存不足（若经常出现此问题，可以试着在选项里限制内存用量）");
    krkr::i18n::SetLanguage("en_us");
    REQUIRE(krkr::i18n::Get("ui.dialog.ok") == "OK");
    REQUIRE(krkr::i18n::Get("ui.dialog.cancel") == "Cancel");
    REQUIRE(krkr::i18n::Get("ui.dialog.browse_patch_lib") == "Patch Lib");
    REQUIRE(krkr::i18n::Get("ui.error.out_of_memory") ==
            "Insufficent Memory\nIf this error occured frequently, you can try "
            "limit memory usage in preference.");
}
