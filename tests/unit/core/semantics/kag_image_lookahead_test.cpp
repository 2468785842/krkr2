#include "KagImageLookahead.h"
#include <catch2/catch_test_macros.hpp>

using namespace krkr::kag;

namespace {
    struct Line {
        const char16_t *Start;
        int Length;
        Line(Text line) :
            Start(line.data()), Length(static_cast<int>(line.size())) {}
    };
} // namespace

TEST_CASE(
    "KAG lookahead accepts only literal images immediately after a wait") {
    Line lines[] = { Text(u"text[p]"), Text(u"; comment"),
                     Text(u"@image layer=base storage=\"bg/one two.png\"") };
    auto next = AfterWait(lines, 3, 0, 4);
    REQUIRE(next.storage == u"bg/one two.png");
    REQUIRE(next.line == 2);
    REQUIRE(next.column == 0);
    Line in[] = { Text(u"[l][img storage=portrait page=back]") };
    auto inlineTag = AfterWait(in, 1, 0, 0);
    REQUIRE(inlineTag.storage == u"portrait");
    REQUIRE(inlineTag.column == 3);
    Line command[] = { Text(u"@p"), Text(u"[image storage=a.png]") };
    REQUIRE(AfterWait(command, 2, 0, 0).storage == u"a.png");
}

TEST_CASE("KAG lookahead never follows script, macro or control flow") {
    for(Text barrier :
        { u"@jump target=*next", u"*next", u"[iscript]", u"[if exp=x]",
          u"[macro name=m]", u"[eval exp=x]", u"[beginskip]", u"[call]",
          u"[emb exp=x]", u"[custom]", u"text" }) {
        Line lines[] = { Text(u"[p]"), Line(barrier),
                         Text(u"[image storage=a.png]") };
        REQUIRE(AfterWait(lines, 3, 0, 0).storage.empty());
    }
    Line distant[] = { Text(u"@l"), Text(u""),
                       Text(u""),   Text(u""),
                       Text(u""),   Text(u""),
                       Text(u""),   Text(u""),
                       Text(u""),   Text(u"@image storage=a.png") };
    REQUIRE(AfterWait(distant, 10, 0, 0).storage.empty());
}

TEST_CASE("KAG literal image scanner rejects dynamic attributes and ambiguous "
          "paths") {
    for(Text tag :
        { u"[image storage=&f.x]", u"[image storage=%file]",
          u"@image storage=foo cond=x", u"@image storage=foo key=123",
          u"@image storage=foo layer=&f.layer", u"@image storage=x storage=y",
          u"@image storage=\"abc", u"[[image storage=foo]",
          u"@image storage=../foo", u"@image storage=foo.jpg",
          u"@image storage=file://x", u"@image storage=foo>bar",
          u"[image storage=foo", u"[image storage=foo *]" }) {
        REQUIRE(LiteralImage(tag, true).empty());
    }
    REQUIRE(LiteralImage(u"@image storage=x", false).empty());
}
