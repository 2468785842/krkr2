//
// Data-structure audit for the timeline path.
//
// An E-mote "timeline" carries no motion of its own: it animates control
// variables (emotefile.h:203-215: label/lastTime/loopBegin/loopEnd +
// variableList). The base motion is started separately by play(). So if a
// timeline's control tracks or their keyframes are not populated, playback
// advances the clock while the portrait keeps rendering one frozen frame —
// which is exactly the reported symptom.
//
// This case checks the values the runtime actually receives from the sample.
//
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "EmotePlayer.h"
#include "PlayerInternal.h"
#include "RuntimeSupport.h"
#include "test_config.h"

namespace {
    constexpr const char *kSamplePsb =
        KRKR2_TEST_DATA_DIR "/emote/e-mote3.0バニラパジャマa.psb";
}

TEST_CASE("timeline control data is populated from the sample",
          "[motionplayer][timeline][data]") {
    const auto snapshot =
        motion::detail::loadMotionSnapshot(kSamplePsb, 742877301);
    REQUIRE(snapshot);

    const auto allLabels = [&] {
        std::vector<std::string> labels = snapshot->mainTimelineLabels;
        labels.insert(labels.end(), snapshot->diffTimelineLabels.begin(),
                      snapshot->diffTimelineLabels.end());
        return labels;
    }();
    REQUIRE_FALSE(allLabels.empty());

    std::size_t withBinding = 0;
    std::size_t withTracks = 0;
    std::size_t withFrames = 0;
    std::size_t withAuthoredKeys = 0;
    for(const auto &label : allLabels) {
        INFO("timeline = " << label);
        CAPTURE(label.size());

        // Every declared timeline needs a loop window / total frame count,
        // otherwise progress() has no span to walk.
        const auto total = snapshot->timelineTotalFrames.find(label);
        if(total != snapshot->timelineTotalFrames.end()) {
            CHECK(total->second >= 0.0);
        }

        const auto bindingIt = snapshot->timelineControlByLabel.find(label);
        if(bindingIt == snapshot->timelineControlByLabel.end()) {
            continue;
        }
        ++withBinding;
        const auto &binding = bindingIt->second;
        CAPTURE(binding.tracks.size(), binding.lastTime, binding.loopBegin,
                binding.loopEnd);
        if(binding.tracks.empty()) {
            continue;
        }
        ++withTracks;
        std::size_t frames = 0;
        bool authored = false;
        for(const auto &track : binding.tracks) {
            frames += track.frames.size();
            authored |=
                std::any_of(track.frames.begin(), track.frames.end(),
                            [](const auto &frame) { return frame.hasContent; });
        }
        if(frames > 0) {
            ++withFrames;
        }
        withAuthoredKeys += authored;
    }

    CAPTURE(allLabels.size(), withBinding, withTracks, withFrames);
    // Every timeline that the game can play must carry control tracks, and
    // those tracks must carry keyframes; an empty track list is a silent
    // "animation never changes anything".
    CHECK(withBinding == allLabels.size());
    CHECK(withTracks == allLabels.size());
    CHECK(withFrames == allLabels.size());
    CHECK(withAuthoredKeys == allLabels.size());
}

