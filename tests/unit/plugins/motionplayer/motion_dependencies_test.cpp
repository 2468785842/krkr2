#include <catch2/catch_test_macros.hpp>

#include "EnvSwitch.h"
#include "PlayerInternal.h"
#include "ResourceManager.h"
#include "test_config.h"

namespace {
    using namespace motion::detail;
    using Dict = PSB::PSBDictionary;
    using List = PSB::PSBList;

    auto layer(int slot = -1) {
        auto result = std::make_shared<Dict>();
        result->emplace("type", std::make_shared<PSB::PSBNumber>(0));
        if(slot >= 0)
            result->emplace("parameterize",
                            std::make_shared<PSB::PSBNumber>(slot));
        return result;
    }
} // namespace

static auto loadDependencyFixture() {
    return loadMotionSnapshot(
        KRKR2_TEST_DATA_DIR "/emote/e-mote3.0バニラパジャマa.psb", 742877301);
}

TEST_CASE("motion hints stay private and are consumed only once",
          "[motionplayer][preload]") {
    using Manager = motion::ResourceManager;
    const auto sample = loadDependencyFixture();
    REQUIRE(sample);
    const auto path = widen(sample->path);
    const auto setSeed = [](tjs_int seed) {
        tTJSVariant value(seed);
        tTJSVariant *arg = &value;
        return Manager::setEmotePSBDecryptSeed(nullptr, 1, &arg, nullptr);
    };
    struct RestoreSeed {
        decltype(setSeed) set;
        tjs_int original = Manager::getEmotePSBDecryptSeed();
        ~RestoreSeed() { set(original); }
    } restore{ setSeed };
    REQUIRE(setSeed(sample->file->getSeed()) == TJS_S_OK);
    Manager scene(nullptr, 64 * 1024 * 1024), player;
    Manager tiny(nullptr, 1);
    CHECK_FALSE(tiny.preload(path));
    CHECK_FALSE(scene.preload(ttstr{}));
    REQUIRE(scene.preload(path));
    REQUIRE(scene.preload(path));
    CHECK_FALSE(scene.isExistMotion(path));
    CHECK(scene.getLastLoadedModule().Type() == tvtVoid);
    CHECK(scene.uniqueCachedModuleCount() == 0);
    CHECK(scene.preloadTextures(path, 0) == 0);
    CHECK(scene.preloadTextures(path, 1) == 1);
    CHECK(player.preloadTextures(path, 1) == 0);
    SECTION("load on a different layer manager consumes the hint") {
        const auto first = player.load(path);
        REQUIRE(first.Type() == tvtObject);
        CHECK(player.isExistMotion(path));
        CHECK_FALSE(scene.isExistMotion(path));
        CHECK(scene.preloadTextures(path, 1) == 0);
        const auto second = player.load(path);
        REQUIRE(second.Type() == tvtObject);
        CHECK(first.AsObjectNoAddRef() != second.AsObjectNoAddRef());
        CHECK(lookupModuleSnapshot(first) != lookupModuleSnapshot(second));
    }
    SECTION("unload and clear also cancel unpublished work") {
        scene.unload(path);
        CHECK(scene.preloadTextures(path, 1) == 0);
        REQUIRE(scene.preload(path));
        scene.clearCache();
        CHECK(scene.preloadTextures(path, 1) == 0);
    }
    SECTION("hints cannot use a new seed") {
        REQUIRE(setSeed(0) == TJS_S_OK);
        CHECK(scene.preloadTextures(path, 1) == 0);
    }
}

TEST_CASE("loading PSB compiles ordered dependencies before activation",
          "[motionplayer][dependencies]") {
    const auto snapshot = loadDependencyFixture();
    REQUIRE(snapshot);
    if(!krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_DEPENDENCIES", true)) {
        CHECK_FALSE(snapshot->dependencies);
        return;
    }
    REQUIRE(snapshot->dependencies);
    const auto &compiled = *snapshot->dependencies;
    CHECK(compiled.clipLayers.size() == snapshot->clipList.size());
    CHECK_FALSE(compiled.parameters.empty());
    CHECK_FALSE(compiled.timelines.empty());
    std::unordered_map<std::string, TimelineState> reference, actual;
    primeTimelineStates(reference, *snapshot);
    restoreTimelineDefaults(actual, compiled);
    REQUIRE(actual.size() == reference.size());
    for(const auto &[key, expected] : reference) {
        const auto &entry = actual.at(key);
        CHECK(entry.loop == expected.loop);
        CHECK(entry.loopTime == expected.loopTime);
        CHECK(entry.totalFrames == expected.totalFrames);
    }
}

