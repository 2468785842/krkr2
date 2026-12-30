#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "FrameDiagnostics.h"
#include "MotionTimeline.h"
#include "Player.h"
#include "test_config.h"

namespace {
    using namespace motion::detail;

    TimelineControlFrame content(double time, float value,
                                 double easing = 0.0) {
        return { time, false, value, 1.0, true, easing };
    }

    TimelineControlFrame emptyFrame(double time) {
        return { time, true, 0.0f, 1.0, false, 0.0 };
    }

    struct RecordedAction {
        size_t trackIndex = 0;
        float value = 0.0f;
        double transition = 0.0;
        double easeWeight = 1.0;
    };

    struct RecordedInstant {
        std::string label;
        double value = 0.0;
        double transition = 0.0;
        double easeWeight = 1.0;
    };
} // namespace

TEST_CASE("plain timeline clock wraps and stops at total frames",
          "[motionplayer][timeline][compute]") {
    TimelineState state;
    state.totalFrames = 10.0;

    SECTION("loops back to loop time") {
        state.currentTime = 9.0;
        state.loopTime = 4.0;
        CHECK(advancePlainTimelineTime(state, 2.0));
        CHECK(state.currentTime == Catch::Approx(5.0));
    }
    SECTION("stops at the end without a loop") {
        state.currentTime = 9.0;
        state.loopTime = -1.0;
        CHECK_FALSE(advancePlainTimelineTime(state, 2.0));
        CHECK(state.currentTime == Catch::Approx(10.0));
    }
    SECTION("degenerate loop time stops at the end") {
        state.currentTime = 9.0;
        state.loopTime = 10.0;
        CHECK_FALSE(advancePlainTimelineTime(state, 2.0));
        CHECK(state.currentTime == Catch::Approx(10.0));
    }
    SECTION("unbounded timeline keeps advancing") {
        state.totalFrames = 0.0;
        state.currentTime = 9.0;
        CHECK(advancePlainTimelineTime(state, 2.0));
        CHECK(state.currentTime == Catch::Approx(11.0));
    }
    SECTION("advance below total frame count") {
        state.currentTime = 1.0;
        CHECK(advancePlainTimelineTime(state, 2.0));
        CHECK(state.currentTime == Catch::Approx(3.0));
    }
}

TEST_CASE("emote timeline clock wraps, clamps and resamples blend",
          "[motionplayer][timeline][compute]") {
    TimelineControlBinding binding;
    binding.loopBegin = 2.0;
    binding.loopEnd = 6.0;
    TimelineState state;
    state.currentTime = 5.0;
    state.blendRatio = 1.0;
    advanceEmoteTimelineTime(state, binding, 2.0, 0.0);
    CHECK(state.currentTime == Catch::Approx(3.0));

    binding.loopBegin = -1.0;
    binding.loopEnd = -1.0;
    binding.lastTime = 10.0;
    state.currentTime = 9.0;
    advanceEmoteTimelineTime(state, binding, 5.0, 0.0);
    CHECK(state.currentTime == Catch::Approx(10.0));

    binding.lastTime = -1.0;
    state.currentTime = 9.0;
    advanceEmoteTimelineTime(state, binding, 5.0, 0.0);
    CHECK(state.currentTime == Catch::Approx(14.0));

    state.blendRatio = 1.0;
    state.controlBlend.set(1.0, 0.0, 0.0, 4.0, 0.0);
    state.currentTime = 0.0;
    binding.lastTime = 10.0;
    advanceEmoteTimelineTime(state, binding, 1.0, 2.0);
    CHECK(state.blendRatio == Catch::Approx(0.5));
}

