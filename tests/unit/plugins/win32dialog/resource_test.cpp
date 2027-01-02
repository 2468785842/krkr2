#include <catch2/catch_test_macros.hpp>

#include "Win32DialogResource.h"

#include <initializer_list>
#include <stdexcept>

namespace {
    using namespace krkr::dialog;

    std::vector<std::uint8_t>
    Words(std::initializer_list<std::uint16_t> words) {
        std::vector<std::uint8_t> bytes;
        for(auto word : words) {
            bytes.push_back(static_cast<std::uint8_t>(word));
            bytes.push_back(static_cast<std::uint8_t>(word >> 8));
        }
        return bytes;
    }

    void CheckTruncation(const std::vector<std::uint8_t> &bytes) {
        for(std::size_t n = 0; n < bytes.size(); ++n) {
            CAPTURE(n);
            CHECK_THROWS_AS(ParseDialogResource(bytes.data(), n),
                            std::invalid_argument);
        }
    }
} // namespace

TEST_CASE(
    "win32dialog reads standard resources with aligned controls and UTF-16") {
    const auto bytes =
        Words({ 0x0040, 0x80c0, 1,      0x0100, 2,      0xffff, 4,
                80,     40,     0xffff, 25,     'C',    0,      0x4fdd,
                0x5b58, 0,      9,      'A',    0,
                0, // align first control
                3,      0x5000, 0x20,   0,      1,      2,      15,
                16,     201,    0xffff, 0x80,   0xd83d, 0xde00, 0,
                4,      0xabcd, // creation data includes the length WORD
                0,      0x5000, 0,      0,      20,     0xfffe, 18,
                9,      0xffff, 'S',    't',    'a',    't',    'i',
                'c',    0,      0xffff, 7,      0 });
    const auto dialog = ParseDialogResource(bytes.data(), bytes.size());
    CHECK(dialog.title == "保存");
    CHECK(static_cast<std::uint32_t>(dialog.style) == 0x80c00040u);
    CHECK(dialog.exStyle == 0x01000001);
    CHECK(dialog.x == -1);
    CHECK(dialog.pointSize == 9);
    CHECK(dialog.typeFace == "A");
    REQUIRE(dialog.items.size() == 2);
    CHECK(dialog.items[0].windowClass == "Button");
    CHECK(dialog.items[0].id == 201);
    CHECK(dialog.items[0].text == "\xf0\x9f\x98\x80");
    CHECK(dialog.items[0].style == 0x50000003);
    CHECK(dialog.items[0].exStyle == 0x20);
    CHECK(dialog.items[1].id == -1);
    CHECK(dialog.items[1].y == -2);
    CHECK(dialog.items[1].windowClass == "Static");
    CHECK(dialog.items[1].text == "#7");
    CheckTruncation(bytes);
}

TEST_CASE(
    "win32dialog reads extended resources with full IDs and font fields") {
    const auto bytes = Words({
        1,      0xffff, 0xaa, 0,     0x100, 0,      0x40, 0x80c0, 1,
        1,      2,      100,  80,    0,     0,      0,    12,     700,
        0x8101, 'J',    'P',  0,     0,     0,      2,    0,      0x80,
        0x5000, 3,      4,    50,    10,    0xabcd, 1,    0xffff, 0x81,
        0x6587, 0,      2,    0x1234 // two bytes after the count
    });
    const auto dialog = ParseDialogResource(bytes.data(), bytes.size());
    CHECK(dialog.title.empty());
    CHECK(dialog.exStyle == 0x100);
    CHECK(dialog.pointSize == 12);
    CHECK(dialog.weight == 700);
    CHECK(dialog.italic);
    CHECK(dialog.typeFace == "JP");
    REQUIRE(dialog.items.size() == 1);
    CHECK(dialog.items[0].windowClass == "Edit");
    CHECK(dialog.items[0].id == 0x1abcd);
    CHECK(dialog.items[0].style == 0x50000080);
    CHECK(dialog.items[0].exStyle == 2);
    CHECK(dialog.items[0].text == "文");
    CheckTruncation(bytes);
}

TEST_CASE(
    "win32dialog rejects invalid resource headers and unpaired surrogates") {
    CHECK_THROWS_AS(ParseDialogResource(nullptr, 4), std::invalid_argument);
    const auto version = Words({ 2, 0xffff, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 });
    CHECK_THROWS_AS(ParseDialogResource(version.data(), version.size()),
                    std::invalid_argument);
    const auto title =
        Words({ 0, 0, 0, 0, 0, 0, 0, 2, 2, 0, 0, 0xd811, 'a', 0 });
    CHECK_THROWS_AS(ParseDialogResource(title.data(), title.size()),
                    std::invalid_argument);
#ifdef _WIN32
    CHECK_THROWS_AS(LoadDialogResource("fixture.dll", "#65536"),
                    std::invalid_argument);
    CHECK_THROWS_AS(LoadDialogResource("fixture.dll", "#1x"),
                    std::invalid_argument);
#else
    CHECK_THROWS_AS(LoadDialogResource("fixture.dll", "#2"),
                    std::runtime_error);
#endif
}
