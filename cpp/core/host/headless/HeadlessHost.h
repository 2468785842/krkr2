#pragma once

#include <cstdint>
#include <string>

class iWindowLayer;
class tTJSNI_Window;

namespace krkr::headless {
    struct Options {
        // Serve JSON-RPC 2.0 on stdin/stdout and only advance on command.
        bool control = false;
        // Stop after this many frames; negative runs until the game exits.
        long long frames = -1;
        // Seed for the deterministic clock and random sources.
        std::uint32_t seed = 0;
    };

    bool Active();

    // Runs the game with no window, no display server and no audio device.
    // The wall clock is replaced by a virtual one that advances one fixed step
    // per frame, so the same command sequence always walks the same timeline.
    int Run(const std::string &game, const Options &options);

    // Window factory used by TVPCreateAndAddWindow while a headless session is
    // running.
    iWindowLayer *CreateGameWindow(tTJSNI_Window *owner);
} // namespace krkr::headless