TEST_CASE("control animator scheduling applies zero and positive transitions",
          "[motionplayer][timeline][compute]") {
    TimelineState state;
    scheduleTimelineControlAnimator(state, 0, 5.0f, 0.0, 2.0);
    REQUIRE(state.controlTrackAnimators.size() == 1);
    CHECK(state.controlTrackValues.size() == 1);
    CHECK(state.controlTrackValues[0] == Catch::Approx(5.0f));
    auto &immediate = state.controlTrackAnimators[0];
    CHECK(immediate.currentValue == Catch::Approx(5.0f));
    CHECK(immediate.startValue == Catch::Approx(5.0f));
    CHECK(immediate.targetValue == Catch::Approx(5.0f));
    CHECK(immediate.progress == Catch::Approx(1.0f));
    CHECK(immediate.weight == Catch::Approx(2.0f));

    TimelineState queued;
    scheduleTimelineControlAnimator(queued, 0, 8.0f, 4.0, 1.5);
    REQUIRE(queued.controlTrackAnimators.size() == 1);
    auto &animator = queued.controlTrackAnimators[0];
    REQUIRE(animator.queue.size() == 1);
    CHECK(animator.queue.front().value == Catch::Approx(8.0f));
    CHECK(animator.queue.front().duration == Catch::Approx(4.0f));
    CHECK(animator.queue.front().weight == Catch::Approx(1.5f));
    CHECK(animator.currentValue == Catch::Approx(0.0f));
    CHECK(animator.startValue == Catch::Approx(0.0f));
    CHECK(animator.targetValue == Catch::Approx(0.0f));
    // The value is published only when the queued transition is sampled.
    CHECK(queued.controlTrackValues.size() == 1);
    CHECK(queued.controlTrackValues[0] == Catch::Approx(0.0f));
}

TEST_CASE("control reset samples the active segment and reports actions",
          "[motionplayer][timeline][compute]") {
    TimelineControlBinding binding;
    binding.tracks = {
        { "nonInstant",
          false,
          { content(0, 10.0f), emptyFrame(2), content(6, 20.0f) } },
        { "instant", true, { emptyFrame(0), content(2, 5.0f) } },
        { "emptyActive",
          false,
          { content(0, 10.0f), emptyFrame(2), content(4, 7.0f) } },
        { "previous", false, { content(0, 3.0f), content(2, 8.0f) } },
    };
    // Time 3 selects the empty key of nonInstant at index 1; reset does not
    // schedule and keeps its control value at zero.
    TimelineState state;
    std::vector<RecordedAction> scheduled;
    std::vector<RecordedInstant> instants;
    resetTimelineControlState(
        state, binding, 3.0,
        [&](size_t index, float value, double transition, double easeWeight) {
            scheduled.push_back({ index, value, transition, easeWeight });
        },
        [&](const std::string &label, double value, double transition,
            double easeWeight) {
            instants.push_back({ label, value, transition, easeWeight });
        });
    CHECK(state.controlInitialized);
    CHECK(state.controlLastAppliedTime == Catch::Approx(3.0));
    CHECK(state.controlFrameCursor == std::vector<int>{ 1, 1, 1, 1 });
    CHECK(state.controlTrackValues ==
          std::vector<float>{ 0.0f, 0.0f, 0.0f, 3.0f });
    CHECK(state.controlTrackAnimators.size() == 4);
    CHECK(state.controlTrackAnimators[3].currentValue == Catch::Approx(3.0f));
    REQUIRE(scheduled.size() == 1);
    CHECK(scheduled[0].trackIndex == 3);
    CHECK(scheduled[0].value == Catch::Approx(8.0f));
    CHECK(scheduled[0].transition == Catch::Approx(0.0));
    CHECK(scheduled[0].easeWeight == Catch::Approx(1.0));
    REQUIRE(instants.size() == 1);
    CHECK(instants[0].label == "instant");
    CHECK(instants[0].value == Catch::Approx(5.0));
    CHECK(instants[0].transition == Catch::Approx(0.0));

    // At time 0 each first content key ramps toward its next key.
    TimelineControlBinding startBinding;
    startBinding.tracks = {
        { "nonInstant", false, { content(0, 10.0f), content(4, 20.0f) } },
        { "instant", true, { content(0, 4.0f), content(4, 8.0f) } },
        { "short", false, { content(0, 10.0f), content(2, 20.0f) } },
    };
    TimelineState startState;
    std::vector<RecordedAction> startScheduled;
    std::vector<RecordedInstant> startInstants;
    resetTimelineControlState(
        startState, startBinding, 0.0,
        [&](size_t index, float value, double transition, double easeWeight) {
            startScheduled.push_back({ index, value, transition, easeWeight });
        },
        [&](const std::string &label, double value, double transition,
            double easeWeight) {
            startInstants.push_back({ label, value, transition, easeWeight });
        });
    CHECK(startState.controlFrameCursor == std::vector<int>{ 0, 0, 0 });
    REQUIRE(startScheduled.size() == 2);
    CHECK(startScheduled[0].trackIndex == 0);
    CHECK(startScheduled[0].value == Catch::Approx(10.0f));
    CHECK(startScheduled[0].transition == Catch::Approx(3.0));
    CHECK(startScheduled[1].trackIndex == 2);
    CHECK(startScheduled[1].value == Catch::Approx(10.0f));
    CHECK(startScheduled[1].transition == Catch::Approx(1.0));
    REQUIRE(startInstants.size() == 1);
    CHECK(startInstants[0].label == "instant");
    CHECK(startInstants[0].value == Catch::Approx(4.0));
    CHECK(startInstants[0].transition == Catch::Approx(3.0));
}

