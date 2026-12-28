#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "EnvSwitch.h"
#include "FrameDiagnostics.h"
#include "NodeTree.h"
#include "PhysicsControl.h"
#include "Player.h"
#include "RuntimeSupport.h"
#include "ncbind.hpp"
#include "tjsArray.h"
#include "tjsObject.h"

namespace motion::detail {
    struct EvaluationTestAccess {
        static PlayerRuntime *runtime(Player &player) {
            return player._runtime.get();
        }
        static bool hasVariableKeysArray(const Player &player) {
            return player._variableKeys.Type() == tvtObject;
        }
        static std::uint64_t fingerprint(const Player &player) {
            return player.computeEvaluationStateFingerprint();
        }
        static void bindTable(Player &player) {
            for(int i = 0; i < 8; ++i)
                player._variableValues["unused" + std::to_string(i)] = 0;
            player._variableValues["actor::v"] = 0.5;
            player.bindVariableTable();
        }
        static void bindZero(Player &player) {
            player.bindParameterValue("v", 0, 0.0);
        }
        static void sync(Player &player) {
            player.syncParameterEntriesFromVariables();
        }
        static void geometry(Player &player) {
            player.updateEmoteSurfaceGeometry();
        }
        static void closure(Player &player, const EmotePhysics &physics) {
            player.computeAnchorClosure(physics,
                                        player._runtime->anchorClosureMask);
        }
        static void setCameraVelocity(Player &player, double x, double y,
                                      double z) {
            player._cameraVelocityX = x;
            player._cameraVelocityY = y;
            player._cameraVelocityZ = z;
        }
        static void setPhysics(Player &player, const EmotePhysics &physics) {
            player._physics = physics;
            player._physicsMotion = player._runtime->activeMotion.get();
            player._physicsRulesFromScript = true;
        }
        static void clearPhysics(Player &player) {
            player._physics.reset({}, {}, {});
            player._physicsMotion = player._runtime->activeMotion.get();
            player._physicsRulesFromScript = true;
        }
        static void setEvalTime(Player &player, double time) {
            player._clampedEvalTime = time;
        }
        static std::shared_ptr<const MotionEvaluationPlan>
        ensurePlan(Player &player) {
            return player.ensureMotionEvaluationPlan();
        }
        static void evaluateWithPass(Player &player, EvaluationPass pass,
                                     const EmotePhysics *rules) {
            player.evaluateEmoteLayersForPass(pass, rules,
                                              player._runtime->evaluationPlan);
        }
        static std::uint64_t randomDraws(const Player &player) {
            return player._debugRandomDraws;
        }
    };
} // namespace motion::detail

namespace {
    using Dictionary = PSB::PSBDictionary;
    using List = PSB::PSBList;
    using motion::detail::EvaluationInputKind;
    using motion::detail::EvaluationPass;
    using motion::detail::EvaluationResultKind;
    using motion::detail::EvaluationTestAccess;
    using motion::detail::MotionSnapshot;
    using motion::detail::PlayerRuntime;

    std::shared_ptr<Dictionary> layerDict(const std::string &label, int type,
                                          const std::string &src = {}) {
        auto frameContent = std::make_shared<Dictionary>();
        if(!src.empty()) {
            frameContent->emplace(
                "src", std::make_shared<PSB::PSBString>(src.c_str()));
        }
        auto frame = std::make_shared<Dictionary>();
        frame->emplace("time", std::make_shared<PSB::PSBNumber>(0));
        frame->emplace("type", std::make_shared<PSB::PSBNumber>(2));
        frame->emplace("content", frameContent);
        auto frames = std::make_shared<List>(1);
        frames->push_back(frame);
        auto layer = std::make_shared<Dictionary>();
        layer->emplace("label",
                       std::make_shared<PSB::PSBString>(label.c_str()));
        layer->emplace("type", std::make_shared<PSB::PSBNumber>(type));
        layer->emplace("frameList", frames);
        return layer;
    }

    std::shared_ptr<MotionSnapshot>
    makeSnapshot(const std::vector<std::shared_ptr<Dictionary>> &layers,
                 bool emoteLike = true) {
        auto snapshot = std::make_shared<MotionSnapshot>();
        for(const auto &layer : layers) {
            snapshot->layerList.push_back(layer);
        }
        if(emoteLike) {
            snapshot->variableLabels.push_back("v");
        }
        return snapshot;
    }

    void installSnapshot(motion::Player &player, PlayerRuntime &runtime,
                         const std::shared_ptr<MotionSnapshot> &snapshot) {
        runtime.activeMotion = snapshot;
        runtime.parameterEntries.clear();
        runtime.parameterEntryById.clear();
        motion::detail::resetNodeTreeKeepRoot(runtime);
        motion::detail::buildNodeTree(runtime, *snapshot, "");
    }

    void rebuildSameShape(PlayerRuntime &runtime,
                          const std::shared_ptr<MotionSnapshot> &snapshot) {
        motion::detail::resetNodeTreeKeepRoot(runtime);
        motion::detail::buildNodeTree(runtime, *snapshot, "");
    }

    struct StatsScope {
        krkr::frame_stats::Counters counters;
        krkr::frame_stats::Counters *previous = krkr::frame_stats::current;
        StatsScope() { krkr::frame_stats::current = &counters; }
        ~StatsScope() { krkr::frame_stats::current = previous; }
    };

    void setSkipMode(const char *value) {
#ifdef _WIN32
        _putenv_s("KRKR2_MOTION_SKIP_EVAL", value ? value : "");
#else
        if(value)
            setenv("KRKR2_MOTION_SKIP_EVAL", value, 1);
        else
            unsetenv("KRKR2_MOTION_SKIP_EVAL");
#endif
    }

