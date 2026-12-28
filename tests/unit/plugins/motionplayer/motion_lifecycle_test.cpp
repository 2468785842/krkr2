#include <catch2/catch_test_macros.hpp>

#include "PlayerInternal.h"
#include "tjsObject.h"

namespace {
    using namespace motion::detail;
    using Dict = PSB::PSBDictionary;

    std::shared_ptr<Dict> makeTestLayer(const char *label, int type = 0) {
        auto layer = std::make_shared<Dict>();
        layer->emplace("label", std::make_shared<PSB::PSBString>(label));
        layer->emplace("type", std::make_shared<PSB::PSBNumber>(type));
        return layer;
    }

    void appendClip(MotionSnapshot &snapshot, const char *owner,
                    const char *label, const char *parameter) {
        auto table = std::make_shared<Dict>();
        auto entry = std::make_shared<Dict>();
        entry->emplace("id", std::make_shared<PSB::PSBString>(parameter));
        table->emplace("parameterize", entry);
        snapshot.clipIndexByLabel[label] =
            static_cast<int>(snapshot.clipList.size());
        auto &clip = snapshot.clipList.emplace_back();
        clip.owner = owner;
        clip.label = label;
        clip.motionObject = table;
        clip.layerList.push_back(makeTestLayer(parameter));
        snapshot.mainTimelineLabels.push_back(label);
    }
} // namespace

TEST_CASE(
    "clip changes rebind the parameter table and replay keeps the default",
    "[motionplayer][lifecycle]") {
    motion::Player player;
    auto snapshot = std::make_shared<MotionSnapshot>();
    snapshot->variableLabels = { "x", "y", "z" };
    appendClip(*snapshot, "first", "a", "x");
    appendClip(*snapshot, "second", "a", "z");
    appendClip(*snapshot, "first", "b", "y");
    compileMotionDependencies(*snapshot);
    player.loadFromSnapshot(snapshot);
    const auto checkClip = [&](const tjs_char *name, const char *expected) {
        REQUIRE(player.playMotion(name, 0));
        const auto &rt = *player.runtime();
        REQUIRE(rt.parameterEntries.size() == 1);
        CHECK(rt.parameterEntries.front().id == expected);
        REQUIRE(rt.nodes.size() == 2);
        CHECK(rt.nodes[1].layerName == expected);
        CHECK(rt.defaultParameterEntryPtr == rt.parameterEntries.data());
        CHECK(rt.nodes[1].parameterEntry == rt.defaultParameterEntryPtr);
    };
    player.setChara(TJS_W("first"));
    checkClip(TJS_W("a"), "x");
    checkClip(TJS_W("a"), "x");
    checkClip(TJS_W("b"), "y");
    player.setChara(TJS_W("second"));
    checkClip(TJS_W("a"), "z");
}

TEST_CASE("live layer walk rejects ancestry cycles and permits sibling reuse",
          "[motionplayer][lifecycle]") {
    MotionSnapshot snapshot;
    auto parent = makeTestLayer("parent");
    auto refs = std::make_shared<PSB::PSBList>(3);
    for(int i : { 0, 1, 1 })
        refs->push_back(std::make_shared<PSB::PSBNumber>(i));
    parent->emplace("children", refs);
    snapshot.layerList = { parent, makeTestLayer("child") };
    compileMotionDependencies(snapshot);
    REQUIRE_FALSE(snapshot.dependencies->rootLayers);
    auto runtime = makePlayerRuntime();
    buildNodeTree(*runtime, snapshot, "");
    REQUIRE(runtime->nodes.size() == 5);
    CHECK(runtime->nodes[2].parentIndex == 1);
    CHECK(runtime->nodes[3].parentIndex == 1);
    CHECK(runtime->nodes[4].parentIndex == 0);
}

TEST_CASE("detached children do not retain parent access or leak layer ids",
          "[motionplayer][lifecycle]") {
    motion::ResourceManager manager;
    auto parent = std::make_unique<motion::Player>(manager);
    auto child = std::make_unique<motion::Player>(manager, parent.get());
    REQUIRE(child->parentPlayer() == parent.get());
    SECTION("tree replaced") { parent->loadFromSnapshot(nullptr); }
    SECTION("owner gone") { parent.reset(); }
    CHECK(child->parentPlayer() == nullptr);
    auto snapshot = std::make_shared<MotionSnapshot>();
    snapshot->layerList.push_back(makeTestLayer("body"));
    child->loadFromSnapshot(snapshot);
    child->playMotion(TJS_W("body"), 0);
    REQUIRE(child->runtime()->nodes.size() == 2);
    const auto first = child->runtime()->nodes[1].layerId1;
    const auto second = child->runtime()->nodes[1].layerId2;
    child.reset();
    CHECK(manager.requireLayerId() == first);
    CHECK(manager.requireLayerId() == second);
}

TEST_CASE("PSB pixel decoding rejects short data and invalid palette indices",
          "[motionplayer][lifecycle]") {
    using namespace motion::internal;
    MotionSnapshot snapshot;
    PSB::PSBResource resource;
    std::vector<std::uint8_t> decoded;
    resource.data = { 0x80, 1, 2, 3, 4 };
    CHECK(
        decodePsbPixelResource(snapshot, "eye", resource, 3, 1, true, decoded));
    CHECK(decoded.size() == 12);
    resource.data.pop_back();
    CHECK_FALSE(
        decodePsbPixelResource(snapshot, "eye", resource, 3, 1, true, decoded));
    CHECK_FALSE(decodePsbPixelResource(snapshot, "eye", resource, 3, 1, false,
                                       decoded));
    CHECK_FALSE(decodePsbPixelResource(snapshot, "eye", resource, 2147483647, 2,
                                       true, decoded));
    auto palette = std::make_shared<PSB::PSBResource>();
    palette->data = { 0, 0, 0, 255 };
    snapshot.resourcesByPath["eye/pal"] = palette;
    resource.data = { 1 };
    CHECK_FALSE(decodePsbPixelResource(snapshot, "eye", resource, 1, 1, false,
                                       decoded));
    resource.data = { 0x80, 1 };
    CHECK_FALSE(
        decodePsbPixelResource(snapshot, "eye", resource, 3, 1, true, decoded));
}

TEST_CASE(
    "direct frame progress rejects invalid steps and preserves reverse time",
    "[motionplayer][lifecycle]") {
    motion::Player player;
    player.setSpeed(true);
    player.setQueuing(false);
    player.setFrameLoopTime(7);
    for(double invalid : { std::numeric_limits<double>::infinity(),
                           std::numeric_limits<double>::quiet_NaN(),
                           std::numeric_limits<double>::max() }) {
        player.frameProgress(invalid);
        CHECK(player.getFrameLoopTime() == 7);
    }
    player.frameProgress(-1.0);
    CHECK(player.getFrameLoopTime() == 6);
}
