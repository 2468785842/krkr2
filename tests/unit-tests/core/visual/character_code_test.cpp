#include <catch2/catch_test_macros.hpp>

#include "CharacterCode.h"

#include <vector>

namespace {

    tTVPCharCode readOne(const std::u16string_view text, std::size_t &offset) {
        const tjs_char *p = text.data() + offset;
        const tTVPCharCode code = TVPNextCodePoint(p);
        offset = static_cast<std::size_t>(p - text.data());
        return code;
    }

} // namespace

TEST_CASE("BMP 字符按单码元读取") {
    const std::u16string_view text = u"あA1";
    std::size_t offset = 0;
    REQUIRE(readOne(text, offset) == 0x3042);
    REQUIRE(readOne(text, offset) == 'A');
    REQUIRE(readOne(text, offset) == '1');
    REQUIRE(offset == text.size());
}

TEST_CASE("代理对合并成一个补充平面码点") {
    const std::u16string_view text = u"😀"; // U+1F600
    std::size_t offset = 0;
    REQUIRE(readOne(text, offset) == 0x1f600);
    REQUIRE(offset == 2);
}

TEST_CASE("孤立代理按原值返回且不越界读取") {
    // C++ 字面量不能直接写代理码点，这里显式构造 UTF-16 串。
    std::u16string high(1, static_cast<char16_t>(0xd83d));
    const std::u16string_view highView(high);
    std::size_t offset = 0;
    REQUIRE(readOne(highView, offset) == 0xd83d);
    REQUIRE(offset == 1);

    std::u16string low(1, static_cast<char16_t>(0xde00));
    const std::u16string_view lowView(low);
    offset = 0;
    REQUIRE(readOne(lowView, offset) == 0xde00);
    REQUIRE(offset == 1);

    // 高位代理后面不是低位代理：高位原样返回，低位留给下一次读取。
    std::u16string broken;
    broken.push_back(static_cast<char16_t>(0xd83d));
    broken.push_back(u'A');
    const std::u16string_view brokenView(broken);
    offset = 0;
    REQUIRE(readOne(brokenView, offset) == 0xd83d);
    REQUIRE(readOne(brokenView, offset) == 'A');
    REQUIRE(offset == 2);
}

TEST_CASE("混合文本按码点计数与按码元计数不同") {
    const std::u16string_view text = u"a😀b";
    std::vector<tTVPCharCode> codes;
    std::size_t offset = 0;
    while(offset < text.size())
        codes.push_back(readOne(text, offset));

    REQUIRE(codes == std::vector<tTVPCharCode>{ 'a', 0x1f600, 'b' });
    REQUIRE(text.size() == 4); // 脚本可见的 length 仍是码元数
}