    struct SkipModeGuard {
        std::string previous;
        bool had = false;
        SkipModeGuard() {
            if(const char *value = std::getenv("KRKR2_MOTION_SKIP_EVAL")) {
                had = true;
                previous = value;
            }
        }
        ~SkipModeGuard() { setSkipMode(had ? previous.c_str() : nullptr); }
    };
} // namespace

TEST_CASE("variable keys materialize once per load and stay local to a player",
          "[motionplayer][variables]") {
    auto snapshot = std::make_shared<MotionSnapshot>();
    snapshot->variableLabels = { "eye", "mouth" };
    motion::Player player, other;
    player.loadFromSnapshot(snapshot);
    other.loadFromSnapshot(snapshot);
    CHECK_FALSE(EvaluationTestAccess::hasVariableKeysArray(player));

    auto first = player.getVariableKeys();
    auto *array = first.AsObjectNoAddRef();
    REQUIRE(array);
    REQUIRE(TJSGetArrayElementCount(array) == 2);
    tTJSVariant keys[2];
    REQUIRE(TJSCopyArrayElementTo(array, keys, 0, 2) == 2);
    CHECK(ttstr(keys[0]) == TJS_W("eye"));
    CHECK(ttstr(keys[1]) == TJS_W("mouth"));
    tTJSVariant edited(TJS_W("edited"));
    REQUIRE(TJS_SUCCEEDED(array->PropSetByNum(0, 0, &edited, array)));
    CHECK(player.getVariableKeys().AsObjectNoAddRef() == array);
    CHECK(other.getVariableKeys().AsObjectNoAddRef() != array);

    player.loadFromSnapshot(snapshot);
    CHECK_FALSE(EvaluationTestAccess::hasVariableKeysArray(player));
    auto second = player.getVariableKeys();
    REQUIRE(second.AsObjectNoAddRef() != array);
    REQUIRE(TJSGetArrayElementCount(second.AsObjectNoAddRef()) == 2);
    REQUIRE(TJSCopyArrayElementTo(second.AsObjectNoAddRef(), keys, 0, 2) == 2);
    CHECK(ttstr(keys[0]) == TJS_W("eye"));
    REQUIRE(TJSCopyArrayElementTo(array, keys, 0, 2) == 2);
    CHECK(ttstr(keys[0]) == TJS_W("edited"));
}

TEST_CASE("pending variable keys follow replacement and unload semantics",
          "[motionplayer][variables]") {
    motion::Player player;
    auto snapshot = std::make_shared<MotionSnapshot>();
    snapshot->variableLabels = { "eye" };
    player.loadFromSnapshot(snapshot);
    SECTION("explicit value wins before first read") {
        player.setVariableKeys(tTJSVariant(42));
        CHECK(player.getVariableKeys().AsInteger() == 42);
    }
    SECTION("unloading a named resource preserves the loaded labels") {
        EvaluationTestAccess::runtime(player)->motionsByKey["clip"] = snapshot;
        player.unload(TJS_W("clip"));
        snapshot.reset();
        CHECK(TJSGetArrayElementCount(
                  player.getVariableKeys().AsObjectNoAddRef()) == 1);
    }
    SECTION("unloading all discards unread labels") {
        player.unloadAll();
        CHECK(TJSGetArrayElementCount(
                  player.getVariableKeys().AsObjectNoAddRef()) == 0);
    }
    SECTION("a loaded empty list still has stable array identity") {
        player.loadFromSnapshot(std::make_shared<MotionSnapshot>());
        auto keys = player.getVariableKeys();
        CHECK(TJSGetArrayElementCount(keys.AsObjectNoAddRef()) == 0);
        CHECK(player.getVariableKeys().AsObjectNoAddRef() ==
              keys.AsObjectNoAddRef());
    }
}

TEST_CASE(
    "a completed child restarts the same source and observes character changes",
    "[motionplayer][reload][lifecycle]") {
    motion::Player player;
    auto &rt = *EvaluationTestAccess::runtime(player);
    rt.motionsByKey["motion/a/idle"] = makeSnapshot({ layerDict("left", 0) });
    rt.motionsByKey["motion/b/idle"] = makeSnapshot({ layerDict("right", 0) });
    player.setChara(TJS_W("a"));
    player.onFindMotion(TJS_W("idle"));
    REQUIRE(rt.nodes.size() == 2);
    CHECK(rt.nodes[1].layerName == "left");
    motion::detail::resetNodeTreeKeepRoot(rt);
    player.onFindMotion(TJS_W("idle"));
    REQUIRE(rt.nodes.size() == 2);
    CHECK(rt.nodes[1].layerName == "left");
    player.setChara(TJS_W("b"));
    player.onFindMotion(TJS_W("idle"));
    REQUIRE(rt.nodes.size() == 2);
    CHECK(rt.nodes[1].layerName == "right");
}