TEST_CASE("control window crosses keys with inclusive and exclusive bounds",
          "[motionplayer][timeline][compute]") {
    TimelineControlBinding binding;
    binding.tracks = {
        { "main",
          false,
          { content(1, 10.0f), emptyFrame(3), content(5, 20.0f, 2.0),
            content(7, 30.0f) } },
        { "instant", true, { content(2, 4.0f), content(8, 8.0f) } },
    };
    TimelineState state;
    std::vector<RecordedAction> scheduled;
    std::vector<RecordedInstant> instants;
    const auto schedule = [&](size_t index, float value, double transition,
                              double easeWeight) {
        scheduled.push_back({ index, value, transition, easeWeight });
    };
    const auto setInstant = [&](const std::string &label, double value,
                                double transition, double easeWeight) {
        instants.push_back({ label, value, transition, easeWeight });
    };

    // Exclusive end at 5: keys at 1 and 3 cross, key at 5 does not. The key at
    // 5 is the next content key after empty key 3, so the action from key 1
    // uses transition = 5 - target(5) - 1 < 0 -> 0.
    applyTimelineControlWindow(state, binding, 5.0, false, schedule,
                               setInstant);
    CHECK(state.currentTime == Catch::Approx(5.0));
    CHECK(state.controlLastAppliedTime == Catch::Approx(5.0));
    CHECK(state.controlFrameCursor == std::vector<int>{ 1, 0 });
    REQUIRE(scheduled.size() == 1);
    CHECK(scheduled[0].trackIndex == 0);
    CHECK(scheduled[0].value == Catch::Approx(10.0f));
    CHECK(scheduled[0].transition == Catch::Approx(0.0));
    REQUIRE(instants.size() == 1);
    CHECK(instants[0].label == "instant");
    CHECK(instants[0].value == Catch::Approx(4.0));
    CHECK(instants[0].transition == Catch::Approx(2.0));

    scheduled.clear();
    instants.clear();
    // Inclusive end at 5 crosses key 5 too. Its following key is at 7, so the
    // transition is 7 - 5 - 1 = 1 and the key easing is preserved.
    TimelineState inclusive;
    applyTimelineControlWindow(inclusive, binding, 5.0, true, schedule,
                               setInstant);
    CHECK(inclusive.controlFrameCursor == std::vector<int>{ 2, 0 });
    REQUIRE(scheduled.size() == 2);
    CHECK(scheduled[0].trackIndex == 0);
    CHECK(scheduled[0].value == Catch::Approx(10.0f));
    CHECK(scheduled[1].value == Catch::Approx(20.0f));
    CHECK(scheduled[1].transition == Catch::Approx(1.0));
    CHECK(scheduled[1].easeWeight == Catch::Approx(1.0));
    REQUIRE(instants.size() == 1);
    CHECK(instants[0].value == Catch::Approx(4.0));
    CHECK(instants[0].transition == Catch::Approx(2.0));

    // Fade-out flags skip instant tracks entirely and leave their cursors at
    // the initial reset state.
    TimelineState faded;
    faded.flags = 4;
    faded.controlFrameCursor.assign(2, -1);
    scheduled.clear();
    instants.clear();
    applyTimelineControlWindow(faded, binding, 7.0, true, schedule, setInstant);
    CHECK(faded.controlFrameCursor == std::vector<int>{ 3, -1 });
    REQUIRE(scheduled.size() == 2);
    CHECK(scheduled[0].value == Catch::Approx(10.0f));
    CHECK(scheduled[1].value == Catch::Approx(20.0f));
    CHECK(instants.empty());
}

