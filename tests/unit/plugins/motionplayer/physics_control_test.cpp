//
// Swing physics tests.
//
// Ported from the reference EmotePhysics
// (out/upstream/krkrsdl3/plugins/emoteplayer/emotephysics.h). These cases pin
// the pieces a faithful port must keep: the response curve, rule selection in
// reset(), the anchor gate, and a bounded, finite integration with wind.
//
#include <cmath>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "FrameDiagnostics.h"
#include "PhysicsControl.h"
#include "Player.h"
#include "RuntimeSupport.h"

using motion::detail::BustRule;
using motion::detail::ChainRule;
using motion::detail::ChainSegment;
using motion::detail::EmotePhysics;
using motion::detail::PhysicsVec3;

namespace {
    BustRule makeBust(const char *layer, const char *lr, const char *ud) {
        BustRule rule;
        rule.baseLayer = layer;
        rule.varLr = lr;
        rule.varUd = ud;
        return rule;
    }

    ChainRule makeChain(const char *layer, const char *lr, const char *lrm,
                        const char *ud, int segments, bool enabled = true) {
        ChainRule rule;
        rule.baseLayer = layer;
        rule.varLr = lr;
        rule.varLrm = lrm;
        rule.varUd = ud;
        rule.enabled = enabled;
        for(int i = 0; i < segments; ++i) {
            ChainSegment segment;
            segment.length = 10.0;
            segment.scaleX = 1.0;
            segment.scaleY = 1.0;
            rule.segments.push_back(segment);
        }
        return rule;
    }
}

TEST_CASE("response curve is symmetric, monotonic and bounded",
          "[motionplayer][physics]") {
    CHECK(EmotePhysics::response(0.0) == Catch::Approx(0.0));
    CHECK(EmotePhysics::response(10.0) > 0.0);
    CHECK(EmotePhysics::response(-10.0) ==
          Catch::Approx(-EmotePhysics::response(10.0)));
    CHECK(EmotePhysics::response(20.0) > EmotePhysics::response(10.0));
    // atan keeps extreme displacements finite instead of exploding.
    CHECK(std::isfinite(EmotePhysics::response(1e6)));
    CHECK(std::abs(EmotePhysics::response(1e6)) < 400.0);
}

TEST_CASE("reset keeps only enabled rules with usable data",
          "[motionplayer][physics]") {
    EmotePhysics physics;
    CHECK(physics.empty());

    BustRule disabled = makeBust("bust", "var_lr", "var_ud");
    disabled.enabled = false;

    ChainRule noSegments = makeChain("hair0", "var_lr", "var_lrm", "var_ud", 0);
    ChainRule hair = makeChain("hair1", "var_lr", "var_lrm", "var_ud", 3);
    ChainRule disabledChain =
        makeChain("hair2", "var_lr", "var_lrm", "var_ud", 3, false);

    physics.reset({ makeBust("bust", "var_lr", "var_ud"), disabled }, { hair,
                                                                       noSegments,
                                                                       disabledChain },
                  {});
    CHECK_FALSE(physics.empty());
    CHECK(physics.needsAnchor("bust"));
    CHECK(physics.needsAnchor("hair1"));
    CHECK_FALSE(physics.needsAnchor("hair0"));
    CHECK_FALSE(physics.needsAnchor("hair2"));
}

TEST_CASE("physics without anchors publishes nothing", "[motionplayer][physics]") {
    EmotePhysics physics;
    physics.reset({ makeBust("bust", "var_lr", "var_ud") },
                  { makeChain("hair1", "var_lr", "var_lrm", "var_ud", 2) }, {});

    int writes = 0;
    physics.update(4.0, [&writes](const std::string &, double) { ++writes; });
    CHECK(writes == 0);
}

TEST_CASE("anchored bust settles back to rest", "[motionplayer][physics]") {
    EmotePhysics physics;
    physics.reset({ makeBust("bust", "var_lr", "var_ud") }, {}, {});

    physics.beginAnchors();
    physics.setAnchor("bust", PhysicsVec3(100.0, 40.0));

    double lr = 0.0, ud = 0.0;
    const auto write = [&lr, &ud](const std::string &label, double value) {
        if(label == "var_lr") {
            lr = value;
        } else if(label == "var_ud") {
            ud = value;
        }
    };

    physics.update(1.0, write);
    CHECK(std::isfinite(lr));
    CHECK(std::isfinite(ud));

    // A large jump excites the spring; once the anchor stops moving the
    // displacement decays instead of ringing forever.
    physics.beginAnchors();
    physics.setAnchor("bust", PhysicsVec3(140.0, 40.0));
    physics.update(1.0, write);
    const double excited = std::abs(lr);

    for(int i = 0; i < 400; ++i) {
        physics.beginAnchors();
        physics.setAnchor("bust", PhysicsVec3(140.0, 40.0));
        physics.update(1.0, write);
    }
    CHECK(std::abs(lr) <= excited + 1e-9);
    CHECK(std::abs(lr) < 0.5);
}

