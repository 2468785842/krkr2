#include <catch2/catch_test_macros.hpp>

#include "TextEncoding.h"

#include <cstdint>
#include <string>
#include <vector>

namespace {

    using Bytes = std::vector<unsigned char>;

    TVPTextEncodingResult detect(const Bytes &data) {
        return TVPDetectTextEncoding(data.data(), data.size());
    }

    // 全局状态（强制编码、粘性默认）在用例之间必须复原。
    struct EncodingScope {
        EncodingScope() { reset(); }
        ~EncodingScope() { reset(); }

        static void reset() {
            TVPSetForcedTextEncoding("");
            TVPSetDefaultTextEncoding("UTF-8");
        }
    };

    const Bytes kSjisKana = { 0x82, 0xB1, 0x82, 0xF1, 0x82, 0xC9,
                              0x82, 0xBF, 0x82, 0xCD, 0x81, 0x41,
                              0x90, 0xA2, 0x8A, 0x45, 0x81, 0x42 };
    const Bytes kSjisMixed = { 0x23, 0x20, 0x96, 0xBC, 0x91, 0x4F, 0x3A, 0x20,
                               0x8F, 0x47, 0x96, 0xBE, 0x0D, 0x0A, 0x6E, 0x61,
                               0x6D, 0x65, 0x2C, 0x74, 0x79, 0x70, 0x65, 0x2C,
                               0x76, 0x61, 0x6C, 0x75, 0x65, 0x0D, 0x0A, 0x82,
                               0xDF, 0x82, 0xAE, 0x82, 0xE9, 0x2C, 0x31, 0x30,
                               0x30, 0x2C, 0x32, 0x30, 0x30, 0x0D, 0x0A };
    const Bytes kGbkText = { 0xD5, 0xE2, 0xCA, 0xC7, 0xD2, 0xBB, 0xB8, 0xF6,
                             0xB2, 0xE2, 0xCA, 0xD4, 0xCE, 0xC4, 0xBC, 0xFE,
                             0xA3, 0xAC, 0xCE, 0xD2, 0xC3, 0xC7, 0xCB, 0xB5,
                             0xB5, 0xC4, 0xB6, 0xD4, 0xA3, 0xAC, 0xC4, 0xE3,
                             0xBA, 0xC3, 0xCA, 0xC0, 0xBD, 0xE7, 0xA1, 0xA3 };
    const Bytes kBig5Text = { 0xB3, 0x6F, 0xAC, 0x4F, 0xA4, 0x40, 0xAD, 0xD3,
                              0xB4, 0xFA, 0xB8, 0xD5, 0xC0, 0xC9, 0xAE, 0xD7,
                              0xA1, 0x41, 0xA7, 0xDA, 0xAD, 0xCC, 0xBB, 0xA1,
                              0xAA, 0xBA, 0xB9, 0xEF, 0xA1, 0x41, 0xA7, 0x41,
                              0xA6, 0x6E, 0xA5, 0x40, 0xAC, 0xC9, 0xA1, 0x43 };
    const Bytes kEucKrText = { 0xBE, 0xC8, 0xB3, 0xE7, 0xC7, 0xCF, 0xBC, 0xBC,
                               0xBF, 0xE4, 0x2E, 0x20, 0xC0, 0xCC, 0xB0, 0xCD,
                               0xC0, 0xBA, 0x20, 0xC5, 0xD7, 0xBD, 0xBA, 0xC6,
                               0xAE, 0x20, 0xC6, 0xC4, 0xC0, 0xCF, 0xC0, 0xD4,
                               0xB4, 0xCF, 0xB4, 0xD9, 0x2E };
    const Bytes kUtf16LeAscii = {
        0x70, 0x00, 0x6C, 0x00, 0x61, 0x00, 0x69, 0x00, 0x6E, 0x00, 0x20, 0x00,
        0x61, 0x00, 0x73, 0x00, 0x63, 0x00, 0x69, 0x00, 0x69, 0x00, 0x20, 0x00,
        0x74, 0x00, 0x65, 0x00, 0x78, 0x00, 0x74, 0x00, 0x0D, 0x00, 0x0A, 0x00,
    };
    const Bytes kUtf8Text = { 0xE6, 0x97, 0xA5, 0xE6, 0x9C, 0xAC, 0xE8, 0xAA,
                              0x9E, 0xE3, 0x81, 0xAE, 0x20, 0x55, 0x54, 0x46,
                              0x2D, 0x38, 0x20, 0xE3, 0x83, 0x86, 0xE3, 0x82,
                              0xAD, 0xE3, 0x82, 0xB9, 0xE3, 0x83, 0x88 };

} // namespace