TEST_CASE("same resource activation recycles only clean timeline storage",
          "[motionplayer][dependencies][reload]") {
    using motion::internal::activateMotion;
    auto snapshot = std::make_shared<MotionSnapshot>();
    snapshot->mainTimelineLabels = { "idle", "blink" };
    snapshot->diffTimelineLabels = { "blink", "look" };
    snapshot->timelineTotalFrames["idle"] = 12;
    snapshot->loopTimelines["idle"] = true;
    compileMotionDependencies(*snapshot);
    auto runtime = makePlayerRuntime();
    activateMotion(*runtime, snapshot);
    REQUIRE(runtime->timelines.size() == 3);
    auto &old = runtime->timelines.at("idle");
    auto *address = &old;
    old.flags = 3;
    old.playing = old.wasPlaying = old.controlInitialized = true;
    old.blendRatio = .4;
    old.currentTime = old.controlLastAppliedTime = old.loopTime = 6;
    old.controlFrameCursor.push_back(1);
    old.controlTrackValues.push_back(.5f);
    old.controlTrackAnimators.emplace_back();
    old.controlInitialValues["v"] = 7;
    old.blendAutoStop = true;
    old.blendAnimator.active = true;
    old.blendAnimator.queue.emplace_back();
    old.controlBlend.set(0, 1, 3);
    runtime->playingTimelineLabels.push_back("blink");
    activateMotion(*runtime, snapshot);
    const auto &clean = runtime->timelines.at("idle");
    CHECK(&clean == address);
    CHECK(clean.flags == 0);
    CHECK_FALSE(clean.playing);
    CHECK_FALSE(clean.wasPlaying);
    CHECK(clean.currentTime == 0);
    CHECK(clean.loop);
    CHECK(clean.loopTime == -1);
    CHECK(clean.totalFrames == 12);
    CHECK(clean.blendRatio == 1);
    CHECK_FALSE(clean.controlInitialized);
    CHECK(clean.controlLastAppliedTime == 0);
    CHECK(clean.controlFrameCursor.empty());
    CHECK(clean.controlTrackValues.empty());
    CHECK(clean.controlTrackAnimators.empty());
    CHECK(clean.controlInitialValues.empty());
    CHECK_FALSE(clean.blendAutoStop);
    CHECK_FALSE(clean.blendAnimator.active);
    CHECK(clean.blendAnimator.queue.empty());
    CHECK_FALSE(clean.controlBlend.armed);
    CHECK(runtime->playingTimelineLabels ==
          std::vector<std::string>{ "blink" });

    runtime->timelines.erase("blink");
    runtime->timelines["stale"].playing = true;
    activateMotion(*runtime, snapshot);
    CHECK(runtime->timelines.count("stale") == 0);
    CHECK(runtime->timelines.count("blink") == 1);
    auto other = std::make_shared<MotionSnapshot>();
    other->mainTimelineLabels = { "idle" };
    compileMotionDependencies(*other);
    activateMotion(*runtime, other);
    REQUIRE(runtime->timelines.size() == 1);
    CHECK_FALSE(runtime->timelines.at("idle").loop);
    CHECK(runtime->timelines.at("idle").totalFrames == 0);
}

TEST_CASE("parameter consumers predict changed subtrees without sharing state",
          "[motionplayer][dependencies]") {
    auto snapshot = std::make_shared<MotionSnapshot>();
    auto parent = layer(0);
    auto children = std::make_shared<List>(1);
    children->push_back(std::make_shared<PSB::PSBNumber>(1));
    parent->emplace("children", children);
    auto duplicate = layer();
    snapshot->layerList = { parent, duplicate, layer(1) };
    compileMotionDependencies(*snapshot);
    auto plan = snapshot->dependencies->rootLayers;
    REQUIRE(plan);
    REQUIRE(plan->layers.size() == 5);
    CHECK(plan->layers[1].end == 3);
    CHECK(plan->layers[2].parent == 1);
    CHECK(plan->layers[3].parent == 0);
    CHECK(plan->staticNodes == std::vector<size_t>{ 2, 3 });
    CHECK(plan->dynamicNodes == std::vector<size_t>{ 1, 4 });
    CHECK(plan->consumers.at(0) == std::vector<size_t>{ 1 });
    auto first = makePlayerRuntime();
    auto second = makePlayerRuntime();
    for(auto *runtime : { first.get(), second.get() }) {
        runtime->activeMotion = snapshot;
        runtime->parameterEntries.resize(2);
        buildNodeTree(*runtime, *snapshot, "");
        REQUIRE(runtime->layerDependencies == plan);
        predictDirtyNodes(*runtime);
        REQUIRE(runtime->dirtyPrediction);
        CHECK(runtime->dirtyPrediction->nodes ==
              std::vector<unsigned char>(5, 1));
        predictDirtyNodes(*runtime);
        CHECK(runtime->dirtyPrediction->nodes ==
              std::vector<unsigned char>(5, 0));
    }
    first->parameterEntries[0].value = 1;
    predictDirtyNodes(*first);
    CHECK(first->dirtyPrediction->nodes ==
          std::vector<unsigned char>{ 1, 1, 1, 0, 0 });
    CHECK(second->dirtyPrediction->nodes == std::vector<unsigned char>(5, 0));
    first->parameterEntries[1].mode = 1;
    predictDirtyNodes(*first);
    CHECK(first->dirtyPrediction->nodes ==
          std::vector<unsigned char>{ 1, 0, 0, 0, 1 });
    ++evaluationInputVersion(first->inputVersions,
                             EvaluationInputKind::Physics);
    predictDirtyNodes(*first);
    CHECK(first->dirtyPrediction->nodes == std::vector<unsigned char>(5, 1));
    ++first->evaluationGeneration.physicsRules;
    predictDirtyNodes(*first);
    CHECK(first->dirtyPrediction->nodes == std::vector<unsigned char>(5, 1));
    resetNodeTreeKeepRoot(*first);
    CHECK_FALSE(first->layerDependencies);
    CHECK_FALSE(first->dirtyPrediction);
    snapshot->layerList[1] = layer(1);
    buildNodeTree(*first, *snapshot, "");
    CHECK_FALSE(first->layerDependencies);
    REQUIRE(first->nodes.size() == 5);
    CHECK(first->nodes[2].parameterEntry == &first->parameterEntries[1]);
    predictDirtyNodes(*first);
    CHECK(first->dirtyPrediction->nodes == std::vector<unsigned char>(5, 1));
}

