#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>

#include <SDL3/SDL.h>

#include <cstring>
#include <string>
#include <vector>

#include "sdl3/SdlGpu.h"

namespace {
    // 最小软件纹理：只实现双驻留层用到的 CPU 接口。
    class LocalTexture final : public iTVPTexture2D {
    public:
        LocalTexture(int w, int h, const std::vector<uint8_t> &pixels) :
            iTVPTexture2D(w, h), Data(pixels) {}
        TVPTextureFormat::e GetFormat() const override {
            return TVPTextureFormat::RGBA;
        }
        const void *GetScanLineForRead(tjs_uint l) override {
            return Data.data() + static_cast<size_t>(l) * Width * 4u;
        }
        void *GetScanLineForWrite(tjs_uint l) override {
            return Data.data() + static_cast<size_t>(l) * Width * 4u;
        }
        tjs_int GetPitch() const override { return Width * 4; }
        void Update(const void *, TVPTextureFormat::e, int,
                    const tTVPRect &) override {}
        uint32_t GetPoint(int, int) override { return 0; }
        void SetPoint(int, int, uint32_t) override {}
        bool IsStatic() override { return false; }
        bool IsOpaque() override { return false; }
        krkr::render::TextureFrame GetPresentationFrame() override {
            return krkr::render::RGBAFrame{ static_cast<unsigned>(Width),
                                            static_cast<unsigned>(Height),
                                            Data.data(), Width * 4 };
        }

    private:
        std::vector<uint8_t> Data;
    };

    // 测试只验证设备、着色器、管线、渲染通道与读回这条链路，不涉及图层合成。
    struct VideoSubsystem {
        bool ok = false;
        VideoSubsystem() {
            ok = SDL_InitSubSystem(SDL_INIT_VIDEO);
        }
        ~VideoSubsystem() {
            if(ok)
                SDL_QuitSubSystem(SDL_INIT_VIDEO);
        }
    };
} // namespace

TEST_CASE("SDL_GPU device renders a constant triangle and reads it back") {
    using namespace krkr::sdl::gpu;

    if(!Supported())
        SKIP("no shader binary is available for this platform's GPU backend");

    VideoSubsystem video;
    if(!video.ok)
        SKIP(std::string("SDL video subsystem unavailable: ") + SDL_GetError());

    Device device;
    if(!device.Create())
        SKIP(device.LastError());

    const char *driver = device.DriverName();
    REQUIRE(driver != nullptr);
    REQUIRE(std::string(driver).size() > 0);

    constexpr unsigned width = 32;
    constexpr unsigned height = 16;
    std::vector<uint8_t> pixels;
    REQUIRE(device.SelfTest(width, height, pixels));
    REQUIRE(pixels.size() == static_cast<size_t>(width) * height * 4);

    // 着色器输出 float4(0.25, 0.5, 0.75, 1.0)，全屏三角形覆盖整张目标纹理。
    const size_t center = (static_cast<size_t>(height) / 2 * width +
                           width / 2) * 4;
    const auto channel = [&](size_t offset) {
        return static_cast<int>(pixels[center + offset]);
    };
    REQUIRE(std::abs(channel(0) - 64) <= 2);
    REQUIRE(std::abs(channel(1) - 128) <= 2);
    REQUIRE(std::abs(channel(2) - 191) <= 2);
    REQUIRE(channel(3) == 255);
}

