#pragma once

#include "settings/Settings.h"

#include <string>
#include <vector>

namespace krkr::launch {
    using settings::DefaultDesktopHost;
    using settings::DesktopHost;

    // Arguments exclude argv[0], and use UTF-8 on all desktop platforms.
    settings::Settings
    Parse(const std::vector<std::string> &arguments,
          settings::DesktopHost defaultHost = settings::DefaultDesktopHost);

    std::string HelpText();
    std::string ListSettings();
    const char *Usage();
} // namespace krkr::launch
