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

#include "ResourceManager.h"
#include "RuntimeSupport.h"
#include "SeparateLayerAdaptor.h"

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
    // EmotePlayer facade's inclusive `coord <= x <= coord + width * scale`
    // check returns for a negative scale.
    CHECK_FALSE(pointInsideScaledRect(-50.0, -25.0, 0.0, 0.0, -100.0, -50.0));
}

TEST_CASE("released layer ids are reused lowest-first",
          "[motionplayer][resource]") {
    motion::ResourceManager manager;
    const tjs_int first = manager.requireLayerId();
    const tjs_int second = manager.requireLayerId();
    REQUIRE(first > 0);
    REQUIRE(second > first);
    manager.releaseLayerId(-1);
    manager.releaseLayerId(second + 10);
    manager.releaseLayerId(second);
    manager.releaseLayerId(first);
    manager.releaseLayerId(first);
    CHECK(manager.requireLayerId() == first);
    CHECK(manager.requireLayerId() == second);
    // 仍占用的 ID 不会被再次发出。
    CHECK(manager.requireLayerId() == second + 1);
    const auto named = manager.requireLayerIdForName(TJS_W("eye"));
    manager.releaseLayerId(named);
    CHECK(manager.requireLayerId() == named);
    CHECK(manager.requireLayerIdForName(TJS_W("eye")) == named + 1);
}

TEST_CASE("SLA ordinals retain nodes across reordered and changed draws",
          "[motionplayer][sla]") {
    motion::NativeSLAOrderedMap previous, active;
    motion::NativeSLAPayload source;
    source.key = TJS_W("eye");
    source.vertices = { 1, 2, 3, 4 };
    auto &first = previous.ensure(1);
    first.payload = source;
    first.payload.layerVariant = tTJSVariant(41);
    auto *vertices = first.payload.vertices.data();
    previous.ensure(2).payload.layerVariant = tTJSVariant(42);
    previous.ensure(3);
    auto &changed = active.resolve(2, source, previous);
    CHECK(changed.payload.compatibleWith(source));
    CHECK(changed.payload.layerVariant.AsInteger() == 42);
    auto &same = active.resolve(1, source, previous);
    CHECK(&same == &first);
    CHECK(same.payload.vertices.data() == vertices);
    CHECK(same.payload.layerVariant.AsInteger() == 41);
    CHECK(previous.find(3) != previous.end());
    CHECK(active.find(3) == active.end());
    source.layerVariant = tTJSVariant(99);
    CHECK(active.resolve(4, source, previous).payload.layerVariant.Type() ==
          tvtVoid);
}
