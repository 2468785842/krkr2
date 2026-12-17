#pragma once

namespace krkr::settings {
    // 软件纹理压缩方式（解码/图像处理用；不是渲染后端选择）。
    enum class SoftwareTexture { None, HalfLine, Lz4, Lz4Tlg5 };

    // 渲染后端只有 GPU（SDL_GPU）。这里不再有 Renderer 选择项：CPU 只做解码
    // 等辅助工作，`software` 管理器不再注册为可渲染后端（t5）。
    struct RenderSettings {
        SoftwareTexture softwareTexture = SoftwareTexture::None;
        bool showFps = false;
    };
} // namespace krkr::settings
