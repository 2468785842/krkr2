// t17：CpuTexture2D 是 header-only 类，必须能在多个 TU 里同时包含（t10 时
// GetPresentationFrame 少了 inline，多 TU 包含会出现 vtable/typeinfo
// 重复符号）。 本文件与 support/cpu_texture.cpp 构成两个
// TU；能链接即为回归证据。
#include <catch2/catch_test_macros.hpp>

#include <variant>

#include "sdl3/CpuTexture2D.h"

TEST_CASE("CpuTexture2D can be included from multiple translation units") {
    krkr::sdl::gpu::CpuTexture2D texture(4, 3, TVPTextureFormat::RGBA);
    REQUIRE(texture.GetWidth() == 4u);
    REQUIRE(texture.GetHeight() == 3u);
    const auto frame = texture.GetPresentationFrame();
    REQUIRE(std::holds_alternative<krkr::render::RGBAFrame>(frame));
    REQUIRE(std::get<krkr::render::RGBAFrame>(frame).width == 4u);
}
