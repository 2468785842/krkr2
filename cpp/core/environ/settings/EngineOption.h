#pragma once

#include <string>

namespace krkr::settings {
    // 逐条透传给引擎命令行，保持顺序、重复项和空值。
    struct EngineOption {
        std::string name;
        std::string value;
    };
} // namespace krkr::settings