TEST_CASE("SDL_GPU texture round-trips through upload, sampling and readback") {
    using namespace krkr::sdl::gpu;

    if(!Supported())
        SKIP("no shader binary is available for this platform's GPU backend");
    VideoSubsystem video;
    if(!video.ok)
        SKIP(std::string("SDL video subsystem unavailable: ") + SDL_GetError());
    Device device;
    if(!device.Create())
        SKIP(device.LastError());

    constexpr int width = 8;
    constexpr int height = 4;
    std::vector<uint8_t> source(static_cast<size_t>(width) * height * 4u);
    for(int y = 0; y < height; ++y) {
        for(int x = 0; x < width; ++x) {
            const size_t i = (static_cast<size_t>(y) * width + x) * 4u;
            const bool even = ((x + y) % 2) == 0;
            source[i + 0] = static_cast<uint8_t>(even ? 200 : 20);
            source[i + 1] = static_cast<uint8_t>(x * 32);
            source[i + 2] = static_cast<uint8_t>(y * 64);
            source[i + 3] = 255;
        }
    }

    Texture texture(device, width, height, source.data(), width * 4, true);
    // CPU 镜像与构造参数一致。
    REQUIRE(texture.GetWidth() == width);
    REQUIRE(texture.GetPitch() == width * 4);
    REQUIRE(std::memcmp(texture.GetScanLineForRead(0), source.data(),
                        static_cast<size_t>(width) * 4u) == 0);
    REQUIRE(texture.GetPoint(1, 0) != 0);

    std::vector<uint8_t> pixels;
    REQUIRE(device.RenderTexture(texture, pixels));
    REQUIRE(pixels.size() == source.size());
    // 全屏三角形 + 最近邻采样 + 同尺寸目标：应逐像素一致。
    REQUIRE(std::memcmp(pixels.data(), source.data(), source.size()) == 0);
}

TEST_CASE("SDL_GPU alpha blend composites source over destination") {
    using namespace krkr::sdl::gpu;

    if(!Supported())
        SKIP("no shader binary is available for this platform's GPU backend");
    VideoSubsystem video;
    if(!video.ok)
        SKIP(std::string("SDL video subsystem unavailable: ") + SDL_GetError());
    Device device;
    if(!device.Create())
        SKIP(device.LastError());

    constexpr int size = 2;
    std::vector<uint8_t> red(static_cast<size_t>(size) * size * 4u);
    std::vector<uint8_t> blue(red.size());
    for(int i = 0; i < size * size; ++i) {
        red[i * 4 + 0] = 255;
        red[i * 4 + 1] = 0;
        red[i * 4 + 2] = 0;
        red[i * 4 + 3] = 255;
        blue[i * 4 + 0] = 0;
        blue[i * 4 + 1] = 0;
        blue[i * 4 + 2] = 255;
        blue[i * 4 + 3] = 128;
    }

    Texture dst(device, size, size, red.data(), size * 4, true);
    Texture src(device, size, size, blue.data(), size * 4, true);
    REQUIRE(device.Blit(dst, src));

    // 混合后第一次读取应触发 GPU 回读。
    const auto *row = static_cast<const uint8_t *>(dst.GetScanLineForRead(0));
    REQUIRE(row != nullptr);
    // src*0.502 + dst*0.498
    REQUIRE(std::abs(static_cast<int>(row[0]) - 127) <= 3);
    REQUIRE(std::abs(static_cast<int>(row[2]) - 128) <= 3);
    REQUIRE(row[3] >= 250);
}

TEST_CASE("hybrid texture keeps software pixels authoritative across GPU draw") {
    using namespace krkr::sdl::gpu;

    if(!Supported())
        SKIP("no shader binary is available for this platform's GPU backend");
    VideoSubsystem video;
    if(!video.ok)
        SKIP(std::string("SDL video subsystem unavailable: ") + SDL_GetError());
    Device device;
    if(!device.Create())
        SKIP(device.LastError());

    constexpr int size = 2;
    std::vector<uint8_t> red(static_cast<size_t>(size) * size * 4u);
    std::vector<uint8_t> blue(red.size());
    for(int i = 0; i < size * size; ++i) {
        red[i * 4 + 0] = 255;
        red[i * 4 + 3] = 255;
        blue[i * 4 + 2] = 255;
        blue[i * 4 + 3] = 128;
    }

    // 用最小 iTVPTexture2D 实现充当软件副本，避免依赖偏好存储初始化。
    LocalTexture softDst(size, size, red);
    LocalTexture softSrc(size, size, blue);
    HybridTexture dst(device, &softDst);
    HybridTexture src(device, &softSrc);

    REQUIRE(dst.EnsureGpu());
    REQUIRE(src.EnsureGpu());
    REQUIRE(device.Blit(*dst.Gpu(), *src.Gpu()));
    // Blit 只标记底层 GPU 纹理；双驻留层要知道自己脏了。
    dst.MarkGpuModified();
    REQUIRE(dst.SyncToSoftware());

    const auto *row = static_cast<const uint8_t *>(dst.GetScanLineForRead(0));
    REQUIRE(row != nullptr);
    REQUIRE(std::abs(static_cast<int>(row[0]) - 127) <= 3);
    REQUIRE(std::abs(static_cast<int>(row[2]) - 128) <= 3);
}

