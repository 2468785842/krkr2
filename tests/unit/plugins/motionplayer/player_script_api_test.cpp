//
// Script API surface of the MTN Player facade.
//
// The reference registers setCoord / setScale / setColor / hitTest on both
// Player and EmotePlayer (out/upstream/krkrsdl3/plugins/emoteplayer/
// emoteplayer.cpp:151-164) and dispatches hitTest(x, y) or hitTest(label, x, y)
// through dispatchEmoteHitTest (emoteplayerclass.h:28-40). These cases pin the
// bounding-box math the unlabeled overload uses.
//
#include <catch2/catch_test_macros.hpp>

#include "RuntimeSupport.h"

using motion::detail::pointInsideScaledRect;

TEST_CASE("unlabeled hit test covers the inclusive bounding box",
          "[motionplayer][hittest]") {
    // 200x100 box at (10, 20), unscaled.
    CHECK(pointInsideScaledRect(10.0, 20.0, 10.0, 20.0, 200.0, 100.0));
    CHECK(pointInsideScaledRect(110.0, 70.0, 10.0, 20.0, 200.0, 100.0));
    CHECK(pointInsideScaledRect(210.0, 120.0, 10.0, 20.0, 200.0, 100.0));
    CHECK_FALSE(pointInsideScaledRect(9.9, 70.0, 10.0, 20.0, 200.0, 100.0));
    CHECK_FALSE(pointInsideScaledRect(110.0, 120.1, 10.0, 20.0, 200.0, 100.0));
}

TEST_CASE("hit test rejects empty extents", "[motionplayer][hittest]") {
    CHECK_FALSE(pointInsideScaledRect(0.0, 0.0, 0.0, 0.0, 0.0, 100.0));
    CHECK_FALSE(pointInsideScaledRect(0.0, 0.0, 0.0, 0.0, 100.0, 0.0));
    // Mirrored (negative) extents collapse to an empty range, which is what the
    // EmotePlayer facade's inclusive `coord <= x <= coord + width * scale` check
    // returns for a negative scale.
    CHECK_FALSE(pointInsideScaledRect(-50.0, -25.0, 0.0, 0.0, -100.0, -50.0));
}