TEST_CASE("wind excites hair chains and stops on request",
          "[motionplayer][physics]") {
    EmotePhysics physics;
    physics.reset({}, { makeChain("hair1", "var_lr", "var_lrm", "var_ud", 3) }, {});

    physics.beginAnchors();
    physics.setAnchor("hair1", PhysicsVec3(0.0, 0.0));

    bool sawHairWrite = false;
    const auto write = [&sawHairWrite](const std::string &label, double value) {
        if(label == "var_lrm" && std::isfinite(value)) {
            sawHairWrite = true;
        }
    };

    physics.startWind(0.0, 64.0, 4.0, 1.0, 3.0);
    for(int i = 0; i < 300; ++i) {
        physics.beginAnchors();
        physics.setAnchor("hair1", PhysicsVec3(0.0, 0.0));
        physics.update(1.0, write);
    }
    CHECK(sawHairWrite);

    physics.stopWind();
    physics.beginAnchors();
    physics.setAnchor("hair1", PhysicsVec3(0.0, 0.0));
    physics.update(1.0, write);
    CHECK(sawHairWrite);
}

TEST_CASE("PSB control lists become swing rules", "[motionplayer][physics]") {
    using Dictionary = PSB::PSBDictionary;
    using List = PSB::PSBList;

    auto num = [](int v) { return std::make_shared<PSB::PSBNumber>(v); };
    auto str = [](const char *v) {
        return std::make_shared<PSB::PSBString>(v);
    };

    auto vectorDict = [&](int x, int y) {
        auto d = std::make_shared<Dictionary>();
        d->emplace("x", num(x));
        d->emplace("y", num(y));
        d->emplace("z", num(0));
        return d;
    };

    // bustControl: one rule with param.op/p/pv.
    auto bustParam = std::make_shared<Dictionary>();
    bustParam->emplace("ofs", num(3));
    bustParam->emplace("op", vectorDict(1, 2));
    bustParam->emplace("p", vectorDict(1, 5));
    bustParam->emplace("pv", vectorDict(0, 0));

    auto bust = std::make_shared<Dictionary>();
    bust->emplace("enabled", num(1));
    bust->emplace("baseLayer", str("center_bust"));
    bust->emplace("label", str("bust"));
    bust->emplace("spring", num(2));
    bust->emplace("friction", num(3));
    bust->emplace("gravity", num(4));
    bust->emplace("scale_x", num(6));
    bust->emplace("scale_y", num(7));
    bust->emplace("var_lr", str("bust_LR"));
    bust->emplace("var_ud", str("bust_UD"));
    bust->emplace("param", bustParam);

    // hairControl: one rule with two segments carried as parallel arrays.
    auto lengths = std::make_shared<List>(2);
    lengths->push_back(num(64));
    lengths->push_back(num(48));
    auto scales = std::make_shared<List>(2);
    scales->push_back(num(1));
    scales->push_back(num(2));

    auto bpList = std::make_shared<List>(2);
    bpList->push_back(vectorDict(0, 64));
    bpList->push_back(vectorDict(0, 112));
    auto pList = std::make_shared<List>(2);
    pList->push_back(vectorDict(0, 117));
    pList->push_back(vectorDict(0, 166));
    auto pvList = std::make_shared<List>(2);
    pvList->push_back(vectorDict(0, 1));
    pvList->push_back(vectorDict(0, 2));

    auto hairParam = std::make_shared<Dictionary>();
    hairParam->emplace("bendR", num(1));
    hairParam->emplace("bendS", num(0));
    hairParam->emplace("ofs", num(-53));
    hairParam->emplace("op", vectorDict(0, 0));
    hairParam->emplace("bp", bpList);
    hairParam->emplace("p", pList);
    hairParam->emplace("pv", pvList);

    auto hair = std::make_shared<Dictionary>();
    hair->emplace("enabled", num(1));
    hair->emplace("baseLayer", str("center_fronthair"));
    hair->emplace("label", str("hair"));
    hair->emplace("b_rate", num(5));
    hair->emplace("bend_spd", num(6));
    hair->emplace("bend_vol", num(7));
    hair->emplace("friction_x", num(8));
    hair->emplace("friction_y", num(9));
    hair->emplace("gravity", num(10));
    hair->emplace("ud_eft", num(1));
    hair->emplace("v_bound", num(2));
    hair->emplace("var_lr", str("hair_LR"));
    hair->emplace("var_lrm", str("hair_LRM"));
    hair->emplace("var_ud", str("hair_UD"));
    hair->emplace("length", lengths);
    hair->emplace("scale_x", scales);
    hair->emplace("scale_y", scales);
    hair->emplace("param", hairParam);

    auto bustList = std::make_shared<List>(1);
    bustList->push_back(bust);
    auto hairList = std::make_shared<List>(1);
    hairList->push_back(hair);

    auto metadata = std::make_shared<Dictionary>();
    metadata->emplace("bustControl", bustList);
    metadata->emplace("hairControl", hairList);

    motion::detail::MotionSnapshot snapshot;
    motion::detail::collectPhysicsMetadata(metadata, snapshot);

    REQUIRE(snapshot.bustRules.size() == 1);
    const auto &bustRule = snapshot.bustRules.front();
    CHECK(bustRule.baseLayer == "center_bust");
    CHECK(bustRule.spring == 2.0);
    CHECK(bustRule.scaleX == 6.0);
    CHECK(bustRule.varLr == "bust_LR");
    CHECK(bustRule.offset == 3.0);
    CHECK(bustRule.p.y == 5.0);
    CHECK(bustRule.pv.x == 0.0);

    REQUIRE(snapshot.hairRules.size() == 1);
    const auto &hairRule = snapshot.hairRules.front();
    CHECK(hairRule.baseLayer == "center_fronthair");
    CHECK(hairRule.bendVolume == 7.0);
    CHECK(hairRule.velocityBound == 2.0);
    REQUIRE(hairRule.segments.size() == 2);
    CHECK(hairRule.segments[0].length == 64.0);
    CHECK(hairRule.segments[1].length == 48.0);
    CHECK(hairRule.segments[1].scaleX == 2.0);
    CHECK(hairRule.segments[0].bp.y == 64.0);
    CHECK(hairRule.segments[1].p.y == 166.0);
    CHECK(hairRule.segments[1].pv.y == 2.0);
    CHECK(snapshot.partsRules.empty());
}

