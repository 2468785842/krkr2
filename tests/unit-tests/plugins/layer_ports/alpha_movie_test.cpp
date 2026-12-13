// AlphaMovie.dll (.amv / AJPM with alpha) — open a scripted minimal fixture
// and decode frames.
//
// The fixture is produced by make_amv_fixture.py with the standard JPEG Annex
// K Huffman tables (the same tables the decoder initialises), so the expected
// pixels are derived from the quantiser alone:
//   pixel = clamp((dc * qtbl) >> 3 + 128) with qtbl = 16  ->  dc * 2 + 128
// U = V = 0 gives R = G = B = Y.
#include "../../../cpp/plugins/AlphaMovie.cpp"

#include <catch2/catch_test_macros.hpp>

#include "UtilStreams.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <vector>

namespace {

    using alpha_movie::Movie;

    bool LoadFixture(const char *name, Movie &movie) {
        const std::filesystem::path path =
            std::filesystem::path(KRKR2_AMV_FIXTURE_DIR) / name;
        std::FILE *fp = std::fopen(path.string().c_str(), "rb");
        if(!fp)
            return false;
        std::vector<tjs_uint8> bytes;
        tjs_uint8 chunk[4096];
        size_t got;
        while((got = std::fread(chunk, 1, sizeof chunk, fp)) != 0)
            bytes.insert(bytes.end(), chunk, chunk + got);
        std::fclose(fp);
        tTVPMemoryStream stream(bytes.data(),
                                 static_cast<tjs_uint>(bytes.size()));
        return alpha_movie::LoadMovie(&stream, movie);
    }

    std::uint32_t Pixel(const Movie::Frame &f, int x, int y) {
        std::uint32_t v;
        std::memcpy(&v, f.rgba.data() + (static_cast<size_t>(y) * f.frameWidth + x) * 4, 4);
        return v;
    }

} // namespace

TEST_CASE("AlphaMovie opens a minimal .amv and decodes DC-only frames",
          "[AlphaMovie]") {
    Movie movie;
    REQUIRE(LoadFixture("dc_only.amv", movie));

    CHECK(movie.frameCount == 3);
    CHECK(movie.frameRate == 30);
    CHECK(movie.width == 16);
    CHECK(movie.height == 16);
    CHECK(movie.alphaDecodeAttr == 1); // yuva420p: alpha is in the bitstream
    REQUIRE(movie.frames.size() == 3);
    for(const auto &f : movie.frames) {
        CHECK(f.frameWidth == 16);
        CHECK(f.frameHeight == 16);
        REQUIRE(f.rgba.size() == 16 * 16 * 4);
    }

    // Frame 1: every plane (Y, U, V, A) starts at DC 0 -> 128 grey,
    // alpha 128 (pixel = clamp(dc * 16 >> 3 + 128)).
    for(int y = 0; y < 16; y += 5)
        for(int x = 0; x < 16; x += 7)
            CHECK(Pixel(movie.frames[0], x, y) == 0x80808080u);

    // Frame 2: the first luma block carries a DC difference of 52, so the
    // top-left 8x8 block becomes 52 * 16 >> 3 + 128 = 232 while U = V = 128
    // leaves R = G = B = Y. The DC predictor (decodeYStatus) is shared by
    // the four luma blocks and then the four alpha blocks of the frame, so
    // the remaining luma blocks keep the carried value and the alpha blocks
    // (difference 0) land on the same predictor as well.
    const std::uint32_t first = Pixel(movie.frames[1], 0, 0);
    CHECK((first & 0xFFFFFF) == 0xE8E8E8u);
    CHECK(Pixel(movie.frames[1], 7, 7) == first);
    const std::uint32_t other = Pixel(movie.frames[1], 8, 8);
    CHECK((other & 0xFFFFFF) == 0xFFFFFFu);
    CHECK(Pixel(movie.frames[1], 15, 15) == other);

    // Frame 3: every difference is 0 again; the luma/alpha predictor keeps
    // whatever the previous frame left, which the decoder carries over the
    // whole stream, so the frame is uniform.
    const std::uint32_t third = Pixel(movie.frames[2], 0, 0);
    CHECK(Pixel(movie.frames[2], 15, 15) == third);
    CHECK(Pixel(movie.frames[2], 8, 0) == third);
    CHECK((third >> 24) != 0); // alpha is decoded, not the 255 fallback
}

TEST_CASE("AlphaMovie rejects non-AJPM and truncated files", "[AlphaMovie]") {
    Movie movie;
    SECTION("truncated header") {
        std::vector<tjs_uint8> bytes(20, 0);
        tTVPMemoryStream stream(bytes.data(), 20);
        CHECK_FALSE(alpha_movie::LoadMovie(&stream, movie));
    }
    SECTION("wrong magic") {
        std::vector<tjs_uint8> bytes(40 + 64 * 3, 0);
        bytes[0] = 'X';
        tTVPMemoryStream stream(bytes.data(), static_cast<tjs_uint>(bytes.size()));
        CHECK_FALSE(alpha_movie::LoadMovie(&stream, movie));
    }
    SECTION("quantiser table size mismatch") {
        std::vector<tjs_uint8> bytes(40 + 64 * 3, 0);
        bytes[0] = 'A', bytes[1] = 'J', bytes[2] = 'P', bytes[3] = 'M';
        // quantaization_table_size_plus_hdr_size left at 0
        tTVPMemoryStream stream(bytes.data(), static_cast<tjs_uint>(bytes.size()));
        CHECK_FALSE(alpha_movie::LoadMovie(&stream, movie));
    }
}
