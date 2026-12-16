// util_generic の SHA-256 実装（純粋関数層）のテスト。
// TJS 側のバインディングはエンジン初期化が必要なので、ここでは
// Digest.sha256 が使う変換・ハッシュ処理だけを直接検証する。

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <string>

#include "util_generic.h"

namespace {

    std::string Sha256OfAsciiRepeated(std::size_t count) {
        const std::string data(count, 'a');
        return UtilGeneric::Sha256Hex(data.data(), data.size());
    }

} // namespace

TEST_CASE("sha256 known vectors", "[util_generic]") {
    SECTION("empty message") {
        REQUIRE(
            UtilGeneric::Sha256Hex(nullptr, 0) ==
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    }

    SECTION("abc") {
        const std::string data = "abc";
        REQUIRE(
            UtilGeneric::Sha256Hex(data.data(), data.size()) ==
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    }

    SECTION("448 bit message") {
        const std::string data =
            "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
        REQUIRE(
            UtilGeneric::Sha256Hex(data.data(), data.size()) ==
            "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    }

    SECTION("padding boundaries") {
        REQUIRE(
            Sha256OfAsciiRepeated(55) ==
            "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318");
        REQUIRE(
            Sha256OfAsciiRepeated(56) ==
            "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a");
        REQUIRE(
            Sha256OfAsciiRepeated(64) ==
            "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb");
        REQUIRE(
            Sha256OfAsciiRepeated(119) ==
            "31eba51c313a5c08226adf18d4a359cfdfd8d2e816b13f4af952f7ea6584dcfb");
        REQUIRE(
            Sha256OfAsciiRepeated(120) ==
            "2f3d335432c70b580af0e8e1b3674a7c020d683aa5f73aaaedfdc55af904c21c");
        REQUIRE(
            Sha256OfAsciiRepeated(1000) ==
            "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
    }
}

TEST_CASE("sha256 of utf-8 bytes", "[util_generic]") {
    // 「日本語テスト」の UTF-8 表現（18 バイト）
    const std::string data = u8"日本語テスト";
    REQUIRE(data.size() == 18);
    REQUIRE(UtilGeneric::Sha256Hex(data.data(), data.size()) ==
            "4b09dffafb42f5b069c66a0283523c0e85c9af2a5530a8fbd541b3e5f9a9c7cd");
}

TEST_CASE("string digests hash utf-16 code units as little-endian bytes",
          "[util_generic]") {
    // The original plug-in digested the UTF-16 buffer directly, so the ASCII
    // string "abc" hashes to sha256(61 00 62 00 63 00) rather than sha256("abc").
    SECTION("ascii") {
        REQUIRE(UtilGeneric::Sha256HexUtf16(u"abc", 3) ==
                "13e228567e8249fce53337f25d7970de3bd68ab2653424c7b8f9fd05e33caedf");
    }

    SECTION("empty string") {
        REQUIRE(
            UtilGeneric::Sha256HexUtf16(u"", 0) ==
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    }

    SECTION("bmp characters") {
        // 「日本語」 = e5 65 2c 67 9e 8a in UTF-16LE
        REQUIRE(UtilGeneric::Sha256HexUtf16(u"日本語", 3) ==
                "7999f45aba62c81764b530f21d639a68115528211c95f8adff366d3380893f66");
    }

    SECTION("surrogate pair keeps both code units") {
        // U+1F600 = d8 3d 00 de in UTF-16LE
        const char16_t emoji[] = { 0xd83d, 0xde00 };
        REQUIRE(UtilGeneric::Sha256HexUtf16(emoji, 2) ==
                "81c96284b596ed3155a3f0f11da0dd13494dc91618323a3bff4c9701229015cc");
    }

    SECTION("code units are byte-swapped, not re-encoded") {
        // "abo" and "abc" differ in the last code unit only, yet their digests
        // are over 2-byte units, not over the ASCII bytes.
        REQUIRE(UtilGeneric::Sha256HexUtf16(u"abo", 3) ==
                "2d7de6bdbd63d77a0b4307c28031af2724f0da054ebbf7f81e4c5d2af343fa31");
    }
}
