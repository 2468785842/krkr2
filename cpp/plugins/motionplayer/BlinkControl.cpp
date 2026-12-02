//
// Eye blink state machine — see BlinkControl.h for provenance.
//
#include "BlinkControl.h"

#include <cmath>

namespace motion::detail {

    bool eyeCanBlink(double current, double closedValue) {
        return current <= closedValue;
    }

    double eyeBlinkValue(double current, double closedValue, double ratio) {
        if(!eyeCanBlink(current, closedValue)) {
            return current;
        }
        return current + (closedValue - current) * ratio;
    }

    bool advanceEyeBlink(const BlinkConfig &config, BlinkState &state,
                         double tick, double randomUnit, double &value) {
        if(!state.started) {
            state.started = true;
            state.lastTick = tick;
        }
        if(state.waitInterval < 0.0) {
            const double span =
                static_cast<double>(config.intervalMax - config.intervalMin);
            const double unit =
                randomUnit < 0.0 ? 0.0 : (randomUnit > 1.0 ? 1.0 : randomUnit);
            state.waitInterval =
                static_cast<double>(config.intervalMin) + span * unit;
        }

        if(!state.blinking) {
            if(tick - state.lastTick < state.waitInterval) {
                return false;
            }
            if(!eyeCanBlink(value, config.closedFrame)) {
                return false;
            }
            state.blinking = true;
            state.lastTick = tick;
        }

        const double elapsed = tick - state.lastTick;
        if(config.frameCount <= 0 || elapsed >= config.frameCount) {
            state.blinking = false;
            state.waitInterval = -1.0;
            state.lastTick = tick;
            return false;
        }

        const double ratio =
            1.0 - std::abs(2.0 * elapsed / config.frameCount - 1.0);
        const double blinked = eyeBlinkValue(value, config.closedFrame, ratio);
        if(blinked == value) {
            return false;
        }
        value = blinked;
        return true;
    }

} // namespace motion::detail
