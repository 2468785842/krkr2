#include <catch2/catch_test_macros.hpp>

#include "PlayerInternal.h"
#include "SourceCache.h"
#include "tjsError.h"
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

TEST_CASE("zero-step timeline outputs rebuild from the current control base",
          "[motionplayer][lifecycle][timeline]") {
    auto snapshot = std::make_shared<MotionSnapshot>();
    snapshot->variableLabels = { "model" };
    snapshot->diffTimelineLabels = { "expression" };
    snapshot->fixedControllerOutputs.push_back({ "mouth", 6, 0, "talkLabel" });
    auto &binding = snapshot->timelineControlByLabel["expression"];
    binding.tracks = {
        { "face_talk", true, { { 0, false, 3, 1, true, 0 } } },
        { "driven", true, { { 0, false, 1, 1, true, 0 } } },
        { "driven", true, { { 0, false, 2, 1, true, 0 } } },
        { u8"表情", true, { { 0, false, 5, 1, true, 0 } } },
    };
    motion::Player player;
    player.loadFromSnapshot(snapshot);
    player.playTimeline("expression", 0);
    REQUIRE(player.getTimelinePlaying("expression"));
    for(double base : { 4.0, 5.0 }) {
        player.setVariable("face_talk", base);
        player.frameProgress(0);
        CHECK(player.getVariable("face_talk") == base);
        CHECK(player.getVariable("mouth") == base + 3);
        CHECK(player.getVariable("driven") == 3);
        CHECK(player.getVariable(TJS_W("表情")) == 5);
    }
    player.stopTimeline("expression");
    player.frameProgress(0);
    CHECK(player.getVariable("mouth") == 5);
    CHECK(player.getVariable("driven") == 0);
}

TEST_CASE("zero-step timeline labels preserve TJS conversion errors",
          "[motionplayer][lifecycle][timeline]") {
    auto snapshot = std::make_shared<MotionSnapshot>();
    snapshot->variableLabels = { "model" };
    snapshot->diffTimelineLabels = { "expression" };
    auto &binding = snapshot->timelineControlByLabel["expression"];
    binding.tracks = {
        { "invalid\xc0\x80", true, { { 0, false, 1, 1, true, 0 } } },
    };
    motion::Player player;
    player.loadFromSnapshot(snapshot);
    player.playTimeline("expression", 0);
    CHECK_THROWS_AS(player.frameProgress(0), TJS::eTJSVariantError);
}

TEST_CASE("prepared source candidates keep full names and bare label order",
          "[motionplayer][lifecycle][render-cache]") {
    auto runtime = makePlayerRuntime();
    auto snapshot = std::make_shared<MotionSnapshot>();
    runtime->activeMotion = snapshot;
    snapshot->resourceAliases = { "atlas" };
    snapshot->sourceCandidates = { "src/a/eye", "src/b/eye.png",
                                   "other\\eye.tlg" };
    const auto lookup = [&](const char *key) {
        std::vector<std::string> result;
        for(const auto &path :
            motion::internal::buildSourceCandidates(*runtime, ttstr(key)))
            result.push_back(narrow(path));
        return result;
    };
    CHECK(lookup("src/a/eye") ==
          std::vector<std::string>{ "src/a/eye", "src/a/eye",
                                    "psb://atlas/src/a/eye" });
    CHECK(lookup("eye") ==
          std::vector<std::string>{
              "eye", "src/a/eye", "psb://atlas/src/a/eye", "src/b/eye.png",
              "psb://atlas/src/b/eye.png", "other\\eye.tlg",
              "psb://atlas/other\\eye.tlg" });
}

TEST_CASE("prepared sources follow promoted entries and survive invalidation",
          "[motionplayer][lifecycle][render-cache]") {
    motion::SourceCache cache;
    cache.loadSourceByName("icon", tTJSVariant(1));
    cache.loadSourceByName(TJS_W("表情"), tTJSVariant(2));
    const auto revision = cache.revision();
    CHECK(cache.findPreparedSource("icon").AsInteger() == 1);
    CHECK(cache.findPreparedSource(u8"表情").AsInteger() == 2);
    CHECK(
        cache.findPreparedSource(std::string("icon\0other", 10)).AsInteger() ==
        1);
    CHECK_THROWS_AS(cache.findPreparedSource("icon\xc0\x80"),
                    TJS::eTJSVariantError);
    CHECK(cache.revision() == revision);

    // 同一个源名可以有多种混合模式，按链表顺序读取最近提升的那一项。
    const auto load = [&](int mode, int value) {
        return cache.loadRenderSourceByName("icon", tTJSVariant(value), mode,
                                            {}, nullptr, nullptr);
    };
    load(1, 3);
    load(2, 4);
    CHECK(cache.findPreparedSource("icon").AsInteger() == 4);
    load(1, 5);
    CHECK(cache.findPreparedSource("icon").AsInteger() == 5);
    cache.eraseSource("icon");
    CHECK(cache.size() == 1);
    CHECK(cache.findPreparedSource(u8"表情").AsInteger() == 2);
    cache.loadSourceByName("icon", tTJSVariant(6));
    CHECK(cache.findPreparedSource("icon").AsInteger() == 6);
    cache.clearCache();
    cache.loadSourceByName("icon", tTJSVariant(7));
    CHECK(cache.findPreparedSource("icon").AsInteger() == 7);
}