TEST_CASE("timeline outputs blend main channels before difference channels",
          "[motionplayer][timeline][compute]") {
    std::unordered_map<std::string, TimelineState> timelines;
    std::unordered_map<std::string, TimelineControlBinding> bindings;

    TimelineControlBinding mainBinding;
    mainBinding.tracks = {
        { "a", false, { content(0, 10.0f) } },
        { "future", false, { content(5, 99.0f) } },
    };
    bindings["main"] = mainBinding;
    TimelineControlBinding diffBinding;
    diffBinding.tracks = {
        { "a", true, { content(0, 4.0f) } },
    };
    bindings["diff"] = diffBinding;

    auto &main = timelines["main"];
    main.flags = 1;
    main.blendRatio = 0.5;
    main.currentTime = 0.0;
    main.controlTrackValues = { 6.0f, 0.0f };
    auto &diff = timelines["diff"];
    diff.flags = 3;
    diff.blendRatio = 0.5;
    diff.currentTime = 0.0;

    const std::vector<std::string> playing = { "main", "diff" };
    const auto base = [](const std::string &label) {
        return label == "a" ? 2.0 : -1.0;
    };

    SECTION("E-mote sampling blends main then adds difference") {
        std::unordered_map<std::string, double> outputs;
        accumulateTimelineControlOutputs(playing, timelines, bindings, true,
                                         outputs, base);
        REQUIRE(outputs.size() == 1);
        // main: 2 + (10 - 2) * 0.5 = 6; diff: 6 + 4 * 0.5 = 8.
        CHECK(outputs["a"] == Catch::Approx(8.0));
    }
    SECTION(
        "legacy path uses stepped control values and skips instant tracks") {
        std::unordered_map<std::string, double> outputs;
        accumulateTimelineControlOutputs(playing, timelines, bindings, false,
                                         outputs, base);
        REQUIRE(outputs.size() == 2);
        // main: 2 + (6 - 2) * 0.5 = 4; instant difference track is skipped.
        CHECK(outputs["a"] == Catch::Approx(4.0));
        // The legacy path publishes every stepped non-instant track value,
        // including tracks whose current time precedes their first key.
        CHECK(outputs["future"] == Catch::Approx(-0.5));
    }
    SECTION("existing outputs seed the base only once") {
        std::unordered_map<std::string, double> outputs = { { "a", 100.0 } };
        accumulateTimelineControlOutputs(playing, timelines, bindings, true,
                                         outputs, base);
        // main: 100 + (10 - 100) * 0.5 = 55; diff: 55 + 4 * 0.5 = 57.
        CHECK(outputs["a"] == Catch::Approx(57.0));
    }
    SECTION("missing tracks and missing timelines are ignored") {
        timelines.erase("diff");
        std::unordered_map<std::string, double> outputs;
        accumulateTimelineControlOutputs(playing, timelines, bindings, true,
                                         outputs, base);
        REQUIRE(outputs.size() == 1);
        CHECK(outputs["a"] == Catch::Approx(6.0));
        std::unordered_map<std::string, double> emptyOutputs;
        accumulateTimelineControlOutputs({ "absent" }, timelines, bindings,
                                         true, emptyOutputs, base);
        CHECK(emptyOutputs.empty());
    }
}

TEST_CASE("timeline finish helpers detect last-time and auto-stop",
          "[motionplayer][timeline][compute]") {
    TimelineControlBinding binding;
    binding.lastTime = 5.0;
    TimelineState state;
    state.currentTime = 4.0;
    CHECK_FALSE(timelineReachedLastTime(state, binding));
    state.currentTime = 5.0;
    CHECK(timelineReachedLastTime(state, binding));
    binding.loopBegin = 1.0;
    binding.loopEnd = 5.0;
    CHECK_FALSE(timelineReachedLastTime(state, binding));
    binding.lastTime = -1.0;
    CHECK_FALSE(timelineReachedLastTime(state, binding));

    TimelineState autoStop;
    autoStop.blendAutoStop = false;
    autoStop.controlBlend.set(1.0, 0.0, 0.0, 4.0, 0.0);
    CHECK_FALSE(timelineAutoStopComplete(autoStop, 2.0));
    autoStop.blendAutoStop = true;
    CHECK_FALSE(timelineAutoStopComplete(autoStop, 2.0));
    CHECK(timelineAutoStopComplete(autoStop, 4.0));
}


