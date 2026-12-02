//
// Eye blink state machine for motionplayer/emoteplayer.
//
// Ported from the reference implementation's emoteengine::updateEyeControl
// (out/upstream/krkrsdl3/plugins/emoteplayer/emoterunner.cpp:1010-1109), which
// drivesthe blink of every eye controller flagged blinkEnabled in the PSB
// metadata. Metadata parsing lives in RuntimeSupport.cpp.
//
#pragma once

namespace motion::detail {

    struct BlinkConfig {
        int frameCount = 0;
        int intervalMin = 0;
        int intervalMax = 0;
        double closedFrame = 0.0; // fully closed value ("endFrame")
    };

    struct BlinkState {
        bool started = false;
        bool blinking = false;
        double lastTick = 0.0;
        double waitInterval = -1.0;
    };

    // Advances one eye for one frame.
    // `value` is the eye's current control value and is rewritten when a blink
    // is in progress. `randomUnit` is the 0..1 draw used to pick the wait
    // interval, matching the reference's uniform_int_distribution over
    // [intervalMin, intervalMax]. Returns true when `value` changed.
    bool advanceEyeBlink(const BlinkConfig &config, BlinkState &state,
                         double tick, double randomUnit, double &value);

    // Exposed for tests: the reference refuses to blink an eye whose current
    // value is already past the closed frame.
    bool eyeCanBlink(double current, double closedValue);

    double eyeBlinkValue(double current, double closedValue, double ratio);

} // namespace motion::detail
