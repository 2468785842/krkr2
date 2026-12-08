#include "TextComposeRoute.h"

#include <catch2/catch_test_macros.hpp>

// 文字合成路由的判定与回退计数是"不静默失效"的判据来源：
// 多色字形必须走软件合成，回退必须被计数并按节奏打印。
TEST_CASE("multi-color glyph routes to software compose") {
    REQUIRE(krkr::render::GlyphNeedsSoftwareCompose(true));
    REQUIRE_FALSE(krkr::render::GlyphNeedsSoftwareCompose(false));
}

TEST_CASE("text fallback counter prints first hit then throttles") {
    krkr::render::TextFallbackCounter counter;
    REQUIRE(counter.count == 0);
    // 首次命中必须打印，否则回退就是静默的。
    REQUIRE(counter.Bump());
    REQUIRE(counter.count == 1);
    REQUIRE(counter.printed == 1);
    // 默认每 100 次一条，中间不刷屏：count=2..100 都不打印。
    for(int i = 0; i < 99; i++)
        REQUIRE_FALSE(counter.Bump());
    REQUIRE(counter.count == 100);
    REQUIRE(counter.printed == 1);
    // 距上一次打印满 100 次才再打一条。
    REQUIRE(counter.Bump());
    REQUIRE(counter.count == 101);
    REQUIRE(counter.printed == 101);
}

TEST_CASE("text fallback counter honours a custom step") {
    krkr::render::TextFallbackCounter counter;
    REQUIRE(counter.Bump(3)); // 第 1 次命中立刻打印
    REQUIRE_FALSE(counter.Bump(3)); // count=2，距上次打印 1
    REQUIRE_FALSE(counter.Bump(3)); // count=3，距上次打印 2
    REQUIRE(counter.Bump(3)); // count=4，距上次打印 3 -> 打印
    REQUIRE(counter.printed == 4);
}