TEST_CASE("motion callbacks can advance and dispatch another event batch",
          "[motionplayer][lifecycle]") {
    struct Callback final : TJS::tTJSDispatch {
        motion::Player &player;
        PlayerRuntime &rt;
        std::vector<std::string> labels;
        explicit Callback(motion::Player &p) :
            player(p), rt(*EvaluationTestAccess::runtime(p)) {}
        tjs_error FuncCall(tjs_uint32, const tjs_char *, tjs_uint32 *,
                           tTJSVariant *, tjs_int count, tTJSVariant **param,
                           iTJSDispatch2 *) override {
            if(count != 2)
                return TJS_E_BADPARAMCOUNT;
            labels.push_back(ttstr(*param[0]).AsU8String());
            if(labels.size() == 1) {
                player.advanceByMilliseconds(0);
                rt.pendingEvents.push_back({ 0, "nested", {} });
                player.dispatchPendingMotionEvents(this);
            } else if(labels.size() == 2) {
                rt.pendingEvents.push_back({ 0, "later", {} });
                throw std::runtime_error("callback failure");
            }
            return TJS_S_OK;
        }
    };
    motion::Player player;
    auto &rt = *EvaluationTestAccess::runtime(player);
    auto *callback = new Callback(player);
    tTJSVariant hold(callback);
    callback->Release();
    rt.pendingEvents = { { 0, "first", {} }, { 0, "second", {} } };
    player.dispatchPendingMotionEvents(callback);
    CHECK(callback->labels ==
          std::vector<std::string>{ "first", "nested", "second" });
    REQUIRE(rt.pendingEvents.size() == 1);
    CHECK(rt.pendingEvents.front().param1 == "later");
}

TEST_CASE("forced reload timing excludes ordinary lookup and partitions "
          "initialization",
          "[motionplayer][reload]") {
    const bool emote = GENERATE(true, false);
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    runtime.motionsByKey["clip"] = makeSnapshot({ layerDict("eye", 0) }, emote);
    StatsScope scope;
    const auto &stats = scope.counters;
    player.onFindMotion(TJS_W("clip"));
    player.onFindMotion(TJS_W("clip"));
    player.onFindMotion(TJS_W("clip"), motion::PlayFlagAsCan);
    CHECK(stats.findMotionCalls == 3);
    CHECK(stats.findMotionReloads == 2);
    CHECK(stats.forceReload.calls == 0);

    player.onFindMotion(TJS_W("clip"), motion::PlayFlagForce);
    CHECK(stats.findMotionReloads == 3);
    CHECK(stats.forceReload.calls == 1);
    std::int64_t total = 0;
    for(const auto *stage :
        { &stats.reloadLookup, &stats.reloadReset, &stats.reloadTimelines,
          &stats.reloadKeys, &stats.reloadSetup, &stats.reloadParams,
          &stats.reloadTree, &stats.reloadVars, &stats.reloadSync,
          &stats.reloadFinish }) {
        CHECK(stage->calls == 1);
        total += stage->ns;
    }
    CHECK(stats.forceReload.ns == total);
}

TEST_CASE("forced rebuild restores authored defaults but rebinds live state",
          "[motionplayer][reload]") {
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    auto child = layerDict("child", 3);
    child->emplace("stencilType", std::make_shared<PSB::PSBNumber>(5));
    auto icon = layerDict("eye", 0, "src/sheet/eye");
    icon->emplace("meshDivision", std::make_shared<PSB::PSBNumber>(12));
    icon->emplace("parameterize", std::make_shared<PSB::PSBNumber>(0));
    auto clip = makeSnapshot({ child, icon });
    clip->mainTimelineLabels = { "fade" };
    clip->timelineLoopTimes["fade"] = 3;
    clip->timelineTotalFrames["fade"] = 20;
    runtime.motionsByKey["clip"] = clip;
    StatsScope scope;
    const bool cache =
        krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_RELOAD_CACHE", true);
    player.setCompletionType(0);
    player.onFindMotion(TJS_W("clip"), motion::PlayFlagForce);
    REQUIRE(runtime.nodes.size() == 3);
    CHECK(runtime.nodes[1].stencilType == 5);
    CHECK(runtime.nodes[2].parameterEntryMissing);
    CHECK(scope.counters.reloadNodeMisses == (cache ? 2u : 0u));
    runtime.nodes[2].meshDivision = 1;
    runtime.nodes[2].flags = 7;
    auto &fade = runtime.timelines.at("fade");
    fade.currentTime = 15;
    fade.playing = true;
    fade.blendAnimator.queue.emplace_back();

    // The same layer dictionaries can appear under another parameter table.
    auto next = makeSnapshot({ child, icon });
    auto root = std::make_shared<Dictionary>();
    auto parameter = std::make_shared<Dictionary>();
    parameter->emplace("id", std::make_shared<PSB::PSBString>("v"));
    root->emplace("parameterize", parameter);
    next->root = root;
    next->mainTimelineLabels = { "fade" };
    next->loopTimelines["fade"] = true;
    runtime.motionsByKey["clip"] = next;
    player.setCompletionType(1);
    player.onFindMotion(TJS_W("clip"), motion::PlayFlagForce);
    REQUIRE(runtime.nodes.size() == 3);
    CHECK(scope.counters.reloadNodeHits == (cache ? 2u : 0u));
    CHECK(runtime.nodes[1].stencilType == 1);
    CHECK(runtime.nodes[2].meshDivision == 12);
    CHECK(runtime.nodes[2].flags == 0);
    CHECK_FALSE(runtime.nodes[2].parameterEntryMissing);
    REQUIRE(runtime.parameterEntries.size() == 1);
    CHECK(runtime.nodes[2].parameterEntry == &runtime.parameterEntries.front());
    const auto &reset = runtime.timelines.at("fade");
    CHECK(reset.loop);
    CHECK(reset.loopTime == -1);
    CHECK(reset.totalFrames == 0);
    CHECK(reset.currentTime == 0);
    CHECK_FALSE(reset.playing);
    CHECK(reset.blendAnimator.queue.empty());

    // Same name and slot, different PSB dictionary and shorter tree.
    runtime.motionsByKey["clip"] = makeSnapshot({ layerDict("child", 0) });
    player.onFindMotion(TJS_W("clip"), motion::PlayFlagForce);
    REQUIRE(runtime.nodes.size() == 2);
    CHECK(runtime.nodes[1].nodeType == 0);
    CHECK(runtime.motionSubNodeIndices.empty());
    CHECK(runtime.timelines.empty());
    CHECK(scope.counters.reloadNodeMisses == (cache ? 3u : 0u));
    if(cache) {
        REQUIRE(runtime.reloadNodeDefaults);
        CHECK(runtime.reloadNodeDefaults->size() == 1);
    }
    player.unloadAll();
    CHECK_FALSE(runtime.reloadNodeDefaults);
}