TEST_CASE("CopyRect mirrors on the requested axis") {
    using namespace krkr::sdl::gpu;

    if(!Supported())
        SKIP("no shader binary is available for this platform's GPU backend");
    VideoSubsystem video;
    if(!video.ok)
        SKIP(std::string("SDL video subsystem unavailable: ") + SDL_GetError());
    Device device;
    if(!device.Create())
        SKIP(device.LastError());

    // 2x2 四色：左上红、右上绿、左下蓝、右下白。
    std::vector<uint8_t> srcPixels(2 * 2 * 4, 0);
    const uint8_t colors[4][4] = {
        { 255, 0, 0, 255 }, { 0, 255, 0, 255 },
        { 0, 0, 255, 255 }, { 255, 255, 255, 255 }
    };
    for(int i = 0; i < 4; ++i)
        std::memcpy(srcPixels.data() + i * 4, colors[i], 4);
    std::vector<uint8_t> dstPixels(2 * 2 * 4, 0);

    LocalTexture softDst(2, 2, dstPixels);
    LocalTexture softSrc(2, 2, srcPixels);
    HybridTexture dst(device, &softDst);
    HybridTexture src(device, &softSrc);
    REQUIRE(dst.EnsureGpu());
    REQUIRE(src.EnsureGpu());

    // 上下翻转：目标第一行应得到源的第二行。
    REQUIRE(device.CopyRect(*dst.Gpu(), *src.Gpu(), 0, 0, 2, 2, 0, 0, 2, 2,
                            true, false, true));
    dst.MarkGpuModified();
    REQUIRE(dst.SyncToSoftware());

    const auto *row0 = static_cast<const uint8_t *>(dst.GetScanLineForRead(0));
    const auto *row1 = static_cast<const uint8_t *>(dst.GetScanLineForRead(1));
    REQUIRE(row0[0] == 0);   // 蓝的 R
    REQUIRE(row0[2] == 255); // 蓝的 B
    REQUIRE(row1[0] == 255); // 红的 R
    REQUIRE(row1[1] == 0);
}

namespace {
    // 用 1x1 纹理跑一次 CopyRect 混合，返回结果的 BGRA 四字节。
    std::vector<uint8_t> blendPixel(krkr::sdl::gpu::Device &device,
                                    krkr::sdl::gpu::BlendMode mode,
                                    const uint8_t dst[4], const uint8_t src[4]) {
        using namespace krkr::sdl::gpu;
        LocalTexture softDst(1, 1, std::vector<uint8_t>(dst, dst + 4));
        LocalTexture softSrc(1, 1, std::vector<uint8_t>(src, src + 4));
        HybridTexture d(device, &softDst);
        HybridTexture s(device, &softSrc);
        REQUIRE(d.EnsureGpu());
        REQUIRE(s.EnsureGpu());
        REQUIRE(device.CopyRect(*d.Gpu(), *s.Gpu(), 0, 0, 1, 1, 0, 0, 1, 1,
                                true, false, false, mode));
        d.MarkGpuModified();
        REQUIRE(d.SyncToSoftware());
        const auto *row = static_cast<const uint8_t *>(d.GetScanLineForRead(0));
        return std::vector<uint8_t>(row, row + 4);
    }
} // namespace

