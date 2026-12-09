#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace krkr::launch {
    struct EngineOption {
        std::string name;
        std::string value;
    };

    enum class DesktopHost { SDL3 };
    inline constexpr DesktopHost DefaultDesktopHost = DesktopHost::SDL3;

    // Runner configuration after parsing. Windowed/headless selection and the
    // control channel are independent: either host can serve the channel, and
    // the headless host runs without one.
    struct RunOptions {
        bool headless = false;
        bool control = false;
        // Stop after this many frames; negative runs until the game exits.
        long long frames = -1;
        // Deterministic run: fixed random sources and a frame-stepped clock.
        // Unset keeps the host's normal timing and random sources.
        std::optional<unsigned long long> seed;
    };

    struct LaunchOptions {
        std::optional<std::filesystem::path> game;
        std::vector<EngineOption> engineOptions;
        std::map<std::string, std::string> settings;
        DesktopHost host = DefaultDesktopHost;
        // Run without a window, display server or audio device.
        bool headless = false;
        // Serve the JSON-RPC control channel on stdin/stdout.
        bool control = false;
        // Frame budget; negative runs until the game exits.
        long long frames = -1;
        // Seed for a deterministic run.
        std::optional<unsigned long long> seed;
        bool help = false;
        bool listSettings = false;
    };

    // Arguments exclude argv[0], and use UTF-8 on all desktop platforms.
    LaunchOptions Parse(const std::vector<std::string> &arguments,
                        DesktopHost defaultHost = DefaultDesktopHost);
    // Prefer loose startup.tjs, then data.xp3. Archive contents are validated
    // later by the runtime's existing readers, before creating a GL window.
    std::filesystem::path ResolveTarget(const std::filesystem::path &input);
    const char *Usage();
} // namespace krkr::launch
