#pragma once

#include <cstdint>
#include <string>

#include <nlohmann/json.hpp>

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

    // Embedded mode: a host app (iOS) drives the same session call by call
    // instead of through stdin, always from the one thread that started it.
    // The settings and local services must be installed first. Returns false
    // (with `error`) when the game could not start or opened no window.
    bool StartEmbedded(const std::string &game, std::uint32_t seed,
                       std::string &error);
    // One control command (`step`, `click`, `text`, `state`...), as over the
    // JSON-RPC channel. Throws std::runtime_error for client errors.
    nlohmann::json DispatchEmbedded(const std::string &method,
                                    const nlohmann::json &params);
    // The last frame the game presented (RGBA, top row first), or null.
    // Valid until the next command.
    const void *EmbeddedFrame(unsigned &width, unsigned &height,
                              std::uint64_t &serial);
    // Advance `count` frames of game time (no reply to build, unlike `step`).
    void StepEmbedded(int count);
    // True while the game runs (it has not closed its last window).
    bool EmbeddedLive();
    // Why the game ended, when an error ended it ("" when it quit or runs).
    std::string EmbeddedError();
    void StopEmbedded();
} // namespace krkr::headless