TEST_CASE(
    "compiled clip defaults rebind per instance and match dynamic loading",
    "[motionplayer][dependencies][reload]") {
    auto snapshot = std::make_shared<MotionSnapshot>();
    snapshot->variableLabels = { "eye" };
    snapshot->mainTimelineLabels = { "face" };
    auto parameter = std::make_shared<Dict>();
    parameter->emplace("id", std::make_shared<PSB::PSBString>("eye"));
    parameter->emplace("rangeBegin", std::make_shared<PSB::PSBNumber>(-5));
    parameter->emplace("rangeEnd", std::make_shared<PSB::PSBNumber>(5));
    parameter->emplace("division", std::make_shared<PSB::PSBNumber>(20));
    auto object = std::make_shared<Dict>();
    object->emplace("parameterize", parameter);
    auto &clip = snapshot->clipList.emplace_back();
    snapshot->clipIndexByLabel["face"] = 0;
    clip.label = "face";
    clip.motionObject = object;
    clip.layerList = { layer(), layer(0), layer(8) };
    auto dynamic = std::make_shared<MotionSnapshot>(*snapshot);
    compileMotionDependencies(*snapshot);
    REQUIRE(snapshot->dependencies->parameters.size() == 1);
    CHECK(snapshot->dependencies->parameters.at(parameter).rangeScale == 2);
    motion::Player first, second, fallback;
    for(auto *player : { &first, &second, &fallback }) {
        player->loadFromSnapshot(player == &fallback ? dynamic : snapshot);
        REQUIRE(player->playMotion(TJS_W("face"), motion::PlayFlagForce));
        const auto *runtime = player->runtime();
        REQUIRE(runtime->parameterEntries.size() == 1);
        const auto &entry = runtime->parameterEntries[0];
        CHECK(entry.id == "eye");
        CHECK(entry.rangeScale == 2);
        CHECK(entry.value == 10);
        REQUIRE(runtime->nodes.size() == 4);
        CHECK(runtime->nodes[1].parameterEntry == &entry);
        CHECK(runtime->nodes[2].parameterEntry == &entry);
        CHECK(runtime->nodes[3].parameterEntryMissing);
    }
    CHECK_FALSE(fallback.runtime()->layerDependencies);
    REQUIRE(first.runtime()->layerDependencies);
    CHECK(first.runtime()->layerDependencies ==
          second.runtime()->layerDependencies);
    CHECK(first.runtime()->nodes[1].parameterEntry !=
          second.runtime()->nodes[1].parameterEntry);
    first.unloadAll();
    CHECK_FALSE(first.runtime()->layerDependencies);
    CHECK(second.runtime()->nodes[1].parameterEntry ==
          &second.runtime()->parameterEntries[0]);
}

TEST_CASE("indirect layer inputs keep the full dirty prediction",
          "[motionplayer][dependencies]") {
    auto snapshot = std::make_shared<MotionSnapshot>();
    auto expression = layer();
    expression->emplace("parameterize",
                        std::make_shared<PSB::PSBString>("dynamic"));
    snapshot->layerList = { expression, layer() };
    compileMotionDependencies(*snapshot);
    auto runtime = makePlayerRuntime();
    runtime->activeMotion = snapshot;
    buildNodeTree(*runtime, *snapshot, "");
    predictDirtyNodes(*runtime);
    predictDirtyNodes(*runtime);
    CHECK(runtime->dirtyPrediction->nodes == std::vector<unsigned char>(3, 1));
}