TEST_CASE("E-mote timeline samples keys irrespective of the progress step",
          "[motionplayer][timeline]") {
    auto snapshot = std::make_shared<motion::detail::MotionSnapshot>();
    // Select the E-mote control path without seeding the test output as a
    // script-owned base variable.
    snapshot->variableLabels = { "model" };
    snapshot->mainTimelineLabels = { "pose" };
    snapshot->diffTimelineLabels = { "breathing" };

    auto &pose = snapshot->timelineControlByLabel["pose"];
    pose.lastTime = 10.0;
    pose.tracks = {
        { "driven",
          false,
          { { 0, false, 10, 1, true, 0 }, { 11, true, 0, 1, false, 0 } } },
    };

    auto &breathing = snapshot->timelineControlByLabel["breathing"];
    breathing.loopBegin = 2.0;
    breathing.loopEnd = 6.0;
    breathing.tracks = {
        { "driven",
          true,
          { { 2, false, 3, 1, true, 0 },
            { 5, true, 0, 1, false, 0 },
            { 6, true, 0, 1, false, 0 } } },
    };

    motion::Player player;
    player.loadFromSnapshot(snapshot);
    player.playTimeline("breathing", 0);
    player.playTimeline("pose", 0);
    player.setTimelineBlendRatio("pose", 0.5);
    const double msPerFrame = 1000.0 / 60.0;

    CHECK(player.getTimelinePlaying(ttstr()));
    SECTION("one step") { player.advanceByMilliseconds(4 * msPerFrame); }
    SECTION("four steps") {
        for(int i = 0; i < 4; ++i) {
            player.advanceByMilliseconds(msPerFrame);
        }
    }

    // Main pose reaches 4 at local tick 4, blended at half strength.
    // The instant difference key contributes 3 regardless of start order.
    CHECK(player.getVariable("driven") == Catch::Approx(5.0));
    player.advanceByMilliseconds(msPerFrame);
    CHECK(player.getVariable("driven") ==
          Catch::Approx(2.5)); // interior empty key
    player.advanceByMilliseconds(msPerFrame);
    CHECK(player.getVariable("driven") ==
          Catch::Approx(6.0)); // wrapped to tick 2
    player.advanceByMilliseconds(4 * msPerFrame);
    CHECK_FALSE(player.getTimelinePlaying("pose"));
    CHECK(player.getVariable("driven") == Catch::Approx(5.0)); // committed base
    CHECK(player.getTimelinePlaying("breathing"));
}

TEST_CASE("E-mote fade retargets from the current ratio and survives restore",
          "[motionplayer][timeline]") {
    auto snapshot = std::make_shared<motion::detail::MotionSnapshot>();
    snapshot->variableLabels = { "model" };
    snapshot->diffTimelineLabels = { "breathing" };
    auto &binding = snapshot->timelineControlByLabel["breathing"];
    binding.loopBegin = 1.0;
    binding.loopEnd = 4.0;

    motion::Player player;
    player.loadFromSnapshot(snapshot);
    player.playTimeline("breathing", 0);
    player.fadeOutTimeline("breathing", 4.0, 1.0);
    const double msPerFrame = 1000.0 / 60.0;
    player.advanceByMilliseconds(msPerFrame);
    CHECK(player.getTimelineBlendRatio("breathing") == Catch::Approx(0.9375));
    player.setTimelineBlendRatio("breathing", 1.0, 2.0);
    CHECK(player.isAnimationActive());
    player.advanceByMilliseconds(msPerFrame);
    CHECK(player.getTimelineBlendRatio("breathing") == Catch::Approx(0.96875));

    auto saved = player.serialize();
    motion::Player restored;
    restored.loadFromSnapshot(snapshot);
    restored.unserialize(saved);
    restored.advanceByMilliseconds(msPerFrame);
    CHECK(restored.getTimelineBlendRatio("breathing") == Catch::Approx(1.0));
    CHECK_FALSE(restored.isAnimationActive());
    restored.fadeOutTimeline("breathing");
    restored.advanceByMilliseconds(0.0);
    CHECK_FALSE(restored.getTimelinePlaying(ttstr()));
}