TEST_CASE("prepared control tracks match linear sampling",
          "[motionplayer][timeline][compute]") {
    TimelineControlTrack track;
    track.label = "prepared";
    track.frames = {
        content(0, 1.0f),        content(0, 2.0f, 0.5), emptyFrame(2),
        content(4, 10.0f, 1.0),  content(4, 12.0f),     emptyFrame(6),
        content(6, 14.0f, -0.5), content(10, 20.0f),
    };
    track.prepareSampleIndex();
    REQUIRE(track.sortedByTime);
    REQUIRE(track.lastContentBefore.size() == track.frames.size());
    CHECK(track.lastContentBefore ==
          std::vector<int>{ -1, 0, 1, 1, 3, 4, 4, 6 });

    TimelineControlTrack linear = track;
    linear.sortedByTime = false;
    linear.lastContentBefore.clear();
    for(double time = -1.0; time <= 11.0; time += 0.25) {
        const auto expected = linear.sample(time, 3.0);
        const auto actual = track.sample(time, 3.0);
        CAPTURE(time);
        REQUIRE(expected.has_value() == actual.has_value());
        if(expected) {
            CHECK(*actual == Catch::Approx(*expected).margin(1e-12));
        }
        // Instant tracks return the current key without interpolation.
        track.instantVariable = false;
    }
    track.instantVariable = true;
    linear.instantVariable = true;
    for(double time = -1.0; time <= 11.0; time += 0.25) {
        const auto expected = linear.sample(time, 3.0);
        const auto actual = track.sample(time, 3.0);
        CAPTURE(time);
        REQUIRE(expected.has_value() == actual.has_value());
        if(expected) {
            CHECK(*actual == Catch::Approx(*expected).margin(1e-12));
        }
    }

    TimelineControlTrack unsorted;
    unsorted.label = "unsorted";
    unsorted.frames = { content(4, 4.0f), content(0, 1.0f), content(2, 2.0f) };
    unsorted.prepareSampleIndex();
    CHECK_FALSE(unsorted.sortedByTime);
    TimelineControlTrack unsortedLinear = unsorted;
    for(double time = -1.0; time <= 5.0; time += 0.5) {
        const auto expected = unsortedLinear.sample(time, 0.0);
        const auto actual = unsorted.sample(time, 0.0);
        REQUIRE(expected.has_value() == actual.has_value());
        if(expected) {
            CHECK(*actual == Catch::Approx(*expected).margin(1e-12));
        }
    }
}

TEST_CASE("E-mote frame advance stays within the 5 ms budget",
          "[motionplayer][timeline][performance]") {
    constexpr const char *kSamplePsb =
        KRKR2_TEST_DATA_DIR "/emote/e-mote3.0バニラパジャマa.psb";
    const auto snapshot =
        motion::detail::loadMotionSnapshot(kSamplePsb, 742877301);
    REQUIRE(snapshot);
    REQUIRE_FALSE(snapshot->mainTimelineLabels.empty());
    REQUIRE(snapshot->timelineControlByLabel.count("sample_全自動_test"));
    REQUIRE(snapshot->timelineControlByLabel.count("差分用_waiting_loop"));

    const auto makePlayer = [&] {
        auto player = std::make_unique<motion::Player>();
        player->loadFromSnapshot(snapshot);
        REQUIRE(player->playMotion(ttstr(snapshot->mainTimelineLabels.front()),
                                   motion::PlayFlagForce));
        player->playTimeline(TJS_W("sample_全自動_test"), 1);
        player->playTimeline(TJS_W("差分用_waiting_loop"), 3);
        return player;
    };
    const auto measureMsPerFrame = [](auto &players, int frames) {
        for(int i = 0; i < 15; ++i)
            for(auto &player : players)
                player->advanceByMilliseconds(1000.0 / 60.0);
        double best = 1.0e9;
        for(int batch = 0; batch < 5; ++batch) {
            const auto start = std::chrono::steady_clock::now();
            for(int i = 0; i < frames; ++i)
                for(auto &player : players)
                    player->advanceByMilliseconds(1000.0 / 60.0);
            const double total = std::chrono::duration<double, std::milli>(
                                     std::chrono::steady_clock::now() - start)
                                     .count();
            best = std::min(best, total / frames);
        }
        return best;
    };

    std::vector<std::unique_ptr<motion::Player>> single;
    single.push_back(makePlayer());
    const double singleMs = measureMsPerFrame(single, 60);
    INFO("single-player advance ms/frame = " << singleMs);
    CHECK(singleMs < 5.0);

#ifndef NDEBUG
    // The multi-player budget is defined for optimized Release builds; Debug
    // still exercises the real sample above with the same 5 ms single-player
    // budget.
    WARN("multi-player advance budget is only checked in Release builds");
#else
    std::vector<std::unique_ptr<motion::Player>> seven;
    for(int i = 0; i < 7; ++i)
        seven.push_back(makePlayer());
    const double sevenMs = measureMsPerFrame(seven, 60);
    INFO("seven-player advance ms/frame = " << sevenMs);
    CHECK(sevenMs < 5.0);
#endif
}
