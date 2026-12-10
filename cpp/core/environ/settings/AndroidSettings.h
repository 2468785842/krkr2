#pragma once

namespace krkr::settings {
    // 仅 Android SDL3 宿主消费；桌面端不注册这些参数。
    struct AndroidSettings {
        bool showFps = false;
        int fpsLimit = 60;
        bool keepScreenAlive = true;
        bool virtualMouse = false;
        float cursorScale = 0.5f;
    };
} // namespace krkr::settings
