#include "sdl3/RenderPostProcess.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <vector>

using namespace krkr::sdl;

TEST_CASE("super resolution only runs when both axes upscale") {
    REQUIRE(SuperResolutionApplies(1280, 720, 2560, 1440));
    REQUIRE(SuperResolutionApplies(640, 480, 1280, 720));
    REQUIRE_FALSE(SuperResolutionApplies(1280, 720, 1280, 720));
    REQUIRE_FALSE(SuperResolutionApplies(1280, 720, 1280, 1440));
    REQUIRE_FALSE(SuperResolutionApplies(1920, 1080, 1280, 720));
    REQUIRE_FALSE(SuperResolutionApplies(0, 720, 1280, 1440));
}

TEST_CASE("frame interpolation phase is clamped to the frame interval") {
    REQUIRE(FrameInterpolationPhase(1.0, 1.0, 2.0) == 0.0f);
    REQUIRE(FrameInterpolationPhase(1.5, 1.0, 2.0) == 0.5f);
    REQUIRE(FrameInterpolationPhase(2.0, 1.0, 2.0) == 1.0f);
    REQUIRE(FrameInterpolationPhase(0.0, 1.0, 2.0) == 0.0f);
    REQUIRE(FrameInterpolationPhase(5.0, 1.0, 2.0) == 1.0f);
    REQUIRE(FrameInterpolationPhase(1.5, 2.0, 1.0) == 0.0f);
}

TEST_CASE("video scene cut uses the low resolution luma signature") {
    constexpr int w = 64, h = 64;
    std::vector<std::uint8_t> dark(static_cast<std::size_t>(w) * h, 20);
    std::vector<std::uint8_t> bright(static_cast<std::size_t>(w) * h, 220);
    std::vector<std::uint8_t> gradient(static_cast<std::size_t>(w) * h);
    for(int y = 0; y < h; ++y)
        for(int x = 0; x < w; ++x)
            gradient[static_cast<std::size_t>(y) * w + x] =
                static_cast<std::uint8_t>((x + y) & 1 ? 35 : 5);
    VideoLumaSignature a{}, b{}, c{};
    BuildVideoLumaSignature(dark.data(), w, h, w, a);
    BuildVideoLumaSignature(dark.data(), w, h, w, b);
    BuildVideoLumaSignature(bright.data(), w, h, w, c);
    REQUIRE_FALSE(IsVideoSceneCut(a, b));
    REQUIRE(IsVideoSceneCut(a, c));
    VideoLumaSignature g{};
    BuildVideoLumaSignature(gradient.data(), w, h, w, g);
    REQUIRE_FALSE(IsVideoSceneCut(a, g));
}