namespace {
    // 用 1x1 纹理跑一次双采样混合（读取目标像素），返回结果的四字节。
    std::vector<uint8_t> dstBlendPixel(krkr::sdl::gpu::Device &device,
                                       krkr::sdl::gpu::DstBlendOp op,
                                       const uint8_t dst[4],
                                       const uint8_t src[4]) {
        using namespace krkr::sdl::gpu;
        LocalTexture softDst(1, 1, std::vector<uint8_t>(dst, dst + 4));
        LocalTexture softSrc(1, 1, std::vector<uint8_t>(src, src + 4));
        HybridTexture d(device, &softDst);
        HybridTexture s(device, &softSrc);
        REQUIRE(d.EnsureGpu());
        REQUIRE(s.EnsureGpu());
        REQUIRE(device.BlendWithDst(*d.Gpu(), *s.Gpu(), op));
        d.MarkGpuModified();
        REQUIRE(d.SyncToSoftware());
        const auto *row = static_cast<const uint8_t *>(d.GetScanLineForRead(0));
        return std::vector<uint8_t>(row, row + 4);
    }
} // namespace

TEST_CASE("destination-reading blends match the software formulas") {
    using namespace krkr::sdl::gpu;

    if(!Supported())
        SKIP("no shader binary is available for this platform's GPU backend");
    VideoSubsystem video;
    if(!video.ok)
        SKIP(std::string("SDL video subsystem unavailable: ") + SDL_GetError());
    Device device;
    if(!device.Create())
        SKIP(device.LastError());

    const uint8_t dst[4] = { 100, 100, 100, 255 };
    const uint8_t src[4] = { 200, 200, 200, 200 };

    SECTION("multiply") {
        const auto out = dstBlendPixel(device, DstBlendOp::Multiply, dst, src);
        // 200 * 100 / 255 约 78。
        REQUIRE(std::abs(static_cast<int>(out[0]) - 78) <= 3);
        REQUIRE(std::abs(static_cast<int>(out[1]) - 78) <= 3);
    }
    SECTION("screen") {
        const auto out = dstBlendPixel(device, DstBlendOp::Screen, dst, src);
        // 255 - (255-200)(255-100)/255 约 222。
        REQUIRE(std::abs(static_cast<int>(out[0]) - 222) <= 3);
        REQUIRE(std::abs(static_cast<int>(out[1]) - 222) <= 3);
    }
    SECTION("Ps variants composite by source alpha") {
        // 不透明源时 PsDarken 退化为 min，PsLighten 退化为 max。
        const uint8_t d2[4] = { 100, 100, 100, 255 };
        const uint8_t s2[4] = { 200, 50, 150, 255 };
        auto dark = dstBlendPixel(device, DstBlendOp::PsDarken, d2, s2);
        REQUIRE(std::abs(static_cast<int>(dark[0]) - 100) <= 2); // min(100,200)
        auto light = dstBlendPixel(device, DstBlendOp::PsLighten, d2, s2);
        REQUIRE(std::abs(static_cast<int>(light[0]) - 200) <= 2); // max(100,200)
        REQUIRE(light[3] == 255);

        // 半透明源时结果落在目标与混合色之间。
        const uint8_t s3[4] = { 200, 50, 150, 128 };
        auto mid = dstBlendPixel(device, DstBlendOp::PsLighten, d2, s3);
        REQUIRE((mid[0] > 100 && mid[0] < 200));
    }

    SECTION("table-driven Ps variants follow the same formulas as software") {
        // 期望值直接按 blend_function.cpp 里 TVPPsInitTable 的公式算：
        // dodge: (255-s)<=d ? 255 : d*255/(255-s)
        // burn : s<=(255-d) ? 0   : 255-(255-d)*255/s
        // 不透明源时合成不改变结果。
        const uint8_t d4[4] = { 80, 80, 80, 255 };
        const int sVal = 160;
        const uint8_t s4[4] = { 160, 160, 160, 255 };

        const auto dodge =
            dstBlendPixel(device, DstBlendOp::PsColorDodge, d4, s4);
        const int expectDodge = (255 - sVal) <= 80
            ? 255
            : (80 * 255) / (255 - sVal);
        REQUIRE(std::abs(static_cast<int>(dodge[0]) - expectDodge) <= 3);

        // SoftLight：s>=128 时 pow(d/255, 128/s)*255。
        auto softLight =
            dstBlendPixel(device, DstBlendOp::PsSoftLight, d4,
                          std::array<uint8_t, 4>{ 200, 200, 200, 255 }.data());
        const int expectSoft =
            static_cast<int>(std::pow(80.0 / 255.0, 128.0 / 200.0) * 255.0);
        REQUIRE(std::abs(static_cast<int>(softLight[0]) - expectSoft) <= 3);

        const auto burn =
            dstBlendPixel(device, DstBlendOp::PsColorBurn, d4, s4);
        const int expectBurn =
            sVal <= (255 - 80) ? 0 : 255 - ((255 - 80) * 255) / sVal;
        REQUIRE(std::abs(static_cast<int>(burn[0]) - expectBurn) <= 3);
    }

    SECTION("destination alpha is preserved") {
        const auto out = dstBlendPixel(device, DstBlendOp::Screen, dst, src);
        REQUIRE(out[3] == 255);
    }
}