TEST_CASE("byte order marks outrank forced encoding", "[text][encoding]") {
    const EncodingScope scope;
    TVPSetForcedTextEncoding("cp932");

    const Bytes utf8Bom = { 0xEF, 0xBB, 0xBF, 0x41 };
    auto result = detect(utf8Bom);
    CHECK(result.charset == "UTF-8");
    CHECK(result.bomSize == 3);
    CHECK(result.confident);

    const Bytes utf16LeBom = { 0xFF, 0xFE, 0x41, 0x00 };
    result = detect(utf16LeBom);
    CHECK(result.charset == "UTF-16LE");
    CHECK(result.bomSize == 2);

    const Bytes utf16BeBom = { 0xFE, 0xFF, 0x00, 0x41 };
    CHECK(detect(utf16BeBom).charset == "UTF-16BE");

    // UTF-32LE 的 BOM 以 FF FE 开头，必须比 UTF-16LE 先判。
    const Bytes utf32LeBom = { 0xFF, 0xFE, 0x00, 0x00, 0x41, 0x00, 0x00, 0x00 };
    result = detect(utf32LeBom);
    CHECK(result.charset == "UTF-32LE");
    CHECK(result.bomSize == 4);

    const Bytes utf32BeBom = { 0x00, 0x00, 0xFE, 0xFF, 0x00, 0x00, 0x00, 0x41 };
    result = detect(utf32BeBom);
    CHECK(result.charset == "UTF-32BE");
    CHECK(result.bomSize == 4);
}

TEST_CASE("ascii and utf-8 need no guessing", "[text][encoding]") {
    const EncodingScope scope;

    const Bytes ascii = { 'a', 'b', 'c', '\r', '\n' };
    auto result = detect(ascii);
    CHECK(result.charset == "UTF-8");
    CHECK(result.bomSize == 0);
    CHECK(result.confident);

    // 纯 ASCII 的字节在 UTF-8 与 ASCII 下相同，直接按 UTF-8 处理。
    result = detect(kUtf8Text);
    CHECK(result.charset == "UTF-8");
    CHECK(result.confident);
}

TEST_CASE("utf-16 without a bom is recognised from the nul pattern",
          "[text][encoding]") {
    const EncodingScope scope;

    const auto result = detect(kUtf16LeAscii);
    CHECK(result.charset == "UTF-16LE");
    CHECK(result.bomSize == 0);
    CHECK(result.confident);
}

TEST_CASE("shift_jis text is detected from kana", "[text][encoding]") {
    const EncodingScope scope;

    auto result = detect(kSjisKana);
    CHECK(result.charset == "cp932");
    CHECK(result.confident);
    CHECK(TVPDefaultTextEncoding() == "cp932");
}

TEST_CASE("mostly ascii shift_jis still lands on cp932", "[text][encoding]") {
    const EncodingScope scope;

    // 文件名、表头都是 ASCII，只有几个日文词；这正是 uchardet 判错的形状。
    const auto result = detect(kSjisMixed);
    CHECK(result.charset == "cp932");
    CHECK(result.confident);
}

TEST_CASE("simplified and traditional chinese are separated",
          "[text][encoding]") {
    const EncodingScope scope;

    CHECK(detect(kGbkText).charset == "gb18030");
    CHECK(detect(kBig5Text).charset == "big5");
}

TEST_CASE("korean is detected", "[text][encoding]") {
    const EncodingScope scope;

    CHECK(detect(kEucKrText).charset == "euc-kr");
}

TEST_CASE("forced encoding overrides detection but not the bom",
          "[text][encoding]") {
    const EncodingScope scope;
    TVPSetForcedTextEncoding("gb18030");

    auto result = detect(kSjisKana);
    CHECK(result.charset == "gb18030");
    CHECK(result.confident);
    // 强制编码是宿主决定，不进入粘性默认。
    CHECK(TVPDefaultTextEncoding() == "UTF-8");

    TVPSetForcedTextEncoding("");
    CHECK(detect(kSjisKana).charset == "cp932");
}

TEST_CASE("a confident guess becomes the sticky default", "[text][encoding]") {
    const EncodingScope scope;

    REQUIRE(detect(kSjisKana).charset == "cp932");
    REQUIRE(TVPDefaultTextEncoding() == "cp932");

    // 纯 ASCII 不改变已有结论。
    const Bytes ascii = { 'x', '\r', '\n' };
    CHECK(detect(ascii).charset == "UTF-8");
    CHECK(TVPDefaultTextEncoding() == "cp932");
}

TEST_CASE("binary data falls back to the default with low confidence",
          "[text][encoding]") {
    const EncodingScope scope;

    const Bytes binary = { 0x00, 0xFF, 0x80, 0x81, 0x02, 0x03 };
    const auto result = detect(binary);
    CHECK(result.charset == "UTF-8");
    CHECK_FALSE(result.confident);
}
