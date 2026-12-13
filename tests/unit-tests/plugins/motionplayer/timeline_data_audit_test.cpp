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

TEST_CASE("timeline control data is populated from the sample",
          "[motionplayer][timeline][data]") {
    const auto snapshot = motion::detail::loadMotionSnapshot(kSamplePsb, 742877301);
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
        for(const auto &track : binding.tracks) {
            frames += track.frames.size();
        }
        if(frames > 0) {
            ++withFrames;
        }
    }

    CAPTURE(allLabels.size(), withBinding, withTracks, withFrames);
    // Every timeline that the game can play must carry control tracks, and
    // those tracks must carry keyframes; an empty track list is a silent
    // "animation never changes anything".
    CHECK(withBinding == allLabels.size());
    CHECK(withTracks == allLabels.size());
    CHECK(withFrames == allLabels.size());
}