TEST_CASE("fixed-function blend modes match the software formulas") {
    using namespace krkr::sdl::gpu;

    if(!Supported())
        SKIP("no shader binary is available for this platform's GPU backend");
    VideoSubsystem video;
    if(!video.ok)
        SKIP(std::string("SDL video subsystem unavailable: ") + SDL_GetError());
    Device device;
    if(!device.Create())
        SKIP(device.LastError());

    // BGRA 顺序。alpha 两端都取 255，便于只观察色彩通道。
    const uint8_t dst[4] = { 200, 50, 100, 255 };  // B=200 G=50 R=100
    const uint8_t src[4] = { 60, 120, 30, 255 };   // B=60  G=120 R=30

    SECTION("none overwrites") {
        const auto out = blendPixel(device, BlendMode::None, dst, src);
        REQUIRE(out[0] == 60);
        REQUIRE(out[1] == 120);
        REQUIRE(out[2] == 30);
    }
    SECTION("add saturates per channel") {
        const auto out = blendPixel(device, BlendMode::Add, dst, src);
        REQUIRE(out[0] == 255); // 200+60 饱和
        REQUIRE(out[1] == 170); // 50+120
        REQUIRE(out[2] == 130); // 100+30
    }
    SECTION("additive alpha attenuates the destination by 1-srcA") {
        const uint8_t dstA[4] = { 200, 50, 100, 255 };
        const uint8_t srcA[4] = { 60, 120, 30, 128 };
        auto out = blendPixel(device, BlendMode::AddAlpha, dstA, srcA);
        // 按 BGRA：dst*(1-128/255) 约 (100,25,50)，加 src 得 (160,145,80)。
        REQUIRE(std::abs(static_cast<int>(out[0]) - 160) <= 3);
        REQUIRE(std::abs(static_cast<int>(out[1]) - 145) <= 3);
        REQUIRE(std::abs(static_cast<int>(out[2]) - 80) <= 3);
        REQUIRE(std::abs(static_cast<int>(out[3]) - 128) <= 2);
    }
    SECTION("darken takes the minimum") {
        const auto out = blendPixel(device, BlendMode::Darken, dst, src);
        REQUIRE(out[0] == 60);
        REQUIRE(out[1] == 50);
        REQUIRE(out[2] == 30);
    }
    SECTION("lighten takes the maximum") {
        const auto out = blendPixel(device, BlendMode::Lighten, dst, src);
        REQUIRE(out[0] == 200);
        REQUIRE(out[1] == 120);
        REQUIRE(out[2] == 100);
    }
}

