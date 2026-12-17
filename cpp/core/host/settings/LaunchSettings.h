#pragma once

#include "EngineOption.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace krkr::settings {
    enum class DesktopHost { SDL3 };
    inline constexpr DesktopHost DefaultDesktopHost = DesktopHost::SDL3;

    enum class ScriptBackend { Tjs2, Ciallang };

    struct LaunchSettings {
        std::optional<std::filesystem::path> game;
        DesktopHost host = DefaultDesktopHost;
        std::optional<ScriptBackend> scriptBackend;
        std::optional<std::string> logLevel;
        std::optional<std::filesystem::path> logArchive;
        std::vector<EngineOption> engineOptions;
        bool help = false;
        bool listSettings = false;
    };
} // namespace krkr::settings
