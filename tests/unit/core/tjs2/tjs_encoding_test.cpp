#include <catch2/catch_test_macros.hpp>

#include "tjsEncoding.h"
#include "tjsString.h"

using namespace TJS;

TEST_CASE("encoding layer round-trips BMP and supplementary text") {
    const tjs_char *text = u"日本語と中文-😀";
    const std::string utf8 = encoding::ToUtf8(text);
    REQUIRE(utf8 == u8"日本語と中文-😀");

    std::u16string back;
    REQUIRE(encoding::FromUtf8(utf8, back));
    REQUIRE(back == std::u16string(text));
}

TEST_CASE("encoding layer keeps unpaired surrogates as WTF-8") {
    const tjs_char loneHigh[] = { 0xd83d, 0 };
    const std::string high = encoding::ToUtf8(loneHigh);
    REQUIRE(high == "\xed\xa0\xbd");

    std::u16string back;
    REQUIRE(encoding::FromUtf8(high, back));
    REQUIRE(back.size() == 1);
    REQUIRE(back[0] == 0xd83d);
}

TEST_CASE("FromUtf8 rejects invalid input without touching the output") {
    std::u16string out = u"unchanged";
    REQUIRE_FALSE(encoding::FromUtf8("\xf0\x80\x80\x80", out)); // overlong
    REQUIRE_FALSE(encoding::FromUtf8("\xf4\x90\x80\x80", out)); // > U+10FFFF
    REQUIRE_FALSE(encoding::FromUtf8("\xc0\x80", out)); // overlong 2 字节
    REQUIRE(out == u"unchanged");
}

TEST_CASE("FromUtf8 accepts empty input") {
    std::u16string out = u"stale";
    REQUIRE(encoding::FromUtf8("", out));
    REQUIRE(out.empty());
}

TEST_CASE("null and empty pointers convert to empty results") {
    REQUIRE(encoding::ToUtf8(nullptr).empty());
    REQUIRE(encoding::ToWide(nullptr).empty());
    REQUIRE(encoding::Utf8Length(nullptr) == 0);
    REQUIRE(encoding::ToUtf8(u"").empty());
    REQUIRE(encoding::ToWide(u"").empty());
}

TEST_CASE("WriteUtf8 writes whole text and reports capacity exhaustion") {
    // 每个汉字 3 字节。
    tjs_nchar buf[16] = {};
    const size_t written = encoding::WriteUtf8(buf, sizeof(buf), u"日本語");
    REQUIRE(written == 9);
    REQUIRE(std::string(buf, written) == u8"日本語");

    // 容量 4 只够一个汉字，TJS_wcstombs 返回 -1 而不是截断。
    REQUIRE(encoding::WriteUtf8(buf, 4, u"日本語") ==
            static_cast<size_t>(-1));
}

TEST_CASE("ToWide follows the platform wchar_t width") {
    const std::wstring wide = encoding::ToWide(u"A😀");
    REQUIRE(wide.front() == L'A');
    if constexpr(sizeof(wchar_t) == 2) {
        REQUIRE(wide.size() == 3); // A + 代理对
    } else {
        REQUIRE(wide.size() == 2); // A + U+1F600
        REQUIRE(wide[1] == 0x1F600);
    }
}

TEST_CASE("tTJSString conversion helpers agree with the encoding layer") {
    const ttstr value(u"混合 mixed テキスト");
    REQUIRE(value.AsU8String() == encoding::ToUtf8(value.c_str()));
    REQUIRE(value.AsU8String() == value.AsU8String());
    REQUIRE(value.toWString() == encoding::ToWide(value.c_str()));
}