TEST_CASE("parameter binding respects mixed child order and live particles",
          "[motionplayer][binding]") {
    motion::Player player, donor;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    auto &source = *EvaluationTestAccess::runtime(donor);
    installSnapshot(player, runtime,
                    makeSnapshot({ layerDict("a", 3), layerDict("body", 0),
                                   layerDict("group", 4), layerDict("b", 3) }));
    installSnapshot(donor, source, makeSnapshot({ layerDict("particle", 3) }));
    REQUIRE(runtime.parameterChildNodeIndices == std::vector<int>{ 1, 3, 4 });
    REQUIRE(runtime.motionSubNodeIndices == std::vector<int>{ 1, 4 });
    auto addParameter = [](motion::detail::MotionNode &node) {
        // Catch's engine main has no registered Motion.Player class object.
        // Install the actual ncbind adaptor on an isolated dispatch instead.
        auto *object = new tTJSCustomObject();
        node.childPlayerVar = tTJSVariant(object, object);
        object->Release();
        REQUIRE(
            ncbInstanceAdaptor<motion::Player>::SetAdaptorWithNativeInstance(
                object, new motion::Player()));
        auto *child = node.getChildPlayer();
        REQUIRE(child);
        auto &entries = EvaluationTestAccess::runtime(*child)->parameterEntries;
        auto &entry = entries.emplace_back();
        entry.id = "v";
        entry.mode = 1;
        return &entry;
    };
    auto *a = addParameter(runtime.nodes[1]);
    auto *b = addParameter(runtime.nodes[4]);
    auto *particle = addParameter(source.nodes[1]);
    EvaluationTestAccess::bindZero(player);
    CHECK(a->mode == 0);
    CHECK(b->mode == 0);
    CHECK(particle->mode == 1);
    auto &group = runtime.nodes[3];
    group.addParticleChild(source.nodes[1].childPlayerVar);
    REQUIRE(group.getParticleCount() == 1);
    EvaluationTestAccess::bindZero(player);
    CHECK(particle->mode == 0);
    a->mode = b->mode = particle->mode = 1;
    runtime.parameterEntries.resize(3);
    runtime.parameterEntries[0].id = "v";
    runtime.parameterEntries[1].id = "actor::v";
    runtime.parameterEntries[2].id = "v";
    for(auto &entry : runtime.parameterEntries)
        entry.mode = 1;
    EvaluationTestAccess::bindTable(player);
    for(const auto &entry : runtime.parameterEntries)
        CHECK(entry.mode == 0);
    CHECK(a->mode == 0);
    CHECK(b->mode == 0);
    CHECK(particle->mode == 0);
    group.eraseParticleChild(0);
    REQUIRE(group.getParticleCount() == 0);
    particle->mode = 1;
    EvaluationTestAccess::bindTable(player);
    CHECK(particle->mode == 1);
    installSnapshot(player, runtime, makeSnapshot({ layerDict("leaf", 0) }));
    CHECK(runtime.parameterChildNodeIndices.empty());
    EvaluationTestAccess::bindZero(player);
}

TEST_CASE("evaluation plan separates topology, resource and physics versions",
          "[motionplayer][plan]") {
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    auto rootSnapshot =
        makeSnapshot({ layerDict("body", 0), layerDict("particles", 4) });
    installSnapshot(player, runtime, rootSnapshot);
    REQUIRE(runtime.nodes.size() == 3);

    StatsScope stats;
    auto plan = EvaluationTestAccess::ensurePlan(player);
    REQUIRE(plan);
    REQUIRE(plan->entries.size() == 1);
    CHECK(plan->entries[0].motionChildEntries.empty());
    CHECK(plan->entries[0].particleGroupNodeIndices == std::vector<int>{ 2 });
    CHECK(plan->hasParticleGroups);
    const auto topology0 = plan->topologyKey;
    const auto resource0 = plan->resourceKey;
    CHECK(stats.counters.planBuilds == 1);

    // Same-shape reset + rebuild is a resource rebind, not a topology change.
    rebuildSameShape(runtime, rootSnapshot);
    const auto resourceAfterReload = runtime.evaluationGeneration.resource;
    stats.counters = {};
    auto plan2 = EvaluationTestAccess::ensurePlan(player);
    CHECK(plan2.get() == plan.get());
    CHECK(plan2->topologyKey == topology0);
    CHECK(plan2->entries[0].resourceStamp == resourceAfterReload);
    CHECK(plan2->resourceKey != resource0);
    CHECK(stats.counters.planTopologyRebuilds == 0);
    CHECK(stats.counters.planResourceRebinds == 1);
    CHECK(stats.counters.planRuleUpdates == 0);

    // A real node-set change rebuilds the topology plan.
    auto changedSnapshot =
        makeSnapshot({ layerDict("body", 0), layerDict("particles", 4),
                       layerDict("extra", 0) });
    runtime.activeMotion = changedSnapshot;
    motion::detail::resetNodeTreeKeepRoot(runtime);
    motion::detail::buildNodeTree(runtime, *changedSnapshot, "");
    stats.counters = {};
    auto plan3 = EvaluationTestAccess::ensurePlan(player);
    CHECK(plan3->entries.size() == 1);
    CHECK(plan3->entries[0].treeShape ==
          motion::detail::playerTreeShape(runtime));
    CHECK(plan3->topologyKey != topology0);
    CHECK(stats.counters.planTopologyRebuilds == 1);

    // Changing only the physics-rule generation does not rebuild topology.
    const auto topology1 = plan3->topologyKey;
    const auto physics1 = plan3->physicsKey;
    ++runtime.evaluationGeneration.physicsRules;
    stats.counters = {};
    auto plan4 = EvaluationTestAccess::ensurePlan(player);
    CHECK(plan4->entries.size() == 1);
    CHECK(plan4->topologyKey == topology1);
    CHECK(plan4->physicsKey != physics1);
    CHECK(stats.counters.planRuleUpdates == 1);
    CHECK(stats.counters.planTopologyRebuilds == 0);
}