TEST_CASE("FillRect writes the colour only inside the rectangle") {
    using namespace krkr::sdl::gpu;

    if(!Supported())
        SKIP("no shader binary is available for this platform's GPU backend");
    VideoSubsystem video;
    if(!video.ok)
        SKIP(std::string("SDL video subsystem unavailable: ") + SDL_GetError());
    Device device;
    if(!device.Create())
        SKIP(device.LastError());

    constexpr int w = 4;
    constexpr int h = 4;
    LocalTexture soft(w, h, std::vector<uint8_t>(static_cast<size_t>(w) * h * 4u, 0));
    HybridTexture tex(device, &soft);
    REQUIRE(tex.EnsureGpu());

    // 填充 (1,1) 起 2x2，颜色按 RGBA8 打包：B=10 G=20 R=30 A=255。
    const uint32_t colour = 0xff1e140a;
    REQUIRE(device.FillRect(*tex.Gpu(), 1, 1, 2, 2, colour));
    tex.MarkGpuModified();
    REQUIRE(tex.SyncToSoftware());

    for(int y = 0; y < h; ++y) {
        const auto *row = static_cast<const uint8_t *>(tex.GetScanLineForRead(y));
        for(int x = 0; x < w; ++x) {
            const bool inRect = x >= 1 && x < 3 && y >= 1 && y < 3;
            const size_t i = static_cast<size_t>(x) * 4u;
            REQUIRE(row[i + 0] == (inRect ? 10 : 0));
            REQUIRE(row[i + 1] == (inRect ? 20 : 0));
            REQUIRE(row[i + 2] == (inRect ? 30 : 0));
            REQUIRE(row[i + 3] == (inRect ? 255 : 0));
        }
    }
}

TEST_CASE("FillRect honours alpha-write and constant-alpha modes") {
    using namespace krkr::sdl::gpu;

    if(!Supported())
        SKIP("no shader binary is available for this platform's GPU backend");
    VideoSubsystem video;
    if(!video.ok)
        SKIP(std::string("SDL video subsystem unavailable: ") + SDL_GetError());
    Device device;
    if(!device.Create())
        SKIP(device.LastError());

    constexpr int w = 2;
    constexpr int h = 2;
    std::vector<uint8_t> base(static_cast<size_t>(w) * h * 4u);
    for(size_t i = 0; i < base.size(); i += 4) {
        base[i + 0] = 100; // B
        base[i + 1] = 100; // G
        base[i + 2] = 100; // R
        base[i + 3] = 128; // A
    }

    SECTION("FillColor keeps destination alpha") {
        LocalTexture soft(w, h, base);
        HybridTexture tex(device, &soft);
        REQUIRE(tex.EnsureGpu());
        // RGB = (10,20,30)，alpha 位设成 0xff 也不应写入。
        REQUIRE(device.FillRect(*tex.Gpu(), 0, 0, w, h, 0xff1e140a, false));
        tex.MarkGpuModified();
        REQUIRE(tex.SyncToSoftware());
        const auto *row = static_cast<const uint8_t *>(tex.GetScanLineForRead(0));
        REQUIRE(row[0] == 10);
        REQUIRE(row[1] == 20);
        REQUIRE(row[2] == 30);
        REQUIRE(row[3] == 128); // 目标 alpha 不变
    }

    SECTION("ConstAlphaBlend blends by opacity") {
        LocalTexture soft(w, h, base);
        HybridTexture tex(device, &soft);
        REQUIRE(tex.EnsureGpu());
        // B=10 G=20 R=30，opa=128：约 (55,60,65)。
        REQUIRE(device.FillRect(*tex.Gpu(), 0, 0, w, h, 0xff1e140a, false, 128));
        tex.MarkGpuModified();
        REQUIRE(tex.SyncToSoftware());
        const auto *row = static_cast<const uint8_t *>(tex.GetScanLineForRead(0));
        REQUIRE(std::abs(static_cast<int>(row[0]) - 55) <= 3);
        REQUIRE(std::abs(static_cast<int>(row[1]) - 60) <= 3);
        REQUIRE(std::abs(static_cast<int>(row[2]) - 65) <= 3);
        REQUIRE(row[3] == 128); // 目标 alpha 不变
    }
}

