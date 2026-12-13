// layerExImage.dll (Layer.light / colorize / modulate / noise /
// generateWhiteNoise) — light / lut numeric checks.
//
// The pixel routines are pure, so the plug-in source is compiled directly
// into the test; its ncbind registration only links itself into a list and
// never runs without LoadModule.
#include "../../../cpp/plugins/LayerExImage.cpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstring>
#include <vector>

namespace {

    using layer_ex_image::Pixels;

    struct Image {
        long w, h;
        std::vector<std::uint8_t> pixels; // BGRA, pitch = w * 4
        Image(long width, long height)
            : w(width), h(height), pixels(static_cast<size_t>(w) * h * 4, 0) {}
        void put(long x, long y, std::uint8_t b, std::uint8_t g,
                 std::uint8_t r, std::uint8_t a) {
            std::uint8_t *p = pixels.data() + (static_cast<size_t>(y) * w + x) * 4;
            p[0] = b, p[1] = g, p[2] = r, p[3] = a;
        }
        std::uint32_t at(long x, long y) const {
            std::uint32_t v;
            std::memcpy(&v, pixels.data() + (static_cast<size_t>(y) * w + x) * 4, 4);
            return v;
        }
        Pixels view() const {
            Pixels px;
            px.buffer = const_cast<std::uint8_t *>(pixels.data());
            px.pitch = w * 4;
            px.width = w;
            px.height = h;
            return px;
        }
    };

    // The light() table: clamp((i - 128) * (100 + contrast) / 100 + brightness + 128)
    int LightRef(int i, int brightness, int contrast) {
        const float c = (100 + contrast) / 100.0f;
        const int v = static_cast<int>((i - 128) * c + (brightness + 128));
        return v < 0 ? 0 : (v > 255 ? 255 : v);
    }

} // namespace

TEST_CASE("layerExImage.light applies brightness and contrast to BGR only",
          "[layerExImage]") {
    Image img(4, 1);
    img.put(0, 0, 0, 64, 255, 7);
    img.put(1, 0, 255, 128, 1, 200);
    img.put(2, 0, 17, 250, 99, 0);
    img.put(3, 0, 200, 33, 128, 255);

    layer_ex_image::Light(img.view(), 40, 0);
    CHECK(img.at(0, 0) == (std::uint32_t(7) << 24 | LightRef(255, 40, 0) << 16 |
                           LightRef(64, 40, 0) << 8 | LightRef(0, 40, 0)));
    CHECK(img.at(1, 0) == (std::uint32_t(200) << 24 | LightRef(1, 40, 0) << 16 |
                           LightRef(128, 40, 0) << 8 | LightRef(255, 40, 0)));
    CHECK(img.at(2, 0) == (std::uint32_t(0) << 24 | LightRef(99, 40, 0) << 16 |
                           LightRef(250, 40, 0) << 8 | LightRef(17, 40, 0)));
    // alpha untouched even for an opaque 255
    CHECK(img.at(3, 0) == (std::uint32_t(255) << 24 | LightRef(128, 40, 0) << 16 |
                           LightRef(33, 40, 0) << 8 | LightRef(200, 40, 0)));
}

TEST_CASE("layerExImage.light with contrast clamps to 0..255", "[layerExImage]") {
    Image img(3, 1);
    img.put(0, 0, 0, 0, 0, 255);
    img.put(1, 0, 128, 128, 128, 255);
    img.put(2, 0, 255, 255, 255, 255);

    // contrast +100 doubles the distance from 128: 0 -> 0, 128 -> 128, 255 -> 255
    layer_ex_image::Light(img.view(), 0, 100);
    CHECK((img.at(0, 0) & 0xFFFFFF) == 0x000000);
    CHECK((img.at(1, 0) & 0xFFFFFF) == 0x808080);
    CHECK((img.at(2, 0) & 0xFFFFFF) == 0xFFFFFF);

    // contrast -100 collapses everything to the mid grey 128
    Image flat(3, 1);
    flat.put(0, 0, 0, 0, 0, 255);
    flat.put(1, 0, 128, 128, 128, 255);
    flat.put(2, 0, 255, 255, 255, 255);
    layer_ex_image::Light(flat.view(), 0, -100);
    CHECK((flat.at(0, 0) & 0xFFFFFF) == 0x808080);
    CHECK((flat.at(1, 0) & 0xFFFFFF) == 0x808080);
    CHECK((flat.at(2, 0) & 0xFFFFFF) == 0x808080);
}

TEST_CASE("layerExImage.lut maps each channel through the table", "[layerExImage]") {
    Image img(2, 1);
    img.put(0, 0, 10, 20, 30, 99);
    img.put(1, 0, 200, 150, 100, 0);
    std::uint8_t table[256];
    for(int i = 0; i < 256; i++)
        table[i] = static_cast<std::uint8_t>(255 - i); // invert

    layer_ex_image::ApplyLut(img.view(), table);
    CHECK(img.at(0, 0) == (99u << 24 | (255 - 30) << 16 | (255 - 20) << 8 | (255 - 10)));
    CHECK(img.at(1, 0) == (0u << 24 | (255 - 100) << 16 | (255 - 150) << 8 | (255 - 200)));
}

TEST_CASE("layerExImage respects a pitch larger than width * 4", "[layerExImage]") {
    // Two rows with 8 bytes of padding between them; the padding must be
    // left alone and the second row must still be transformed.
    std::vector<std::uint8_t> buf(2 * (8 + 8), 0xEE);
    Pixels px;
    px.buffer = buf.data();
    px.pitch = 16; // 2 pixels + 8 bytes pad
    px.width = 2;
    px.height = 2;
    buf[0] = 0;  buf[1] = 0;  buf[2] = 0;  buf[3] = 255;
    buf[4] = 255; buf[5] = 255; buf[6] = 255; buf[7] = 255;
    buf[16] = 100; buf[17] = 100; buf[18] = 100; buf[19] = 255;
    buf[20] = 0; buf[21] = 0; buf[22] = 0; buf[23] = 255;

    layer_ex_image::Light(px, 10, 0);
    CHECK(buf[0] == LightRef(0, 10, 0));
    CHECK(buf[6] == LightRef(255, 10, 0));
    CHECK(buf[8] == 0xEE); // padding row 0 untouched
    CHECK(buf[16] == LightRef(100, 10, 0));
    CHECK(buf[22] == LightRef(0, 10, 0));
    CHECK(buf[24] == 0xEE); // padding row 1 untouched
}

TEST_CASE("layerExImage.generateWhiteNoise writes grey and keeps alpha",
          "[layerExImage]") {
    Image img(16, 2);
    for(long x = 0; x < 16; x++)
        img.put(x, 0, 1, 2, 3, static_cast<std::uint8_t>(x));
    for(long x = 0; x < 16; x++)
        img.put(x, 1, 250, 100, 50, 200);

    layer_ex_image::GenerateWhiteNoise(img.view());
    bool sawNonConstant = false;
    for(long y = 0; y < 2; y++)
        for(long x = 0; x < 16; x++) {
            const std::uint32_t v = img.at(x, y);
            const std::uint8_t b = v & 0xFF, g = (v >> 8) & 0xFF, r = (v >> 16) & 0xFF;
            CHECK(b == g);
            CHECK(g == r);
            CHECK(((v >> 24) & 0xFF) == (y == 0 ? x : 200));
            if(b != img.at(0, y) & 0xFF)
                sawNonConstant = true;
        }
    CHECK(sawNonConstant);
}