TEST_CASE("scheduler reuses the cached plan across stable frames",
          "[motionplayer][plan]") {
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    auto rootSnapshot = makeSnapshot({ layerDict("body", 0) });
    installSnapshot(player, runtime, rootSnapshot);
    REQUIRE(runtime.nodes.size() == 2);
    StatsScope stats;
    player.evaluateEmoteLayers();
    const auto plan = runtime.evaluationPlan;
    REQUIRE(plan);
    CHECK(plan->entries.size() == 1);
    CHECK(plan->entries[0].particleGroupNodeIndices.empty());
    CHECK(runtime.evaluationResultKind == EvaluationResultKind::Final);
    // A second unchanged evaluation reuses the plan and skips the layer body.
    stats.counters = {};
    player.evaluateEmoteLayers();
    CHECK(stats.counters.planHits >= 1);
    CHECK(stats.counters.planTopologyRebuilds == 0);
    CHECK(stats.counters.skipLayerHits == 1);
}

TEST_CASE("final layer evaluation of an unchanged static leaf is skipped",
          "[motionplayer][skip]") {
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    auto snapshot = makeSnapshot({ layerDict("body", 0) });
    installSnapshot(player, runtime, snapshot);
    SkipModeGuard env;
    setSkipMode(nullptr);

    StatsScope first;
    player.evaluateEmoteLayers();
    CHECK(runtime.evaluationResultKind == EvaluationResultKind::Final);
    CHECK(first.counters.skipCandidates == 1);
    CHECK(first.counters.skipLayerHits == 0);
    CHECK(first.counters.motion.calls[static_cast<unsigned>(
              krkr::frame_stats::MotionCallKind::EvaluateEmoteLayers)] == 1);

    StatsScope second;
    player.evaluateEmoteLayers();
    CHECK(runtime.evaluationResultKind == EvaluationResultKind::Final);
    CHECK(second.counters.skipCandidates == 1);
    CHECK(second.counters.skipLayerHits == 1);
    CHECK(second.counters.motion.calls[static_cast<unsigned>(
              krkr::frame_stats::MotionCallKind::EvaluateEmoteLayers)] == 0);

    setSkipMode("0");
    StatsScope forced;
    player.evaluateEmoteLayers();
    CHECK(runtime.evaluationResultKind == EvaluationResultKind::Final);
    CHECK(forced.counters.skipLayerHits == 0);
    CHECK(forced.counters.motion.calls[static_cast<unsigned>(
              krkr::frame_stats::MotionCallKind::EvaluateEmoteLayers)] == 1);
}

TEST_CASE("independent final evaluations agree across reuse and invalidation",
          "[motionplayer][skip]") {
    SkipModeGuard env;
    motion::Player full, incremental;
    auto &left = *EvaluationTestAccess::runtime(full);
    auto &right = *EvaluationTestAccess::runtime(incremental);
    installSnapshot(full, left, makeSnapshot({ layerDict("body", 0) }));
    installSnapshot(incremental, right, makeSnapshot({ layerDict("body", 0) }));
    for(int frame = 0; frame < 4; ++frame) {
        CAPTURE(frame);
        if(frame == 2) {
            full.setOpacity(0.5);
            incremental.setOpacity(0.5);
        }
        setSkipMode("0");
        StatsScope reference;
        full.evaluateEmoteLayers();
        CHECK(reference.counters.skipCandidates == 0);
        setSkipMode("1");
        StatsScope candidate;
        incremental.evaluateEmoteLayers();
        CHECK(candidate.counters.skipLayerHits == (frame % 2 ? 1u : 0u));
        REQUIRE(left.nodes.size() == right.nodes.size());
        REQUIRE(left.nodes.size() > 1);
        for(size_t i = 0; i < left.nodes.size(); ++i) {
            CAPTURE(i);
            const auto &a = left.nodes[i].accumulated;
            const auto &b = right.nodes[i].accumulated;
            CHECK(a.opacity == b.opacity);
            CHECK(a.visible == b.visible);
            CHECK(a.posX == b.posX);
            CHECK(a.posY == b.posY);
            CHECK(a.m11 == b.m11);
            CHECK(a.m12 == b.m12);
            CHECK(a.m21 == b.m21);
            CHECK(a.m22 == b.m22);
        }
    }
}

