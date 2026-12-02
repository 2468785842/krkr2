//
// Eye blink state machine tests.
//
// The reference implementation drives blinking in
// emoteengine::updateEyeControl (out/upstream/krkrsdl3/plugins/emoteplayer/
// emoterunner.cpp:1079-1109). These cases pin the observable behaviour our
// players need: no blink before the wait interval elapses, a symmetric close
// and reopen across blinkFrameCount, and a reset so the next blink can start.
//
#include <catch2/catch_test_macros.hpp>

#include "BlinkControl.h"
#include "RuntimeSupport.h"

using motion::detail::advanceEyeBlink;
using motion::detail::BlinkConfig;
using motion::detail::BlinkState;
using motion::detail::eyeCanBlink;
using motion::detail::eyeBlinkValue;

namespace {
    BlinkConfig makeConfig() {
        BlinkConfig config;
        config.frameCount = 10;
        config.intervalMin = 100;
        config.intervalMax = 100; // fixed wait so the test is deterministic
        config.closedFrame = 1.0;
        return config;
    }
}

TEST_CASE("eye blink waits for the interval before closing", "[motionplayer][blink]") {
    auto config = makeConfig();
    BlinkState state;
    double value = 0.0;

    CHECK_FALSE(advanceEyeBlink(config, state, 0.0, 0.0, value));
    CHECK_FALSE(advanceEyeBlink(config, state, 50.0, 0.0, value));
    CHECK(value == 0.0);
    CHECK(state.blinking == false);
    CHECK(state.waitInterval == 100.0);
}

TEST_CASE("eye blink closes then reopens across frameCount", "[motionplayer][blink]") {
    auto config = makeConfig();
    BlinkState state;
    double value = 0.0;

    // Start the blink at tick 100; the first frame of the blink only arms it.
    advanceEyeBlink(config, state, 0.0, 0.0, value);
    advanceEyeBlink(config, state, 100.0, 0.0, value);
    REQUIRE(state.blinking);

    // ratio = 1 - |2*elapsed/frameCount - 1|: half way through the blink the
    // value sits exactly on the closed frame.
    double midway = 0.0;
    CHECK(advanceEyeBlink(config, state, 105.0, 0.0, midway));
    CHECK(midway == 1.0);

    double early = 0.0;
    BlinkState state2;
    advanceEyeBlink(config, state2, 0.0, 0.0, early);
    advanceEyeBlink(config, state2, 100.0, 0.0, early);
    CHECK(advanceEyeBlink(config, state2, 102.5, 0.0, early));
    CHECK(early > 0.0);
    CHECK(early < 1.0);
}

TEST_CASE("eye blink resets after frameCount so it can repeat", "[motionplayer][blink]") {
    auto config = makeConfig();
    BlinkState state;
    double value = 0.0;

    advanceEyeBlink(config, state, 0.0, 0.0, value);
    advanceEyeBlink(config, state, 100.0, 0.0, value);
    REQUIRE(state.blinking);

    CHECK_FALSE(advanceEyeBlink(config, state, 111.0, 0.0, value));
    CHECK(state.blinking == false);
    CHECK(state.waitInterval == -1.0);

    // The next frame re-draws the wait interval, so blinking stays possible.
    CHECK_FALSE(advanceEyeBlink(config, state, 112.0, 1.0, value));
    CHECK(state.waitInterval == 100.0);
}

TEST_CASE("eye whose value is already past the closed frame never blinks",
          "[motionplayer][blink]") {
    auto config = makeConfig();
    BlinkState state;
    double value = 2.0; // further than closedFrame

    CHECK_FALSE(eyeCanBlink(value, config.closedFrame));
    CHECK(eyeBlinkValue(value, config.closedFrame, 0.5) == value);
    advanceEyeBlink(config, state, 0.0, 0.0, value);
    CHECK_FALSE(advanceEyeBlink(config, state, 500.0, 0.0, value));
    CHECK(state.blinking == false);
}

TEST_CASE("only enabled blinking eyes reach the state machine",
          "[motionplayer][blink]") {
    using Dictionary = PSB::PSBDictionary;
    using List = PSB::PSBList;

    auto eye = [](bool enabled, bool blink, const char *label) {
        auto dic = std::make_shared<Dictionary>();
        dic->emplace("enabled", std::make_shared<PSB::PSBBool>(enabled));
        dic->emplace("blinkEnabled", std::make_shared<PSB::PSBBool>(blink));
        dic->emplace("label", std::make_shared<PSB::PSBString>(label));
        dic->emplace("beginFrame", std::make_shared<PSB::PSBNumber>(0));
        dic->emplace("endFrame", std::make_shared<PSB::PSBNumber>(1000));
        dic->emplace("blinkFrameCount", std::make_shared<PSB::PSBNumber>(12));
        dic->emplace("blinkIntervalMin", std::make_shared<PSB::PSBNumber>(900));
        dic->emplace("blinkIntervalMax", std::make_shared<PSB::PSBNumber>(1200));
        return dic;
    };

    auto list = std::make_shared<List>(3);
    list->push_back(eye(true, true, "eye_l"));
    list->push_back(eye(true, false, "eye_no_blink"));
    list->push_back(eye(false, true, "eye_disabled"));

    auto metadata = std::make_shared<Dictionary>();
    metadata->emplace("eyeControl", list);

    motion::detail::MotionSnapshot snapshot;
    motion::detail::collectEyeBlinkMetadata(metadata, snapshot);

    REQUIRE(snapshot.eyeBlinkControls.size() == 1);
    const auto &binding = snapshot.eyeBlinkControls.front();
    CHECK(binding.label == "eye_l");
    CHECK(binding.openFrame == 0.0);
    CHECK(binding.blink.closedFrame == 1000.0);
    CHECK(binding.blink.frameCount == 12);
    CHECK(binding.blink.intervalMin == 900);
    CHECK(binding.blink.intervalMax == 1200);
}

TEST_CASE("metadata without an eye list clears previous blink controls",
          "[motionplayer][blink]") {
    motion::detail::MotionSnapshot snapshot;
    snapshot.eyeBlinkControls.push_back({ "stale", 0.0, {} });

    auto metadata = std::make_shared<PSB::PSBDictionary>();
    motion::detail::collectEyeBlinkMetadata(metadata, snapshot);
    CHECK(snapshot.eyeBlinkControls.empty());
}
