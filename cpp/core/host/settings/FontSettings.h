#pragma once

#include <string>

namespace krkr::settings {
    struct FontSettings {
        std::string defaultFont;
        bool forceDefaultFont = false;
    };
} // namespace krkr::settings