TEST_CASE("restoring parameter mode alone does not authorize final reuse",
          "[motionplayer][skip][versions]") {
    SkipModeGuard env;
    setSkipMode("1");
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    installSnapshot(player, runtime, makeSnapshot({ layerDict("body", 0) }));
    auto &entry = runtime.parameterEntries.emplace_back();
    entry.id = "v";
    entry.rangeEnd = 1.0;
    EvaluationTestAccess::sync(player);
    player.evaluateEmoteLayers();
    REQUIRE(runtime.resultFingerprintValid);
    REQUIRE(entry.mode == 1);
    const auto saved = runtime.resultStateFingerprint;
    EvaluationTestAccess::bindZero(player);
    REQUIRE(entry.mode == 0);
    CHECK(EvaluationTestAccess::fingerprint(player) != saved);
    EvaluationTestAccess::sync(player);
    REQUIRE(entry.mode == 1);
    CHECK(EvaluationTestAccess::fingerprint(player) == saved);
    CHECK(runtime.evaluationResultKind == EvaluationResultKind::Invalid);
    StatsScope stats;
    player.evaluateEmoteLayers();
    CHECK(stats.counters.skipMissNoFinal == 1);
    CHECK(stats.counters.skipLayerHits == 0);
    CHECK(runtime.evaluationResultKind == EvaluationResultKind::Final);
}

TEST_CASE("input version categories invalidate a completed final result",
          "[motionplayer][versions]") {
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    auto snapshot = makeSnapshot({ layerDict("body", 0) });
    installSnapshot(player, runtime, snapshot);
    StatsScope stats;
    player.evaluateEmoteLayers();
    REQUIRE(runtime.evaluationResultKind == EvaluationResultKind::Final);

    const auto transform0 =
        runtime.inputVersions
            .values[static_cast<size_t>(EvaluationInputKind::Transform)];
    player.setX(123.5);
    CHECK(runtime.inputVersions
              .values[static_cast<size_t>(EvaluationInputKind::Transform)] ==
          transform0 + 1);
    CHECK(runtime.evaluationResultKind == EvaluationResultKind::Invalid);

    player.evaluateEmoteLayers();
    REQUIRE(runtime.evaluationResultKind == EvaluationResultKind::Final);
    const auto parameter0 =
        runtime.inputVersions
            .values[static_cast<size_t>(EvaluationInputKind::Parameter)];
    player.setVariable(TJS_W("v"), 2.5);
    CHECK(runtime.inputVersions
              .values[static_cast<size_t>(EvaluationInputKind::Parameter)] >
          parameter0);
    CHECK(runtime.evaluationResultKind == EvaluationResultKind::Invalid);

    player.evaluateEmoteLayers();
    REQUIRE(runtime.evaluationResultKind == EvaluationResultKind::Final);
    const auto resource0 =
        runtime.inputVersions
            .values[static_cast<size_t>(EvaluationInputKind::Resource)];
    const auto visibility0 =
        runtime.inputVersions
            .values[static_cast<size_t>(EvaluationInputKind::Visibility)];
    const auto geometry0 =
        runtime.inputVersions
            .values[static_cast<size_t>(EvaluationInputKind::Geometry)];
    const auto physics0 =
        runtime.inputVersions
            .values[static_cast<size_t>(EvaluationInputKind::Physics)];
    const auto timeline0 =
        runtime.inputVersions
            .values[static_cast<size_t>(EvaluationInputKind::Timeline)];
    const auto structure0 =
        runtime.inputVersions
            .values[static_cast<size_t>(EvaluationInputKind::Structure)];
    player.setVisible(false);
    player.setZoom(1.5);
    player.setHairScale(2.0);
    player.setTimelineBlendRatio(TJS_W("v"), 0.5);
    CHECK(runtime.inputVersions
              .values[static_cast<size_t>(EvaluationInputKind::Visibility)] >
          visibility0);
    CHECK(runtime.inputVersions
              .values[static_cast<size_t>(EvaluationInputKind::Geometry)] >
          geometry0);
    CHECK(runtime.inputVersions
              .values[static_cast<size_t>(EvaluationInputKind::Physics)] >
          physics0);
    CHECK(runtime.inputVersions
              .values[static_cast<size_t>(EvaluationInputKind::Timeline)] >
          timeline0);
    player.evaluateEmoteLayers();
    REQUIRE(runtime.evaluationResultKind == EvaluationResultKind::Final);
    rebuildSameShape(runtime, snapshot);
    CHECK(runtime.inputVersions
              .values[static_cast<size_t>(EvaluationInputKind::Resource)] >
          resource0);
    CHECK(runtime.evaluationResultKind == EvaluationResultKind::Invalid);
    auto changedSnapshot =
        makeSnapshot({ layerDict("body", 0), layerDict("extra", 0) });
    runtime.activeMotion = changedSnapshot;
    motion::detail::resetNodeTreeKeepRoot(runtime);
    motion::detail::buildNodeTree(runtime, *changedSnapshot, "");
    CHECK(runtime.inputVersions
              .values[static_cast<size_t>(EvaluationInputKind::Structure)] >
          structure0);
    CHECK(runtime.evaluationResultKind == EvaluationResultKind::Invalid);
}

TEST_CASE("blink RNG still advances when the final layer body is skipped",
          "[motionplayer][skip][blink]") {
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    auto snapshot = makeSnapshot({ layerDict("body", 0) });
    motion::detail::EyeBlinkBinding blink;
    blink.label = "face_eye_open";
    blink.blink.frameCount = 16;
    blink.blink.intervalMin = 9999;
    blink.blink.intervalMax = 9999;
    blink.blink.closedFrame = 10.0;
    snapshot->eyeBlinkControls.push_back(blink);
    installSnapshot(player, runtime, snapshot);
    SkipModeGuard env;
    setSkipMode(nullptr);

    StatsScope first;
    player.advanceEmoteFrame(0.0, nullptr);
    CHECK(EvaluationTestAccess::randomDraws(player) == 1);
    CHECK(first.counters.skipLayerHits == 0);

    StatsScope second;
    player.advanceEmoteFrame(0.0, nullptr);
    CHECK(EvaluationTestAccess::randomDraws(player) == 2);
    CHECK(second.counters.skipCandidates == 1);
    CHECK(second.counters.skipLayerHits == 1);
    CHECK(second.counters.motion.calls[static_cast<unsigned>(
              krkr::frame_stats::MotionCallKind::EvaluateEmoteLayers)] == 0);
    CHECK(runtime.evaluationResultKind == EvaluationResultKind::Final);
}

