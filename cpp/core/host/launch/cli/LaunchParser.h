#pragma once

#include "settings/Settings.h"

#include <string>
#include <vector>

namespace krkr::launch {
    // Arguments exclude argv[0], and use UTF-8 on all desktop platforms.
    settings::Settings Parse(const std::vector<std::string> &arguments);

    std::string HelpText();
    std::string ListSettings();
    const char *Usage();
} // namespace krkr::launch
