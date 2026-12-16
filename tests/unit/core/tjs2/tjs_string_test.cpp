//
// Created by LiDon on 2025/9/16.
//
#include <catch2/catch_test_macros.hpp>

#include "tjsEncoding.h"
#include "tjsString.h"

TEST_CASE("string to tjsString") {
    using namespace TJS;
    SECTION("Japanese convert") {
        auto v1 = "レイヤー 1";
        auto v1_utf8 = u8"レイヤー 1";
        // auto v1_cp932 = boost::locale::conv::from_utf(v1_utf8, "cp932");
        // auto v1_shift_jis = boost::locale::conv::from_utf(v1_utf8,
        // "SHIFT_JIS");
        auto v1_tjs = ttstr{ v1 };
        REQUIRE(v1_tjs == v1);
        REQUIRE(v1_tjs == v1_utf8);
        REQUIRE(v1_tjs == v1_tjs);
        REQUIRE(v1_tjs.AsU8String() == v1);
    }
}

TEST_CASE("string conversion preserves Unicode without public Boost headers") {
    using namespace TJS;
    const auto text = u8"日本語与中文";
    const ttstr value(text);
    REQUIRE(value.toWString() == L"日本語与中文");
    ttstr formatted;
    formatted.printf("%s:%d", text, 42);
    REQUIRE(formatted.AsU8String() == std::string(text) + ":42");
    REQUIRE(ttstr().toWString().empty());
}

TEST_CASE("supplementary plane characters use four-byte UTF-8") {
    using namespace TJS;
    // 外部库（SDL、剪贴板、ffmpeg）按严格 UTF-8 解码；代理对必须编成 4 字节，
    // 而不是两段 3 字节的 WTF-8。
    const ttstr emoji(u"剪贴板-😀");
    const std::string utf8 = emoji.AsU8String();
    REQUIRE(utf8 == u8"剪贴板-😀");
    REQUIRE(utf8.size() == std::string(u8"剪贴板-😀").size());
    REQUIRE(ttstr(utf8) == emoji);
}

TEST_CASE("UTF-8 sequences decode to surrogate pairs") {
    using namespace TJS;
    tjs_char buf[4] = {};
    REQUIRE(encoding::WriteUtf16(buf, 4, "\xf0\x9f\x98\x80") == 2);
    REQUIRE(buf[0] == 0xd83d);
    REQUIRE(buf[1] == 0xde00);
}

TEST_CASE("unpaired surrogates round-trip through WTF-8") {
    using namespace TJS;
    // charAt/substr 能产出孤立代理，写回时不能变成替换字符。
    const tjs_char loneHigh[] = { 0xd83d, 0 };
    const tjs_char loneLow[] = { 0xde00, 0 };

    const std::string highUtf8 = ttstr(loneHigh).AsU8String();
    REQUIRE(highUtf8 == "\xed\xa0\xbd");
    REQUIRE(ttstr(highUtf8).GetLen() == 1);
    REQUIRE(ttstr(highUtf8).c_str()[0] == 0xd83d);

    const std::string lowUtf8 = ttstr(loneLow).AsU8String();
    REQUIRE(lowUtf8 == "\xed\xb8\x80");
    REQUIRE(ttstr(lowUtf8).c_str()[0] == 0xde00);
}

TEST_CASE("invalid UTF-8 is rejected instead of truncated") {
    using namespace TJS;
    tjs_char buf[8] = {};
    REQUIRE(encoding::WriteUtf16(buf, 8, "\xf0\x80\x80\x80") ==
            static_cast<size_t>(-1)); // overlong
    REQUIRE(encoding::WriteUtf16(buf, 8, "\xf4\x90\x80\x80") ==
            static_cast<size_t>(-1)); // > U+10FFFF
    REQUIRE(encoding::WriteUtf16(buf, 8, "\xc0\x80") ==
            static_cast<size_t>(-1)); // overlong 2 字节
}