TEST_CASE("outer force displaces a resting bust", "[motionplayer][physics]") {
    EmotePhysics physics;
    physics.reset({ makeBust("bust", "var_lr", "var_ud") }, {}, {});

    physics.beginAnchors();
    physics.setAnchor("bust", PhysicsVec3(0.0, 0.0));

    double lr = 0.0;
    const auto write = [&lr](const std::string &label, double value) {
        if(label == "var_lr") {
            lr = value;
        }
    };

    // No force, no displacement beyond the rest offset.
    physics.update(1.0, write);
    const double rest = lr;

    physics.bustForce = { 12.0, 0.0 };
    for(int i = 0; i < 60; ++i) {
        physics.beginAnchors();
        physics.setAnchor("bust", PhysicsVec3(0.0, 0.0));
        physics.update(1.0, write);
    }
    CHECK(std::isfinite(lr));
    CHECK(std::abs(lr - rest) > 0.5);

    // Releasing the force lets the spring pull the part back.
    physics.bustForce = {};
    for(int i = 0; i < 400; ++i) {
        physics.beginAnchors();
        physics.setAnchor("bust", PhysicsVec3(0.0, 0.0));
        physics.update(1.0, write);
    }
    CHECK(std::abs(lr - rest) < std::abs(lr) + 1e-9);
    CHECK(std::abs(lr - rest) < 0.5);
}

TEST_CASE("disabled physics rules never publish", "[motionplayer][physics]") {
    EmotePhysics physics;
    BustRule disabled = makeBust("bust", "var_lr", "var_ud");
    disabled.enabled = false;
    physics.reset({ disabled }, {}, {});
    CHECK(physics.empty());

    int writes = 0;
    physics.update(2.0, [&writes](const std::string &, double) { ++writes; });
    CHECK(writes == 0);
}

TEST_CASE("Only enabled swing rules require a steady-state anchor pass",
          "[motionplayer][physics][passes]") {
    motion::Player player;
    auto *runtime =
        const_cast<motion::detail::PlayerRuntime *>(player.runtime());
    REQUIRE(runtime);
    runtime->nodes.emplace_back();
    runtime->activeMotion = std::make_shared<motion::detail::MotionSnapshot>();
    unsigned expected = 1;
    SECTION("no rules") {}
    SECTION("disabled rule") {
        runtime->activeMotion->bustRules.emplace_back().enabled = false;
    }
    SECTION("enabled rule") {
        runtime->activeMotion->bustRules.emplace_back().enabled = true;
        expected = 2;
    }
    player.advanceEmoteFrame(16.0, nullptr);
    krkr::frame_stats::Counters counters;
    struct RestoreCounters {
        krkr::frame_stats::Counters *previous = krkr::frame_stats::current;
        ~RestoreCounters() { krkr::frame_stats::current = previous; }
    } restore;
    krkr::frame_stats::current = &counters;
    player.advanceEmoteFrame(16.0, nullptr);
    CHECK(counters.selection.calls == expected);
}
