#pragma once

#include <cstdint>

namespace krkr::virtualclock {
    // Replaces the wall clock the engine observes. Platform tick sources call
    // Now() before falling back to the OS clock, so every timer, transition
    // and script tick moves with the virtual time.
    //
    // Enable before engine startup; the virtual time starts at startMs and only
    // moves when the host advances it.
    void Enable(std::uint32_t startMs);

    [[nodiscard]] bool Enabled();

    void Advance(std::uint32_t ms);

    [[nodiscard]] std::uint32_t Now();
} // namespace krkr::virtualclock
