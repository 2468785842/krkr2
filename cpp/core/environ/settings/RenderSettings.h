#pragma once

namespace krkr::settings {
    enum class Renderer { Software, Hardware };

    enum class SoftwareTexture { None, HalfLine, Lz4, Lz4Tlg5 };

    struct RenderSettings {
        Renderer renderer = Renderer::Software;
        SoftwareTexture softwareTexture = SoftwareTexture::None;
    };
} // namespace krkr::settings
