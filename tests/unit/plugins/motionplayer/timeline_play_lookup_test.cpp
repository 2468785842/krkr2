//
// The user-visible symptom is a completely static E-mote character: the game
// starts the idle/blink/lipsync/sway timelines from TJS, and if any of those
// calls silently no-ops the portrait renders one frozen pose.
//
// Player::playTimeline() looks the label up in _runtime->timelines and returns
// early when the key is missing, so a label/key mismatch turns every play call
// into a no-op with no error. This case pins that lookup on the real sample.
//
#include <memory>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "Player.h"
#include "RuntimeSupport.h"
#include "test_config.h"

namespace {
    constexpr const char *kSamplePsb =
        KRKR2_TEST_DATA_DIR "/emote/e-mote3.0バニラパジャマa.psb";
}

TEST_CASE("every declared timeline label can actually be played",
          "[motionplayer][timeline]") {
    const auto snapshot = motion::detail::loadMotionSnapshot(kSamplePsb, 742877301);
    REQUIRE(snapshot);
    REQUIRE((!snapshot->mainTimelineLabels.empty() || !snapshot->diffTimelineLabels.empty()));

    motion::Player player;
    player.loadFromSnapshot(snapshot);
    player.setSpeed(true);
    REQUIRE(player.playMotion(ttstr(snapshot->mainTimelineLabels.empty()
                                        ? std::string()
                                        : snapshot->mainTimelineLabels.front()),
                              motion::PlayFlagForce));

    std::size_t checked = 0;
    const auto playAll = [&](const std::vector<std::string> &labels) {
        for(const auto &label : labels) {
            INFO("label = " << label << " (len " << label.size() << ")");
            player.playTimeline(ttstr(label), 1);
            ++checked;
            // playTimeline() silently returns when the key is unknown, so this
            // is the assertion that catches a label/key mismatch.
            CHECK(player.getTimelinePlaying(ttstr(label)));
        }
    };
    playAll(snapshot->mainTimelineLabels);
    playAll(snapshot->diffTimelineLabels);
    CHECK(checked >= 2);

    // Multiple timelines must be able to run at once (the game stacks the
    // idle loop with a difference/idle overlay); a single-slot implementation
    // would drop the earlier label here.
    CHECK(player.getPlayingTimelineLabelAt(0) != ttstr(""));
    CHECK(player.getPlayingTimelineLabelAt(1) != ttstr(""));
}
