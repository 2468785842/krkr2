#pragma once

namespace krkr::settings {
    // 渲染后端只有 GPU（SDL_GPU）。这里不再有 Renderer 选择项：CPU 只做解码
    // 等辅助工作，`software` 管理器不再注册为可渲染后端（t5）。
    struct RenderSettings {
        bool showFps = false;
    };
} // namespace krkr::settings
