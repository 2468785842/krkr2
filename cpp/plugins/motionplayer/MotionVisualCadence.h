#pragma once

#include <cmath>
#include <cstdint>

namespace motion::detail {
    // Held frames skip the render-derived prepass/final pass and defer
    // physics time to the next sampled frame. Logical timeline, controller,
    // blink, event and parameter work still runs every frame.
    enum class VisualUpdate { Exact, Sample, Hold };

    inline unsigned visualRate(const char *value) {
        if(!value || !*value)
            return 0;
        unsigned hz = 0;
        for(; *value; ++value) {
            if(*value < '0' || *value > '9')
                return 0;
            hz = hz * 10 + static_cast<unsigned>(*value - '0');
            if(hz > 30)
                return 0;
        }
        return hz >= 8 ? hz : 0;
    }

    class VisualCadence {
        unsigned lastRate = 0;
        double phase = 0;
        bool forced = false;
        bool refresh = false;

    public:
        void invalidate() { refresh = true; }

        // Children follow the root clock. Clear their sample on interactive
        // frames so releasing a blink or mouth pose also rebuilds the grid.
        VisualUpdate inherit(VisualUpdate parent, bool interactive) {
            const bool exact = interactive || refresh;
            refresh = false;
            return exact ? VisualUpdate::Exact : parent;
        }

        VisualUpdate advance(unsigned hz, std::uint64_t id, double deltaMs,
                             bool interactive, bool active) {
            if(!hz) {
                invalidate();
                return VisualUpdate::Exact;
            }
            // The idle tier runs at half rate, with an 8 Hz floor.
            const unsigned rate = active ? hz : (hz < 16 ? 8 : hz / 2);
            const bool force =
                interactive || !std::isfinite(deltaMs) || deltaMs <= 0;
            // Also sample the first frame after a blink, speech or tween.
            const bool restart = refresh || force || forced || lastRate != rate;
            refresh = false;
            forced = force;
            lastRate = rate;
            if(restart) {
                // Mix creation order instead of using id % N: equally sized
                // character trees often give their roots equally spaced IDs.
                const auto slot = static_cast<std::uint32_t>(id * 2654435769u);
                phase = static_cast<double>(slot) / 4294967296.0;
                return VisualUpdate::Sample;
            }
            // One decision per script tick. Carry the fractional part across
            // uneven frames, never run a burst of catch-up evaluations.
            phase += deltaMs * rate / 1000.0;
            if(phase < 1.0)
                return VisualUpdate::Hold;
            phase -= std::floor(phase);
            return VisualUpdate::Sample;
        }
    };
} // namespace motion::detail
