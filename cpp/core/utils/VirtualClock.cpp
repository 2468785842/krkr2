#include "VirtualClock.h"

namespace krkr::virtualclock {
    namespace {
        bool enabled = false;
        std::uint32_t current = 0;
    } // namespace

    void Enable(std::uint32_t startMs) {
        enabled = true;
        current = startMs;
    }

    bool Enabled() { return enabled; }

    void Advance(std::uint32_t ms) {
        if(enabled)
            current += ms;
    }

    std::uint32_t Now() { return current; }
} // namespace krkr::virtualclock