TEST_CASE("E-mote terminal empty keys hide icons and retain shape geometry",
          "[motionplayer][timeline]") {
    const auto frame = [](int time, int type, const char *src) {
        auto key = std::make_shared<PSB::PSBDictionary>();
        key->emplace("time", std::make_shared<PSB::PSBNumber>(time));
        key->emplace("type", std::make_shared<PSB::PSBNumber>(type));
        if(src) {
            auto content = std::make_shared<PSB::PSBDictionary>();
            content->emplace("src", std::make_shared<PSB::PSBString>(src));
            key->emplace("content", content);
        }
        return key;
    };
    auto layer = std::make_shared<PSB::PSBDictionary>();
    auto frames = std::make_shared<PSB::PSBList>(3);
    frames->push_back(frame(2, 2, "src/sheet/first"));
    frames->push_back(frame(6, 2, "src/sheet/second"));
    frames->push_back(frame(8, 0, nullptr));
    layer->emplace("frameList", frames);

    motion::detail::MotionNode icon;
    icon.psbNode = layer;
    const auto select = [](motion::detail::MotionNode &node, double time) {
        return motion::internal::advanceNodeFrameSelection(node, time, true);
    };
    CHECK_FALSE(select(icon, 1).visible);
    const auto interpolated = select(icon, 4);
    CHECK(interpolated.visible);
    CHECK(interpolated.debugInterpolated);
    CHECK(interpolated.debugInterpT == Catch::Approx(0.5));
    CHECK(select(icon, 5).debugInterpT == Catch::Approx(0.75));
    CHECK(select(icon, 3).debugInterpT == Catch::Approx(0.25));
    CHECK_FALSE(select(icon, 8).visible);
    CHECK(select(icon, 6).src == "src/sheet/second");

    // 换层后即使两槽编号和时间区间相同，仍需重新取帧表和有效载荷。
    auto alternate = std::make_shared<PSB::PSBDictionary>();
    auto alternateFrames = std::make_shared<PSB::PSBList>(3);
    alternateFrames->push_back(frame(2, 2, "src/sheet/first"));
    alternateFrames->push_back(frame(6, 2, "src/sheet/alternate"));
    alternateFrames->push_back(frame(8, 0, nullptr));
    alternate->emplace("frameList", alternateFrames);
    icon.psbNode = alternate;
    CHECK(select(icon, 6).src == "src/sheet/alternate");
    icon.psbNode = layer;
    CHECK(select(icon, 6).src == "src/sheet/second");
    icon.psbNode = std::make_shared<PSB::PSBDictionary>();
    CHECK_FALSE(select(icon, 6).visible);
    icon.psbNode = layer;
    const auto restored = select(icon, 6);
    CHECK(restored.visible);
    CHECK(restored.src == "src/sheet/second");

    motion::detail::MotionNode shape;
    shape.psbNode = layer;
    shape.nodeType = motion::LayerTypeShape;
    const auto lastShape = select(shape, 8);
    CHECK(lastShape.visible);
    CHECK(lastShape.debugActiveIndex == 1);

    // Multiple trailing empty keys: reference selectEmoteNodeFrames keeps the
    // last eligible layout/blank/shape frame while `next` has no content, not
    // only when the empty key is the very last list element.
    auto layout = std::make_shared<PSB::PSBDictionary>();
    auto layoutFrames = std::make_shared<PSB::PSBList>(3);
    layoutFrames->push_back(frame(2, 2, "layout"));
    layoutFrames->push_back(frame(6, 0, nullptr));
    layoutFrames->push_back(frame(9, 0, nullptr));
    layout->emplace("frameList", layoutFrames);
    motion::detail::MotionNode layoutNode;
    layoutNode.psbNode = layout;
    layoutNode.nodeType = motion::LayerTypeLayout;
    const auto betweenEmpties = select(layoutNode, 7);
    CHECK(betweenEmpties.visible);
    CHECK(betweenEmpties.debugActiveIndex == 0);
    CHECK_FALSE(select(layoutNode, 1).visible);
    CHECK(select(layoutNode, 9).debugActiveIndex == 0);

    auto unordered = std::make_shared<PSB::PSBDictionary>();
    auto mixed = std::make_shared<PSB::PSBList>(4);
    mixed->push_back(frame(2, 2, "src/sheet/early"));
    mixed->push_back(frame(6, 2, "src/sheet/late"));
    mixed->push_back(frame(6, 2, "src/sheet/repeated"));
    mixed->push_back(frame(4, 2, "src/sheet/reversed"));
    unordered->emplace("frameList", mixed);
    motion::detail::MotionNode unsorted;
    unsorted.psbNode = unordered;
    CHECK(select(unsorted, 6).debugActiveIndex == 3);
    CHECK(select(unsorted, 5).debugActiveIndex == 0);
    CHECK(select(unsorted, 6).debugActiveIndex == 3);

    layoutNode.parentIndex = 0;
    using motion::internal::isEmptyRootLayout;
    CHECK_FALSE(isEmptyRootLayout(layoutNode, nullptr));
    auto empty = std::make_shared<PSB::PSBDictionary>();
    auto keys = std::make_shared<PSB::PSBList>(2);
    keys->push_back(frame(0, 0, nullptr));
    keys->push_back(frame(61, 0, nullptr));
    empty->emplace("frameList", keys);
    layoutNode.psbNode = empty;
    CHECK(isEmptyRootLayout(layoutNode, nullptr));
    layoutNode.parameterizeIndex = 0;
    CHECK_FALSE(isEmptyRootLayout(layoutNode, nullptr));
    layoutNode.parameterizeIndex = -1;
    layoutNode.parentIndex = 1;
    CHECK_FALSE(isEmptyRootLayout(layoutNode, nullptr));
    icon.psbNode = empty;
    icon.parentIndex = 0;
    CHECK_FALSE(isEmptyRootLayout(icon, nullptr));
}

