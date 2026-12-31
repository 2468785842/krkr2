#pragma once

namespace krkr::settings {
    enum class SuperResolutionMode {
        Off,
        Fsr1,
        Lanczos,
    };

    enum class FrameInterpolationMode {
        Off,
        Blend,
        Flow,
    };

    // 渲染后端只有 GPU（SDL_GPU）。这里不再有 Renderer 选择项：CPU 只做解码
    // 等辅助工作，`software` 管理器不再注册为可渲染后端（t5）。
    struct RenderSettings {
        bool showFps = false;
        // 仅在窗口内容区同时放大宽高时启用；等尺寸/缩小沿用原路径。
        SuperResolutionMode superResolution = SuperResolutionMode::Off;
        // 0 表示关闭 RCAS 锐化（只保留 EASU），1 表示 FSR1 支持的最大锐度。
        float srSharpness = 0.5f;
        // 首期只作用于 overlay 视频（VideoOverlay 默认模式）。
        FrameInterpolationMode frameInterpolation = FrameInterpolationMode::Off;
        // 首期只支持 60 Hz 输出。
        int fiTarget = 60;
    };
} // namespace krkr::settings
