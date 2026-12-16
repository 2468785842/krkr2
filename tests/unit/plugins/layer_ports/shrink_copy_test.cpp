// shrinkCopy.dll (Layer.shrinkCopy / shrinkCopyFast) — result size and pixels.
//
// The pixel code is pure, so the plug-in source is compiled directly into the
// test (same approach as pvrtc_decoder_test.cpp); the TJS registration in it
// only links itself into ncbind's module list and never runs without
// LoadModule.
#include "../../../cpp/plugins/shrinkCopy.cpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

namespace {

    using shrink_copy::GeometryT;
    using shrink_copy::LayerImage;
    using shrink_copy::ShrinkCopy;

    struct Image {
        GeometryT w, h;
        std::vector<std::uint8_t> pixels; // BGRA, pitch = w * 4
        Image(GeometryT width, GeometryT height)
            : w(width), h(height), pixels(static_cast<size_t>(w) * h * 4, 0) {}
        std::uint32_t at(GeometryT x, GeometryT y) const {
            std::uint32_t v;
            std::memcpy(&v, pixels.data() + (static_cast<size_t>(y) * w + x) * 4, 4);
            return v;
        }
        void put(GeometryT x, GeometryT y, std::uint8_t b, std::uint8_t g,
                 std::uint8_t r, std::uint8_t a) {
            std::uint8_t *p = pixels.data() + (static_cast<size_t>(y) * w + x) * 4;
            p[0] = b, p[1] = g, p[2] = r, p[3] = a;
        }
        LayerImage view(bool forWrite) const {
            LayerImage img;
            img.width = w;
            img.height = h;
            img.pitch = w * 4;
            if(forWrite)
                img.write = const_cast<std::uint8_t *>(pixels.data());
            else
                img.read = pixels.data();
            return img;
        }
    };

    ShrinkCopy::Status Run(Image &src, Image &dst, double dx, double dy,
                           double dw, double dh, GeometryT sx, GeometryT sy,
                           GeometryT sw, GeometryT sh) {
        ShrinkCopy op(nullptr, dx, dy, dw, dh, nullptr, sx, sy, sw, sh);
        return op.run(src.view(false), dst.view(true));
    }

} // namespace

TEST_CASE("shrinkCopy halves a 2x2 block into one averaged pixel",
          "[shrinkCopy]") {
    Image src(2, 2);
    src.put(0, 0, 0, 0, 0, 255);
    src.put(1, 0, 255, 255, 255, 255);
    src.put(0, 1, 255, 255, 255, 255);
    src.put(1, 1, 0, 0, 0, 255);
    Image dst(1, 1);

    REQUIRE(Run(src, dst, 0, 0, 1, 1, 0, 0, 2, 2) == ShrinkCopy::Done);
    const std::uint32_t v = dst.at(0, 0);
    // The 2x2 block becomes one cell. Its centre covers both columns with
    // weight 1 and the left/right edge taps replicate the border columns of
    // the image (the source rectangle is the whole image, so there is no
    // pixel outside it to read): column 0 gets weight 2, column 1 weight 1.
    // Vertical taps replicate the rows the same way, so the white column
    // contributes 3 of the 4 vertical units and the black column 1 of 4:
    // 255 * 3 / 4 = 191 per channel, and every alpha is 255.
    CHECK((v & 0xFF) == 191);
    CHECK(((v >> 8) & 0xFF) == 191);
    CHECK(((v >> 16) & 0xFF) == 191);
    CHECK(((v >> 24) & 0xFF) == 255);
}

TEST_CASE("shrinkCopy keeps a uniform colour unchanged at 1/4 scale",
          "[shrinkCopy]") {
    Image src(8, 8);
    for(GeometryT y = 0; y < 8; y++)
        for(GeometryT x = 0; x < 8; x++)
            src.put(x, y, 10, 200, 37, 128);
    Image dst(2, 2);
    REQUIRE(Run(src, dst, 0, 0, 2, 2, 0, 0, 8, 8) == ShrinkCopy::Done);
    for(GeometryT y = 0; y < 2; y++)
        for(GeometryT x = 0; x < 2; x++) {
            const std::uint32_t v = dst.at(x, y);
            // BGRA bytes [10, 200, 37, 128] read as little-endian.
            CHECK(v == 0x8025C80A);
        }
}

TEST_CASE("shrinkCopy clips against the destination image", "[shrinkCopy]") {
    Image src(4, 4);
    for(GeometryT y = 0; y < 4; y++)
        for(GeometryT x = 0; x < 4; x++)
            src.put(x, y, 255, 255, 255, 255);
    Image dst(2, 2); // all zero

    // The 4x4 source is shrunk to 2x2 but placed at x = 1, so only a 1-wide
    // strip lands inside the 2x2 destination.
    REQUIRE(Run(src, dst, 1, 0, 2, 2, 0, 0, 4, 4) == ShrinkCopy::Done);
    CHECK(dst.at(0, 0) == 0x00000000);
    CHECK(dst.at(1, 0) == 0xFFFFFFFF);
    CHECK(dst.at(0, 1) == 0x00000000);
    CHECK(dst.at(1, 1) == 0xFFFFFFFF);
}

TEST_CASE("shrinkCopy rejects upscaling and fully clipped requests",
          "[shrinkCopy]") {
    Image src(2, 2);
    Image dst(2, 2);
    SECTION("dw exceeds sw") {
        CHECK(Run(src, dst, 0, 0, 3, 1, 0, 0, 2, 2) == ShrinkCopy::Invalid);
    }
    SECTION("zero-size source") {
        CHECK(Run(src, dst, 0, 0, 1, 1, 0, 0, 0, 2) == ShrinkCopy::Invalid);
    }
    SECTION("source rectangle outside the image") {
        CHECK(Run(src, dst, 0, 0, 1, 1, 5, 5, 2, 2) == ShrinkCopy::Clipped);
    }
    SECTION("destination rectangle outside the image") {
        CHECK(Run(src, dst, 10, 10, 1, 1, 0, 0, 2, 2) == ShrinkCopy::Clipped);
    }
}