TEST_CASE("GPU-side texture copy keeps pixels without an eager readback") {
    using namespace krkr::sdl::gpu;

    if(!Supported())
        SKIP("no shader binary is available for this platform's GPU backend");
    VideoSubsystem video;
    if(!video.ok)
        SKIP(std::string("SDL video subsystem unavailable: ") + SDL_GetError());
    Device device;
    if(!device.Create())
        SKIP(device.LastError());

    constexpr int w = 4;
    constexpr int h = 3;
    std::vector<uint8_t> src(static_cast<size_t>(w) * h * 4u);
    for(int y = 0; y < h; ++y) {
        for(int x = 0; x < w; ++x) {
            const size_t i = (static_cast<size_t>(y) * w + x) * 4u;
            src[i + 0] = static_cast<uint8_t>(10 + x * 20);
            src[i + 1] = static_cast<uint8_t>(30 + y * 20);
            src[i + 2] = 50;
            src[i + 3] = 255;
        }
    }

    LocalTexture softSrc(w, h, src);
    HybridTexture source(device, &softSrc);
    REQUIRE(source.EnsureGpu());

    // 模拟 Independ()：按 GPU 侧拷贝创建独立副本（分配 + CopyPixels +
    // 标记镜像陈旧），不经过软件管理器，避免依赖宿主偏好初始化。
    LocalTexture softDst(w, h, std::vector<uint8_t>(src.size(), 0));
    HybridTexture copy(device, &softDst);
    REQUIRE(copy.EnsureGpuAllocated());
    REQUIRE(device.CopyPixels(*copy.Gpu(), *source.Gpu()));
    copy.MarkGpuModified(); // 镜像陈旧，直到有人读

    REQUIRE(copy.SyncToSoftware());
    for(int y = 0; y < h; ++y) {
        const auto *row = static_cast<const uint8_t *>(copy.GetScanLineForRead(y));
        for(int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(x) * 4u;
            const size_t si = (static_cast<size_t>(y) * w + x) * 4u;
            REQUIRE(row[i + 0] == src[si + 0]);
            REQUIRE(row[i + 1] == src[si + 1]);
            REQUIRE(row[i + 2] == src[si + 2]);
            REQUIRE(row[i + 3] == src[si + 3]);
        }
    }
}

TEST_CASE("AlphaBlend_d follows the over-compositing formula") {
    using namespace krkr::sdl::gpu;

    if(!Supported())
        SKIP("no shader binary is available for this platform's GPU backend");
    VideoSubsystem video;
    if(!video.ok)
        SKIP(std::string("SDL video subsystem unavailable: ") + SDL_GetError());
    Device device;
    if(!device.Create())
        SKIP(device.LastError());

    constexpr int n = 1;
    // dst: 半透明蓝 (B=100 A=128)，src: 半透明红 (R=200 A=128)。
    const uint8_t dstPx[4] = { 100, 0, 0, 128 };
    const uint8_t srcPx[4] = { 0, 0, 200, 128 };
    LocalTexture softDst(n, n, std::vector<uint8_t>(dstPx, dstPx + 4));
    LocalTexture softSrc(n, n, std::vector<uint8_t>(srcPx, srcPx + 4));
    HybridTexture dst(device, &softDst);
    HybridTexture src(device, &softSrc);
    REQUIRE(dst.EnsureGpu());
    REQUIRE(src.EnsureGpu());
    REQUIRE(device.BlendAlphaD(*dst.Gpu(), *src.Gpu()));
    dst.MarkGpuModified();
    REQUIRE(dst.SyncToSoftware());
    const auto *out = static_cast<const uint8_t *>(dst.GetScanLineForRead(0));

    // 期望值按软件公式：at=bt=128/255。
    const double at = 128.0 / 255.0;
    const double bt = 128.0 / 255.0;
    const double aOut = at + bt - at * bt;
    const double sopa = bt / aOut;
    const int expB = static_cast<int>(std::lround(100.0 * (1.0 - sopa)));
    const int expR = static_cast<int>(std::lround(200.0 * sopa));
    const int expA = static_cast<int>(std::lround(aOut * 255.0));
    REQUIRE(std::abs(static_cast<int>(out[0]) - expB) <= 3);
    REQUIRE(std::abs(static_cast<int>(out[2]) - expR) <= 3);
    REQUIRE(std::abs(static_cast<int>(out[3]) - expA) <= 3);
}

