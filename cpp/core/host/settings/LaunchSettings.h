#pragma once

#include "EngineOption.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace krkr::settings {
    enum class ScriptBackend { Tjs2, Ciallang };

    struct LaunchSettings {
        std::optional<std::filesystem::path> game;
        std::optional<ScriptBackend> scriptBackend;
        std::optional<std::string> logLevel;
        std::optional<std::filesystem::path> logArchive;
        std::vector<EngineOption> engineOptions;
        bool probe = false;
        bool probeImages = false;
        unsigned probeImage = 0;
        bool launcherEvents = false;
        bool help = false;
        bool listSettings = false;
        bool buildInfo = false;
        bool version = false;
    };
} // namespace krkr::settings
