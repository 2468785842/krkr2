#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "EnvSwitch.h"
#include "CharacterEvaluation.h"
#include "imageops/ImageOps.h"
#include "FrameDiagnostics.h"
#include "MotionEvaluationTrace.h"
#include "MotionVisualCadence.h"
#include "NodeTree.h"
#include "PhysicsControl.h"
#include "Player.h"
#include "RuntimeSupport.h"
#include "ncbind.hpp"
#include "tjsArray.h"
#include "tjsObject.h"

namespace motion::detail {
    struct EvaluationTestAccess {
        static auto owner(Player &player) { return player._runtime; }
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
        static void rebind(Player &player) { player.bindVariableTable(); }
        static void
        controls(Player &player,
                 const std::unordered_map<std::string, double> &values) {
            player.bindVariableTable(&values);
        }
        static void bindZero(Player &player) {
            player.bindParameterValue("v", 0, 0.0);
        }
        static void sync(Player &player) {
            player.syncParameterEntriesFromVariables();
        }
        static auto &baseValues(Player &player) {
            return player._variableValues;
        }
        static auto &controlValues(Player &player) {
            return player._evalResultValues;
        }
        static void selectFrames(Player &player, double time) {
            player.updateLayersPhase2_MainLoop(time);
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
        static void stepBeforeVisuals(Player &player) {
            const auto plan = player.advanceEmoteLogic(1.0);
            player.runEmotePrepass(1.0, true, false, plan);
        }
        static VisualUpdate sample(Player &player) {
            return player._visualCadence.advance(20, 1, 1, false, true);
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

    motion::Player &installChild(motion::detail::MotionNode &node) {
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
        return *child;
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

TEST_CASE("frame selection borrows the next slot and isolates missing frames",
          "[motionplayer][timeline]") {
    auto animated = layerDict("animated", 0);
    auto frames = std::dynamic_pointer_cast<List>((*animated)["frameList"]);
    auto second = std::make_shared<Dictionary>();
    second->emplace("time", std::make_shared<PSB::PSBNumber>(4));
    second->emplace("type", std::make_shared<PSB::PSBNumber>(2));
    auto content = std::make_shared<Dictionary>();
    content->emplace("src", std::make_shared<PSB::PSBString>("src/group/eye"));
    content->emplace("mask", std::make_shared<PSB::PSBNumber>(2));
    auto coord = std::make_shared<List>(1);
    coord->push_back(std::make_shared<PSB::PSBNumber>(20));
    content->emplace("coord", coord);
    second->emplace("content", content);
    frames->push_back(second);

    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    auto snapshot = makeSnapshot({ animated, std::make_shared<Dictionary>() });
    snapshot->hasVariableList = false;
    installSnapshot(player, runtime, snapshot);
    REQUIRE(runtime.nodes.size() == 3);
    runtime.nodes[0].accumulated.dirty = false;
    auto &node = runtime.nodes[1];
    auto &missing = runtime.nodes[2];
    missing.activeSlot().x = -3;
    missing.flags = 0;
    missing.delta.dirty = false;

    // 同一选帧区间内前进再回退，下一槽只供插值，不能覆盖当前槽。
    for(double t : { 1.0, 3.0, 2.0 }) {
        EvaluationTestAccess::selectFrames(player, t);
        CHECK(node.interpolatedCache.x == t * 5);
        CHECK(node.interpolatedCache.src == "src/group/eye");
        CHECK(node.activeSlot().src.empty());
        CHECK(node.activeSlot().x == 0);
        CHECK(node.otherSlot().x == 20);
        CHECK(missing.activeSlot().done);
        CHECK(missing.lastActiveFrameIndex == -1);
        CHECK(missing.lastActiveSrc.empty());
        CHECK(missing.delta.posX == -3);
    }
}

TEST_CASE("unchanged local samples still honor dirtiness and slot boundaries",
          "[motionplayer][timeline]") {
    auto layer = layerDict("item", 0, "src/sheet/first");
    auto frames = std::dynamic_pointer_cast<List>((*layer)["frameList"]);
    auto key = std::make_shared<Dictionary>();
    key->emplace("time", std::make_shared<PSB::PSBNumber>(4));
    key->emplace("type", std::make_shared<PSB::PSBNumber>(2));
    auto content = std::make_shared<Dictionary>();
    content->emplace("src",
                     std::make_shared<PSB::PSBString>("src/sheet/second"));
    key->emplace("content", content);
    frames->push_back(key);
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    auto snapshot = makeSnapshot({ layer });
    snapshot->hasVariableList = false;
    installSnapshot(player, runtime, snapshot);
    REQUIRE(runtime.nodes.size() == 2);
    auto &root = runtime.nodes[0];
    auto &node = runtime.nodes[1];
    root.accumulated.dirty = true;
    EvaluationTestAccess::selectFrames(player, 1);
    REQUIRE(node.activeSlot().frameIndex == 0);
    node.flags = 0;
    const bool enabled =
        krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_NODE_CACHE", true) &&
        krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_SELECTION_CACHE", true) &&
        krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_TIMELINE_CACHE", true);
    StatsScope stats;
    root.accumulated.posX = 42;
    EvaluationTestAccess::selectFrames(player, 1);
    CHECK(node.accumulated.posX == 42);
    CHECK(stats.counters.reusedSamples == (enabled ? 1 : 0));
    root.accumulated.dirty = false;
    node.delta.posX = -100;
    EvaluationTestAccess::selectFrames(player, 1);
    CHECK(node.delta.posX == node.activeSlot().x);
    CHECK(node.accumulated.posX == 42);
    CHECK(stats.counters.cleanSamples == (enabled ? 1 : 0));
    node.delta.dirty = true;
    root.accumulated.posX = 57;
    EvaluationTestAccess::selectFrames(player, 1);
    CHECK(node.accumulated.posX == 57);
    CHECK_FALSE(node.delta.dirty);
    EvaluationTestAccess::selectFrames(player, 4);
    CHECK(node.activeSlot().frameIndex == 1);
    CHECK(node.activeSlot().src == "src/sheet/second");
    CHECK(stats.counters.reusedSamples == (enabled ? 2 : 0));
}

TEST_CASE("timeline traversal handles repeated and out-of-order keys",
          "[motionplayer][timeline]") {
    auto layer = layerDict("animated", 0);
    auto frames = std::dynamic_pointer_cast<List>((*layer)["frameList"]);
    const auto key = [&](int time, int x) {
        auto frame = std::make_shared<Dictionary>();
        frame->emplace("time", std::make_shared<PSB::PSBNumber>(time));
        frame->emplace("type", std::make_shared<PSB::PSBNumber>(2));
        auto content = std::make_shared<Dictionary>();
        content->emplace("mask", std::make_shared<PSB::PSBNumber>(2));
        auto coord = std::make_shared<List>(1);
        coord->push_back(std::make_shared<PSB::PSBNumber>(x));
        content->emplace("coord", coord);
        frame->emplace("content", content);
        frames->push_back(frame);
    };
    key(4, 40);
    key(4, 48);
    key(2, 20);
    key(8, 80);
    auto end = std::make_shared<Dictionary>();
    end->emplace("time", std::make_shared<PSB::PSBNumber>(12));
    frames->push_back(end);

    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    auto snapshot = makeSnapshot({ layer });
    snapshot->hasVariableList = false;
    installSnapshot(player, runtime, snapshot);
    REQUIRE(runtime.nodes.size() == 2);
    runtime.nodes[0].accumulated.dirty = false;
    auto &node = runtime.nodes[1];
    const auto sample = [&](int tick, int active, int other) {
        CAPTURE(tick);
        EvaluationTestAccess::selectFrames(player, tick);
        CHECK(node.activeSlot().frameIndex == active);
        CHECK(node.otherSlot().frameIndex == other);
        node.flags = 0;
    };
    sample(1, 0, 1);
    sample(3, 0, 1);
    CHECK(node.accumulated.posX == 30);
    // 不能按二分查找假设顺序，也不能在选中第一个重复键后提前停止。
    sample(4, 3, 4);
    sample(5, 3, 4);
    CHECK(node.accumulated.posX == 50);
    CHECK(node.delta.posX == 0);
    sample(5, 3, 4);
    CHECK(node.delta.posX == 20);
    sample(8, 4, -1);
    sample(12, 4, -1);
    sample(3, 0, 1);
    CHECK(node.accumulated.posX == 30);
    sample(9, 4, -1);
}

TEST_CASE("seven interleaved characters share local samples and recheck the "
          "live tick",
          "[motionplayer][parallel][timeline]") {
    using Samples = motion::detail::CharacterSamples;
    struct Guard {
        std::uint64_t frame = krkr::frame_stats::engineFrame;
        int threads = krkr::imageops::GetThreadCount();
        ~Guard() {
            krkr::frame_stats::engineFrame = frame;
            krkr::imageops::SetThreadCount(threads);
        }
    } guard;
    krkr::imageops::SetThreadCount(2);
    krkr::frame_stats::engineFrame += 40;
    Samples::beginFrame();
    StatsScope scope;
    auto layer = layerDict("animated", 0);
    auto keys = std::dynamic_pointer_cast<List>((*layer)["frameList"]);
    auto last = std::make_shared<Dictionary>();
    last->emplace("time", std::make_shared<PSB::PSBNumber>(4));
    last->emplace("type", std::make_shared<PSB::PSBNumber>(2));
    auto content = std::make_shared<Dictionary>();
    content->emplace("mask", std::make_shared<PSB::PSBNumber>(2));
    auto coord = std::make_shared<List>(1);
    coord->push_back(std::make_shared<PSB::PSBNumber>(20));
    content->emplace("coord", coord);
    last->emplace("content", content);
    keys->push_back(last);
    auto snapshot =
        makeSnapshot(std::vector<std::shared_ptr<Dictionary>>(80, layer));
    snapshot->hasVariableList = false;
    std::array<motion::Player, 7> players;
    for(auto &player : players) {
        auto rt = EvaluationTestAccess::owner(player);
        installSnapshot(player, *rt, snapshot);
        rt->nodes.front().accumulated.dirty = true;
        EvaluationTestAccess::selectFrames(player, 1);
        for(auto &node : rt->nodes)
            node.flags = 0;
        REQUIRE(rt->nodes[1].interpolatedCache.x == 5);
        Samples::remember(rt, rt);
        Samples::remember(rt, rt);
    }
    ++krkr::frame_stats::engineFrame;
    Samples::beginFrame();
    CHECK(scope.counters.parallelEvalRoots == 7);
    CHECK(scope.counters.parallelEvalNodes == 560);
    for(size_t i = 0; i < players.size(); ++i) {
        auto &player = players[i];
        auto &rt = *EvaluationTestAccess::runtime(player);
        REQUIRE(rt.characterSamples);
        if(i == 6) {
            rebuildSameShape(rt, snapshot);
            CHECK_FALSE(rt.characterSamples);
        }
        rt.nodes[0].accumulated.dirty = i != 0;
        rt.nodes[0].accumulated.posX = 50;
        rt.nodes[1].delta.dirty = i == 2;
        const double t = i == 0 ? 1 : i == 1 ? 4 : 3;
        EvaluationTestAccess::selectFrames(player, t);
        CHECK(rt.nodes[1].interpolatedCache.x == 5 * t);
        if(i == 0)
            CHECK(rt.nodes[1].delta.posX == 0);
        else
            CHECK(rt.nodes[1].accumulated.posX == 50 + 5 * t);
    }
    if(krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_NODE_CACHE", true) &&
       krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_SELECTION_CACHE", true) &&
       krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_TIMELINE_CACHE", true))
        CHECK(scope.counters.parallelEvalHits == 399);
    const auto hits = scope.counters.parallelEvalHits;
    EvaluationTestAccess::selectFrames(players[0], 2);
    CHECK(scope.counters.parallelEvalHits == hits);
    CHECK(EvaluationTestAccess::runtime(players[0])
              ->nodes[1]
              .interpolatedCache.x == 10);
}

TEST_CASE("repeated timeline samples restore working fields and inherit anew",
          "[motionplayer][timeline]") {
    auto animated = layerDict("animated", 0);
    auto frames = std::dynamic_pointer_cast<List>((*animated)["frameList"]);
    for(int time : { 4, 8 }) {
        auto key = std::make_shared<Dictionary>();
        key->emplace("time", std::make_shared<PSB::PSBNumber>(time));
        key->emplace("type", std::make_shared<PSB::PSBNumber>(2));
        auto content = std::make_shared<Dictionary>();
        content->emplace("mask", std::make_shared<PSB::PSBNumber>(2));
        auto coord = std::make_shared<List>(1);
        coord->push_back(std::make_shared<PSB::PSBNumber>(5 * time));
        content->emplace("coord", coord);
        key->emplace("content", content);
        frames->push_back(key);
    }
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    auto snapshot = makeSnapshot({ animated, layerDict("fixed", 0) });
    snapshot->hasVariableList = false;
    installSnapshot(player, runtime, snapshot);
    REQUIRE(runtime.nodes.size() == 3);
    auto &root = runtime.nodes[0];
    auto &node = runtime.nodes[1];
    auto &fixed = runtime.nodes[2];
    root.accumulated.dirty = true;
    EvaluationTestAccess::selectFrames(player, 2);
    REQUIRE(node.interpolatedCache.x == 10);

    // 模拟换槽。插值缓冲和只读直通路径都必须重新采样。
    auto &slot = node.activeSlot();
    slot.hasMeshControlPoints = true;
    slot.meshControlPoints.fill(0);
    slot.prtTrigger = 3;
    slot.action = "enter";
    node.otherSlot().hasMeshControlPoints = true;
    node.otherSlot().meshControlPoints.fill(1);
    node.hasTimelineEvalRatio = false;
    fixed.activeSlot().x = 3;
    fixed.activeSlot().srcList = { "item" };
    fixed.activeSlot().cp.t = { 1 };
    fixed.hasTimelineEvalRatio = false;
    EvaluationTestAccess::selectFrames(player, 2);
    REQUIRE(node.meshBpControlPoints == std::vector<float>(32, 0.5f));
    REQUIRE(fixed.interpolatedCache.x == 3);
    const auto color = node.colorBytes[0];

    // 几何、锚点和粒子在上一次选帧后改过工作字段。即使两槽、比例不变，
    // 也要恢复这些字段并使用本次的父级变换。
    node.flags = fixed.flags = 0;
    root.accumulated.posX = 42;
    node.accumulated.posX = fixed.accumulated.posX = -100;
    node.meshControlPoints.assign(128, -1);
    fixed.meshControlPoints.assign(32, -1);
    node.colorBytes[0] ^= 0xFF;
    node.prtTrigger = -1;
    EvaluationTestAccess::selectFrames(player, 2);
    CHECK(node.meshControlPoints == std::vector<float>(32, 0.5f));
    CHECK(node.colorBytes[0] == color);
    CHECK(node.prtTrigger == 3);
    CHECK(node.interpolatedCache.action == "enter");
    CHECK(node.localState.posX == 10);
    CHECK(node.accumulated.posX == 52);
    CHECK(slot.meshControlPoints[0] == 0);
    CHECK(node.otherSlot().meshControlPoints[0] == 1);
    CHECK(fixed.accumulated.posX == 45);
    CHECK(fixed.meshControlPoints.empty());
    CHECK(fixed.interpolatedCache.srcList == fixed.activeSlot().srcList);
    CHECK(fixed.interpolatedCache.hasCpRotation);

    // 小于脏检查容差的变化在父级脏时仍需精确插值。
    node.timelineParameterOverride = true;
    node.timelineParameterValue = 2 + 1.0e-12;
    EvaluationTestAccess::selectFrames(player, 2);
    CHECK(node.interpolatedCache.x > 10);
    node.timelineParameterOverride = false;
    EvaluationTestAccess::selectFrames(player, 2);
    REQUIRE(node.timelineEvalRatio == 0.5);
    EvaluationTestAccess::selectFrames(player, 6);
    CHECK(node.timelineEvalRatio == 0.5);
    CHECK(node.interpolatedCache.x == 30);
    CHECK(node.interpolatedCache.action.empty());
    CHECK(node.meshBpControlPoints.empty());
}

TEST_CASE("parameter sync resolves root lanes before child labels each pass",
          "[motionplayer][variables]") {
    const std::string label = GENERATE("actor::eye", "actor/eye");
    motion::Player root, middle, other, leaf;
    middle.setParentPlayer(&root);
    leaf.setParentPlayer(&middle);
    auto &runtime = *EvaluationTestAccess::runtime(leaf);
    auto &entry = runtime.parameterEntries.emplace_back();
    entry.id = label;
    entry.rangeEnd = 1;
    EvaluationTestAccess::baseValues(leaf)[label] = 0.125;
    EvaluationTestAccess::controlValues(middle)[label] = 0.25;
    EvaluationTestAccess::baseValues(root)["eye"] = 0.5;
    EvaluationTestAccess::sync(leaf);
    CHECK(entry.value == 0.5);
    CHECK(entry.mode == 1);
    EvaluationTestAccess::baseValues(root)[label] = 0.625;
    EvaluationTestAccess::controlValues(root)["eye"] = 0.75;
    EvaluationTestAccess::sync(leaf);
    CHECK(entry.value == 0.75);
    EvaluationTestAccess::controlValues(root)[label] = 0.875;
    EvaluationTestAccess::sync(leaf);
    CHECK(entry.value == 0.875);
    middle.setParentPlayer(&other);
    EvaluationTestAccess::sync(leaf);
    CHECK(entry.value == 0.25);
    EvaluationTestAccess::baseValues(other)["eye"] = 1;
    EvaluationTestAccess::sync(leaf);
    CHECK(entry.value == 1);
    leaf.setParentPlayer(nullptr);
    EvaluationTestAccess::sync(leaf);
    CHECK(entry.value == 0.125);
}

TEST_CASE("deep parameter sync searches outer ancestors before inline parents",
          "[motionplayer][variables]") {
    std::array<motion::Player, 7> chain;
    for(size_t i = 1; i < chain.size(); ++i)
        chain[i].setParentPlayer(&chain[i - 1]);
    auto &leaf = chain.back();
    auto &runtime = *EvaluationTestAccess::runtime(leaf);
    auto &entry = runtime.parameterEntries.emplace_back();
    entry.id = "eye";
    entry.rangeEnd = 1;
    EvaluationTestAccess::baseValues(chain[0])["eye"] = 0.25;
    EvaluationTestAccess::baseValues(chain[1])["eye"] = 0.5;
    EvaluationTestAccess::controlValues(chain[2])["eye"] = 0.75;
    EvaluationTestAccess::controlValues(chain[5])["eye"] = 1;
    EvaluationTestAccess::sync(leaf);
    CHECK(entry.value == 0.25);
    chain[2].setParentPlayer(nullptr);
    EvaluationTestAccess::sync(leaf);
    CHECK(entry.value == 0.75);
}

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

TEST_CASE("forced frame decode follows the resolved key and live timeline",
          "[motionplayer][reload][timeline]") {
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    const auto layer = std::make_shared<Dictionary>();
    auto frames = std::make_shared<List>(2);
    frames->push_back(std::make_shared<PSB::PSBNumber>(1));
    frames->push_back(std::make_shared<PSB::PSBNumber>(2));
    layer->emplace("frameList", frames);
    const auto key = [](int time, int x, const char *action,
                        bool source = false) {
        auto frame = std::make_shared<Dictionary>();
        frame->emplace("time", std::make_shared<PSB::PSBNumber>(time));
        frame->emplace("type", std::make_shared<PSB::PSBNumber>(2));
        auto content = std::make_shared<Dictionary>();
        auto coord = std::make_shared<List>(1);
        coord->push_back(std::make_shared<PSB::PSBNumber>(x));
        content->emplace("mask", std::make_shared<PSB::PSBNumber>(2));
        content->emplace("coord", coord);
        content->emplace("action", std::make_shared<PSB::PSBString>(action));
        if(source)
            content->emplace("src", std::make_shared<PSB::PSBString>("layout"));
        frame->emplace("content", content);
        return frame;
    };
    auto start = key(0, 0, "start");
    auto end = key(4, 20, "end");
    const auto sample = [&](const std::shared_ptr<Dictionary> &first,
                            double t) {
        auto clip = makeSnapshot({ layer, first, end });
        clip->hasVariableList = false;
        runtime.motionsByKey["clip"] = clip;
        player.onFindMotion(TJS_W("clip"), motion::PlayFlagForce);
        REQUIRE(runtime.nodes.size() == 4);
        EvaluationTestAccess::selectFrames(player, t);
    };
    sample(start, 1);
    CHECK(runtime.nodes[1].interpolatedCache.x == 5);
    CHECK_FALSE(runtime.nodes[1].hasSource);
    if(krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_RELOAD_CACHE", true)) {
        REQUIRE(runtime.reloadNodeDefaults);
        const auto &decoded = runtime.reloadNodeDefaults->front().frames;
        REQUIRE(decoded.size() == 2);
        CHECK(decoded[0].frame.lock() == start);
        CHECK(decoded[1].frame.lock() == end);
    }
    runtime.nodes[1].activeSlot().action = "transient";
    runtime.nodes[1].otherSlot().x = -1;
    sample(start, 3);
    CHECK(runtime.nodes[1].interpolatedCache.x == 15);
    CHECK(runtime.nodes[1].activeSlot().action == "start");
    CHECK(runtime.nodes[1].otherSlot().x == 20);
    // Same layer, both key indices unchanged, new dictionary at index 1.
    sample(key(0, 12, "replacement", true), 1);
    CHECK(runtime.nodes[1].interpolatedCache.x == 14);
    CHECK(runtime.nodes[1].hasSource);
    CHECK(runtime.nodes[1].activeSlot().action == "replacement");
}

TEST_CASE("timeline controls retain outputs and rebind current parameters",
          "[motionplayer][binding]") {
    motion::Player player;
    auto &base = EvaluationTestAccess::baseValues(player);
    base["actor::v"] = 0.9;
    std::unordered_map<std::string, double> outputs{ { "actor::v", 0.5 } };
    for(int i = 0; i < 8; ++i)
        outputs["unused" + std::to_string(i)] = i;
    EvaluationTestAccess::controls(player, outputs);
    CHECK(EvaluationTestAccess::controlValues(player) == outputs);

    auto &entries = EvaluationTestAccess::runtime(player)->parameterEntries;
    entries.resize(3);
    for(auto &entry : entries) {
        entry.id = "v";
        entry.mode = 1;
        entry.rangeEnd = 1;
    }
    entries[1].id = "actor::v";
    EvaluationTestAccess::controls(player, outputs);
    for(const auto &entry : entries)
        CHECK(entry.value == 0.5);

    entries.reserve(entries.capacity() + 1);
    entries[0].rangeScale = 2;
    outputs["actor::v"] = 0.25;
    EvaluationTestAccess::controls(player, outputs);
    CHECK(entries[0].value == 0.5);
    CHECK(entries[1].value == 0.25);
    CHECK(entries[2].value == 0.25);
    CHECK(EvaluationTestAccess::controlValues(player) == outputs);
    CHECK(base.at("actor::v") == 0.9);
}

TEST_CASE("parameter index validates both ordered name sequences on reuse",
          "[motionplayer][binding]") {
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    const auto param = static_cast<size_t>(EvaluationInputKind::Parameter);
    auto &entries = runtime.parameterEntries;
    entries.resize(3);
    for(auto &entry : entries) {
        entry.id = "v";
        entry.rangeEnd = 1.0;
        entry.mode = 1;
    }
    entries[1].id = "actor::v";
    const auto initial = runtime.inputVersions.values[param];
    const bool indexed =
        krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_BIND_INDEX", true);
    StatsScope stats;
    EvaluationTestAccess::bindTable(player);
    CHECK(runtime.inputVersions.values[param] == initial + 1);
    CHECK(stats.counters.bindIndexBuilds == (indexed ? 1u : 0u));
    // Moving the table invalidates every prior pointer. Values and ranges
    // must be read from the new entries even when all ids are unchanged.
    entries.reserve(entries.capacity() + 1);
    entries[0].rangeScale = 2;
    auto &values = EvaluationTestAccess::baseValues(player);
    values["actor::v"] = 0.25;
    EvaluationTestAccess::rebind(player);
    CHECK(entries[0].value == 0.5);
    CHECK(entries[1].value == 0.25);
    CHECK(entries[2].value == 0.25);
    CHECK(runtime.inputVersions.values[param] == initial + 2);
    CHECK(stats.counters.bindIndexBuilds == (indexed ? 1u : 0u));
    std::swap(entries[1].id, entries[2].id);
    entries[0].id = "w";
    values["actor::v"] = 0.75;
    EvaluationTestAccess::rebind(player);
    CHECK(entries[0].value == 0.5);
    CHECK(entries[1].value == 0.75);
    CHECK(entries[2].value == 0.75);
    CHECK(stats.counters.bindIndexBuilds == (indexed ? 2u : 0u));
    values.erase("actor::v");
    values["actor/w"] = 0.125;
    EvaluationTestAccess::rebind(player);
    CHECK(entries[0].value == 0.25);
    CHECK(entries[1].value == 0.75);
    CHECK(entries[2].value == 0.75);
    CHECK(stats.counters.bindIndexBuilds == (indexed ? 3u : 0u));
    CHECK(runtime.inputVersions.values[param] == initial + 4);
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
        auto &child = installChild(node);
        auto &entries = EvaluationTestAccess::runtime(child)->parameterEntries;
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

TEST_CASE("nested leaf rebuilds its fingerprint before skipping a final pass",
          "[motionplayer][skip]") {
    SkipModeGuard env;
    setSkipMode("1");
    motion::Player parent;
    auto &root = *EvaluationTestAccess::runtime(parent);
    installSnapshot(parent, root, makeSnapshot({ layerDict("child", 3) }));
    REQUIRE(root.nodes.size() == 2);
    auto &child = installChild(root.nodes[1]);
    child.setParentPlayer(&parent);
    auto &leaf = *EvaluationTestAccess::runtime(child);
    installSnapshot(child, leaf, makeSnapshot({ layerDict("body", 0) }));

    StatsScope stats;
    parent.evaluateEmoteLayers();
    REQUIRE(leaf.resultSerial == 1);
    REQUIRE(leaf.resultFingerprintValid);
    CHECK(stats.counters.fingerprintSaves == 1);

    child.setOpacity(0.5);
    REQUIRE(leaf.evaluationResultKind == EvaluationResultKind::Invalid);
    parent.evaluateEmoteLayers();
    REQUIRE(leaf.evaluationResultKind == EvaluationResultKind::Final);
    REQUIRE(leaf.resultSerial == 2);
    const bool tracing =
        motion::detail::MotionEvaluationTrace::instance().enabled();
    CHECK(leaf.resultFingerprintValid == tracing);
    CHECK(stats.counters.fingerprintSaves == (tracing ? 2 : 1));

    // Without a saved fingerprint the first stable pass must run in full.
    if(!tracing) {
        parent.evaluateEmoteLayers();
        REQUIRE(leaf.resultSerial == 3);
        REQUIRE(leaf.resultFingerprintValid);
        CHECK(stats.counters.fingerprintSaves == 2);
        CHECK(stats.counters.skipLayerHits == 0);
    }
    const auto serial = leaf.resultSerial;
    parent.evaluateEmoteLayers();
    CHECK(leaf.resultSerial == serial);
    CHECK(stats.counters.skipLayerHits == 1);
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

TEST_CASE("visual cadence staggers roots without catching up missed grids",
          "[motionplayer][visual]") {
    using motion::detail::visualRate;
    using motion::detail::VisualCadence;
    using motion::detail::VisualUpdate;
    CHECK(visualRate(nullptr) == 0);
    CHECK(visualRate("7") == 0);
    CHECK(visualRate("31") == 0);
    CHECK(visualRate("15hz") == 0);
    CHECK(visualRate("20") == 20);

    VisualCadence first, second;
    CHECK(first.advance(0, 1, 25, false, true) == VisualUpdate::Exact);
    CHECK(first.advance(20, 1, 25, false, true) == VisualUpdate::Sample);
    CHECK(second.advance(20, 2, 25, false, true) == VisualUpdate::Sample);
    CHECK(first.advance(20, 1, 25, false, true) == VisualUpdate::Sample);
    CHECK(second.advance(20, 2, 25, false, true) == VisualUpdate::Hold);
    CHECK(first.advance(20, 1, 25, false, true) == VisualUpdate::Hold);
    CHECK(second.advance(20, 2, 25, false, true) == VisualUpdate::Sample);

    for(bool active : { true, false }) {
        VisualCadence clock;
        REQUIRE(clock.advance(20, 1, 10, false, active) ==
                VisualUpdate::Sample);
        int samples = 0;
        for(int i = 0; i < 100; ++i)
            if(clock.advance(20, 1, i % 2 ? 14 : 6, false, active) ==
               VisualUpdate::Sample)
                ++samples;
        CHECK(samples == (active ? 20 : 10));
        CHECK(clock.advance(20, 1, 500, false, active) == VisualUpdate::Sample);
        CHECK(clock.advance(20, 1, 1, false, active) == VisualUpdate::Hold);
        clock.invalidate();
        CHECK(clock.advance(20, 1, 1, false, active) == VisualUpdate::Sample);
        CHECK(clock.advance(20, 1, 1, true, active) == VisualUpdate::Sample);
        CHECK(clock.advance(20, 1, 1, false, active) == VisualUpdate::Sample);
        CHECK(clock.advance(20, 1, 0, false, active) == VisualUpdate::Sample);
        CHECK(clock.inherit(VisualUpdate::Hold, true) == VisualUpdate::Exact);
        clock.invalidate();
        CHECK(clock.inherit(VisualUpdate::Hold, false) == VisualUpdate::Exact);
        CHECK(clock.inherit(VisualUpdate::Hold, false) == VisualUpdate::Hold);
    }
}

TEST_CASE("continuous timeline and physics steps keep the visual clock",
          "[motionplayer][visual][pass]") {
    using motion::detail::VisualUpdate;
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    installSnapshot(player, runtime,
                    makeSnapshot({ layerDict("center_bust", 0) }));
    motion::detail::BustRule rule;
    rule.baseLayer = "center_bust";
    rule.varLr = "bust_LR";
    rule.varUd = "bust_UD";
    motion::detail::EmotePhysics physics;
    physics.reset({ rule }, {}, {});
    EvaluationTestAccess::setPhysics(player, physics);
    auto &timeline = runtime.timelines["move"];
    timeline.playing = true;
    timeline.totalFrames = 120;
    runtime.playingTimelineLabels = { "move" };
    // Seed the clock directly, without changing process-wide settings.
    REQUIRE(EvaluationTestAccess::sample(player) == VisualUpdate::Sample);
    EvaluationTestAccess::stepBeforeVisuals(player);
    CHECK(runtime.timelines.at("move").currentTime > 0.0);
    CHECK(EvaluationTestAccess::sample(player) == VisualUpdate::Hold);
    player.setVariable(TJS_W("v"), 0.25);
    CHECK(EvaluationTestAccess::sample(player) == VisualUpdate::Sample);
}

TEST_CASE("held visual grids keep live corners and refresh on source changes",
          "[motionplayer][visual][surface]") {
    using motion::detail::VisualUpdate;
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    installSnapshot(player, runtime,
                    makeSnapshot({ layerDict("icon", 0, "src/body") }));
    auto &node = runtime.nodes[1];
    node.activeSlot().done = false;
    node.activeSlot().src = node.interpolatedCache.src = "src/body";
    node.clipW = node.clipH = 64;
    node.meshDivision = 8;
    node.flags = 0;
    node.stencilType = 1;
    node.meshBpControlPoints.resize(32);
    for(int i = 0; i < 16; ++i) {
        node.meshBpControlPoints[2 * i] = (i % 4) / 3.0f;
        node.meshBpControlPoints[2 * i + 1] = (i / 4) / 3.0f;
    }
    node.meshBpControlPoints[10] += 0.25f;
    StatsScope stats;
    player.updateEmoteSurfaceGeometry(VisualUpdate::Sample);
    REQUIRE(node.surfaceMeshCacheActive);
    const auto grid = node.meshControlPoints;
    const auto signature = node.surfaceMeshCacheSignature;
    const auto corners = node.surfaceMeshCacheVertices;
    const auto anchor = node.surfaceAnchorX;
    node.interpolatedCache.x += 0.5;
    player.updateEmoteSurfaceGeometry(VisualUpdate::Hold);
    REQUIRE(runtime.hasHeldVisualMesh);
    CHECK(node.visualMeshHeld);
    CHECK(node.meshControlPoints == grid);
    CHECK(node.surfaceMeshCacheSignature == signature);
    CHECK(node.surfaceMeshCacheVertices == corners);
    CHECK(node.vertices[0] != corners[0]);
    CHECK(node.surfaceAnchorX != anchor);
    CHECK(stats.counters.visualMeshReuses == 1);

    SECTION("normal sampling resumes") {
        player.updateEmoteSurfaceGeometry(VisualUpdate::Sample);
        CHECK(node.surfaceMeshCacheSignature != signature);
        CHECK(node.meshControlPoints != grid);
    }
    SECTION("a source change cannot borrow the previous grid") {
        node.activeSlot().src = node.interpolatedCache.src = "src/alternate";
        player.updateEmoteSurfaceGeometry(VisualUpdate::Hold);
    }
    SECTION("bounds consumers require a fresh mesh") {
        node.renderTreeFlag200 = true;
        player.updateEmoteSurfaceGeometry(VisualUpdate::Hold);
    }
    SECTION("a mask cannot use stale geometry") {
        node.stencilCompositeMaskReferenced = true;
        player.updateEmoteSurfaceGeometry(VisualUpdate::Hold);
    }
    SECTION("a large movement overrides the clock") {
        node.interpolatedCache.x += 10;
        player.updateEmoteSurfaceGeometry(VisualUpdate::Hold);
    }
    SECTION("a direct query uses the exact path") {
        player.updateEmoteSurfaceGeometry();
    }
    CHECK_FALSE(node.visualMeshHeld);
    CHECK_FALSE(runtime.hasHeldVisualMesh);
    CHECK(node.meshControlPoints != grid);
    CHECK(stats.counters.visualMeshReuses == 1);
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
        CHECK(stats.counters.emoteLogic.calls == 1);
        CHECK(stats.counters.emotePrepass.calls == 1);
        CHECK(stats.counters.emoteFinal.calls == 1);
        CHECK(stats.counters.emoteFinish.calls == 1);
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

TEST_CASE("evaluation node index follows rebuilds and live child slots",
          "[motionplayer][plan]") {
    motion::Player player;
    auto &rt = *EvaluationTestAccess::runtime(player);
    installSnapshot(
        player, rt,
        makeSnapshot({ layerDict("rig", 3), layerDict("camera", 5) }));
    REQUIRE(rt.hasNodeIndex());
    CHECK(rt.mayHaveNodeType(5));
    CHECK_FALSE(rt.mayHaveNodeType(9));
    CHECK(rt.evaluationTreeShape() == motion::detail::playerTreeShape(rt));
    // Catch 的入口没有注册 Motion.Player。先验证补装原生实例后能
    // 识别结构变化，再建立与正常游戏建树完成时相同的缓存状态。
    const auto unbound = rt.evaluationTreeShape();
    installChild(rt.nodes[1]);
    REQUIRE(rt.nodes[1].getChildPlayer());
    CHECK(rt.evaluationTreeShape() != unbound);
    rt.lastTreeShapeAtBuild = motion::detail::playerTreeShape(rt);
    rt.allChildrenBoundAtBuild = true;
    const auto before = rt.evaluationTreeShape();
    CHECK(before == rt.lastTreeShapeAtBuild);
    rt.nodes[1].childPlayerVar.Clear();
    CHECK(rt.evaluationTreeShape() != before);
    CHECK(rt.evaluationTreeShape() == motion::detail::playerTreeShape(rt));
    motion::detail::resetNodeTreeKeepRoot(rt);
    CHECK_FALSE(rt.hasNodeIndex());
    CHECK(rt.evaluationTreeShape() == motion::detail::playerTreeShape(rt));
    installSnapshot(
        player, rt,
        makeSnapshot({ layerDict("shape", 1), layerDict("limit", 9) }));
    REQUIRE(rt.hasNodeIndex());
    CHECK(rt.mayHaveNodeType(1));
    CHECK(rt.mayHaveNodeType(9));
    CHECK_FALSE(rt.mayHaveNodeType(5));
    CHECK(rt.evaluationTreeShape() == motion::detail::playerTreeShape(rt));
}

TEST_CASE("surface mask prefixes restore sibling order and skip missing owners",
          "[motionplayer][surface]") {
    motion::Player player;
    auto &rt = *EvaluationTestAccess::runtime(player);
    installSnapshot(
        player, rt,
        makeSnapshot({ layerDict("outer", 12), layerDict("inner", 12),
                       layerDict("leaf", 2), layerDict("sibling", 2),
                       layerDict("other", 2), layerDict("a", 0),
                       layerDict("b", 0) }));
    auto &nodes = rt.nodes;
    REQUIRE(nodes.size() == 8);
    for(auto &n : nodes)
        n.activeSlot().done = false;
    nodes[2].parentIndex = nodes[4].parentIndex = 1;
    nodes[3].parentIndex = 2;
    nodes[1].stencilCompositeMaskLayerList = { "a", "missing", "a" };
    nodes[2].stencilCompositeMaskLayerList = { "a", "b" };
    nodes[6].activeSlot().src = "src/mask/a";
    nodes[7].activeSlot().src = "src/mask/b";
    using Refs = decltype(nodes[3].surfaceMaskRefs);
    const Refs both{ { &rt, 6 }, { &rt, 7 } }, outer{ { &rt, 6 } },
        inner{ { &rt, 7 } };
    EvaluationTestAccess::geometry(player);
    CHECK(nodes[3].surfaceMaskRefs == both);
    CHECK(nodes[4].surfaceMaskRefs == outer);
    CHECK(nodes[5].surfaceMaskRefs.empty());
    nodes[2].activeSlot().done = true;
    nodes[2].hasSource = false;
    nodes[6].activeSlot().src = "layout";
    EvaluationTestAccess::geometry(player);
    CHECK(nodes[3].surfaceMaskRefs == inner);
    CHECK(nodes[4].surfaceMaskRefs.empty());
    CHECK(nodes[5].surfaceMaskRefs.empty());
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

    StatsScope stats;
    EvaluationTestAccess::geometry(player);
    const bool reuse =
        krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_NODE_CACHE", true);
    CHECK(stats.counters.reusedAnchors == (reuse ? 5 : 0));
    stats.counters.reusedAnchors = 0;
    nodes[2].interpolatedCache.x = 4;
    EvaluationTestAccess::geometry(player);
    CHECK(nodes[2].surfaceAnchorX == 14.5);
    CHECK(nodes[3].surfaceAnchorX == 13.5);
    CHECK(stats.counters.reusedAnchors == (reuse ? 4 : 0));
    stats.counters.reusedAnchors = 0;
    nodes[2].interpolatedCache.x = 2;
    nodes[1].interpolatedCache.x = 20;
    nodes[4].interpolatedCache.x = 50;
    nodes[4].activeSlot().done = true;
    nodes[4].hasSource = false;
    EvaluationTestAccess::geometry(player);
    CHECK(nodes[2].surfaceAnchorX == 22.5);
    CHECK(nodes[3].surfaceAnchorX == 23.5);
    CHECK_FALSE(nodes[4].surfaceGeometryValid);
    CHECK(nodes[5].surfaceAnchorX == 55.5);
    CHECK(stats.counters.reusedAnchors == 0);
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

TEST_CASE("forced reload resolves cached child indices against the live root",
          "[motionplayer][reload]") {
    motion::Player player;
    auto &runtime = *EvaluationTestAccess::runtime(player);
    auto group = layerDict("group", 2);
    auto edit = std::make_shared<Dictionary>();
    group->emplace("emoteEdit", edit);
    auto children = std::make_shared<List>(1);
    children->push_back(std::make_shared<PSB::PSBNumber>(1));
    group->emplace("children", children);
    const auto snapshot = [&](const char *name, int type) {
        auto motion = makeSnapshot({ group, layerDict(name, type) });
        auto root = std::make_shared<Dictionary>();
        auto variables = std::make_shared<List>(1);
        auto entry = std::make_shared<Dictionary>();
        entry->emplace("label", std::make_shared<PSB::PSBString>(name));
        entry->emplace("scope", std::make_shared<PSB::PSBString>("a::b"));
        variables->push_back(entry);
        root->emplace("variable", variables);
        motion->root = root;
        return motion;
    };
    const auto reload = [&](const char *label) {
        player.onFindMotion(TJS_W("clip"), motion::PlayFlagForce);
        REQUIRE(runtime.nodes.size() == 4);
        CHECK(runtime.nodes[1].layerName == "group");
        CHECK(runtime.nodes[1].emoteEditDict == edit);
        CHECK(runtime.nodes[2].parentIndex == 1);
        CHECK(runtime.nodes[2].layerName == label);
        CHECK(runtime.nodes[3].parentIndex == 0);
        CHECK(runtime.nodeLabelMap.at(label) == 3);
        REQUIRE(runtime.variableLabelEntries.size() == 1);
        CHECK(runtime.variableLabelEntries.front().label.AsU8String() == label);
        CHECK(runtime.variableLabelEntries.front().name.AsU8String() == "b");
    };
    runtime.motionsByKey["clip"] = snapshot("particles", 4);
    reload("particles");
    auto oldArray = runtime.nodes[2].particleArrayVar;
    REQUIRE(oldArray.Type() == tvtObject);
    runtime.nodes[1].emoteEditDict.reset();
    runtime.nodes[1].layerName = "override";
    reload("particles");
    REQUIRE(runtime.nodes[2].particleArrayVar.Type() == tvtObject);
    CHECK(runtime.nodes[2].particleArrayVar.AsObjectNoAddRef() !=
          oldArray.AsObjectNoAddRef());
    runtime.motionsByKey["clip"] = snapshot("icon", 0);
    reload("icon");
    CHECK(runtime.nodeLabelMap.count("particles") == 0);
    CHECK(runtime.nodes[2].particleArrayVar.Type() == tvtVoid);
}