TEST_CASE("E-mote variable transitions retarget and survive restore",
          "[motionplayer][timeline]") {
    auto snapshot = std::make_shared<motion::detail::MotionSnapshot>();
    snapshot->variableLabels = { "amount" };
    motion::Player player;
    player.loadFromSnapshot(snapshot);
    player.setVariable("amount", 2);
    player.setVariable("amount", 10, 4, 1);
    const double msPerFrame = 1000.0 / 60.0;
    player.advanceByMilliseconds(2 * msPerFrame);
    CHECK(player.getVariable("amount") == Catch::Approx(4.0));

    player.setVariable("amount", 10, 2);
    player.advanceByMilliseconds(msPerFrame);
    CHECK(player.getVariable("amount") == Catch::Approx(7.0));
    auto saved = player.serialize();
    motion::Player restored;
    restored.loadFromSnapshot(snapshot);
    restored.unserialize(saved);
    restored.advanceByMilliseconds(msPerFrame);
    CHECK(restored.getVariable("amount") == Catch::Approx(10.0));
    CHECK_FALSE(restored.isAnimationActive());

    restored.setVariable("amount", 12, 2);
    restored.skip();
    CHECK(restored.getVariable("amount") == Catch::Approx(12.0));
}

TEST_CASE("E-mote speed controls milliseconds per frame",
          "[motionplayer][timeline]") {
    auto snapshot = std::make_shared<motion::detail::MotionSnapshot>();
    snapshot->variableLabels = { "model" };
    const auto module = motion::detail::makeDictionary({});
    motion::detail::registerModuleSnapshot(module, snapshot);
    motion::EmotePlayer player(motion::ResourceManager{});
    player.setModule(module);
    motion::detail::unregisterModuleSnapshot(module);

    CHECK(player.getSpeed() == Catch::Approx(1000.0 / 60.0));
    player.setSpeed(20.0);
    player.progress(40.0);
    CHECK(player.getFrameLoopTime() == Catch::Approx(2.0));

    const auto saved = player.serialize();
    player.setSpeed(0.0);
    player.progress(40.0);
    CHECK(player.getFrameLoopTime() == Catch::Approx(2.0));
    player.unserialize(saved);
    CHECK(player.getSpeed() == Catch::Approx(20.0));
}