TEST_CASE("PresentScaled fills the target and honours the destination size") {
    using namespace krkr::sdl::gpu;

    if(!Supported())
        SKIP("no shader binary is available for this platform's GPU backend");
    VideoSubsystem video;
    if(!video.ok)
        SKIP(std::string("SDL video subsystem unavailable: ") + SDL_GetError());
    Device device;
    if(!device.Create())
        SKIP(device.LastError());
    auto *dev = static_cast<SDL_GPUDevice *>(device.Handle());

    constexpr int sw = 4;
    constexpr int sh = 4;
    constexpr int tw = 8;
    constexpr int th = 8;
    std::vector<uint8_t> srcPixels(static_cast<size_t>(sw) * sh * 4u);
    for(size_t i = 0; i < srcPixels.size(); i += 4) {
        srcPixels[i + 2] = 255; // R
        srcPixels[i + 3] = 255;
    }
    LocalTexture softSrc(sw, sh, srcPixels);
    HybridTexture source(device, &softSrc);
    REQUIRE(source.EnsureGpu());

    SDL_GPUTextureCreateInfo ti{};
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ti.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    ti.width = tw;
    ti.height = th;
    ti.layer_count_or_depth = 1;
    ti.num_levels = 1;
    ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture *target = SDL_CreateGPUTexture(dev, &ti);
    REQUIRE(target != nullptr);

    REQUIRE(device.PresentScaled(*source.Gpu(), target, 0, 0, tw, th));

    SDL_GPUTransferBufferCreateInfo bi{};
    bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    bi.size = tw * th * 4;
    SDL_GPUTransferBuffer *rb = SDL_CreateGPUTransferBuffer(dev, &bi);
    REQUIRE(rb != nullptr);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion region{};
    region.texture = target;
    region.w = tw;
    region.h = th;
    region.d = 1;
    SDL_GPUTextureTransferInfo dst2{};
    dst2.transfer_buffer = rb;
    dst2.pixels_per_row = tw;
    dst2.rows_per_layer = th;
    SDL_DownloadFromGPUTexture(cp, &region, &dst2);
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    REQUIRE(fence != nullptr);
    SDL_WaitForGPUFences(dev, true, &fence, 1);
    SDL_ReleaseGPUFence(dev, fence);
    void *mapped = SDL_MapGPUTransferBuffer(dev, rb, false);
    REQUIRE(mapped != nullptr);

    // 引擎的纹理按 BGRA 字节序存放，红色在第 2 字节。
    const uint8_t *out = static_cast<const uint8_t *>(mapped);
    for(int y = 0; y < th; ++y) {
        for(int x = 0; x < tw; ++x) {
            const size_t i = (static_cast<size_t>(y) * tw + x) * 4u;
            REQUIRE(out[i + 2] > 200);
            REQUIRE(out[i + 3] > 200);
        }
    }

    SDL_UnmapGPUTransferBuffer(dev, rb);
    SDL_ReleaseGPUTransferBuffer(dev, rb);
    SDL_ReleaseGPUTexture(dev, target);
}