TEST_CASE("advanceEmoteFrame selects explicit physics and camera passes",
          "[motionplayer][pass]") {
    using motion::detail::BustRule;
    motion::detail::BustRule bust;
    bust.baseLayer = "center_bust";
    bust.varLr = "bust_LR";
    bust.varUd = "bust_UD";
    motion::detail::EmotePhysics physics;
    physics.reset({ bust }, {}, {});

    SECTION("physics only") {
        motion::Player player;
        auto &runtime = *EvaluationTestAccess::runtime(player);
        auto snapshot = makeSnapshot({ layerDict("center_bust", 0) });
        installSnapshot(player, runtime, snapshot);
        EvaluationTestAccess::setPhysics(player, physics);
        StatsScope stats;
        player.advanceEmoteFrame(16.0, nullptr);
        CHECK(stats.counters.motion.evaluationByPass[static_cast<unsigned>(
                  EvaluationPass::PhysicsAnchor)] == 1);
        CHECK(stats.counters.motion.evaluationByPass[static_cast<unsigned>(
                  EvaluationPass::Final)] == 1);
        CHECK(stats.counters.motion.evaluationByPass[static_cast<unsigned>(
                  EvaluationPass::CameraPrepass)] == 0);
        CHECK(stats.counters.motion.evaluationByPass[static_cast<unsigned>(
                  EvaluationPass::PhysicsAnchorAndCamera)] == 0);
    }
    SECTION("camera only") {
        motion::Player player;
        auto &runtime = *EvaluationTestAccess::runtime(player);
        auto snapshot = makeSnapshot({ layerDict("center_bust", 0) });
        installSnapshot(player, runtime, snapshot);
        EvaluationTestAccess::clearPhysics(player);
        EvaluationTestAccess::setCameraVelocity(player, 1.0, 0.0, 0.0);
        StatsScope stats;
        player.advanceEmoteFrame(16.0, nullptr);
        CHECK(stats.counters.motion.evaluationByPass[static_cast<unsigned>(
                  EvaluationPass::CameraPrepass)] == 1);
        CHECK(stats.counters.motion.evaluationByPass[static_cast<unsigned>(
                  EvaluationPass::Final)] == 1);
        CHECK(stats.counters.motion.evaluationByPass[static_cast<unsigned>(
                  EvaluationPass::PhysicsAnchor)] == 0);
    }
    SECTION("physics and camera") {
        motion::Player player;
        auto &runtime = *EvaluationTestAccess::runtime(player);
        auto snapshot = makeSnapshot({ layerDict("center_bust", 0) });
        installSnapshot(player, runtime, snapshot);
        EvaluationTestAccess::setPhysics(player, physics);
        EvaluationTestAccess::setCameraVelocity(player, 0.5, 0.0, 0.0);
        StatsScope stats;
        player.advanceEmoteFrame(16.0, nullptr);
        CHECK(stats.counters.motion.evaluationByPass[static_cast<unsigned>(
                  EvaluationPass::PhysicsAnchorAndCamera)] == 1);
        CHECK(stats.counters.motion.evaluationByPass[static_cast<unsigned>(
                  EvaluationPass::Final)] == 1);
        CHECK(stats.counters.motion.evaluationByPass[static_cast<unsigned>(
                  EvaluationPass::PhysicsAnchor)] == 0);
    }
}

TEST_CASE("physics-anchor prepass only visits its anchor closure",
          "[motionplayer][pass][closure]") {
    using motion::detail::BustRule;
    BustRule bust;
    bust.baseLayer = "center_bust";
    bust.varLr = "bust_LR";
    bust.varUd = "bust_UD";
    motion::detail::EmotePhysics physics;
    physics.reset({ bust }, {}, {});

    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    auto snapshot =
        makeSnapshot({ layerDict("center_bust", 0), layerDict("other", 0) });
    installSnapshot(player, runtime, snapshot);
    REQUIRE(runtime.nodes.size() == 3);
    REQUIRE(runtime.nodes[1].layerName == "center_bust");
    REQUIRE(runtime.nodes[2].layerName == "other");
    auto &anchorNode = runtime.nodes[1];
    auto &otherNode = runtime.nodes[2];
    const auto anchorVertices = anchorNode.vertices;
    const auto otherVertices = otherNode.vertices;

    StatsScope stats;
    EvaluationTestAccess::evaluateWithPass(
        player, EvaluationPass::PhysicsAnchor, &physics);
    CHECK(runtime.evaluationResultKind == EvaluationResultKind::AnchorOnly);
    CHECK(runtime.anchorClosureMask.size() == runtime.nodes.size());
    CHECK(runtime.anchorClosureMask[1] == 1);
    CHECK(runtime.anchorClosureMask[2] == 0);
    CHECK(anchorNode.surfaceGeometryValid);
    CHECK_FALSE(otherNode.surfaceGeometryValid);
    // The non-closure node did not run VertexComputation in the anchor pass.
    for(size_t i = 0; i < 8; ++i) {
        CHECK(otherNode.vertices[i] == otherVertices[i]);
    }
    (void)anchorVertices;
    (void)stats;

    player.evaluateEmoteLayers();
    CHECK(runtime.evaluationResultKind == EvaluationResultKind::Final);
}

