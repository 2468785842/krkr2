#pragma once

#include <optional>

namespace krkr::settings {
    // 窗口/无头选择与控制通道相互独立；frames 为负表示跑到游戏退出。
    struct RunSettings {
        bool headless = false;
        bool control = false;
        long long frames = -1;
        std::optional<unsigned long long> seed;
        bool virtualClock = false;
    };
} // namespace krkr::settings