TEST_CASE(
    "prepared items keep source and geometry through stable depth sorting",
    "[motionplayer][lifecycle][render-cache]") {
    motion::SourceCache standalone;
    motion::Player player;
    player.loadFromSnapshot(std::make_shared<MotionSnapshot>());
    auto *runtime = const_cast<PlayerRuntime *>(player.runtime());
    if(!runtime->sourceCacheNative)
        runtime->sourceCacheNative = &standalone;
    runtime->nodes.clear();
    runtime->nodes.resize(6);
    for(int i = 0; i < 6; ++i) {
        auto &node = runtime->nodes[i];
        node.index = i;
        node.nodeType = 0;
        node.hasSource = true;
        node.interpolatedCache.src = "icon" + std::to_string(i);
        runtime->sourceCacheNative->loadSourceByName(
            widen(node.interpolatedCache.src), tTJSVariant(100 + i));
        node.meshControlPoints = { float(10 + i), float(20 + i) };
    }
    const auto check = [&](std::array<int, 6> depth, std::array<int, 6> order) {
        for(size_t i = 0; i < depth.size(); ++i)
            runtime->nodes[i].accumulated.posZ = depth[i];
        player.draw();
        REQUIRE(runtime->preparedRenderItems.size() == order.size());
        for(size_t i = 0; i < order.size(); ++i) {
            const auto &item = runtime->preparedRenderItems[i];
            CHECK(item.nodeIndex == order[i]);
            CHECK(item.srcRef.AsInteger() == 100 + order[i]);
            CHECK(item.worldPoints() ==
                  runtime->nodes[order[i]].meshControlPoints);
        }
    };
    check({ 2, 0, 1, 0, 2, 1 }, { 1, 3, 2, 5, 0, 4 });
    check({ 5, 4, 3, 2, 1, 0 }, { 5, 4, 3, 2, 1, 0 });
    check({ 0, 0, 0, 1, 1, 1 }, { 0, 1, 2, 3, 4, 5 });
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

TEST_CASE("PSB frame source geometry resolves nested icons and fallback paths",
          "[motionplayer][timeline]") {
    using namespace motion::internal;
    MotionSnapshot snapshot;
    auto root = std::make_shared<Dict>();
    snapshot.root = root;
    auto child = [](const auto &parent, const char *key) {
        auto node = std::make_shared<Dict>();
        parent->emplace(key, node);
        return node;
    };
    auto group = child(child(root, "source"), "face");
    auto icon = child(child(child(group, "icon"), "eye"), "left");
    icon->emplace("width", std::make_shared<PSB::PSBNumber>(1));
    icon->emplace("height", std::make_shared<PSB::PSBNumber>(1));
    icon->emplace("originX", std::make_shared<PSB::PSBNumber>(-3));
    auto texture = child(group, "texture");
    texture->emplace("width", std::make_shared<PSB::PSBNumber>(2));
    texture->emplace("height", std::make_shared<PSB::PSBNumber>(1));
    auto atlas = std::make_shared<PSB::PSBResource>();
    atlas->data.resize(8);
    snapshot.resourcesByPath["source/face/texture/pixel"] = atlas;
    auto single = std::make_shared<PSB::PSBResource>();
    single->data.resize(4);
    snapshot.resourcesByPath["source/face/icon/eye/left/pixel"] = single;

    CHECK(navigatePSBPath(root, "//source//face/icon/eye/left/") == icon);
    CHECK_FALSE(navigatePSBPath(root, "source/face/icon/eye/missing"));
    CHECK_FALSE(navigatePSBPath(root, "source/face/texture/width"));

    int w, h;
    double x, y;
    std::vector<std::uint8_t> pixels;
    const auto query = [&](const char *path) {
        return findPSBResourceBySourceName(snapshot, path, w, h, pixels, x, y,
                                           nullptr, false);
    };
    CHECK(query("src/face/eye/left") == atlas.get());
    CHECK(w == 1);
    CHECK(h == 1);
    CHECK(x == -3);
    CHECK(pixels.empty());
    snapshot.resourcesByPath.erase("source/face/texture/pixel");
    CHECK(query("src/face/eye/left") == single.get());
    CHECK(x == -3);
    CHECK(query("left") == single.get());
    CHECK(w == 1);
    CHECK(h == 1);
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