TEST_CASE("anchor closure tracks duplicate labels, cameras and rebuilt trees",
          "[motionplayer][pass][closure]") {
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    auto snapshot =
        makeSnapshot({ layerDict("target", 0), layerDict("other", 0),
                       layerDict("target", 0), layerDict("camera", 9) });
    installSnapshot(player, runtime, snapshot);
    REQUIRE(runtime.nodes.size() == 5);
    motion::detail::BustRule bust;
    bust.baseLayer = "target";
    bust.varLr = "lr";
    bust.varUd = "ud";
    motion::detail::EmotePhysics physics;
    physics.reset({ bust }, {}, {});
    const auto &mask = runtime.anchorClosureMask;
    runtime.nodes[4].accumulated.active = false;
    EvaluationTestAccess::closure(player, physics);
    CHECK(mask == std::vector<std::uint8_t>{ 1, 1, 0, 1, 0 });
    runtime.nodes[4].accumulated.active = true;
    EvaluationTestAccess::closure(player, physics);
    CHECK(mask == std::vector<std::uint8_t>{ 1, 1, 0, 1, 1 });

    bust.baseLayer = "other";
    physics.reset({ bust }, {}, {});
    EvaluationTestAccess::closure(player, physics);
    CHECK(mask == std::vector<std::uint8_t>{ 1, 0, 1, 0, 1 });
    installSnapshot(player, runtime, makeSnapshot({ layerDict("other", 0) }));
    EvaluationTestAccess::closure(player, physics);
    CHECK(mask == std::vector<std::uint8_t>{ 1, 1 });
}

TEST_CASE("surface paths share parents only within one geometry pass",
          "[motionplayer][surface]") {
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    installSnapshot(player, runtime,
                    makeSnapshot({ layerDict("parent", 2), layerDict("a", 2),
                                   layerDict("b", 2), layerDict("other", 2),
                                   layerDict("c", 2) }));
    auto &nodes = runtime.nodes;
    REQUIRE(nodes.size() == 6);
    for(auto &node : nodes) {
        node.activeSlot().done = false;
        node.interpolatedCache.scaleX = 1;
        node.interpolatedCache.scaleY = 1;
    }
    nodes[2].parentIndex = nodes[3].parentIndex = 1;
    nodes[5].parentIndex = 4;
    nodes[1].interpolatedCache.x = 10;
    nodes[2].interpolatedCache.x = 2;
    nodes[3].interpolatedCache.x = 3;
    nodes[4].interpolatedCache.x = 40;
    nodes[5].interpolatedCache.x = 5;
    EvaluationTestAccess::geometry(player);
    // Layout anchors start at (0.5, 0.5) before the path translations.
    CHECK(nodes[2].surfaceAnchorX == 12.5);
    CHECK(nodes[3].surfaceAnchorX == 13.5);
    CHECK(nodes[4].surfaceAnchorX == 40.5);
    CHECK(nodes[5].surfaceAnchorX == 45.5);

    nodes[1].interpolatedCache.x = 20;
    nodes[4].interpolatedCache.x = 50;
    nodes[4].activeSlot().done = true;
    nodes[4].hasSource = false;
    EvaluationTestAccess::geometry(player);
    CHECK(nodes[2].surfaceAnchorX == 22.5);
    CHECK(nodes[3].surfaceAnchorX == 23.5);
    CHECK_FALSE(nodes[4].surfaceGeometryValid);
    CHECK(nodes[5].surfaceAnchorX == 55.5);
}

TEST_CASE("surface cache tracks shared ancestors and sibling replacement",
          "[motionplayer][surface]") {
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    std::vector<std::shared_ptr<Dictionary>> layers;
    layers.push_back(layerDict("parent", 2));
    for(int i = 0; i < 12; ++i)
        layers.push_back(layerDict("shape" + std::to_string(i), 1));
    installSnapshot(player, runtime, makeSnapshot(layers));
    auto &nodes = runtime.nodes;
    REQUIRE(nodes.size() == 14);
    for(auto &node : nodes) {
        node.activeSlot().done = false;
        node.interpolatedCache.scaleX = 1;
        node.interpolatedCache.scaleY = 1;
    }
    nodes[1].meshBpControlPoints.resize(32, 0.0f);
    for(size_t i = 2; i < nodes.size(); ++i) {
        nodes[i].parentIndex = 1;
        nodes[i].activeSlot().src = "shape/quad";
        nodes[i].interpolatedCache.x = static_cast<double>(i);
    }
    EvaluationTestAccess::geometry(player);
    const auto first = nodes[2].surfaceShapeCacheSignature;
    const auto second = nodes[3].surfaceShapeCacheSignature;
    REQUIRE(first != second);
    for(size_t i = 2; i < nodes.size(); ++i) {
        REQUIRE(nodes[i].surfaceShapeCacheValid);
        REQUIRE(nodes[i].surfaceShapePoints.size() == 9 * 9 * 2);
    }
    nodes[2].interpolatedCache.x = 3;
    EvaluationTestAccess::geometry(player);
    CHECK(nodes[2].surfaceShapeCacheSignature == second);
    CHECK(nodes[3].surfaceShapeCacheSignature == second);
    nodes[1].meshBpControlPoints[3] += 1;
    EvaluationTestAccess::geometry(player);
    CHECK(nodes[2].surfaceShapeCacheSignature != second);
    CHECK(nodes[3].surfaceShapeCacheSignature != second);
}
