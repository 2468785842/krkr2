// EmoteTween.h — per-property transition used by script setCoord/setScale/
// setRotate.
//
// Same shape as the reference EmoteTween
// (out/upstream/krkrsdl3/plugins/emoteplayer/emotephysics.h:23-44): control
// times are 60 Hz frames, positive easing accelerates and negative decelerates,
// and a zero duration means the target applies immediately.
#pragma once

#include <algorithm>
#include <cmath>

namespace motion::detail {

    inline double emoteEase(double t, double easing) {
        t = std::clamp(t, 0.0, 1.0);
        const double exponent = easing >= 0 ? 1 + easing : 1 / (1 - easing);
        return std::pow(t, exponent);
    }

    struct EmoteTween {
        double from = 0.0;
        double to = 0.0;
        double start = 0.0;
        double duration = 0.0;
        double easing = 0.0;
        // Distinguishes "never set" from "set to 0": the player transform is
        // not written until a script call actually asks for it.
        bool armed = false;

        double value(double tick) const {
            return duration > 0.0 ? from +
                    (to - from) * emoteEase((tick - start) / duration, easing)
                                  : to;
        }

        void set(double current, double target, double tick, double time = 0.0,
                 double ease = 0.0) {
            from = current;
            to = target;
            start = tick;
            duration = std::isfinite(time) ? std::max(0.0, time) : 0.0;
            easing = std::isfinite(ease) ? ease : 0.0;
            armed = true;
        }

        bool done(double tick) const { return tick >= start + duration; }

        void reset() { *this = EmoteTween{}; }
    };

} // namespace motion::detail
