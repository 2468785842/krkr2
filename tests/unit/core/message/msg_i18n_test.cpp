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
    krkr::i18n::SetLanguage("fr_fr");
    REQUIRE(krkr::i18n::Language() == "en_us");
    REQUIRE(krkr::i18n::Get("err.storage.read_failed") == "Read failed");
    REQUIRE(krkr::i18n::Get("missing.key.value") == "missing.key.value");
}

TEST_CASE("i18n resolves Japanese and Korean tables") {
    krkr::i18n::SetLanguage("ja_jp");
    REQUIRE(krkr::i18n::Language() == "ja_jp");
    REQUIRE(krkr::i18n::Format("err.storage.open_failed", "data.xp3") ==
            "ストレージ \"data.xp3\" を開けません");
    krkr::i18n::SetLanguage("ko_kr");
    REQUIRE(krkr::i18n::Language() == "ko_kr");
    REQUIRE(krkr::i18n::Format("err.storage.open_failed", "data.xp3") ==
            "저장소 \"data.xp3\"을(를) 열 수 없습니다");
}

TEST_CASE("i18n format errors fall back without crashing") {
    krkr::i18n::SetLanguage("zh_cn");
    REQUIRE(krkr::i18n::Format("err.storage.open_failed") ==
            "无法打开存储 \"{0}\"");
}

TEST_CASE("legacy message placeholders use printable fmt indices") {
    REQUIRE(
        TVPFormatMessage(TJS_W("File Writing Error: %1"), ttstr("probe.ksd"))
            .AsU8String() == "File Writing Error: probe.ksd");
    REQUIRE(TVPFormatMessage(TJS_W("%2: %1"), ttstr("A"), ttstr("B"))
                .AsU8String() == "B: A");
    REQUIRE(TVPFormatMessage(TJS_W("%2$d / %1$s / %1$f / %%"), ttstr("A"),
                             ttstr("B"))
                .AsU8String() == "B / A / A / %");

    // The public formatter supports up to two arguments. Missing arguments
    // return the normalized template, with every index still printable.
    REQUIRE(TVPFormatMessage(TJS_W("%1 %2 %3 %4 %5 %6 %7 %8 %9"), ttstr("A"),
                             ttstr("B"))
                .AsU8String() == "{0} {1} {2} {3} {4} {5} {6} {7} {8}");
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

TEST_CASE("embedded UI messages cover dialog labels in all languages") {
    krkr::i18n::SetLanguage("zh_cn");
    REQUIRE(krkr::i18n::Get("ui.dialog.ok") == "确定");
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
    krkr::i18n::SetLanguage("ja_jp");
    REQUIRE(krkr::i18n::Get("ui.dialog.ok") == "確認");
    REQUIRE(krkr::i18n::Get("ui.dialog.cancel") == "キャンセル");
    REQUIRE(krkr::i18n::Get("ui.dialog.browse_patch_lib") ==
            "パッチライブラリを参照");
    krkr::i18n::SetLanguage("ko_kr");
    REQUIRE(krkr::i18n::Get("ui.dialog.ok") == "확인");
    REQUIRE(krkr::i18n::Get("ui.dialog.cancel") == "취소");
    REQUIRE(krkr::i18n::Get("ui.dialog.browse_patch_lib") ==
            "패치 라이브러리 찾아보기");
}
