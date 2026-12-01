#pragma once

#include <cstdint>

namespace krkr::determinism {
    // Fixes every seed the engine would otherwise derive from wall time,
    // thread identity, memory size or file access timing. Enable before engine
    // startup: noise pushed afterwards is ignored, and anything seeded earlier
    // keeps its value.
    //
    // Callers must also pin the TJS Math seed with TJS::TJSSetRandomSeed, and
    // disable wall-clock mode when they need repeatable runs.
    void Enable(std::uint32_t seed);

    [[nodiscard]] bool Enabled();

    [[nodiscard]] std::uint32_t Seed();
} // namespace krkr::determinism
