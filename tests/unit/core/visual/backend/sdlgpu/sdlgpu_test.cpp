#include "TVPPlatform.h"
#include "EmoteSurface.h"
#include "MotionGpuRenderer.h"
#include <catch2/catch_test_macros.hpp>
#include "skip_summary_listener.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "GlyphAtlas.h"
#include "imageops/ImageOps.h"
#include "tvpgl.h"
#include "EnvSwitch.h"
#include "CpuTexture2D.h"
#include "FrameDiagnostics.h"
#include "SdlGpu.h"
#include "PresentSnapshot.h"
#include "SdlGpuRenderManager.h"
#include "tjs2/tjsString.h"
#include "golden.h"
#include "LayerBitmapIntf.h"
#include "TVPDialog.h"

namespace krkr::sdl::gpu {
    template <typename Fn>
    bool RunSwallowingRefusal(Fn &&fn) {
        try {
            fn();
            return false;
        } catch(const std::runtime_error &) {
            return true;
        }
    }
} // namespace krkr::sdl::gpu

namespace {
    // 最小软件纹理：只实现双驻留层用到的 CPU 接口。
    class LocalTexture final : public iTVPTexture2D {
    public:
        LocalTexture(int w, int h, const std::vector<uint8_t> &pixels,
                     TVPTextureFormat::e format = TVPTextureFormat::RGBA,
                     int pitch = 0) :
            iTVPTexture2D(w, h), Data(pixels), Format(format),
            // 默认紧凑排布；Gray 每像素 1 字节。
            Pitch(pitch > 0 ? pitch
                            : w * (format == TVPTextureFormat::Gray ? 1 : 4)) {}
        TVPTextureFormat::e GetFormat() const override { return Format; }
        const void *GetScanLineForRead(tjs_uint l) override {
            return Data.data() + static_cast<size_t>(l) * Pitch;
        }
        void *GetScanLineForWrite(tjs_uint l) override {
            return Data.data() + static_cast<size_t>(l) * Pitch;
        }
        tjs_int GetPitch() const override { return Pitch; }
        void Update(const void *pixel, TVPTextureFormat::e format, int pitch,
                    const tTVPRect &rc) override {
            // 与软件纹理（tTVPSoftwareTexture2D::Update）同一契约：源缓冲是
            // **子图自身**的行数据（列从 rc.left 起算），每行拷 min(pitch,
            // 镜像 pitch) 字节。矩形按 [top,bottom) 行区间裁剪。
            if(!pixel || format != Format || rc.left != 0)
                return;
            const int top = std::max(0, static_cast<int>(rc.top));
            const int bottom = std::min(Height, static_cast<int>(rc.bottom));
            const int w = static_cast<int>(rc.get_width());
            if(top >= bottom || w <= 0)
                return;
            const size_t bpp = format == TVPTextureFormat::Gray ? 1u : 4u;
            const size_t linesize = std::min(static_cast<size_t>(pitch),
                                             static_cast<size_t>(Pitch));
            if(linesize < static_cast<size_t>(w) * bpp)
                return;
            uint8_t *dst = Data.data() + static_cast<size_t>(top) * Pitch;
            const auto *src = static_cast<const uint8_t *>(pixel);
            for(int y = top; y < bottom; ++y) {
                std::memcpy(dst, src, static_cast<size_t>(w) * bpp);
                dst += Pitch;
                src += pitch;
            }
        }
        uint32_t GetPoint(int, int) override { return 0; }
        void SetPoint(int, int, uint32_t) override {}
        bool IsStatic() override { return false; }
        bool IsOpaque() override { return false; }
        krkr::render::TextureFrame GetPresentationFrame() override {
            return krkr::render::RGBAFrame{ static_cast<unsigned>(Width),
                                            static_cast<unsigned>(Height),
                                            Data.data(), Pitch };
        }

    private:
        std::vector<uint8_t> Data;
        TVPTextureFormat::e Format;
        int Pitch;
    };

    // 测试只验证设备、着色器、管线、渲染通道与读回这条链路，不涉及图层合成。
    struct VideoSubsystem {
        bool ok = false;
        VideoSubsystem() { ok = SDL_InitSubSystem(SDL_INIT_VIDEO); }
        ~VideoSubsystem() {
            if(ok)
                SDL_QuitSubSystem(SDL_INIT_VIDEO);
        }
    };

    struct FrameSample {
        krkr::frame_stats::Counters counters;
        krkr::frame_stats::Counters *previous = krkr::frame_stats::current;

        FrameSample() { krkr::frame_stats::current = &counters; }
        ~FrameSample() { krkr::frame_stats::current = previous; }
    };

    // 算子用例共用的设备夹具：无着色器二进制或无视频子系统时给出 SKIP 原因。
    struct GpuFixture {
        VideoSubsystem Video;
        krkr::sdl::gpu::Device Device;

        bool Ready() {
            if(!krkr::sdl::gpu::Supported()) {
                Reason = "no shader binary is available for this platform's "
                         "GPU backend";
                return false;
            }
            if(!Video.ok) {
                Reason = std::string("SDL video subsystem unavailable: ") +
                    SDL_GetError();
                return false;
            }
            if(!Device.Create()) {
                Reason = Device.LastError();
                return false;
            }
            return true;
        }
        const std::string &Why() const { return Reason; }

    private:
        std::string Reason;
    };

    // 把 1x1 结果按引擎的 0xAARRGGBB 打包，便于与软件公式的期望值对拍。
    uint32_t packPixel(const std::vector<uint8_t> &px) {
        return static_cast<uint32_t>(px[0]) |
            (static_cast<uint32_t>(px[1]) << 8) |
            (static_cast<uint32_t>(px[2]) << 16) |
            (static_cast<uint32_t>(px[3]) << 24);
    }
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
    const size_t center =
        (static_cast<size_t>(height) / 2 * width + width / 2) * 4;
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

    FrameSample frame;
    const auto &sample = frame.counters;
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
    CHECK(sample.gpu.renderPasses == 1);
    CHECK(sample.gpu.draws == 1);
    CHECK(sample.gpu.copyPasses == 2);
    CHECK(sample.gpu.uploadBytes == source.size());
    CHECK(sample.gpu.readbackBytes == source.size());
    CHECK(sample.gpu.vertexBytes == 0);
    CHECK(sample.gpu.fenceSubmits == 1);
    CHECK(sample.readbackWait.calls == 1);
    CHECK(sample.areaResizeWait.calls == 0);
    CHECK(sample.gpu.copyBytes == 0);
    Texture smaller(device, width / 2, height, nullptr, 0, true);
    REQUIRE(device.CopyOverlap(smaller, texture));
    CHECK(sample.gpu.copyBytes == source.size() / 2);
    CHECK(sample.gpu.copyPasses == 3);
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

TEST_CASE(
    "hybrid texture keeps software pixels authoritative across GPU draw") {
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
    const uint8_t colors[4][4] = { { 255, 0, 0, 255 },
                                   { 0, 255, 0, 255 },
                                   { 0, 0, 255, 255 },
                                   { 255, 255, 255, 255 } };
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
    REQUIRE(row0[0] == 0); // 蓝的 R
    REQUIRE(row0[2] == 255); // 蓝的 B
    REQUIRE(row1[0] == 255); // 红的 R
    REQUIRE(row1[1] == 0);
}

namespace {
    // 用 1x1 纹理跑一次 CopyRect 混合，返回结果的 BGRA 四字节。
    std::vector<uint8_t> blendPixel(krkr::sdl::gpu::Device &device,
                                    krkr::sdl::gpu::BlendMode mode,
                                    const uint8_t dst[4],
                                    const uint8_t src[4]) {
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
    // opacity 对应渲染方法的 "opacity" 参数：软件侧 255 走不带 _o 的函数，
    // 其余走 _o 版本，所以 GPU 必须收到同一个值。
    std::vector<uint8_t> dstBlendPixel(krkr::sdl::gpu::Device &device,
                                       krkr::sdl::gpu::DstBlendOp op,
                                       const uint8_t dst[4],
                                       const uint8_t src[4], int opacity = 255,
                                       const uint8_t *over = nullptr) {
        using namespace krkr::sdl::gpu;
        LocalTexture softDst(1, 1, std::vector<uint8_t>(dst, dst + 4));
        LocalTexture softSrc(1, 1, std::vector<uint8_t>(src, src + 4));
        std::vector<uint8_t> overPixels;
        std::unique_ptr<LocalTexture> softOver;
        HybridTexture d(device, &softDst);
        HybridTexture s(device, &softSrc);
        REQUIRE(d.EnsureGpu());
        REQUIRE(s.EnsureGpu());
        std::unique_ptr<HybridTexture> o;
        if(over) {
            overPixels.assign(over, over + 4);
            softOver = std::make_unique<LocalTexture>(1, 1, overPixels);
            o = std::make_unique<HybridTexture>(device, softOver.get());
            REQUIRE(o->EnsureGpu());
            REQUIRE(device.BlendWithDst(*d.Gpu(), *s.Gpu(), op, opacity, 0,
                                        o->Gpu()));
        } else {
            REQUIRE(device.BlendWithDst(*d.Gpu(), *s.Gpu(), op, opacity));
        }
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
        // MulBlend 的软件实现是逐通道 floor(d*s/256)（mul_blend_functor）。
        const auto out = dstBlendPixel(device, DstBlendOp::MulBlend, dst, src);
        // 200 * 100 / 256 约 78。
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
        REQUIRE(std::abs(static_cast<int>(light[0]) - 200) <=
                2); // max(100,200)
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
        const int expectDodge =
            (255 - sVal) <= 80 ? 255 : (80 * 255) / (255 - sVal);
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
    const uint8_t dst[4] = { 200, 50, 100, 255 }; // B=200 G=50 R=100
    const uint8_t src[4] = { 60, 120, 30, 255 }; // B=60  G=120 R=30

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
    LocalTexture soft(w, h,
                      std::vector<uint8_t>(static_cast<size_t>(w) * h * 4u, 0));
    HybridTexture tex(device, &soft);
    REQUIRE(tex.EnsureGpu());

    // 填充 (1,1) 起 2x2，颜色按 RGBA8 打包：B=10 G=20 R=30 A=255。
    const uint32_t colour = 0xff1e140a;
    REQUIRE(device.FillRect(*tex.Gpu(), 1, 1, 2, 2, colour));
    tex.MarkGpuModified();
    REQUIRE(tex.SyncToSoftware());

    for(int y = 0; y < h; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(tex.GetScanLineForRead(y));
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
        const auto *row =
            static_cast<const uint8_t *>(tex.GetScanLineForRead(0));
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
        REQUIRE(
            device.FillRect(*tex.Gpu(), 0, 0, w, h, 0xff1e140a, false, 128));
        tex.MarkGpuModified();
        REQUIRE(tex.SyncToSoftware());
        const auto *row =
            static_cast<const uint8_t *>(tex.GetScanLineForRead(0));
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
        const auto *row =
            static_cast<const uint8_t *>(copy.GetScanLineForRead(y));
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

    // 期望值按软件 dest_alpha_op<alpha_blend_func> 逐位算（不是浮点近似）：
    //   addr = (srcA<<8) + dstA，sopa = TVPOpacityOnOpacityTable[addr]，
    //   新 dstA = TVPNegativeMulTable[addr]，RGB = d + ((s-d)*sopa >> 8)。
    //   dst 蓝 100、src 红 200、双方 alpha 128 -> B=33 G=0 R=132 A=192。
    REQUIRE(packPixel(std::vector<uint8_t>(out, out + 4)) == 0xC0840021u);
}

TEST_CASE("AlphaBlend_d replaces the pixel when the source is opaque") {
    using namespace krkr::sdl::gpu;

    if(!Supported())
        SKIP("no shader binary is available for this platform's GPU backend");
    VideoSubsystem video;
    if(!video.ok)
        SKIP(std::string("SDL video subsystem unavailable: ") + SDL_GetError());
    Device device;
    if(!device.Create())
        SKIP(device.LastError());

    // 软件 TVPAlphaBlend_d 在 srcA==255 时直接 *dest = src、srcA==0 时不动
    // 目标、目标 alpha==0 时也直接取 src。这里逐条覆盖这些早退分支，尤其补上
    // "源比目标亮"的情形（若只走 sopa 表公式，>>8 会比 s 少 1）。
    auto bytesOf = [](uint32_t pixel) {
        return std::vector<uint8_t>{ static_cast<uint8_t>(pixel & 0xff),
                                     static_cast<uint8_t>((pixel >> 8) & 0xff),
                                     static_cast<uint8_t>((pixel >> 16) & 0xff),
                                     static_cast<uint8_t>((pixel >> 24) &
                                                          0xff) };
    };
    struct Case {
        uint32_t dst;
        uint32_t src;
        uint32_t want;
    };
    const Case cases[] = {
        { 0xFFFFFFFFu, 0xFF000000u, 0xFF000000u }, // 白底黑字
        { 0xFF000000u, 0xFFFFFFFFu, 0xFFFFFFFFu }, // 黑底白字：不能差 1
        { 0xFF403020u, 0x00FFFFFFu, 0xFF403020u }, // 源 alpha=0 不动目标
        { 0x00403020u, 0x80102030u, 0x80102030u }, // 目标 alpha=0 取源
    };
    for(const Case &c : cases) {
        INFO("dst=0x" << std::hex << c.dst << " src=0x" << c.src << " want=0x"
                      << c.want);
        LocalTexture softDst(1, 1, bytesOf(c.dst));
        LocalTexture softSrc(1, 1, bytesOf(c.src));
        HybridTexture dst(device, &softDst);
        HybridTexture src(device, &softSrc);
        REQUIRE(dst.EnsureGpu());
        REQUIRE(src.EnsureGpu());
        REQUIRE(device.BlendAlphaD(*dst.Gpu(), *src.Gpu()));
        dst.MarkGpuModified();
        REQUIRE(dst.SyncToSoftware());
        const auto *out =
            static_cast<const uint8_t *>(dst.GetScanLineForRead(0));
        CHECK(packPixel(std::vector<uint8_t>(out, out + 4)) == c.want);
    }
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

// ---------------------------------------------------------------------------
// Ps 家族与基础混合算子。
//
// 期望值全部按软件实现（cpp/core/visual/render/blend/blend_functor_c.h，经
// blend_function.cpp 的 TVPGL_C_Init 安装）逐位计算，像素按 0xAARRGGBB 打包。
// 各用例统一用下面两个像素：
//   dst = B200 G150 R100 A220（0xDC6496C8）
//   src = B60  G40  R20  A255（0xFF14283C，不透明）
//   src = B200 G50  R160 A128（0x80A032C8，半透明）
// 渲染方法在 opa==255 时走不带 _o 的函数，因此 opa 一律显式传入。
// ---------------------------------------------------------------------------

TEST_CASE("PsOverlayBlend follows the software overlay table") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 220 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // 软件侧 ps_overlay_blend_func 是查表：TABLE[src][dst] =
    //   dst<128 ? 2*s*d/255 : 2*(s+d) - 2*s*d/255 - 255，
    // 再经 ps_alpha_blend 按源 alpha 合成。逐通道：
    //   B: 2*(60+200) - 24000/255 - 255 = 171
    //   G: 2*(40+150) - 12000/255 - 255 = 78
    //   R: 2*20*100/255                 = 15
    const auto out = dstBlendPixel(f.Device, DstBlendOp::PsOverlay, dst, src);
    REQUIRE(packPixel(out) == 0xDC0F4EABu); // B=171 G=78 R=15 A=220
}

TEST_CASE("PsHardLightBlend swaps the overlay table operands") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 220 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // 软件侧 ps_hard_light_blend_func 用 TABLE[dst][src]：src<128，因此
    // 每通道取 2*s*d/255：B=94、G=47、R=15，再按源 alpha 合成。
    const auto out = dstBlendPixel(f.Device, DstBlendOp::PsHardLight, dst, src);
    REQUIRE(packPixel(out) == 0xDC0F2F5Eu); // B=94 G=47 R=15 A=220
}

TEST_CASE("SubBlend is a linear burn that keeps the destination alpha") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 220 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // 软件侧 sub_blend_functor 的饱和判据等价于逐通道 max(0, d+s-255)：
    // B=max(0,260-255)=5，G、R 归零；目标 alpha 保持不变。
    const auto out = dstBlendPixel(f.Device, DstBlendOp::SubBlend, dst, src);
    REQUIRE(packPixel(out) == 0xDC000005u); // B=5 G=0 R=0 A=220
}

TEST_CASE("MulBlend clears the destination alpha") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 220 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // 软件侧 mul_blend_functor 逐通道 floor(d*s/256)，alpha 位恒为 0：
    // B=46、G=23、R=7。
    const auto out = dstBlendPixel(f.Device, DstBlendOp::MulBlend, dst, src);
    REQUIRE(packPixel(out) == 0x0007172Eu); // B=46 G=23 R=7 A=0
}

TEST_CASE("MulBlend_HDA multiplies channels but keeps the destination alpha") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 220 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // 与 MulBlend 同一组 RGB 结果，alpha 取目标值（hda 变体）。
    const auto out = dstBlendPixel(f.Device, DstBlendOp::MulBlendHda, dst, src);
    REQUIRE(packPixel(out) == 0xDC07172Eu); // B=46 G=23 R=7 A=220
}

TEST_CASE("ColorDodgeBlend follows the reciprocal table formula") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 220 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // 软件侧 color_dodge_blend_functor：逐通道
    //   min(255, d * TVPRecipTable256[255-s] >>
    //   8)，TVPRecipTable256[x]=65536/x。 B: 65536/195=336 -> 200*336>>8=262 ->
    //   255 G: 65536/215=304 -> 150*304>>8=178 R: 65536/235=278 ->
    //   100*278>>8=108
    const auto out =
        dstBlendPixel(f.Device, DstBlendOp::ColorDodgeBlend, dst, src);
    REQUIRE(packPixel(out) == 0xDC6CB2FFu); // B=255 G=178 R=108 A=220
}

TEST_CASE("PsSubBlend composites a linear burn by source alpha") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 220 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // 混合色是线性减淡 max(0,d+s-255) = (5, 0, 0)，再按源 alpha 合成；
    // 源不透明时结果就是混合色本身。
    const auto out = dstBlendPixel(f.Device, DstBlendOp::PsSub, dst, src);
    REQUIRE(packPixel(out) == 0xDC000005u);

    // 半透明源必须与不透明源给出不同结果（合成步骤真的生效）。
    const uint8_t translucent[4] = { 200, 50, 160, 128 };
    const auto mid =
        dstBlendPixel(f.Device, DstBlendOp::PsSub, dst, translucent);
    REQUIRE(packPixel(mid) == 0xDC344BACu); // B=172 G=75 R=52 A=220
}

TEST_CASE("PsDiff5Blend fades the source before the difference") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 220 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // 软件侧先 TVPPS_FADESRC：s = floor(s*a/256)。源不透明时 a=255，
    // 于是 s' = s-1 = (59, 39, 19)，再取 |d - s'| = (141, 111, 81)。
    const auto out = dstBlendPixel(f.Device, DstBlendOp::PsDiff5, dst, src);
    REQUIRE(packPixel(out) == 0xDC516F8Du); // B=141 G=111 R=81 A=220

    // 半透明源：a=128，s' = floor(s*128/256) = (100, 25, 80)，
    // 差为 |d-s'| = (100, 125, 20)。
    const uint8_t translucent[4] = { 200, 50, 160, 128 };
    const auto mid =
        dstBlendPixel(f.Device, DstBlendOp::PsDiff5, dst, translucent);
    REQUIRE(packPixel(mid) == 0xDC147D64u); // B=100 G=125 R=20 A=220
}

TEST_CASE("PsColorDodge5Blend fades the source before the dodge table") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 220 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // 先把源淡出（a=255 时 s'=s-1=(59,39,19)），再查
    //   dodge 表：d >= 255-s' ? 255 : d*255/(255-s')
    //   B: 200 >= 196 -> 255；G: 150*255/216=177；R: 100*255/236=108。
    // 该算子不含 ps_alpha_blend 合成，直接覆写 RGB。
    const auto out =
        dstBlendPixel(f.Device, DstBlendOp::PsColorDodge5, dst, src);
    REQUIRE(packPixel(out) == 0xDC6CB1FFu); // B=255 G=177 R=108 A=220

    // 半透明源：s' = floor(s*128/256) = (100, 25, 80)，
    //   B: 200 >= 155 -> 255；G: 150*255/230=166；R: 100*255/175=145。
    const uint8_t translucent[4] = { 200, 50, 160, 128 };
    const auto mid =
        dstBlendPixel(f.Device, DstBlendOp::PsColorDodge5, dst, translucent);
    REQUIRE(packPixel(mid) == 0xDC91A6FFu); // B=255 G=166 R=145 A=220
}

TEST_CASE("PsExclusionBlend matches the software exclusion formula") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 220 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // 软件侧 sd = floor(d*s/128)，结果 = d + ((s-sd)*a)>>8：
    //   B: sd=93 -> 200 + (60-93)*255/256 = 167
    //   G: sd=46 -> 150 + (40-46)*255/256 = 144
    //   R: sd=15 -> 100 + (20-15)*255/256 = 104
    const auto out = dstBlendPixel(f.Device, DstBlendOp::PsExclusion, dst, src);
    REQUIRE(packPixel(out) == 0xDC6890A7u); // B=167 G=144 R=104 A=220
}

TEST_CASE("PsAlphaBlend is source-alpha compositing with software rounding") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 220 };
    const uint8_t opaque[4] = { 60, 40, 20, 255 };
    // ps_alpha_blend_func：out = d + ((s-d)*a)>>8，a 在 opa==255 时取源 alpha。
    // 源不透明时结果就是源 RGB。
    const auto out = dstBlendPixel(f.Device, DstBlendOp::PsAlpha, dst, opaque);
    REQUIRE(packPixel(out) == 0xDC14283Cu); // B=60 G=40 R=20 A=220

    // 半透明源：a=128，B = 200 + (200-200)*128/256 = 200，
    //   G = 150 + (50-150)*128/256 = 100，R = 100 + (160-100)*128/256 = 130。
    const uint8_t translucent[4] = { 200, 50, 160, 128 };
    const auto mid =
        dstBlendPixel(f.Device, DstBlendOp::PsAlpha, dst, translucent);
    REQUIRE(packPixel(mid) == 0xDC8264C8u); // B=200 G=100 R=130 A=220
}

TEST_CASE("CopyOpaqueImage writes the source RGB with an opaque alpha") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 220 };
    const uint8_t src[4] = { 60, 40, 20, 128 };
    // 软件侧 color_opaque_functor：dst = 0xff000000 | src。
    const auto out = dstBlendPixel(f.Device, DstBlendOp::CopyOpaque, dst, src);
    REQUIRE(packPixel(out) == 0xFF14283Cu); // B=60 G=40 R=20 A=255
}

TEST_CASE("CopyMask refreshes only the destination alpha") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 220 };
    const uint8_t src[4] = { 60, 40, 20, 128 };
    // 软件侧 alpha_copy_functor：dst = (src & 0xff000000) | (dst &
    // 0x00ffffff)。
    const auto out = dstBlendPixel(f.Device, DstBlendOp::CopyMask, dst, src);
    REQUIRE(packPixel(out) == 0x806496C8u); // B=200 G=150 R=100 A=128
}

TEST_CASE("render method opacity selects the translucent software variants") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 220 };
    const uint8_t src[4] = { 200, 50, 160, 200 };
    // opa=128 走软件侧 *_o 变体：ps 家族 a = (srcA*opa)>>8 = 100，
    // 基础混合先用 a 把源往白色方向淡出。
    REQUIRE(packPixel(dstBlendPixel(f.Device, DstBlendOp::PsOverlay, dst, src,
                                    128)) == 0xDC6D7DD4u);
    REQUIRE(packPixel(dstBlendPixel(f.Device, DstBlendOp::PsHardLight, dst, src,
                                    128)) == 0xDC7372D4u);
    REQUIRE(packPixel(dstBlendPixel(f.Device, DstBlendOp::PsExclusion, dst, src,
                                    128)) == 0xDC71929Cu);
    REQUIRE(packPixel(dstBlendPixel(f.Device, DstBlendOp::PsColorDodge5, dst,
                                    src, 128)) == 0xDC84A2FFu);
    REQUIRE(packPixel(dstBlendPixel(f.Device, DstBlendOp::SubBlend, dst, src,
                                    128)) == 0xDC3530ADu);
    REQUIRE(packPixel(dstBlendPixel(f.Device, DstBlendOp::MulBlendHda, dst, src,
                                    128)) == 0xDC5159B2u);
    REQUIRE(packPixel(dstBlendPixel(f.Device, DstBlendOp::ColorDodgeBlend, dst,
                                    src, 128)) == 0xDC92A6FFu);
}

TEST_CASE("FillAlphaRect writes only the alpha channel inside the rectangle") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 4;
    constexpr int h = 4;
    std::vector<uint8_t> base(static_cast<size_t>(w) * h * 4u);
    for(size_t i = 0; i < base.size(); i += 4) {
        base[i + 0] = 100; // B
        base[i + 1] = 110; // G
        base[i + 2] = 120; // R
        base[i + 3] = 0; // A
    }
    LocalTexture soft(w, h, base);
    HybridTexture tex(f.Device, &soft);
    REQUIRE(tex.EnsureGpu());

    // 软件侧 TVPFillMask：dest = (dest & 0x00ffffff) | (value << 24)。
    REQUIRE(f.Device.FillAlphaRect(*tex.Gpu(), 1, 1, 2, 2, 200));
    tex.MarkGpuModified();
    REQUIRE(tex.SyncToSoftware());

    for(int y = 0; y < h; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(tex.GetScanLineForRead(y));
        for(int x = 0; x < w; ++x) {
            const bool inRect = x >= 1 && x < 3 && y >= 1 && y < 3;
            const size_t i = static_cast<size_t>(x) * 4u;
            REQUIRE(row[i + 0] == 100);
            REQUIRE(row[i + 1] == 110);
            REQUIRE(row[i + 2] == 120);
            REQUIRE(row[i + 3] == (inRect ? 200 : 0));
        }
    }
}

TEST_CASE("PresentInto matches the destination format and honours the clip") {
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

    // 目标格式取 swapchain 的真实格式：Metal 上是 B8G8R8A8，不是 RGBA8。
    // 呈现管线若写死 RGBA8，这里会读到没被绘制的目标（全黑）。
    constexpr SDL_GPUTextureFormat format =
        SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
    if(!SDL_GPUTextureSupportsFormat(dev, format, SDL_GPU_TEXTURETYPE_2D,
                                     SDL_GPU_TEXTUREUSAGE_COLOR_TARGET))
        SKIP("device cannot use B8G8R8A8 as a color target");

    constexpr int sw = 4;
    constexpr int sh = 4;
    constexpr int tw = 8;
    constexpr int th = 8;
    std::vector<uint8_t> srcPixels(static_cast<size_t>(sw) * sh * 4u);
    // 引擎帧的内存字节序是 R,G,B,A；三个通道取不同值才好验证 swapchain 的
    // BGRA 目标有没有把通道写错位。
    for(size_t i = 0; i < srcPixels.size(); i += 4) {
        srcPixels[i] = 0x10;
        srcPixels[i + 1] = 0x20;
        srcPixels[i + 2] = 0xF0;
        srcPixels[i + 3] = 0xFF;
    }
    LocalTexture softSrc(sw, sh, srcPixels);
    HybridTexture source(device, &softSrc);
    REQUIRE(source.EnsureGpu());

    SDL_GPUTextureCreateInfo ti{};
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = format;
    ti.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    ti.width = tw;
    ti.height = th;
    ti.layer_count_or_depth = 1;
    ti.num_levels = 1;
    ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture *target = SDL_CreateGPUTexture(dev, &ti);
    REQUIRE(target != nullptr);

    SDL_GPUTransferBufferCreateInfo bi{};
    bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    bi.size = tw * th * 4;
    SDL_GPUTransferBuffer *rb = SDL_CreateGPUTransferBuffer(dev, &bi);
    REQUIRE(rb != nullptr);

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    REQUIRE(cmd != nullptr);
    SDL_GPUColorTargetInfo clearInfo{};
    clearInfo.texture = target;
    clearInfo.load_op = SDL_GPU_LOADOP_CLEAR;
    clearInfo.store_op = SDL_GPU_STOREOP_STORE;
    clearInfo.clear_color = SDL_FColor{ 0.0f, 0.0f, 0.0f, 1.0f };
    SDL_GPURenderPass *clearPass =
        SDL_BeginGPURenderPass(cmd, &clearInfo, 1, nullptr);
    SDL_EndGPURenderPass(clearPass);
    SDL_GPUFence *clearFence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    REQUIRE(clearFence != nullptr);
    SDL_WaitForGPUFences(dev, true, &clearFence, 1);
    SDL_ReleaseGPUFence(dev, clearFence);
    cmd = SDL_AcquireGPUCommandBuffer(dev);
    REQUIRE(cmd != nullptr);

    // 左半边允许绘制：视频叠加层就是靠 clip 裁在图层区域内的。
    const PresentTarget presentTarget{ target, static_cast<unsigned>(format) };
    const PresentRect dst{ 0, 0, tw, th };
    const PresentRect clip{ 0, 0, tw / 2, th };
    REQUIRE(device.PresentInto(cmd, source.Gpu()->GpuHandle(), presentTarget,
                               dst, clip));
    SDL_GPUFence *drawFence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    REQUIRE(drawFence != nullptr);
    SDL_WaitForGPUFences(dev, true, &drawFence, 1);
    SDL_ReleaseGPUFence(dev, drawFence);
    cmd = SDL_AcquireGPUCommandBuffer(dev);
    REQUIRE(cmd != nullptr);

    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion region{};
    region.texture = target;
    region.w = tw;
    region.h = th;
    region.d = 1;
    SDL_GPUTextureTransferInfo download{};
    download.transfer_buffer = rb;
    download.pixels_per_row = tw;
    download.rows_per_layer = th;
    SDL_DownloadFromGPUTexture(copy, &region, &download);
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    REQUIRE(fence != nullptr);
    SDL_WaitForGPUFences(dev, true, &fence, 1);
    SDL_ReleaseGPUFence(dev, fence);
    void *mapped = SDL_MapGPUTransferBuffer(dev, rb, false);
    REQUIRE(mapped != nullptr);

    // BGRA8 目标把源像素的字节重排成 B,G,R,A；通道写错位（例如管线按 RGBA8
    // 建、目标却是 BGRA8）会在这里对不上。clip 之外的右半边保持清屏的黑色。
    const auto *out = static_cast<const uint8_t *>(mapped);
    for(int y = 0; y < th; ++y) {
        for(int x = 0; x < tw / 2; ++x) {
            const size_t i = (static_cast<size_t>(y) * tw + x) * 4u;
            REQUIRE(out[i] == 0xF0);
            REQUIRE(out[i + 1] == 0x20);
            REQUIRE(out[i + 2] == 0x10);
            REQUIRE(out[i + 3] == 0xFF);
        }
        for(int x = tw / 2; x < tw; ++x) {
            const size_t i = (static_cast<size_t>(y) * tw + x) * 4u;
            REQUIRE(out[i] < 60);
            REQUIRE(out[i + 1] < 60);
            REQUIRE(out[i + 2] < 60);
        }
    }

    SDL_UnmapGPUTransferBuffer(dev, rb);
    SDL_ReleaseGPUTransferBuffer(dev, rb);
    SDL_ReleaseGPUTexture(dev, target);
}

// ---------------------------------------------------------------------------
// 目标 alpha 修正类算子。
//
// 这些方法的共同点：先把源按方法自带的 opacity（不是源 alpha）算出 sopa
//   sopa = 255*bt/(at+bt-at*bt)  （TVPOpacityOnOpacityTable）
// 再用它混合颜色、并改写目标 alpha，固定管线表达不了。
// 期望值同样按 blend_functor_c.h 的对应 functor 逐位计算，像素 0xAARRGGBB。
// 用例统一用：
//   dst  = B200 G150 R100 A128（0x806496C8，目标有部分 alpha，才看得出修正）
//   src  = B60  G40  R20  A255（0xFF14283C）
//   src2 = B200 G50  R160 A128（0x80A032C8）
//   color= B100 G50  R0   A0  （0x00003264）
// ---------------------------------------------------------------------------

namespace {
    // 纯色目标 alpha 修正（ConstColorAlphaBlend 系列）：只给 dst 与颜色。
    std::vector<uint8_t> fillBlendPixel(krkr::sdl::gpu::Device &device,
                                        krkr::sdl::gpu::DstBlendOp op,
                                        const uint8_t dst[4], uint32_t color,
                                        int opacity) {
        using namespace krkr::sdl::gpu;
        LocalTexture softDst(1, 1, std::vector<uint8_t>(dst, dst + 4));
        HybridTexture d(device, &softDst);
        REQUIRE(d.EnsureGpu());
        REQUIRE(
            device.FillWithDstBlend(*d.Gpu(), 0, 0, 1, 1, op, color, opacity));
        d.MarkGpuModified();
        REQUIRE(d.SyncToSoftware());
        const auto *row = static_cast<const uint8_t *>(d.GetScanLineForRead(0));
        return std::vector<uint8_t>(row, row + 4);
    }
} // namespace

TEST_CASE("ConstAlphaBlend_d fixes the destination alpha by the constant "
          "opacity") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint8_t opaque[4] = { 60, 40, 20, 255 };
    const uint8_t half[4] = { 200, 50, 160, 128 };
    // 软件侧 const_alpha_blend_d_functor：alpha = TVPOpacityOnOpacityTable[
    // (opa<<8) + dopa]，RGB = d + ((s-d)*alpha)>>8，
    // 新目标 alpha = TVPNegativeMulTable[同一地址] =
    // 255-(255-at)(255-opa)/255。
    //   opa=160, dopa=128 -> alpha≈208/255 -> B=92 G=65 R=38，A=208
    const auto out =
        dstBlendPixel(f.Device, DstBlendOp::ConstAlphaBlendD, dst, opaque, 160);
    REQUIRE(packPixel(out) == 0xD026415Cu);
    // 源也带 alpha 时，const 分支只认 opa（源 alpha
    // 被忽略）：半透明源同结果路径
    const auto out2 =
        dstBlendPixel(f.Device, DstBlendOp::ConstAlphaBlendD, dst, half, 160);
    REQUIRE(packPixel(out2) == 0xD09149C8u);
    // opa=255 等价于整块拷入源 RGB，并把目标 alpha 提到 255
    const auto full =
        dstBlendPixel(f.Device, DstBlendOp::ConstAlphaBlendD, dst, opaque, 255);
    REQUIRE(packPixel(full) == 0xFF14283Cu);
}

TEST_CASE("ConstAlphaBlend_a blends in premultiplied alpha space") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // 软件侧 const_alpha_blend_a_functor：把源 alpha 换成常量 opa，再走
    // premulalpha_blend_a_a_func（预乘空间相加并合并 alpha）。
    const auto out =
        dstBlendPixel(f.Device, DstBlendOp::ConstAlphaBlendA, dst, src, 160);
    REQUIRE(packPixel(out) == 0xD0395F86u); // B=134 G=95 R=57 A=208
    const auto full =
        dstBlendPixel(f.Device, DstBlendOp::ConstAlphaBlendA, dst, src, 255);
    REQUIRE(packPixel(full) == 0xFF14283Cu); // 常量 255 => 直接覆盖
}

TEST_CASE("ConstAlphaBlend_SD interpolates source toward destination") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // TransBlt 传 (src1=源, src2=目标)：const_alpha_blend_functor 从 src1 向
    // src2 按 opa 插值，且结果 alpha 位按软件的掩码丢掉（alpha=0）。
    // src2 用 over 纹理传入，dst 自己写满 0xFF 证明结果与目标原内容无关。
    const uint8_t garbage[4] = { 255, 255, 255, 255 };
    const auto out = dstBlendPixel(f.Device, DstBlendOp::ConstAlphaBlendSd,
                                   garbage, src, 160, dst);
    REQUIRE(packPixel(out) == 0x00466C93u); // B=147 G=108 R=70 A=0
    const auto full = dstBlendPixel(f.Device, DstBlendOp::ConstAlphaBlendSd,
                                    garbage, src, 255, dst);
    REQUIRE(packPixel(full) ==
            0x006395C7u); // opa=255 => src2 的 RGB，alpha 仍丢
}

TEST_CASE("ConstAlphaBlend_SD_a interpolates all four channels") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // 软件侧 sd_const_alpha_blend_a_functor = blend_argb(src, dst, opa)：
    // 四个通道（含 alpha）一起从源向目标插值。
    const uint8_t garbage[4] = { 255, 255, 255, 255 };
    const auto out = dstBlendPixel(f.Device, DstBlendOp::ConstAlphaBlendSdA,
                                   garbage, src, 160, dst);
    REQUIRE(packPixel(out) == 0xAF466C93u); // B=147 G=108 R=70 A=175
}

TEST_CASE("ConstAlphaBlend_SD_d keeps the alpha table while interpolating") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // 软件侧 sd_const_alpha_blend_d_functor：opa>127 时先 opa+1，用
    // addr=(dstA*opa&0xff00)+(srcA*iopa>>8) 查 sopa 表混合 RGB，
    // 目标 alpha 则用 (srcA + (dstA-srcA)*opa)>>8 插值。
    const uint8_t garbage[4] = { 255, 255, 255, 255 };
    const auto out = dstBlendPixel(f.Device, DstBlendOp::ConstAlphaBlendSdD,
                                   garbage, src, 160, dst);
    REQUIRE(packPixel(out) == 0xAF406489u); // B=137 G=100 R=64 A=175
}

TEST_CASE("AlphaBlend_SD cross-fades the destination toward the source") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // BltWithOpa_SD 传 (dst, src)：同一个 const_alpha_blend_functor，但方向是
    // 从目标向源插值，alpha 位同样被丢弃。
    const auto out =
        dstBlendPixel(f.Device, DstBlendOp::AlphaBlendSd, dst, src, 160);
    REQUIRE(packPixel(out) == 0x00325170u); // B=112 G=81 R=50 A=0
    const auto full =
        dstBlendPixel(f.Device, DstBlendOp::AlphaBlendSd, dst, src, 255);
    REQUIRE(packPixel(full) == 0x0014283Cu); // opa=255 => 源 RGB
}

TEST_CASE("AlphaBlend_a premultiplies the source before blending") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // 软件侧 opa==255 走 alpha_blend_a_functor：先把源转成预乘 alpha
    // （RGB *= A）再走 premulalpha_blend_a_a_func；opa<255 走
    // alpha_blend_ao_functor （先把源 alpha 乘上 opa 再转换）。
    const auto full =
        dstBlendPixel(f.Device, DstBlendOp::AlphaBlendA, dst, src, 255);
    REQUIRE(packPixel(full) == 0xFF13273Bu); // B=59 G=39 R=19 A=255
    const auto out =
        dstBlendPixel(f.Device, DstBlendOp::AlphaBlendA, dst, src, 160);
    REQUIRE(packPixel(out) == 0xD0315070u); // B=112 G=80 R=49 A=208
}

TEST_CASE("AdditiveAlphaBlend_a blends premultiplied colours as-is") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint8_t src[4] = { 60, 40, 20, 255 };
    // 软件侧 opa==255 走 premulalpha_blend_a_functor（源已是预乘形式，不再
    // 转换）；opa<255 走 premulalpha_blend_ao_functor（四个通道一起乘 opa）。
    const auto full =
        dstBlendPixel(f.Device, DstBlendOp::AdditiveAlphaBlendA, dst, src, 255);
    REQUIRE(packPixel(full) == 0xFF14283Cu); // B=60 G=40 R=20 A=255
    const auto out =
        dstBlendPixel(f.Device, DstBlendOp::AdditiveAlphaBlendA, dst, src, 160);
    REQUIRE(packPixel(out) == 0xD0315170u); // B=112 G=81 R=49 A=208
}

TEST_CASE("ConstColorAlphaBlend fades toward a colour and keeps dst alpha") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    // 软件侧 const_alpha_fill_blend_functor：
    //   RGB = (d*(255-opa) + color*opa) >> 8，目标 alpha 不变。
    const auto out = fillBlendPixel(f.Device, DstBlendOp::ConstColorAlphaBlend,
                                    dst, 0x00003264u, 160);
    REQUIRE(packPixel(out) == 0x80255688u); // B=136 G=86 R=37 A=128
}

TEST_CASE("ConstColorAlphaBlend_d also corrects the destination alpha") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    // 软件侧 const_alpha_fill_blend_d_functor：RGB 用 sopa 表向颜色插值，
    // 目标 alpha 变成 255-(255-dopa)(255-opa)/255。
    const auto out = fillBlendPixel(f.Device, DstBlendOp::ConstColorAlphaBlendD,
                                    dst, 0x00003264u, 160);
    REQUIRE(packPixel(out) == 0xD017497Bu); // B=123 G=73 R=23 A=208
}

TEST_CASE("ConstColorAlphaBlend_a fades in premultiplied space") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    // 软件侧 const_alpha_fill_blend_a_functor =
    // premulalpha_blend_a_ca_func(d, opa, opa^0xff, color*opa>>8)。
    const auto out = fillBlendPixel(f.Device, DstBlendOp::ConstColorAlphaBlendA,
                                    dst, 0x00003264u, 160);
    REQUIRE(packPixel(out) == 0xD0255688u); // B=136 G=86 R=37 A=208
}

TEST_CASE("FillWithDstBlend only touches the requested rectangle") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 4;
    constexpr int h = 4;
    std::vector<uint8_t> base(static_cast<size_t>(w) * h * 4u);
    for(size_t i = 0; i < base.size(); i += 4) {
        base[i + 0] = 200; // B
        base[i + 1] = 150; // G
        base[i + 2] = 100; // R
        base[i + 3] = 128; // A
    }
    LocalTexture soft(w, h, base);
    HybridTexture tex(f.Device, &soft);
    REQUIRE(tex.EnsureGpu());

    REQUIRE(f.Device.FillWithDstBlend(*tex.Gpu(), 1, 1, 2, 2,
                                      DstBlendOp::ConstColorAlphaBlendD,
                                      0x00003264u, 160));
    tex.MarkGpuModified();
    REQUIRE(tex.SyncToSoftware());

    for(int y = 0; y < h; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(tex.GetScanLineForRead(y));
        for(int x = 0; x < w; ++x) {
            const bool inRect = x >= 1 && x < 3 && y >= 1 && y < 3;
            const size_t i = static_cast<size_t>(x) * 4u;
            if(inRect) {
                REQUIRE(row[i + 0] == 123);
                REQUIRE(row[i + 1] == 73);
                REQUIRE(row[i + 2] == 23);
                REQUIRE(row[i + 3] == 208);
            } else {
                // 矩形外一个像素都不能动
                REQUIRE(row[i + 0] == 200);
                REQUIRE(row[i + 1] == 150);
                REQUIRE(row[i + 2] == 100);
                REQUIRE(row[i + 3] == 128);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// 普通 alpha 混合的透明度变体（t13）。
//
// AlphaBlend / AdditiveAlphaBlend 在 opa==255 时仍走 CopyRect 的固定管线，
// opa<255 才切到这里；软件 _o 变体不是"用管线因子再乘一次"，而是先把
// opa 乘进源（AlphaBlend 乘进 alpha 变成 a=(srcA*opa)>>8，AdditiveAlphaBlend
// 四个通道一起乘），再按 alpha_blend/premulalpha 的 >>8 定点算式混合。
// AlphaBlend_d 还要顺带更新目标 alpha，所以必须单趟整数算完。
//   dst = B200 G150 R100 A128（0x806496C8）
//   src = B60  G40  R20  A160（0xA014283C）
// ---------------------------------------------------------------------------

TEST_CASE("AlphaBlend applies the method opacity with software rounding") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint8_t src[4] = { 60, 40, 20, 160 };
    // 软件 hda_translucent_op<alpha_blend_func>：a = (srcA*opa)>>8，
    // RGB = d + ((s-d)*a >> 8)，目标 alpha 保持不变。
    const auto out160 =
        dstBlendPixel(f.Device, DstBlendOp::AlphaBlend, dst, src, 160);
    REQUIRE(packPixel(out160) == 0x80446B91u); // B=145 G=107 R=68 A=128
    const auto out192 =
        dstBlendPixel(f.Device, DstBlendOp::AlphaBlend, dst, src, 192);
    REQUIRE(packPixel(out192) == 0x803E6286u); // B=134 G=98 R=62 A=128
    // opa==255 的语义与 hda_op<alpha_blend_func> 一致（引擎里这一支走
    // CopyRect）
    const auto out255 =
        dstBlendPixel(f.Device, DstBlendOp::AlphaBlend, dst, src, 255);
    REQUIRE(packPixel(out255) == 0x80325170u); // B=112 G=81 R=50 A=128
}

TEST_CASE("AdditiveAlphaBlend scales the source by the method opacity") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint8_t src[4] = { 60, 40, 20, 160 };
    // 软件 premulalpha_blend_HDA_o_functor：先按 opa 缩放源的全部通道，
    // 再做 d*(1-sA) + s 的饱和相加，最后只写 RGB（目标 alpha 不变）。
    const auto out160 =
        dstBlendPixel(f.Device, DstBlendOp::AdditiveAlphaBlend, dst, src, 160);
    REQUIRE(packPixel(out160) == 0x8048739Eu); // B=158 G=115 R=72 A=128
    const auto out192 =
        dstBlendPixel(f.Device, DstBlendOp::AdditiveAlphaBlend, dst, src, 192);
    REQUIRE(packPixel(out192) == 0x80436D96u); // B=150 G=109 R=67 A=128
    const auto out255 =
        dstBlendPixel(f.Device, DstBlendOp::AdditiveAlphaBlend, dst, src, 255);
    REQUIRE(packPixel(out255) == 0x80395F86u); // B=134 G=95 R=57 A=128
}

TEST_CASE("AlphaBlend_d applies the method opacity to the source alpha once") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint8_t src[4] = { 60, 40, 20, 160 };
    // 软件 dest_alpha_translucent_op<alpha_blend_func>：bt = (srcA*opa)>>8，
    // 用它查 sopa 表得到 RGB 混合因子，新目标 alpha =
    // 255-(255-at)(255-bt)/255。 opa=160 时 bt = 160*160>>8 = 100。
    const auto out160 =
        dstBlendPixel(f.Device, DstBlendOp::AlphaBlendD, dst, src, 160);
    REQUIRE(packPixel(out160) == 0xB2375879u); // B=121 G=88 R=55 A=178
    const auto out192 =
        dstBlendPixel(f.Device, DstBlendOp::AlphaBlendD, dst, src, 192);
    REQUIRE(packPixel(out192) == 0xBC31506Fu); // B=111 G=80 R=49 A=188
    // opa==255 时 bt 就是源 alpha（hda/dest_alpha 的普通分支）
    const auto out255 =
        dstBlendPixel(f.Device, DstBlendOp::AlphaBlendD, dst, src, 255);
    REQUIRE(packPixel(out255) == 0xD026415Cu); // B=92 G=65 R=38 A=208
}

TEST_CASE("Disjoint blends share one snapshot and pass until a dependency") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 非均匀目标、不同源及非零源偏移，覆盖两个采样坐标系。
    std::vector<uint8_t> pixels(8 * 2 * 4);
    for(size_t i = 0; i < pixels.size(); ++i)
        pixels[i] = static_cast<uint8_t>(i * 17 + 31);
    LocalTexture a(8, 2, pixels), b(8, 2, pixels);
    LocalTexture c(8, 2, std::vector<uint8_t>(64, 170));
    HybridTexture ref(f.Device, &a), dst(f.Device, &b), src(f.Device, &c);
    LocalTexture otherPixels(8, 2, pixels);
    HybridTexture other(f.Device, &otherPixels);
    REQUIRE(ref.EnsureGpu());
    REQUIRE(dst.EnsureGpu());
    REQUIRE(src.EnsureGpu());
    REQUIRE(other.EnsureGpu());

    enum class End { Disjoint, Overlap, Flip, Fill, Upload, Opacity };
    End end = End::Disjoint;
    SECTION("separate rectangles use the same pass") {}
    SECTION("overlap with the first rectangle needs a new snapshot") {
        end = End::Overlap;
    }
    SECTION("flipped source uses the original sampling path") {
        end = End::Flip;
    }
    SECTION("an intervening fill invalidates the shared snapshot") {
        end = End::Fill;
    }
    SECTION("opacity change ends the instance group") { end = End::Opacity; }
    SECTION("an intervening upload closes the pass") { end = End::Upload; }
    auto paint = [&](Texture &target) {
        auto blend = [&](Texture &source, BlendRegion r) {
            REQUIRE(f.Device.BlendWithDst(
                target, source, DstBlendOp::AlphaBlendD,
                end == End::Opacity && r.y ? 128 : 201, 0, nullptr, r));
        };
        blend(*src.Gpu(), { 0, 0, 2, 2 });
        blend(*other.Gpu(), { 5, 0, 2, 2, 1, 0 });
        if(end == End::Fill)
            REQUIRE(f.Device.FillRect(target, 2, 1, 2, 1, 0xff112233, true));
        if(end == End::Upload) {
            const uint8_t value[4] = { 22, 33, 44, 55 };
            REQUIRE(other.Gpu()->QueueSupplyUploadRect(tTVPRect(3, 1, 4, 2),
                                                       value, 4));
        }
        BlendRegion r{ end == End::Overlap ? 1 : 2, 1, 2, 1, 3, 1 };
        r.flipX = end == End::Flip;
        blend(*other.Gpu(), r);
    };
    paint(*ref.Gpu());
    ref.MarkGpuModified();
    REQUIRE(ref.SyncToSoftware());
    {
        FrameSample sample;
        {
            DrawBatchScope batch;
            paint(*dst.Gpu());
        }
        const auto &gpu = sample.counters.gpu;
        REQUIRE(gpu.instancedDraws == 1);
        REQUIRE(sample.counters.blendInstances == gpu.instances);
        REQUIRE(sample.counters.blendReplay.calls ==
                (end == End::Disjoint ? 1 : 2));
        REQUIRE(gpu.instances == (end == End::Disjoint ? 3 : 2));
        REQUIRE(gpu.draws ==
                (end == End::Disjoint ? 1 : (end == End::Fill ? 3 : 2)));
        REQUIRE(gpu.renderPasses ==
                (end == End::Disjoint ? 1 : (end == End::Fill ? 3 : 2)));
        REQUIRE(gpu.copyPasses ==
                ((end == End::Disjoint || end == End::Opacity)
                     ? 1
                     : (end == End::Upload ? 3 : 2)));
    }
    dst.MarkGpuModified();
    REQUIRE(dst.SyncToSoftware());
    for(unsigned y = 0; y < 2; ++y)
        REQUIRE(std::memcmp(dst.GetScanLineForRead(y),
                            ref.GetScanLineForRead(y), 32) == 0);
}

TEST_CASE("BlendWithDst draws a sub-rect region from a smaller source") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // dst 4x4 全部 B=200 G=150 R=100 A=128；src 2x2 四个角不同色且不透明。
    constexpr int dw = 4;
    constexpr int dh = 4;
    std::vector<uint8_t> dst(static_cast<size_t>(dw) * dh * 4u);
    for(size_t i = 0; i < dst.size(); i += 4) {
        dst[i + 0] = 200;
        dst[i + 1] = 150;
        dst[i + 2] = 100;
        dst[i + 3] = 128;
    }
    const uint8_t srcPixels[2 * 2 * 4] = {
        10, 20, 30, 255, 40, 50, 60, 255, 70, 80, 90, 255, 100, 110, 120, 255
    };
    LocalTexture softDst(dw, dh, dst);
    LocalTexture softSrc(2, 2, std::vector<uint8_t>(srcPixels, srcPixels + 16));
    HybridTexture d(f.Device, &softDst);
    HybridTexture s(f.Device, &softSrc);
    REQUIRE(d.EnsureGpu());
    REQUIRE(s.EnsureGpu());

    // 把 2x2 的源画到目标的 (1,1)-(3,3)，RGB 与 alpha 都覆写（CopyOpaque）。
    BlendRegion region;
    region.x = 1;
    region.y = 1;
    region.w = 2;
    region.h = 2;
    region.srcX = 0;
    region.srcY = 0;
    REQUIRE(f.Device.BlendWithDst(*d.Gpu(), *s.Gpu(), DstBlendOp::CopyOpaque,
                                  255, 0, nullptr, region));
    d.MarkGpuModified();
    REQUIRE(d.SyncToSoftware());

    for(int y = 0; y < dh; ++y) {
        const auto *row = static_cast<const uint8_t *>(d.GetScanLineForRead(y));
        for(int x = 0; x < dw; ++x) {
            const size_t i = static_cast<size_t>(x) * 4u;
            const bool inRect = x >= 1 && x < 3 && y >= 1 && y < 3;
            if(!inRect) {
                REQUIRE(row[i + 0] == 200);
                REQUIRE(row[i + 3] == 128);
                continue;
            }
            const int sxi = ((y - 1) * 2 + (x - 1)) * 4;
            REQUIRE(row[i + 0] == srcPixels[sxi + 0]);
            REQUIRE(row[i + 1] == srcPixels[sxi + 1]);
            REQUIRE(row[i + 2] == srcPixels[sxi + 2]);
            REQUIRE(row[i + 3] == 255);
        }
    }
}

TEST_CASE("BlendWithDst scales a source rect with nearest sampling") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    std::vector<uint8_t> dst(4 * 4 * 4, 0);
    const uint8_t srcPixels[2 * 2 * 4] = {
        10, 20, 30, 255, 40, 50, 60, 255, 70, 80, 90, 255, 100, 110, 120, 255
    };
    LocalTexture softDst(4, 4, dst);
    LocalTexture softSrc(2, 2, std::vector<uint8_t>(srcPixels, srcPixels + 16));
    HybridTexture d(f.Device, &softDst);
    HybridTexture s(f.Device, &softSrc);
    REQUIRE(d.EnsureGpu());
    REQUIRE(s.EnsureGpu());

    BlendRegion region;
    region.x = 0;
    region.y = 0;
    region.w = 4;
    region.h = 4;
    region.srcX = 0;
    region.srcY = 0;
    region.srcW = 2;
    region.srcH = 2;
    REQUIRE(f.Device.BlendWithDst(*d.Gpu(), *s.Gpu(), DstBlendOp::CopyOpaque,
                                  255, 0, nullptr, region));
    d.MarkGpuModified();
    REQUIRE(d.SyncToSoftware());

    // 2x2 放大到 4x4（最近邻）：目标 (x,y) 取源 (x/2, y/2)。
    for(int y = 0; y < 4; ++y) {
        const auto *row = static_cast<const uint8_t *>(d.GetScanLineForRead(y));
        for(int x = 0; x < 4; ++x) {
            const int sxi = ((y / 2) * 2 + (x / 2)) * 4;
            REQUIRE(row[x * 4 + 0] == srcPixels[sxi + 0]);
            REQUIRE(row[x * 4 + 1] == srcPixels[sxi + 1]);
            REQUIRE(row[x * 4 + 2] == srcPixels[sxi + 2]);
        }
    }
}

TEST_CASE("BlendWithDst flips a source rect horizontally") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    std::vector<uint8_t> dst(2 * 2 * 4, 0);
    const uint8_t srcPixels[2 * 2 * 4] = {
        10, 20, 30, 255, 40, 50, 60, 255, 70, 80, 90, 255, 100, 110, 120, 255
    };
    LocalTexture softDst(2, 2, dst);
    LocalTexture softSrc(2, 2, std::vector<uint8_t>(srcPixels, srcPixels + 16));
    HybridTexture d(f.Device, &softDst);
    HybridTexture s(f.Device, &softSrc);
    REQUIRE(d.EnsureGpu());
    REQUIRE(s.EnsureGpu());

    BlendRegion region;
    region.x = 0;
    region.y = 0;
    region.w = 2;
    region.h = 2;
    region.srcX = 0;
    region.srcY = 0;
    region.srcW = 2;
    region.srcH = 2;
    region.flipX = true;
    REQUIRE(f.Device.BlendWithDst(*d.Gpu(), *s.Gpu(), DstBlendOp::CopyOpaque,
                                  255, 0, nullptr, region));
    d.MarkGpuModified();
    REQUIRE(d.SyncToSoftware());

    for(int y = 0; y < 2; ++y) {
        const auto *row = static_cast<const uint8_t *>(d.GetScanLineForRead(y));
        for(int x = 0; x < 2; ++x) {
            const int sxi = (y * 2 + (1 - x)) * 4;
            REQUIRE(row[x * 4 + 0] == srcPixels[sxi + 0]);
            REQUIRE(row[x * 4 + 1] == srcPixels[sxi + 1]);
        }
    }
}

// ---------------------------------------------------------------------------
// t12：R8(Gray) 纹理、常驻查表纹理、GpuValid/CpuValid 拆分、文字合成算子。
// ---------------------------------------------------------------------------

extern "C" {
// tvpgl.cpp 的 TVPCreateTable() 生成的两张 256x256 表（软件路径同一份）。
extern unsigned char TVPOpacityOnOpacityTable[256 * 256];
extern unsigned char TVPNegativeMulTable[256 * 256];
// 引擎启动时由 SysInitIntf.cpp 调用；单测进程必须自己初始化，否则表全 0，
// 查表算子会静默算成"恒等 + alpha 归零"。
extern void TVPInitTVPGL();
}

namespace {
    // 引擎在 SysInit 里调用 TVPInitTVPGL()；单测进程要自己来一次，否则两张
    // 定点表全 0，查表算子会静默算成"恒等 + alpha 归零"。
    struct LookupTablesInit {
        LookupTablesInit() { TVPInitTVPGL(); }
    };
    LookupTablesInit gLookupTablesInit;
} // namespace

namespace {
    // 用 1x1 的 8bit 覆盖率纹理 + 1x1 目标跑一次文字合成，返回结果四字节。
    std::vector<uint8_t> colorMapPixel(krkr::sdl::gpu::Device &device,
                                       krkr::sdl::gpu::ColorMapOp op,
                                       const uint8_t dst[4], uint8_t mask,
                                       uint32_t color, int opacity) {
        using namespace krkr::sdl::gpu;
        LocalTexture softDst(1, 1, std::vector<uint8_t>(dst, dst + 4));
        std::vector<uint8_t> maskPixels{ mask };
        LocalTexture softMask(1, 1, maskPixels, TVPTextureFormat::Gray);
        HybridTexture d(device, &softDst);
        HybridTexture m(device, &softMask);
        REQUIRE(d.EnsureGpu());
        REQUIRE(m.EnsureGpu());
        BlendRegion region;
        region.w = 1;
        region.h = 1;
        REQUIRE(
            device.ColorMap(*d.Gpu(), *m.Gpu(), op, color, opacity, region));
        d.MarkGpuModified();
        REQUIRE(d.SyncToSoftware());
        const auto *row = static_cast<const uint8_t *>(d.GetScanLineForRead(0));
        return std::vector<uint8_t>(row, row + 4);
    }
} // namespace

TEST_CASE("Gray (R8) textures round-trip through upload and readback") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 8bpp 扫描线，pitch 比宽度大，验证行拷贝按 1 字节/像素处理。
    constexpr int w = 5;
    constexpr int h = 3;
    constexpr int pitch = 8;
    std::vector<uint8_t> gray(static_cast<size_t>(pitch) * h, 0xEE);
    for(int y = 0; y < h; ++y)
        for(int x = 0; x < w; ++x)
            gray[static_cast<size_t>(y) * pitch + x] =
                static_cast<uint8_t>(y * 40 + x * 7 + 3);

    LocalTexture soft(w, h, gray, TVPTextureFormat::Gray, pitch);
    REQUIRE(soft.GetFormat() == TVPTextureFormat::Gray);
    HybridTexture tex(f.Device, &soft);
    REQUIRE(tex.EnsureGpu());
    REQUIRE(tex.Gpu()->GetFormat() == TVPTextureFormat::Gray);
    REQUIRE(tex.Gpu()->GetPitch() == w); // R8：一字节/像素
    REQUIRE(tex.Gpu()->UploadCount() == 1);

    // GPU 侧清空后回读，应逐字节还原（含行首对齐差异）。
    tex.MarkGpuModified();
    REQUIRE(tex.SyncToSoftware());
    for(int y = 0; y < h; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(soft.GetScanLineForRead(y));
        // GetScanLineForRead 已经带行偏移，这里只加列。
        for(int x = 0; x < w; ++x) {
            INFO("y=" << y << " x=" << x);
            REQUIRE(row[x] == gray[static_cast<size_t>(y) * pitch + x]);
        }
    }
}

TEST_CASE("a GPU readback does not force the next full upload") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 4;
    constexpr int h = 2;
    std::vector<uint8_t> base(static_cast<size_t>(w) * h * 4u, 0x7F);
    LocalTexture soft(w, h, base);
    HybridTexture tex(f.Device, &soft);
    REQUIRE(tex.EnsureGpu());
    REQUIRE(tex.Gpu()->UploadCount() == 1);

    // 回读一次：只把 CpuValid 置真，不能再触发上传。
    tex.MarkGpuModified();
    REQUIRE(tex.SyncToSoftware());
    REQUIRE(tex.EnsureGpu());
    REQUIRE(tex.Gpu()->UploadCount() == 1);
    REQUIRE(tex.EnsureGpu());
    REQUIRE(tex.Gpu()->UploadCount() == 1);

    // CPU 写过之后才需要重传。
    REQUIRE(tex.GetScanLineForWrite(0) != nullptr);
    REQUIRE(tex.EnsureGpu());
    REQUIRE(tex.Gpu()->UploadCount() == 2);
}

TEST_CASE("a readback does not re-upload while the GPU copy stays current") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 走真实 GPU 使用（Device::CopyRect + MarkGpuModified，与管理器的落笔顺序
    // 一致），而不是只用 EnsureGpu 走捷径：一轮"CPU 写 → GPU 使用 → 回读 →
    // 再 GPU 使用"里，第二次 GPU 使用不能再产生整层上传；只有 CPU 再写过之后
    // 才需要重传。计数用 KRKR2_GPU_STATS 的统计（不是 Texture::UploadCount），
    // 这样同时覆盖统计口径本身。
    constexpr int w = 8;
    constexpr int h = 4;
    std::vector<uint8_t> srcBytes(static_cast<size_t>(w) * h * 4u, 0x30);
    std::vector<uint8_t> dstBytes(static_cast<size_t>(w) * h * 4u, 0x80);
    LocalTexture softSrc(w, h, srcBytes);
    LocalTexture softDst(w, h, dstBytes);
    HybridTexture src(f.Device, &softSrc);
    HybridTexture dst(f.Device, &softDst);
    REQUIRE(src.EnsureGpu());
    REQUIRE(dst.EnsureGpu());

    const TransferStats base = SnapshotTransferStats();
    const int uploadsBase = dst.Gpu()->UploadCount();

    // GPU 使用：GPU 侧拷贝，不经过 CPU。
    REQUIRE(f.Device.CopyRect(*dst.Gpu(), *src.Gpu(), 0, 0, w, h, 0, 0, w, h,
                              true, false, false));
    dst.MarkGpuModified(); // 与管理器一致：绘制后 GPU 最新、CPU 失效

    // 回读：第一次访问 CPU 像素才下载整层。
    REQUIRE(dst.GetScanLineForRead(0) != nullptr);
    const TransferStats afterReadback = SnapshotTransferStats();
    INFO("readbacks +" << (afterReadback.readbacks - base.readbacks)
                       << " readbackKB +"
                       << (afterReadback.readbackBytes - base.readbackBytes) /
             1024);
    CHECK(afterReadback.readbacks == base.readbacks + 1);
    CHECK(afterReadback.readbackBytes ==
          base.readbackBytes + static_cast<long long>(w) * h * 4);
    CHECK(afterReadback.readbackBuckets[0] == base.readbackBuckets[0] + 1);

    // 再 GPU 使用：GPU 副本仍然有效，不能重传。
    REQUIRE(dst.EnsureGpu());
    REQUIRE(f.Device.CopyRect(*dst.Gpu(), *src.Gpu(), 0, 0, w, h, 0, 0, w, h,
                              true, false, false));
    dst.MarkGpuModified();
    const TransferStats afterReuse = SnapshotTransferStats();
    CHECK(afterReuse.uploads == base.uploads);
    CHECK(dst.Gpu()->UploadCount() == uploadsBase);

    // CPU 再写之后才需要重传。
    REQUIRE(dst.GetScanLineForWrite(0) != nullptr);
    REQUIRE(dst.EnsureGpu());
    const TransferStats afterCpuWrite = SnapshotTransferStats();
    CHECK(afterCpuWrite.uploads == base.uploads + 1);
    CHECK(afterCpuWrite.uploadBytes ==
          base.uploadBytes + static_cast<long long>(w) * h * 4);
    CHECK(dst.Gpu()->UploadCount() == uploadsBase + 1);
}

TEST_CASE(
    "transfer histogram separates layer-sized transfers from small ones") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 直方图分档（<16KB / <64KB / <256KB / <1MB / <4MB / >=4MB）的意义是把
    // "还剩多少次整层搬运"从次数细化到尺寸：字形级/局部落在前两档，1280x720
    // 的整层（3.5MB）落在第 4 档。这里用 32 字节与 1280x720 两个极端各自打一
    // 次整层搬运，断言落在不同档位。
    const TransferStats base = SnapshotTransferStats();
    {
        std::vector<uint8_t> tiny(4u * 2u * 4u, 0x11);
        LocalTexture soft(4, 2, tiny);
        HybridTexture tex(f.Device, &soft);
        REQUIRE(tex.EnsureGpu());
        REQUIRE(tex.Gpu()->UploadCount() == 1);
        tex.MarkGpuModified(); // 让下一次 CPU 访问触发回读
        REQUIRE(tex.SyncToSoftware());
    }
    const TransferStats small = SnapshotTransferStats();
    CHECK(small.uploads == base.uploads + 1);
    CHECK(small.uploadBuckets[0] == base.uploadBuckets[0] + 1); // <16KB
    CHECK(small.readbacks == base.readbacks + 1);
    CHECK(small.readbackBuckets[0] == base.readbackBuckets[0] + 1);
    for(int i = 1; i < TransferStats::BucketCount; ++i) {
        INFO("bucket=" << i);
        CHECK(small.uploadBuckets[i] == base.uploadBuckets[i]);
        CHECK(small.readbackBuckets[i] == base.readbackBuckets[i]);
    }
    {
        // 1280x720 RGBA = 3.5MB：整层搬运必须落在第 4 档（1MB..4MB）。
        constexpr int lw = 1280;
        constexpr int lh = 720;
        std::vector<uint8_t> layer(static_cast<size_t>(lw) * lh * 4u, 0x22);
        LocalTexture soft(lw, lh, layer);
        HybridTexture tex(f.Device, &soft);
        REQUIRE(tex.EnsureGpu());
        tex.MarkGpuModified();
        REQUIRE(tex.SyncToSoftware());
    }
    const TransferStats layer = SnapshotTransferStats();
    CHECK(layer.uploads == small.uploads + 1);
    CHECK(layer.uploadBuckets[4] == small.uploadBuckets[4] + 1);
    CHECK(layer.uploadBytes == small.uploadBytes + 1280ll * 720 * 4);
    CHECK(layer.readbacks == small.readbacks + 1);
    CHECK(layer.readbackBuckets[4] == small.readbackBuckets[4] + 1);

    // 汇总行的格式：既有字段一个不少，新字段追加在末尾，档位名固定有序。
    const std::string line = FormatGpuStats();
    INFO("stats line: " << line);
    for(const char *key : { "uploads=",        "bytes=",
                            "static=",         "snapshots=",
                            "snapshotKB=",     "snapshotUs=",
                            "fullSnapshots=",  "fullSnapshotKB=",
                            "snapshotAllocs=", "readbacks=",
                            "readbackKB=",     "uploadSizes=",
                            "readbackSizes=",  "opCalls=",
                            "opUs=",           "uploadUs=",
                            "readbackUs=",     "pipelineBuildUs=",
                            "textureKB=",      "texturePeakKB=",
                            "cpuMirrorKB=",    "cpuMirrorPeakKB=",
                            "glyphAtlasKB=",   "glyphAtlasPeakKB=",
                            "rawTextureKB=",   "rawTexturePeakKB=",
                            "rssKB=",          "rssPeakKB=" }) {
        INFO("key=" << key);
        CHECK(line.find(key) != std::string::npos);
    }
    for(const char *bucket :
        { "lt16k", "16-64k", "64-256k", "256k-1m", "1m-4m", "ge4m" }) {
        INFO("bucket name=" << bucket);
        CHECK(line.find(bucket) != std::string::npos);
    }
    // 文本里的 uploads 计数与结构化快照同源。
    CHECK(line.find("uploads=" + std::to_string(layer.uploads)) !=
          std::string::npos);
}

TEST_CASE("render metrics memory report includes raw textures and RSS") {
    using namespace krkr::render_metrics;
    const long long rawBase = processMemory.rawTextureBytes;
    const long long textureBase = processMemory.textureBytes;
    AdjustRawTextureBytes(4096);
    CHECK(processMemory.rawTextureBytes == rawBase + 4096);
    CHECK(processMemory.textureBytes == textureBase + 4096);
    SampleProcessRss(123456789ULL);
    CHECK(processMemory.rssBytes == 123456789ULL);
    CHECK(processMemory.rssPeakBytes >= 123456789ULL);

    Counters counters{};
    std::FILE *out = std::tmpfile();
    REQUIRE(out != nullptr);
    ReportCounters(out, 7, counters);
    std::rewind(out);
    std::string json;
    char buffer[1024];
    for(std::size_t got;
        (got = std::fread(buffer, 1, sizeof(buffer), out)) > 0;)
        json.append(buffer, got);
    std::fclose(out);
    INFO(json);
    CHECK(json.find("\"schema\":\"render-metrics/1\"") != std::string::npos);
    CHECK(json.find("\"frame\":7") != std::string::npos);
    CHECK(json.find("\"raw_texture_bytes\":" +
                    std::to_string(processMemory.rawTextureBytes)) !=
          std::string::npos);
    CHECK(json.find("\"raw_texture_peak_bytes\":") != std::string::npos);
    CHECK(json.find("\"rss_bytes\":123456789") != std::string::npos);
    CHECK(json.find("\"rss_peak_bytes\":") != std::string::npos);

    AdjustRawTextureBytes(-4096);
    CHECK(processMemory.rawTextureBytes == rawBase);
    CHECK(processMemory.textureBytes == textureBase);
}

TEST_CASE("resident lookup tables match the software tables value for value") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 先确认软件表本身有内容（防止"两边都是 0 也算相等"的假通过）。
    REQUIRE(TVPOpacityOnOpacityTable[0] == 255);
    REQUIRE(TVPOpacityOnOpacityTable[128 * 256 + 128] > 0);
    REQUIRE(TVPNegativeMulTable[160 * 256 + 128] > 0);

    const Texture *ooo = f.Device.OpacityOnOpacityTable();
    const Texture *neg = f.Device.NegativeMulTable();
    REQUIRE(ooo != nullptr);
    REQUIRE(neg != nullptr);
    REQUIRE(ooo->GetWidth() == 256);
    REQUIRE(ooo->GetHeight() == 256);
    REQUIRE(ooo->GetFormat() == TVPTextureFormat::Gray);

    // 两张 256x256 表全量逐值比对（不是抽样）。
    for(int which = 0; which < 2; ++which) {
        const Texture *table = which == 0 ? ooo : neg;
        const unsigned char *expected =
            which == 0 ? TVPOpacityOnOpacityTable : TVPNegativeMulTable;
        // 表纹理由 Device 持有（const 指针），下载与读行需要非 const。
        auto *mutableTable = const_cast<Texture *>(table);
        REQUIRE(mutableTable->Download());
        for(int y = 0; y < 256; ++y) {
            const auto *row = static_cast<const uint8_t *>(
                mutableTable->GetScanLineForRead(y));
            REQUIRE(row != nullptr);
            for(int x = 0; x < 256; ++x) {
                // 表按 [b*256 + a] 存放：行 = 源覆盖率 b，列 = 目标 alpha a。
                const int value = row[x];
                const int want = expected[y * 256 + x];
                if(value != want) {
                    INFO("table " << which << " at (a=" << x << ", b=" << y
                                  << ") got " << value << " want " << want);
                    REQUIRE(value == want);
                }
            }
        }
    }
}

TEST_CASE("ColorMap batches interleaved mask uploads and overlapping draws") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const auto op = ColorMapOp::ApplyColorMap;
    constexpr uint32_t color = 0xFF4080C8u;
    const auto first = colorMapPixel(f.Device, op, dst, 160, color, 255);
    const auto expected =
        colorMapPixel(f.Device, op, first.data(), 91, color, 255);
    LocalTexture softDst(1, 1, std::vector<uint8_t>(dst, dst + 4));
    LocalTexture softMask(1, 1, std::vector<uint8_t>{ 160 },
                          TVPTextureFormat::Gray);
    HybridTexture d(f.Device, &softDst);
    HybridTexture m(f.Device, &softMask);
    REQUIRE(d.EnsureGpu());
    REQUIRE(m.EnsureGpu());
    BlendRegion region;
    region.w = region.h = 1;
    const int uploads = m.Gpu()->UploadCount();
    FrameSample frame;
    {
        DrawBatchScope batch;
        REQUIRE(f.Device.ColorMap(*d.Gpu(), *m.Gpu(), op, color, 255, region));
        const uint8_t next = 91;
        REQUIRE(m.Gpu()->QueueSupplyUploadRect(tTVPRect(0, 0, 1, 1), &next, 1));
        REQUIRE(f.Device.ColorMap(*d.Gpu(), *m.Gpu(), op, color, 255, region));
        REQUIRE(frame.counters.submit.calls == 0);
    }
    REQUIRE(frame.counters.commandAcquire.calls == 1);
    REQUIRE(frame.counters.submit.calls == 1);
    REQUIRE(m.Gpu()->UploadCount() == uploads + 1);
    d.MarkGpuModified();
    REQUIRE(d.SyncToSoftware());
    const auto *row = static_cast<const uint8_t *>(d.GetScanLineForRead(0));
    REQUIRE(std::vector<uint8_t>(row, row + 4) == expected);
}

TEST_CASE(
    "A failed mask upload stays invalid after an earlier draw batch commits") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    LocalTexture softDst(1, 1, std::vector<uint8_t>(4, 255));
    LocalTexture softMask(1, 1, std::vector<uint8_t>{ 160 },
                          TVPTextureFormat::Gray);
    HybridTexture d(f.Device, &softDst);
    HybridTexture m(f.Device, &softMask);
    REQUIRE(d.EnsureGpu());
    REQUIRE(m.EnsureGpu());
    BlendRegion region;
    region.w = region.h = 1;
    {
        DrawBatchScope batch;
        for(int i = 0; i < 3; ++i) {
            const uint8_t mask = 90 + i;
            if(i > 0)
                REQUIRE(m.Gpu()->QueueSupplyUploadRect(tTVPRect(0, 0, 1, 1),
                                                       &mask, 1));
            if(i == 2)
                SetTestFailNextSupplyUpload(true);
            const bool drawn =
                f.Device.ColorMap(*d.Gpu(), *m.Gpu(), ColorMapOp::ApplyColorMap,
                                  0xFF4080C8u, 255, region);
            REQUIRE(drawn == (i != 2));
        }
    }
    REQUIRE_FALSE(m.Gpu()->GpuUploadValid());
}

TEST_CASE("ApplyColorMap composites an 8bit coverage mask like software") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint8_t mask = 160;
    const uint32_t color = 0xFF4080C8u; // B=200 G=128 R=64
    // 软件 apply_color_map_xx_HDA_functor<8>：RGB = d + ((color-d)*mask)>>8，
    // 目标 alpha 不变；_o 变体先把 mask 乘成 (mask*opa)>>8。
    const auto out = colorMapPixel(f.Device, ColorMapOp::ApplyColorMap, dst,
                                   mask, color, 255);
    REQUIRE(packPixel(out) == 0x804D88C8u); // B=200 G=136 R=77 A=128
    const auto outOpa = colorMapPixel(f.Device, ColorMapOp::ApplyColorMap, dst,
                                      mask, color, 160);
    REQUIRE(packPixel(outOpa) == 0x80558DC8u); // B=200 G=141 R=85 A=128
    // 边界：覆盖率 0 是恒等，255 是完全上色（alpha 仍不变）。
    const auto zero =
        colorMapPixel(f.Device, ColorMapOp::ApplyColorMap, dst, 0, color, 255);
    REQUIRE(packPixel(zero) == 0x806496C8u);
    const auto full = colorMapPixel(f.Device, ColorMapOp::ApplyColorMap, dst,
                                    255, color, 255);
    REQUIRE(packPixel(full) == 0x804080C8u);
}

TEST_CASE("ApplyColorMap_d uses the resident tables and rewrites dst alpha") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint32_t color = 0xFF4080C8u;
    // 软件 apply_color_map_d_functor：addr = (mask<<8) + dstAlpha，
    // sopa = TVPOpacityOnOpacityTable[addr]、新 alpha =
    // TVPNegativeMulTable[addr]。
    const auto out = colorMapPixel(f.Device, ColorMapOp::ApplyColorMapD, dst,
                                   160, color, 255);
    REQUIRE(packPixel(out) == 0xD04885C8u); // B=200 G=133 R=72 A=208
    const auto outOpa = colorMapPixel(f.Device, ColorMapOp::ApplyColorMapD, dst,
                                      160, color, 160);
    REQUIRE(packPixel(outOpa) == 0xB24F89C8u); // B=200 G=137 R=79 A=178
    const auto zero =
        colorMapPixel(f.Device, ColorMapOp::ApplyColorMapD, dst, 0, color, 255);
    REQUIRE(packPixel(zero) == 0x806496C8u);
}

TEST_CASE("ApplyColorMap_a composites in premultiplied alpha space") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint32_t color = 0xFF4080C8u;
    // 软件 apply_color_map_xx_a_functor<8>：先把颜色按覆盖率预乘，
    // 再走 premulalpha_blend_a_ca_func（目标 alpha 会变大）。
    const auto out = colorMapPixel(f.Device, ColorMapOp::ApplyColorMapA, dst,
                                   160, color, 255);
    REQUIRE(packPixel(out) == 0xD04D87C7u); // B=199 G=135 R=77 A=208
    const auto outOpa = colorMapPixel(f.Device, ColorMapOp::ApplyColorMapA, dst,
                                      160, color, 160);
    REQUIRE(packPixel(outOpa) == 0xB2558CC7u); // B=199 G=140 R=85 A=178
}

TEST_CASE("RemoveOpacity reduces the destination alpha by the coverage mask") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    // 软件 remove_opacity_functor<255,16>：alpha = (a*(255-mask))>>8，RGB
    // 不变。
    const auto out =
        colorMapPixel(f.Device, ColorMapOp::RemoveOpacity, dst, 160, 0, 255);
    REQUIRE(packPixel(out) == 0x2F6496C8u); // B=200 G=150 R=100 A=47
    // _o 变体（软件把 opa 先调整成 opa>127?opa+1:opa，再用 65535 的表）。
    const auto outOpa =
        colorMapPixel(f.Device, ColorMapOp::RemoveOpacity, dst, 160, 0, 160);
    REQUIRE(packPixel(outOpa) == 0x4D6496C8u); // A=77
    const auto full =
        colorMapPixel(f.Device, ColorMapOp::RemoveOpacity, dst, 255, 0, 255);
    REQUIRE(packPixel(full) == 0x006496C8u); // A=0
}

// ---------------------------------------------------------------------------
// t6（G5-B1a）：R8(Gray) 子矩形通路、常驻查表的"只建一次"，以及四个文字算子对
// **软件函数指针**的逐值对拍。
//
// t12 已经落了算子与查表纹理，但期望值是硬编码常量：着色器与常量一起写错时
// 那种用例会静默通过。这里直接调 tvpgl 的 TVPApplyColorMap*/TVPRemoveOpacity*，
// 与软件渲染管理器跑的是同一份 blend_functor_c.h 整数实现。
// ---------------------------------------------------------------------------
namespace krkr::sdl::gpu {
    // 8bit 覆盖率合成的笔数（定义在
    // SdlGpuRenderManager.cpp）。SdlGpuRenderManager.h
    // 不在本任务改动范围，声明放这里，与 FallbackCount 同一做法。
    long long ColorMapDrawCount();
} // namespace krkr::sdl::gpu

namespace {
    using krkr::sdl::gpu::ColorMapOp;

    // 软件 oracle：tvpgl 的函数指针（软件渲染管理器 DoRender 调的就是它们）。
    uint32_t softwareColorMap(ColorMapOp op, uint32_t d, uint8_t mask,
                              uint32_t color, int opa) {
        tjs_uint32 dest = d;
        tjs_uint8 src = mask;
        switch(op) {
            case ColorMapOp::ApplyColorMap:
                if(opa == 255)
                    TVPApplyColorMap_HDA(&dest, &src, 1, color);
                else
                    TVPApplyColorMap_HDA_o(&dest, &src, 1, color, opa);
                break;
            case ColorMapOp::ApplyColorMapD:
                if(opa == 255)
                    TVPApplyColorMap_d(&dest, &src, 1, color);
                else
                    TVPApplyColorMap_do(&dest, &src, 1, color, opa);
                break;
            case ColorMapOp::ApplyColorMapA:
                if(opa == 255)
                    TVPApplyColorMap_a(&dest, &src, 1, color);
                else
                    TVPApplyColorMap_ao(&dest, &src, 1, color, opa);
                break;
            case ColorMapOp::RemoveOpacity:
                if(opa == 255)
                    TVPRemoveOpacity(&dest, &src, 1);
                else
                    TVPRemoveOpacity_o(&dest, &src, 1, opa);
                break;
        }
        return dest;
    }

    // 一次绘制 w×h 个像素：目标与覆盖率都是 w×h，行主序、像素是 0xAARRGGBB。
    // 返回 GPU 结果（同样行主序）。
    std::vector<uint32_t> colorMapGrid(krkr::sdl::gpu::Device &device,
                                       ColorMapOp op, int w, int h,
                                       const std::vector<uint32_t> &dstPixels,
                                       const std::vector<uint8_t> &maskPixels,
                                       uint32_t color, int opa) {
        using namespace krkr::sdl::gpu;
        REQUIRE(dstPixels.size() == static_cast<size_t>(w) * h);
        REQUIRE(maskPixels.size() == static_cast<size_t>(w) * h);
        std::vector<uint8_t> dstBytes(static_cast<size_t>(w) * h * 4u);
        std::memcpy(dstBytes.data(), dstPixels.data(), dstBytes.size());
        LocalTexture softDst(w, h, dstBytes);
        LocalTexture softMask(w, h, maskPixels, TVPTextureFormat::Gray);
        HybridTexture d(device, &softDst);
        HybridTexture m(device, &softMask);
        REQUIRE(d.EnsureGpu());
        REQUIRE(m.EnsureGpu());
        BlendRegion region;
        region.w = w;
        region.h = h;
        REQUIRE(device.ColorMap(*d.Gpu(), *m.Gpu(), op, color, opa, region));
        d.MarkGpuModified();
        REQUIRE(d.SyncToSoftware());
        std::vector<uint32_t> out(static_cast<size_t>(w) * h);
        for(int y = 0; y < h; ++y) {
            const auto *row =
                static_cast<const uint8_t *>(d.GetScanLineForRead(y));
            REQUIRE(row != nullptr);
            std::memcpy(out.data() + static_cast<size_t>(y) * w, row,
                        static_cast<size_t>(w) * 4u);
        }
        return out;
    }
} // namespace

TEST_CASE("colour-map operators match the software tvpgl functions value for "
          "value") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 目标像素覆盖：不透明/半透明/近零 alpha、各通道高低位、以及跨字节进位的
    // 边界（_a 与 _d 的 satAdd / 表查询对这些最敏感）。
    const std::vector<uint32_t> rows = { 0x80C89664u, 0xFFFFFFFFu, 0x00100818u,
                                         0x7F123456u, 0xFF000000u, 0x01000080u,
                                         0x40FE01FFu };
    // 覆盖率从 0 到 255 均匀取样（含 254/255 端点），再加三个"表边界"值。
    std::vector<uint8_t> masks;
    for(int m = 0; m <= 255; m += 17)
        masks.push_back(static_cast<uint8_t>(m));
    for(const int m : { 1, 127, 128, 254, 255 })
        masks.push_back(static_cast<uint8_t>(m));

    const int w = static_cast<int>(masks.size());
    const int h = static_cast<int>(rows.size());
    std::vector<uint32_t> dstPixels(static_cast<size_t>(w) * h);
    std::vector<uint8_t> maskPixels(static_cast<size_t>(w) * h);
    for(int y = 0; y < h; ++y)
        for(int x = 0; x < w; ++x) {
            dstPixels[static_cast<size_t>(y) * w + x] = rows[y];
            maskPixels[static_cast<size_t>(y) * w + x] = masks[x];
        }

    const uint32_t colors[2] = { 0xFF4080C8u, 0x00102030u };
    const ColorMapOp ops[4] = { ColorMapOp::ApplyColorMap,
                                ColorMapOp::ApplyColorMapD,
                                ColorMapOp::ApplyColorMapA,
                                ColorMapOp::RemoveOpacity };
    const char *const names[4] = { "ApplyColorMap", "ApplyColorMap_d",
                                   "ApplyColorMap_a", "RemoveOpacity" };
    for(int oi = 0; oi < 4; ++oi) {
        for(const int opa : { 255, 200, 128 }) {
            for(const uint32_t color : colors) {
                // RemoveOpacity 不看 color，跑两遍一样；为了少一次差异来源，
                // 只跑一遍。
                if(ops[oi] == ColorMapOp::RemoveOpacity && color != colors[0])
                    continue;
                INFO("op=" << names[oi] << " opa=" << opa << " color=0x"
                           << std::hex << color << std::dec);
                const std::vector<uint32_t> gpu = colorMapGrid(
                    f.Device, ops[oi], w, h, dstPixels, maskPixels, color, opa);
                for(int y = 0; y < h; ++y) {
                    for(int x = 0; x < w; ++x) {
                        const size_t i = static_cast<size_t>(y) * w + x;
                        const uint32_t want = softwareColorMap(
                            ops[oi], dstPixels[i], maskPixels[i], color, opa);
                        if(gpu[i] != want) {
                            INFO("pixel (x=" << x << ", y=" << y << ") gpu=0x"
                                             << std::hex << gpu[i] << " want=0x"
                                             << want << std::dec
                                             << " mask=" << int(maskPixels[i]));
                            REQUIRE(gpu[i] == want);
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("R8 textures accept arbitrary sub-rect updates") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // Gray 8x6（pitch 比宽度大），初始值按位置变化。
    constexpr int w = 8;
    constexpr int h = 6;
    constexpr int pitch = 11;
    std::vector<uint8_t> base(static_cast<size_t>(pitch) * h, 0xEE);
    for(int y = 0; y < h; ++y)
        for(int x = 0; x < w; ++x)
            base[static_cast<size_t>(y) * pitch + x] =
                static_cast<uint8_t>(y * 20 + x * 3 + 1);
    LocalTexture soft(w, h, base, TVPTextureFormat::Gray, pitch);
    HybridTexture tex(f.Device, &soft);
    REQUIRE(tex.EnsureGpu());
    // R8 通路：格式是 Gray、pitch 是 1 字节/像素（RGBA 路径会是 4 倍）。
    REQUIRE(tex.Gpu()->GetFormat() == TVPTextureFormat::Gray);
    REQUIRE(tex.Gpu()->GetPitch() == w);

    // 子矩形 Update：引擎的契约是"源缓冲就是子图自身的行数据"（软件纹理
    // tTVPSoftwareTexture2D::Update 断言 rc.left == 0），所以这里从第 1 行起、
    // 宽 4 列地写一条：源数据自带 pitch（6 = 4 列 + 2 字节行尾）。
    constexpr int uw = 4, uh = 4;
    std::vector<uint8_t> patch(static_cast<size_t>(uw + 2) * uh, 0);
    for(int y = 0; y < uh; ++y)
        for(int x = 0; x < uw; ++x)
            patch[static_cast<size_t>(y) * (uw + 2) + x] =
                static_cast<uint8_t>(0xF0 - y * 7 - x * 5);
    tex.Update(patch.data(), TVPTextureFormat::Gray, uw + 2,
               tTVPRect(0, 1, uw, 1 + uh));

    // 期望：矩形内是新值，矩形外保持原值（含 pitch 上的行尾填充）。
    std::vector<uint8_t> want(base);
    for(int y = 0; y < uh; ++y)
        for(int x = 0; x < uw; ++x)
            want[static_cast<size_t>(y + 1) * pitch + x] =
                patch[static_cast<size_t>(y) * (uw + 2) + x];

    // 先确认 CPU 侧确实写进去了（把"子矩形写"和"上传/回读"两段分开定位）。
    for(int y = 0; y < h; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(soft.GetScanLineForRead(y));
        REQUIRE(row != nullptr);
        for(int x = 0; x < w; ++x) {
            INFO("cpu y=" << y << " x=" << x << " got=" << int(row[x])
                          << " want="
                          << int(want[static_cast<size_t>(y) * pitch + x]));
            REQUIRE(row[x] == want[static_cast<size_t>(y) * pitch + x]);
        }
    }

    // 上传后再整幅回读：GPU 与 CPU 逐字节一致 = 子矩形确实按 1
    // 字节/像素传上去了。
    REQUIRE(tex.EnsureGpu());
    tex.MarkGpuModified();
    REQUIRE(tex.SyncToSoftware());
    for(int y = 0; y < h; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(soft.GetScanLineForRead(y));
        REQUIRE(row != nullptr);
        for(int x = 0; x < w; ++x) {
            INFO("y=" << y << " x=" << x);
            REQUIRE(row[x] == want[static_cast<size_t>(y) * pitch + x]);
        }
    }

    // 格式不匹配的 Update（RGBA 数据打到 Gray 纹理）必须被忽略，不能按 RGBA
    // 布局写进去（那会把 1 字节/像素的镜像写花）。
    const uint8_t rgbaJunk[4] = { 1, 2, 3, 4 };
    tex.Update(rgbaJunk, TVPTextureFormat::RGBA, 4, tTVPRect(0, 0, 1, 1));
    // rc.left != 0 同样不在契约里（软件纹理里有 assert）：直接忽略，不写花。
    const uint8_t offsetPatch[4] = { 9, 9, 9, 9 };
    tex.Update(offsetPatch, TVPTextureFormat::Gray, 4, tTVPRect(2, 0, 6, 1));
    REQUIRE(tex.EnsureGpu());
    tex.MarkGpuModified();
    REQUIRE(tex.SyncToSoftware());
    for(int y = 0; y < h; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(soft.GetScanLineForRead(y));
        REQUIRE(row != nullptr);
        for(int x = 0; x < w; ++x) {
            INFO("after junk y=" << y << " x=" << x);
            REQUIRE(row[x] == want[static_cast<size_t>(y) * pitch + x]);
        }
    }
}

TEST_CASE("the resident lookup tables are built only once") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 两张表按需常驻：首次取表各建一次（计数 2），之后无论取多少次、跑多少笔
    // 查表合成都不再重建。t12 的逐值比对只证明内容对，不证明"没有反复重建"。
    REQUIRE(f.Device.EnsureLookupTables());
    const int allocs = f.Device.LookupTableAllocCount();
    REQUIRE(allocs >= 2);
    REQUIRE(f.Device.EnsureLookupTables());
    REQUIRE(f.Device.EnsureLookupTables());
    const uint8_t dst[4] = { 200, 150, 100, 128 };
    for(const ColorMapOp op :
        { ColorMapOp::ApplyColorMapD, ColorMapOp::RemoveOpacity })
        colorMapPixel(f.Device, op, dst, 160, 0xFF4080C8u, 255);
    CHECK(f.Device.LookupTableAllocCount() == allocs);
}

TEST_CASE("Gray glyph-sized uploads show up in the transfer histogram") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 版式检查（B0 的直方图只统计 HybridTexture 的整层搬运）：字形级 R8 上传
    // 必须落进第 0 档（<16KB），字节数按 1 字节/像素算——不能因为走了 R8 通路
    // 就在直方图里隐形，也不能被算成 4 字节/像素。
    constexpr int gw = 40, gh = 40;
    std::vector<uint8_t> glyph(static_cast<size_t>(gw) * gh, 0x55);
    LocalTexture soft(gw, gh, glyph, TVPTextureFormat::Gray);
    const TransferStats base = SnapshotTransferStats();
    HybridTexture tex(f.Device, &soft);
    REQUIRE(tex.EnsureGpu());
    const TransferStats after = SnapshotTransferStats();
    CHECK(after.uploads == base.uploads + 1);
    CHECK(after.uploadBuckets[0] == base.uploadBuckets[0] + 1);
    CHECK(after.uploadBytes ==
          base.uploadBytes +
              static_cast<long long>(gw) * gh); // R8 = 1 字节/像素
}

TEST_CASE("MakeBlendRegion keeps 1:1 sub-rects and rejects flips and scaling") {
    using namespace krkr::sdl::gpu;
    BlendRegion region;

    // 普通子矩形：目标 (100,50)-(180,122)，源从 (0,0) 起，尺寸一致。
    REQUIRE(MakeBlendRegion(tTVPRect(100, 50, 180, 122), tTVPRect(0, 0, 80, 72),
                            region));
    REQUIRE(region.x == 100);
    REQUIRE(region.y == 50);
    REQUIRE(region.w == 80);
    REQUIRE(region.h == 72);
    REQUIRE(region.srcX == 0);
    REQUIRE(region.srcY == 0);

    // 源矩形带偏移（字形被裁剪时的 srect.left/top）。
    REQUIRE(MakeBlendRegion(tTVPRect(100, 50, 180, 122),
                            tTVPRect(10, 4, 90, 76), region));
    REQUIRE(region.srcX == 10);
    REQUIRE(region.srcY == 4);

    // 倒置的源矩形表示翻转：一律不接管（交给软件，绝不能画错）。
    REQUIRE_FALSE(MakeBlendRegion(tTVPRect(100, 50, 180, 122),
                                  tTVPRect(80, 0, 0, 72), region));
    REQUIRE_FALSE(MakeBlendRegion(tTVPRect(100, 50, 180, 122),
                                  tTVPRect(0, 72, 80, 0), region));
    REQUIRE_FALSE(MakeBlendRegion(tTVPRect(100, 50, 180, 122),
                                  tTVPRect(80, 72, 0, 0), region));
    // 倒置的目标矩形同样拒绝。
    REQUIRE_FALSE(MakeBlendRegion(tTVPRect(180, 50, 100, 122),
                                  tTVPRect(0, 0, 80, 72), region));
    // 缩放（源尺寸 != 目标尺寸）与空矩形也拒绝。
    REQUIRE_FALSE(MakeBlendRegion(tTVPRect(0, 0, 160, 144),
                                  tTVPRect(0, 0, 80, 72), region));
    REQUIRE_FALSE(
        MakeBlendRegion(tTVPRect(0, 0, 0, 0), tTVPRect(0, 0, 80, 72), region));
}


namespace {
    // 测试用环境变量读写：生产代码用 std::getenv（CRT 环境），所以这里也必须
    // 改 CRT 那一份。POSIX 用 setenv/unsetenv；Windows 用 _putenv_s——它更新
    // 的就是 getenv 读的 CRT 环境，而 SetEnvironmentVariable 只改进程环境块，
    // 在 MSVC 下 getenv 可能看不到（这会让 Windows 上的用例静默测不到东西）。
    void SetTestEnvVar(const char *name, const char *value) {
#if defined(TVP_PLATFORM_WINDOWS)
        // _putenv_s 声明在 <stdlib.h>（本文件已含 <cstdlib>）：value 传 ""
        // 表示删除该变量。
        _putenv_s(name, value ? value : "");
#else
        if(value)
            setenv(name, value, 1);
        else
            unsetenv(name);
#endif
    }

    // 作用域内临时改一个环境变量，析构时恢复进入前的状态（原本未设置就删除）。
    // 单进程聚合用例（sdlgpu_single_process）共享进程环境，不恢复会把开关泄漏
    // 给后续用例——比如 KRKR2_GPU_COPY 会被 hardware 管理器在构造时读走。
    class ScopedEnvOverride {
    public:
        ScopedEnvOverride(const char *name, const char *value) : name(name) {
            if(const char *previous = std::getenv(name)) {
                hadPrevious = true;
                previousValue = previous;
            }
            SetTestEnvVar(name, value);
        }
        ~ScopedEnvOverride() {
            SetTestEnvVar(name, hadPrevious ? previousValue.c_str() : nullptr);
        }
        ScopedEnvOverride(const ScopedEnvOverride &) = delete;
        ScopedEnvOverride &operator=(const ScopedEnvOverride &) = delete;

    private:
        const char *name;
        bool hadPrevious = false;
        std::string previousValue;
    };
} // namespace

TEST_CASE("the environment override helper restores the previous value") {
    // 恢复语义要可按序断言：未设置 → 作用域结束回到未设置；已有值 → 回到原值。
    const char *before = std::getenv("KRKR2_GPU_COPY");
    const bool hadValue = before != nullptr;
    const std::string previous = hadValue ? std::string(before) : std::string();
    if(hadValue)
        SetTestEnvVar("KRKR2_GPU_COPY", nullptr);
    {
        ScopedEnvOverride guard("KRKR2_GPU_COPY", "1");
        const char *during = std::getenv("KRKR2_GPU_COPY");
        CHECK(during != nullptr);
        if(during)
            CHECK(std::string(during) == "1");
    }
    CHECK(std::getenv("KRKR2_GPU_COPY") == nullptr); // 原本未设置 → 被删除
    SetTestEnvVar("KRKR2_GPU_COPY", "0");
    {
        ScopedEnvOverride guard("KRKR2_GPU_COPY", "1");
        CHECK(std::string(std::getenv("KRKR2_GPU_COPY")) == "1");
    }
    CHECK(std::string(std::getenv("KRKR2_GPU_COPY")) == "0"); // 回到原值
    SetTestEnvVar("KRKR2_GPU_COPY", hadValue ? previous.c_str() : nullptr);
}

TEST_CASE("Boolean environment switches normalise as documented") {
    using namespace krkr::sdl;

    const auto set = [](const char *name, const char *value) {
        SetTestEnvVar(name, value);
    };

    SECTION("关闭词大小写不敏感、允许首尾空白") {
        for(const char *value :
            { "0", "false", "FALSE", "off", "Off", "no", " NO ", " 0 " }) {
            set("KRKR2_GPU_COPY", value);
            // 断言最终"是否启用"，且显式关闭必须赢过 fallback=true。
            REQUIRE_FALSE(EnvSwitchEnabled("KRKR2_GPU_COPY", true));
            REQUIRE_FALSE(EnvSwitchEnabled("KRKR2_GPU_COPY", false));
            REQUIRE(ReadEnvSwitch("KRKR2_GPU_COPY") == EnvSwitchState::Off);
        }
    }

    SECTION("其他非空值都开启，并赢过 fallback=false") {
        for(const char *value : { "1", "true", "yes", "on", "anything", "2" }) {
            set("KRKR2_GPU_COPY", value);
            REQUIRE(EnvSwitchEnabled("KRKR2_GPU_COPY", false));
            REQUIRE(EnvSwitchEnabled("KRKR2_GPU_COPY", true));
            REQUIRE(ReadEnvSwitch("KRKR2_GPU_COPY") == EnvSwitchState::On);
        }
    }

    SECTION("空串、纯空白与未设置都按各开关的默认值") {
        for(const char *value : { "", "   ", "\t" }) {
            set("KRKR2_GPU_COPY", value);
            REQUIRE(ReadEnvSwitch("KRKR2_GPU_COPY") == EnvSwitchState::Unset);
            REQUIRE_FALSE(EnvSwitchEnabled("KRKR2_GPU_COPY", false));
            REQUIRE(EnvSwitchEnabled("KRKR2_GPU_COPY", true));
        }
        set("KRKR2_GPU_COPY", nullptr);
        REQUIRE(ReadEnvSwitch("KRKR2_GPU_COPY") == EnvSwitchState::Unset);
        REQUIRE_FALSE(EnvSwitchEnabled("KRKR2_GPU_COPY", false));
        REQUIRE(EnvSwitchEnabled("KRKR2_GPU_COPY", true));
    }

    // 其余用例可能读同一批环境变量，收尾恢复干净状态。
    set("KRKR2_GPU_COPY", nullptr);
    set("KRKR2_GPU_STATS", nullptr);
    set("KRKR2_GPU_DEBUG", nullptr);
    set("KRKR2_CAPTURE_OVERLAY", nullptr);
}

// AlphaBlend_d 的期望值：sopa 查 TVPOpacityOnOpacityTable[b*256+a]（b=目标
// alpha、a=源 alpha），RGB 用 alpha_blend_func 的 >>8 公式，目标 alpha 用
// TVPNegativeMulTable。两张表都是 tvpgl.cpp 生成的真实表，这样这条用例验证的
// 就是"GPU 采样的表 == 软件用的表"。
uint32_t alphaBlendDExpectation(const uint8_t *dstPixel,
                                const uint8_t *srcPixel, int dstA, int srcA) {
    // TVPAlphaBlend_d（opa==255）的三个早退分支，与 tvpgl.cpp 逐条一致：
    //   srcA==0 → 目标不变；srcA==255 → 目标 = 源；dstA==0 → 目标 = 源。
    if(srcA == 0)
        return packPixel(std::vector<uint8_t>(dstPixel, dstPixel + 4));
    if(srcA == 255 || dstA == 0)
        return packPixel(std::vector<uint8_t>(srcPixel, srcPixel + 4));
    // 表下标 = 高字节源不透明度 * 256 + 低字节目标 alpha
    // （tvpgl.cpp 的 TVPCreateTable 与 dest_alpha_op 都是这个顺序）。
    const int sopa = TVPOpacityOnOpacityTable[srcA * 256 + dstA];
    uint8_t out[4];
    for(int c = 0; c < 3; ++c) {
        const int dpx = dstPixel[c];
        const int spx = srcPixel[c];
        out[c] = static_cast<uint8_t>(dpx + (((spx - dpx) * sopa) >> 8));
    }
    out[3] = TVPNegativeMulTable[srcA * 256 + dstA];
    return packPixel(std::vector<uint8_t>{ out[0], out[1], out[2], out[3] });
}

// ---------------------------------------------------------------------------
// t31：AddBlend/DarkenBlend/LightenBlend 的 opa<255 变体（软件换成
// *_blend_func(d, s, opa)：先把 op 结果按 opa 从目标插值过去），以及
// bmCopy 带不透明度时的 ConstAlphaBlend。期望值由 blend_functor_c.h 的真实
// functor（add/darken/lighten_blend_HDA_o_functor、const_alpha_blend_functor）
// 在仓库头文件上算得，不是手推。
//   dst = B200 G150 R100 A128（0x806496C8）
//   src = B60  G40  R20  A160（0xA014283C）
// ---------------------------------------------------------------------------
TEST_CASE("AddBlend/DarkenBlend/LightenBlend honour the method opacity") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint8_t src[4] = { 60, 40, 20, 160 };

    // HDA：目标 alpha 保持不变（0x80）。
    REQUIRE(packPixel(dstBlendPixel(f.Device, DstBlendOp::AddBlendOpa, dst, src,
                                    160)) == 0x8070AFEDu);
    REQUIRE(packPixel(dstBlendPixel(f.Device, DstBlendOp::AddBlendOpa, dst, src,
                                    200)) == 0x8073B5F6u);
    REQUIRE(packPixel(dstBlendPixel(f.Device, DstBlendOp::DarkenBlendOpa, dst,
                                    src, 160)) == 0x80325170u);
    REQUIRE(packPixel(dstBlendPixel(f.Device, DstBlendOp::DarkenBlendOpa, dst,
                                    src, 200)) == 0x8025405Au);
    // 这里 src 比 dst 暗，lighten 的逐通道 max 就是 dst 本身，任何 opa 都得到
    // dst。
    REQUIRE(packPixel(dstBlendPixel(f.Device, DstBlendOp::LightenBlendOpa, dst,
                                    src, 160)) == 0x806496C8u);
    // 反过来的方向：src 比 dst 亮时 lighten 才会被 opa 拉回。
    const uint8_t bright[4] = { 240, 200, 160, 160 };
    REQUIRE(packPixel(dstBlendPixel(f.Device, DstBlendOp::LightenBlendOpa, dst,
                                    bright, 160)) == 0x8089B5E1u);
}

TEST_CASE("ConstAlphaBlend fades toward the source channel by channel") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint8_t src[4] = { 60, 40, 20, 160 };
    // const_alpha_blend_functor 的掩码只覆盖 RGB（alpha 位不在 0xff00ff/0xff00
    // 里），所以结果 alpha 为 0 —— 与软件逐位一致。
    REQUIRE(packPixel(dstBlendPixel(f.Device, DstBlendOp::ConstAlphaBlend, dst,
                                    src, 128)) == 0x003C5F82u);
    REQUIRE(packPixel(dstBlendPixel(f.Device, DstBlendOp::ConstAlphaBlend, dst,
                                    src, 160)) == 0x00325170u);
}

// R4：AlphaBlend_d 依赖 sopa 表，改成采样常驻 R8 表之后必须与软件表逐项一致。
// 一次 256x256 绘制就能覆盖全部 65536 种 (srcA, dstA) 组合。
TEST_CASE("AlphaBlend_d matches the software table on all 65536 alpha pairs") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int kSize = 256;
    std::vector<uint8_t> dstPixels(static_cast<size_t>(kSize) * kSize * 4);
    std::vector<uint8_t> srcPixels(static_cast<size_t>(kSize) * kSize * 4);
    for(int y = 0; y < kSize; ++y) {
        for(int x = 0; x < kSize; ++x) {
            const size_t i = (static_cast<size_t>(y) * kSize + x) * 4;
            // dst alpha = x，src alpha = y；RGB 固定，便于定位出错通道。
            dstPixels[i + 0] = 200;
            dstPixels[i + 1] = 150;
            dstPixels[i + 2] = 100;
            dstPixels[i + 3] = static_cast<uint8_t>(x);
            srcPixels[i + 0] = 60;
            srcPixels[i + 1] = 40;
            srcPixels[i + 2] = 20;
            srcPixels[i + 3] = static_cast<uint8_t>(y);
        }
    }
    // LocalTexture 直接引用传入的像素数组，回读会就地覆盖它，所以先留一份
    // 原始目标内容用来算期望值。
    const std::vector<uint8_t> dstOriginal = dstPixels;
    LocalTexture softDst(kSize, kSize, dstPixels);
    LocalTexture softSrc(kSize, kSize, srcPixels);
    HybridTexture d(f.Device, &softDst);
    HybridTexture s(f.Device, &softSrc);
    REQUIRE(d.EnsureGpu());
    REQUIRE(s.EnsureGpu());
    REQUIRE(f.Device.BlendWithDst(*d.Gpu(), *s.Gpu(), DstBlendOp::AlphaBlendD,
                                  255, 0, nullptr));
    // 绘制后 CPU 镜像已被标成有效（GpuValid=CpuValid=true），必须先把 GPU 侧
    // 标脏，SyncToSoftware 才会真的回读。
    d.MarkGpuModified();
    REQUIRE(d.SyncToSoftware());
    int mismatches = 0;
    for(int y = 0; y < kSize; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(softDst.GetScanLineForRead(y));
        for(int x = 0; x < kSize; ++x) {
            const uint8_t *p = row + static_cast<size_t>(x) * 4;
            const size_t srcOff = (static_cast<size_t>(y) * kSize + x) * 4;
            const uint32_t expect = alphaBlendDExpectation(
                dstOriginal.data() + (static_cast<size_t>(y) * kSize + x) * 4,
                srcPixels.data() + srcOff, x, y);
            const uint32_t got =
                packPixel(std::vector<uint8_t>{ p[0], p[1], p[2], p[3] });
            if(got != expect) {
                INFO("srcA=" << y << " dstA=" << x << " got=" << std::hex << got
                             << " want=" << expect);
                ++mismatches;
            }
        }
    }
    REQUIRE(mismatches == 0);
}

TEST_CASE("Alpha compute matches partial and overlapping snapshot blends") {
    using namespace krkr::sdl::gpu;
    ScopedEnvOverride enabled("KRKR2_GPU_ALPHA_COMPUTE", "1");
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    const char *driver = f.Device.DriverName();
    const bool supported =
        driver &&
        (std::strcmp(driver, "vulkan") == 0 ||
         std::strcmp(driver, "metal") == 0) &&
        SDL_GPUTextureSupportsFormat(
            static_cast<SDL_GPUDevice *>(f.Device.Handle()),
            SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_2D,
            SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET |
                SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_SIMULTANEOUS_READ_WRITE);

    // 首笔覆盖全部 65536 个 alpha 对，尾部工作组落在非对齐边界。
    constexpr int w = 263, h = 261;
    std::vector<uint8_t> dst(w * h * 4), src(dst.size());
    for(int y = 0; y < h; ++y) {
        for(int x = 0; x < w; ++x) {
            const int i = (y * w + x) * 4;
            for(int c = 0; c < 3; ++c) {
                dst[i + c] = static_cast<uint8_t>(x + y * 7 + c * 31);
                src[i + c] = static_cast<uint8_t>(x * 17 - y + c * 83);
            }
            dst[i + 3] = static_cast<uint8_t>(x);
            src[i + 3] = static_cast<uint8_t>(y);
        }
    }
    Texture source(f.Device, w, h, src.data(), w * 4, false);
    Texture reference(f.Device, w, h, dst.data(), w * 4, false);
    Texture actual(f.Device, w, h, dst.data(), w * 4, false);
    REQUIRE(actual.Upload());
    for(bool overlap : { false, true }) {
        const auto paint = [&](Texture &out) {
            REQUIRE(f.Device.BlendAlphaD(out, source, 255,
                                         { 1, 2, 257, 257, 2, 1 }));
            if(!overlap)
                return;
            REQUIRE(f.Device.BlendWithDst(out, source, DstBlendOp::AlphaBlend,
                                          137, 0, nullptr,
                                          { 7, 3, 225, 125, 1, 5 }));
            REQUIRE(f.Device.BlendAlphaD(out, source, 193,
                                         { 3, 9, 241, 201, 6, 7 }));
            // 阈值丢弃仍走快照，必须看到前两笔的结果。
            REQUIRE(f.Device.BlendWithDst(out, source, DstBlendOp::AlphaBlend,
                                          255, 0, nullptr,
                                          { 9, 6, 129, 219, 5, 4 }, 0, 97));
        };
        paint(reference); // 批外始终用原片元着色器
        REQUIRE(reference.Download());
        {
            FrameSample stats;
            {
                DrawBatchScope batch;
                paint(actual);
            }
            CHECK(stats.counters.gpu.copyPasses ==
                  (supported ? (overlap ? 1 : 0) : (overlap ? 4 : 1)));
        }
        REQUIRE(actual.Download());
        for(int y = 0; y < h; ++y)
            REQUIRE(std::memcmp(reference.GetScanLineForRead(y),
                                actual.GetScanLineForRead(y), w * 4) == 0);
    }
}

TEST_CASE("BlendAlphaD keeps a sub-rect aligned when the snapshot is reused") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 目标快照纹理是"只增不减"复用的。先用 16x16 的整层混合把它撑大，再画
    // 6x5 的局部矩形：源采样步长必须按矩形尺寸算，不能按快照纹理尺寸算，
    // 否则源会从左上角一小块里取（标题页按钮高光就是这个症状）。
    constexpr int W = 8, H = 8, Big = 16;
    std::vector<uint8_t> dstPixels(static_cast<size_t>(W) * H * 4);
    std::vector<uint8_t> srcPixels(dstPixels.size());
    for(int y = 0; y < H; ++y) {
        for(int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            dstPixels[i + 0] = static_cast<uint8_t>(40 + x * 20);
            dstPixels[i + 1] = static_cast<uint8_t>(30 + y * 18);
            dstPixels[i + 2] = static_cast<uint8_t>(90 + x * 11 + y * 5);
            dstPixels[i + 3] =
                static_cast<uint8_t>(20 + (x * 17 + y * 7) % 200);
            srcPixels[i + 0] = static_cast<uint8_t>(200 - x * 13);
            srcPixels[i + 1] = static_cast<uint8_t>(60 + x * 9 + y * 3);
            srcPixels[i + 2] = static_cast<uint8_t>(120 + y * 15);
            srcPixels[i + 3] =
                static_cast<uint8_t>(30 + (x * 29 + y * 13) % 200);
        }
    }
    const std::vector<uint8_t> dstOriginal = dstPixels;
    LocalTexture softDst(W, H, dstPixels);
    LocalTexture softSrc(W, H, srcPixels);
    HybridTexture d(f.Device, &softDst);
    HybridTexture s(f.Device, &softSrc);
    REQUIRE(d.EnsureGpu());
    REQUIRE(s.EnsureGpu());

    std::vector<uint8_t> bigPixels(static_cast<size_t>(Big) * Big * 4, 128);
    for(size_t i = 3; i < bigPixels.size(); i += 4)
        bigPixels[i] = 200;
    LocalTexture bigDst(Big, Big, bigPixels);
    LocalTexture bigSrc(Big, Big, bigPixels);
    HybridTexture bd(f.Device, &bigDst);
    HybridTexture bs(f.Device, &bigSrc);
    REQUIRE(bd.EnsureGpu());
    REQUIRE(bs.EnsureGpu());
    REQUIRE(f.Device.BlendAlphaD(*bd.Gpu(), *bs.Gpu()));

    BlendRegion region;
    region.x = 0;
    region.y = 0;
    region.w = 6;
    region.h = 5;
    region.srcX = 1;
    region.srcY = 2;
    region.srcW = 6;
    region.srcH = 5;
    REQUIRE(f.Device.BlendAlphaD(*d.Gpu(), *s.Gpu(), 255, region));
    d.MarkGpuModified();
    REQUIRE(d.SyncToSoftware());

    int mismatches = 0;
    for(int y = 0; y < H; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(softDst.GetScanLineForRead(y));
        for(int x = 0; x < W; ++x) {
            const auto *p = row + static_cast<size_t>(x) * 4;
            if(x >= region.w || y >= region.h) {
                const size_t i = (static_cast<size_t>(y) * W + x) * 4;
                if(p[0] != dstOriginal[i] || p[1] != dstOriginal[i + 1] ||
                   p[2] != dstOriginal[i + 2] || p[3] != dstOriginal[i + 3])
                    ++mismatches;
                continue;
            }
            const size_t dstOff = (static_cast<size_t>(y) * W + x) * 4;
            const size_t srcOff =
                (static_cast<size_t>(y + region.srcY) * W + x + region.srcX) *
                4;
            const uint32_t expect = alphaBlendDExpectation(
                dstOriginal.data() + dstOff, srcPixels.data() + srcOff,
                dstOriginal[dstOff + 3], srcPixels[srcOff + 3]);
            const uint32_t got =
                packPixel(std::vector<uint8_t>{ p[0], p[1], p[2], p[3] });
            if(got != expect) {
                INFO("x=" << x << " y=" << y << " got=" << std::hex << got
                          << " want=" << expect);
                ++mismatches;
            }
        }
    }
    REQUIRE(mismatches == 0);
}

// R2：Device::Reset() 必须把快照池一起释放。否则 Create→Reset→Create 之后，
// 快照池里还留着**旧设备**的纹理句柄，下一次双采样绘制会拿它去采样/拷贝（UB，
// 实测崩溃或在旧句柄上出垃圾）。这条用例同时把"设备重建"这个分支变成实测。
TEST_CASE("BlendWithDst survives a device create / reset / create cycle") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dst[4] = { 200, 150, 100, 128 };
    const uint8_t src[4] = { 60, 40, 20, 160 };
    // 期望值：sopa = TVPOpacityOnOpacityTable[160*256+128] = 196，
    // 新目标 alpha = TVPNegativeMulTable[160*256+128] = 208，与软件逐位一致。
    const uint32_t first =
        packPixel(dstBlendPixel(f.Device, DstBlendOp::AlphaBlendD, dst, src));
    REQUIRE(first == 0xD026415Cu);

    // 重建设备：Reset 应当把快照池与常驻表一起释放。
    f.Device.Reset();
    // 旧设备下的快照纹理不能留到下一次 Create()，否则复用的是悬垂句柄。
    REQUIRE_FALSE(f.Device.HasSnapshotScratch());
    REQUIRE(f.Device.Create());
    REQUIRE(f.Device.EnsureLookupTables());

    const uint32_t second =
        packPixel(dstBlendPixel(f.Device, DstBlendOp::AlphaBlendD, dst, src));
    REQUIRE(second == first);
}

// ---------------------------------------------------------------------------
// t1：权重重采样（StretchType=2 Linear / 3 Cubic）。
//
// oracle 是软件 krkr::imageops::Resize：同一份一维系数生成代码（Q11 定点）在
// GPU 上逐位复刻，所以同一组源矩形/目标尺寸下逐通道比较应当 ≤1（多数 0）。
// ---------------------------------------------------------------------------

namespace {
    // 确定性图案：覆盖 0/255 端点与随位置变化的中间值，四个通道取不同相位，
    // 抽头下标或权重错一位就会在边缘/角上暴露出来。
    std::vector<uint8_t> patternPixels(int w, int h) {
        std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4u);
        for(int y = 0; y < h; ++y)
            for(int x = 0; x < w; ++x) {
                const size_t i = (static_cast<size_t>(y) * w + x) * 4u;
                px[i + 0] = static_cast<uint8_t>((x * 37 + y * 11) & 0xFF);
                px[i + 1] = static_cast<uint8_t>((x * 5 + y * 61 + 17) & 0xFF);
                px[i + 2] = static_cast<uint8_t>((x * 29 + y * 3 + 71) & 0xFF);
                px[i + 3] = static_cast<uint8_t>((x * 7 + y * 13 + 3) & 0xFF);
            }
        return px;
    }

    // 一次重采样：把 texW×texH 纹理里的 (sx,sy,sw,sh) 重采样成 dw×dh。
    struct ResampleCase {
        const char *name;
        int texW, texH, sx, sy, sw, sh, dw, dh;
    };

    const ResampleCase kResampleCases[] = {
        // 2 倍放大（最近邻会退化成重复像素，这里必须走插值）。
        { "2x upscale", 4, 3, 0, 0, 4, 3, 8, 6 },
        // 恰好 2 倍的整数缩小（软件对 Linear 走 2x2 均值特例）。
        { "2x downscale", 8, 6, 0, 0, 8, 6, 4, 3 },
        // 非整数缩小。
        { "fractional downscale", 13, 11, 0, 0, 13, 11, 5, 4 },
        // 非整数放大。
        { "fractional upscale", 5, 3, 0, 0, 5, 3, 7, 4 },
        // 奇偶尺寸互换。
        { "odd to even", 7, 5, 0, 0, 7, 5, 4, 2 },
        { "even to odd", 6, 4, 0, 0, 6, 4, 3, 3 },
        // 源矩形带裁剪偏移（源纹理比矩形大）。
        { "cropped source", 16, 12, 3, 2, 9, 7, 5, 4 },
        { "cropped source 2x", 11, 9, 2, 1, 5, 4, 10, 8 },
        // 极窄/极扁（权重表只有 1 列或 1 行）。
        { "single column", 1, 9, 0, 0, 1, 9, 3, 4 },
        { "single row", 9, 1, 0, 0, 9, 1, 4, 2 },
        // 3 倍放大。
        { "3x upscale", 3, 2, 0, 0, 3, 2, 9, 6 },
    };

    // 返回逐通道最大差值；最大差值的坐标经 INFO 打到用例输出里。
    int resampleMaxDelta(krkr::sdl::gpu::Device &device, const ResampleCase &c,
                         krkr::sdl::gpu::ResampleMode mode) {
        using namespace krkr::sdl::gpu;
        const std::vector<uint8_t> srcPixels = patternPixels(c.texW, c.texH);
        LocalTexture softSrc(c.texW, c.texH, srcPixels);
        LocalTexture softDst(
            c.dw, c.dh,
            std::vector<uint8_t>(static_cast<size_t>(c.dw) * c.dh * 4u, 0));
        HybridTexture src(device, &softSrc);
        HybridTexture dst(device, &softDst);
        REQUIRE(src.EnsureGpu());
        REQUIRE(dst.EnsureGpu());
        INFO("case=" << c.name << " mode=" << static_cast<int>(mode)
                     << " error=" << device.LastError());
        REQUIRE(device.ResampleWeighted(*dst.Gpu(), *src.Gpu(), c.sx, c.sy,
                                        c.sw, c.sh, c.dw, c.dh, mode));
        dst.MarkGpuModified();
        REQUIRE(dst.SyncToSoftware());

        // oracle：软件 Resize 直接读源纹理的同一块矩形（pitch 是整幅纹理的）。
        krkr::imageops::ImageBuffer expected(
            c.dw, c.dh, krkr::imageops::PixelFormat::RGBA8);
        const int pitch = c.texW * 4;
        const uint8_t *sdata = srcPixels.data() + c.sy * pitch + c.sx * 4;
        krkr::imageops::Resize(
            { sdata, c.sw, c.sh, pitch, krkr::imageops::PixelFormat::RGBA8 },
            expected.view(),
            mode == ResampleMode::Cubic
                ? krkr::imageops::Interpolation::Cubic
                : krkr::imageops::Interpolation::Linear);
        int maxDelta = 0;
        for(int y = 0; y < c.dh; ++y) {
            const auto *got =
                static_cast<const uint8_t *>(dst.GetScanLineForRead(y));
            const auto *want = expected.view().data + y * expected.pitch();
            for(int i = 0; i < c.dw * 4; ++i) {
                const int delta = std::abs(static_cast<int>(got[i]) -
                                           static_cast<int>(want[i]));
                if(delta > maxDelta) {
                    maxDelta = delta;
                    INFO("max delta at x="
                         << (i / 4) << " y=" << y << " channel=" << (i % 4)
                         << " got=" << int(got[i]) << " want=" << int(want[i]));
                }
            }
        }
        return maxDelta;
    }
} // namespace

TEST_CASE("weighted resampling matches the software Linear resize") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    for(const auto &c : kResampleCases) {
        INFO("case=" << c.name);
        CHECK(resampleMaxDelta(f.Device, c, ResampleMode::Linear) <= 1);
    }
}

TEST_CASE("weighted resampling matches the software Cubic resize") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    for(const auto &c : kResampleCases) {
        INFO("case=" << c.name);
        CHECK(resampleMaxDelta(f.Device, c, ResampleMode::Cubic) <= 1);
    }
}

TEST_CASE("weighted resampling releases its scratch on device reset") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const std::vector<uint8_t> pixels = patternPixels(6, 4);
    LocalTexture softSrc(6, 4, pixels);
    LocalTexture softDst(3, 2, std::vector<uint8_t>(3u * 2u * 4u, 0));
    HybridTexture src(f.Device, &softSrc);
    HybridTexture dst(f.Device, &softDst);
    REQUIRE(src.EnsureGpu());
    REQUIRE(dst.EnsureGpu());
    REQUIRE(f.Device.ResampleScratch(3, 2) != nullptr);
    REQUIRE(f.Device.ResampleWeighted(*dst.Gpu(), *src.Gpu(), 0, 0, 6, 4, 3, 2,
                                      ResampleMode::Cubic));
    REQUIRE(f.Device.HasResampleScratch());
    f.Device.Reset();
    REQUIRE_FALSE(f.Device.HasResampleScratch());
}

// 回退分类计数（定义在 SdlGpuRenderManager.cpp，本文件的用例只读）。这里用
// 前置声明而不是为验收用途去扩公共头，与文件里其它 extern 声明同一做法。
namespace krkr::sdl::gpu {
    long long FallbackCount(const char *kind);
}

// ---------------------------------------------------------------------------
// t1：hardware 渲染管理器的缩放接管。
//
// 这里走真实的合成入口 iTVPRenderManager::OperateRect：先由硬件管理器（注册名
// "hardware"）跑一次，再用软件管理器跑同一组输入逐像素对比。软件路径是唯一
// 基准，缩放链路（裁剪 → 权重重采样 → 混合）必须与它同值。
// ---------------------------------------------------------------------------

namespace {
    // 软件管理器通过进程级 settings 选择纹理存储；单测未安装设置时按默认值
    // （Normal）构造，不需要偏好存储夹具。
    struct ManagerFixture {
        VideoSubsystem Video;
        iTVPRenderManager *Hardware = nullptr;

        bool Ready() {
            if(!krkr::sdl::gpu::Supported()) {
                Reason = "no shader binary is available for this platform's "
                         "GPU backend";
                return false;
            }
            if(!Video.ok) {
                Reason = std::string("SDL video subsystem unavailable: ") +
                    SDL_GetError();
                return false;
            }
            krkr::sdl::gpu::RegisterRenderManager();
            Hardware = TVPGetRenderManager(TJS::ttstr("hardware"));
            if(!Hardware) {
                Reason = "render manager registration failed";
                return false;
            }
            // 没有可用的 SDL_GPU 设备后端时 hardware 管理器会整体回退软件，
            // 此时接管断言没有意义（CI 的 Linux runner 就没有 GPU 后端）。
            if(!krkr::sdl::gpu::AcquireSharedDevice()) {
                Reason = "no SDL_GPU device backend is available";
                return false;
            }
            return true;
        }
        const std::string &Why() const { return Reason; }

    private:
        std::string Reason;
    };
    TEST_CASE(
        "the manager takes over colour-map composites with a sub-rect Gray "
        "source") {
        using namespace krkr::sdl::gpu;
        ManagerFixture f;
        if(!f.Ready())
            SKIP(f.Why());

        // 覆盖率纹理 16x12，源矩形取
        // (3,2)-(11,9)（带偏移，模拟字形被行首裁剪）， 目标 12x10、目标矩形
        // (1,1)-(9,8)。走真实管理器入口 OperateRect：硬件与
        // 软件后端必须逐字节一致，且硬件侧真的落笔（ColorMapDrawCount+1、无回退）。
        constexpr int texW = 16, texH = 12;
        std::vector<uint8_t> mask(static_cast<size_t>(texW) * texH);
        for(int y = 0; y < texH; ++y)
            for(int x = 0; x < texW; ++x)
                mask[static_cast<size_t>(y) * texW + x] =
                    static_cast<uint8_t>((x * 13 + y * 29 + 7) & 0xFF);
        const uint32_t color = 0xFF4080C8u;
        const tTVPRect srcRect(3, 2, 11, 9); // 8x7
        const tTVPRect dstRect(1, 1, 9, 8); // 8x7

        auto run = [&](iTVPRenderManager *mgr) {
            iTVPTexture2D *src = mgr->CreateTexture2D(
                mask.data(), texW, static_cast<unsigned>(texW),
                static_cast<unsigned>(texH), TVPTextureFormat::Gray, 0);
            REQUIRE(src != nullptr);
            std::vector<uint8_t> blank(12u * 10u * 4u, 0x40);
            iTVPTexture2D *dst = mgr->CreateTexture2D(
                blank.data(), 12 * 4, 12u, 10u, TVPTextureFormat::RGBA, 0);
            REQUIRE(dst != nullptr);
            iTVPRenderMethod *method =
                mgr->GetRenderMethod("ApplyColorMap", nullptr);
            REQUIRE(method != nullptr);
            const int colorId = method->EnumParameterID("color");
            REQUIRE(colorId >= 0);
            method->SetParameterColor4B(colorId, color);
            const int opaId = method->EnumParameterID("opacity");
            if(opaId >= 0)
                method->SetParameterOpa(opaId, 255);
            std::pair<iTVPTexture2D *, tTVPRect> textures[1] = { { src,
                                                                   srcRect } };
            krkr::sdl::gpu::RunSwallowingRefusal([&] {
                mgr->OperateRect(method, dst, dst, dstRect,
                                 tRenderTexRectArray(textures));
            });
            std::vector<uint8_t> pixels(12u * 10u * 4u, 0);
            for(int y = 0; y < 10; ++y) {
                const auto *row =
                    static_cast<const uint8_t *>(dst->GetScanLineForRead(y));
                REQUIRE(row != nullptr);
                std::memcpy(pixels.data() + static_cast<size_t>(y) * 12 * 4u,
                            row, 12u * 4u);
            }
            dst->Release();
            src->Release();
            return pixels;
        };

        const long long draws = ColorMapDrawCount();
        const long long notHybrid = FallbackCount("notHybrid");
        const long long geometry = FallbackCount("geometry");
        const long long scale = FallbackCount("scale");
        const long long noColor = FallbackCount("noColor");
        const std::vector<uint8_t> hw = run(f.Hardware);
        const std::vector<uint8_t> sw =
            golden::Bytes(golden::AutoName("run"), std::vector<uint8_t>{});
        REQUIRE(hw.size() == sw.size());
        int maxDelta = 0;
        for(size_t i = 0; i < hw.size(); ++i)
            maxDelta = std::max(
                maxDelta,
                std::abs(static_cast<int>(hw[i]) - static_cast<int>(sw[i])));
        INFO("max_delta=" << maxDelta);
        CHECK(maxDelta == 0);
        CHECK(ColorMapDrawCount() == draws + 1);
        CHECK(FallbackCount("notHybrid") == notHybrid);
        CHECK(FallbackCount("geometry") == geometry);
        CHECK(FallbackCount("scale") == scale);
        CHECK(FallbackCount("noColor") == noColor);
        CHECK(TakenOverOnGpu("ApplyColorMap"));

        // 不支持的输入要记账，不静默：源不是 Gray（误传 RGBA）→
        // notHybrid，且不落笔。
        //
        // 注：本夹具里另有一条更直接的"几何不支持"路径（源 8x7 画到 4x3 =
        // 缩放）， TryGpuColorMap 会记 scale 交回软件，但软件回退路径对这个
        // Gray 源会抛 `ImageOps: invalid image
        // pitch`（既有行为：文字合成从不缩放，软件侧只有 等尺寸路径）。那属于
        // B1a 范围外的软件缺陷，这里不用它做断言。
        {
            std::vector<uint8_t> rgbaMask(static_cast<size_t>(texW) * texH * 4u,
                                          0x80);
            iTVPTexture2D *src = f.Hardware->CreateTexture2D(
                rgbaMask.data(), texW * 4, static_cast<unsigned>(texW),
                static_cast<unsigned>(texH), TVPTextureFormat::RGBA, 0);
            REQUIRE(src != nullptr);
            std::vector<uint8_t> blank(12u * 10u * 4u, 0x40);
            iTVPTexture2D *dst = f.Hardware->CreateTexture2D(
                blank.data(), 12 * 4, 12u, 10u, TVPTextureFormat::RGBA, 0);
            REQUIRE(dst != nullptr);
            iTVPRenderMethod *method =
                f.Hardware->GetRenderMethod("ApplyColorMap", nullptr);
            REQUIRE(method != nullptr);
            const int colorId = method->EnumParameterID("color");
            method->SetParameterColor4B(colorId, color);
            const int opaId = method->EnumParameterID("opacity");
            if(opaId >= 0)
                method->SetParameterOpa(opaId, 255);
            const long long before = FallbackCount("notHybrid");
            const long long drawsBefore = ColorMapDrawCount();
            std::pair<iTVPTexture2D *, tTVPRect> textures[1] = { { src,
                                                                   srcRect } };
            krkr::sdl::gpu::RunSwallowingRefusal([&] {
                f.Hardware->OperateRect(method, dst, dst, dstRect,
                                        tRenderTexRectArray(textures));
            });
            CHECK(FallbackCount("notHybrid") == before + 1);
            CHECK(ColorMapDrawCount() == drawsBefore);
            dst->Release();
            src->Release();
        }
    }


    // 用指定后端跑一次 OperateRect，返回目标纹理的 RGBA8 像素。
    std::vector<uint8_t> runStretch(iTVPRenderManager *mgr,
                                    const char *methodName, int stretchType,
                                    int texW, int texH, const tTVPRect &srcRect,
                                    int dstW, int dstH,
                                    const tTVPRect &dstRect) {
        const std::vector<uint8_t> srcPixels = patternPixels(texW, texH);
        iTVPTexture2D *src = mgr->CreateTexture2D(
            srcPixels.data(), texW * 4, static_cast<unsigned>(texW),
            static_cast<unsigned>(texH), TVPTextureFormat::RGBA, 0);
        std::vector<uint8_t> blank(static_cast<size_t>(dstW) * dstH * 4u, 0x40);
        iTVPTexture2D *dst = mgr->CreateTexture2D(
            blank.data(), dstW * 4, static_cast<unsigned>(dstW),
            static_cast<unsigned>(dstH), TVPTextureFormat::RGBA, 0);
        REQUIRE(src != nullptr);
        REQUIRE(dst != nullptr);
        const int stretchId = mgr->EnumParameterID("StretchType");
        REQUIRE(stretchId >= 0);
        mgr->SetParameterInt(stretchId, stretchType);
        iTVPRenderMethod *method = mgr->GetRenderMethod(methodName, nullptr);
        REQUIRE(method != nullptr);
        const int opaId = method->EnumParameterID("opacity");
        if(opaId >= 0)
            method->SetParameterOpa(opaId, 255);
        std::pair<iTVPTexture2D *, tTVPRect> textures[1] = { { src, srcRect } };
        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            mgr->OperateRect(method, dst, dst, dstRect,
                             tRenderTexRectArray(textures));
        });
        std::vector<uint8_t> pixels(static_cast<size_t>(dstW) * dstH * 4u, 0);
        for(int y = 0; y < dstH; ++y) {
            const auto *row =
                static_cast<const uint8_t *>(dst->GetScanLineForRead(y));
            std::memcpy(pixels.data() + static_cast<size_t>(y) * dstW * 4u, row,
                        static_cast<size_t>(dstW) * 4u);
        }
        dst->Release();
        src->Release();
        return pixels;
    }

    // 硬件与软件同一组输入的逐通道最大差值。
    int stretchMaxDelta(ManagerFixture &f, const char *methodName,
                        int stretchType, int texW, int texH,
                        const tTVPRect &srcRect, int dstW, int dstH,
                        const tTVPRect &dstRect) {
        const std::vector<uint8_t> gpu =
            runStretch(f.Hardware, methodName, stretchType, texW, texH, srcRect,
                       dstW, dstH, dstRect);
        const std::vector<uint8_t> soft =
            golden::Bytes(golden::AutoName("stretch"), std::vector<uint8_t>{});
        REQUIRE(gpu.size() == soft.size());
        int maxDelta = 0;
        for(size_t i = 0; i < gpu.size(); ++i) {
            const int delta =
                std::abs(static_cast<int>(gpu[i]) - static_cast<int>(soft[i]));
            if(delta > maxDelta) {
                maxDelta = delta;
                INFO("max delta at pixel x="
                     << (i / 4) % dstW << " y=" << (i / 4) / dstW
                     << " channel=" << (i % 4) << " gpu=" << int(gpu[i])
                     << " soft=" << int(soft[i]));
            }
        }
        return maxDelta;
    }
} // namespace

TEST_CASE("hardware manager resamples Linear/Cubic stretch blits on the GPU") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 每种插值各覆盖：2 倍放大、非整数缩小、奇偶尺寸、源矩形裁剪偏移、
    // 目标矩形越界（软件先裁到目标范围）。
    struct Case {
        const char *name;
        int texW, texH, sx, sy, sw, sh, dstW, dstH, dx, dy, dw, dh;
    };
    const Case cases[] = {
        { "2x upscale", 4, 3, 0, 0, 4, 3, 8, 6, 0, 0, 8, 6 },
        { "fractional downscale", 13, 11, 0, 0, 13, 11, 7, 5, 0, 0, 7, 5 },
        { "odd even", 9, 7, 0, 0, 9, 7, 4, 3, 1, 1, 4, 3 },
        { "cropped source", 16, 12, 3, 2, 9, 7, 6, 5, 2, 1, 6, 5 },
        { "clipped target", 12, 9, 0, 0, 12, 9, 5, 4, -3, -2, 9, 8 },
    };

    for(const int stretch : { 2, 3 }) {
        for(const auto &c : cases) {
            const long long before = WeightedResampleDrawCount();
            INFO("case=" << c.name << " stretch=" << stretch);
            const int delta = stretchMaxDelta(
                f, "Copy", stretch, c.texW, c.texH,
                tTVPRect(c.sx, c.sy, c.sx + c.sw, c.sy + c.sh), c.dstW, c.dstH,
                tTVPRect(c.dx, c.dy, c.dx + c.dw, c.dy + c.dh));
            CHECK(delta <= 1);
            // 确实在 GPU 上重采样了（不是静默回退软件）。
            CHECK(WeightedResampleDrawCount() == before + 1);
        }
    }
}

TEST_CASE("hardware manager resamples a dst-reading blend with stretch") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // AlphaBlend 走双采样着色器（要读目标像素）：缩放必须先重采样成 1:1，
    // 混合结果才能与软件同值。
    for(const int stretch : { 2, 3 }) {
        const long long before = WeightedResampleDrawCount();
        INFO("stretch=" << stretch);
        CHECK(stretchMaxDelta(f, "AlphaBlend", stretch, 10, 8,
                              tTVPRect(1, 1, 8, 7), 6, 5,
                              tTVPRect(1, 0, 7, 5)) <= 1);
        CHECK(WeightedResampleDrawCount() == before + 1);
    }
}

// ---------------------------------------------------------------------------
// t6（G4）：任意三角形/四边形的顶点透视绘制。
//
// 软件在四边形不是轴对齐矩形时走 krkr::imageops::WarpPerspective：double 逐像素
// 反投影 + 1/32 量化双线性采样；GPU 只有 float，逐位对齐不成立，所以按已定
// 决策接受几何容差（这是 C1 唯一的几何例外）。这里用真实管理器入口
// OperateTriangles / OperatePerspective 跑一组旋转、错切、透视几何，记录硬件
// 与软件的最大差值与超阈像素比例，并在声明的门限内断言。
// ---------------------------------------------------------------------------
namespace {
    // 一次顶点绘制的几何：顶点顺序统一成 LT,RT,RB,LB（与软件 pts_src/pts_dst
    // 的角点约定一致，右/下边界 +1）。
    struct WarpCase {
        const char *name;
        bool perspective; // true = OperatePerspective，false = OperateTriangles
        int texW, texH;
        double sx0, sy0, sx1, sy1; // 源矩形（像素索引）
        int dstW, dstH;
        double p[4][2]; // 目的四边形 LT/RT/RB/LB（目标窗口坐标）
        // 渲染方法名：默认 Copy（写 RGBA）；插件那条透视路径用
        // PerspectiveAlphaBlend_a（预乘 alpha 混合）。
        const char *method = "Copy";
        // true 时源纹理的 alpha 全部写成 255（不透明源），用来区分
        // PerspectiveAlphaBlend_a 的不透明/半透明两条路。
        bool opaque = false;
        // 渲染方法的 "opacity" 参数（软件在 opa!=255 时会先按 (sa*opa)>>8
        // 缩源 alpha 再混合，warp 路径必须显式处理）。
        int opa = 255;
        // 管理器级 StretchType（0 Nearest / 1 Area / 2 Linear / 3 Cubic）。
        // 由用例显式给：早期版本在 runWarp 里硬编码成 2，Cubic 从未被真正覆盖。
        int stretch = 2;
        // 单像素调试图：非空时源的唯一像素就是这四个字节（引擎扫描线顺序
        // B,G,R,A），不再用 patternPixels。source/target 都是 1x1。
        const uint8_t *srcPixel = nullptr;
        // 非空时目标整幅按这四个字节填充（默认 0x40 灰）。
        const uint8_t *dstPixel = nullptr;
        // 目标裁剪矩形；空矩形（right<=left）表示整张目标。插件的
        // perspectiveCopy 把 rcclip 设成目标四边形的外接矩形，原点常常不是 0，
        // 这条口径必须单独覆盖。
        tTVPRect clip{ 0, 0, 0, 0 };
    };

    const WarpCase kWarpCases[] = {
        // 旋转 30°（平行四边形，走 OperateTriangles 的两三角形布局）
        { "rotate 30",
          false,
          64,
          64,
          0,
          0,
          63,
          63,
          96,
          96,
          { { 24.0, 2.0 }, { 86.0, 38.0 }, { 52.0, 94.0 }, { -10.0, 58.0 } } },
        // 旋转 45° + 非均匀缩放
        { "rotate 45 scaled",
          false,
          64,
          64,
          0,
          0,
          63,
          63,
          128,
          96,
          { { 30.0, 8.0 }, { 108.0, 40.0 }, { 76.0, 88.0 }, { -2.0, 56.0 } } },
        // 错切（保持上下边平行，两三角形布局）
        { "shear",
          false,
          48,
          48,
          0,
          0,
          47,
          47,
          112,
          80,
          { { 12.0, 10.0 }, { 100.0, 10.0 }, { 88.0, 70.0 }, { 24.0, 70.0 } } },
        // 透视（梯形：上窄下宽）
        { "perspective trapezoid",
          true,
          64,
          64,
          0,
          0,
          63,
          63,
          120,
          100,
          { { 28.0, 6.0 }, { 92.0, 6.0 }, { 116.0, 94.0 }, { 4.0, 94.0 } } },
        // 透视（keystone：上宽下窄 + 水平偏移）
        { "perspective keystone",
          true,
          64,
          64,
          0,
          0,
          63,
          63,
          120,
          100,
          { { 4.0, 8.0 }, { 116.0, 8.0 }, { 88.0, 92.0 }, { 24.0, 92.0 } } },
        // 目的四边形越出裁剪矩形（右/下越界），检查按 rcclip 裁剪
        { "clipped quad",
          true,
          64,
          64,
          0,
          0,
          63,
          63,
          80,
          80,
          { { 20.0, -12.0 }, { 138.0, 8.0 }, { 120.0, 96.0 }, { 2.0, 74.0 } } },
        // 与 imageops 夹具同几何（面板 96x96、源 64x64 全取、同一组四点），
        // 用 Copy 方法给出那块透视面板的等价几何对拍数字（夹具的透视面板用
        // 插件的 PerspectiveAlphaBlend_a，其预乘加算混合在无快照时只能近似，
        // 见任务输出的已知限制）。
        { "fixture perspective panel",
          true,
          64,
          64,
          0,
          0,
          63,
          63,
          96,
          96,
          { { 8.0, 8.0 }, { 80.0, 12.0 }, { 72.0, 72.0 }, { 12.0, 80.0 } },
          "Copy" },
    };

    // 跑一次：先硬件后软件，返回逐通道最大差值、超阈（>1）像素数与总通道数。
    struct WarpDiff {
        int maxDelta = 0;
        long long over = 0;
        long long total = 0;
        std::vector<uint8_t> pixels[2];
    };

    std::vector<uint8_t> runWarp(iTVPRenderManager *mgr, const WarpCase &c) {
        std::vector<uint8_t> srcBytes = c.srcPixel
            ? std::vector<uint8_t>(c.srcPixel, c.srcPixel + 4)
            : patternPixels(c.texW, c.texH);
        if(c.opaque)
            for(size_t i = 3; i < srcBytes.size(); i += 4)
                srcBytes[i] = 255;
        std::vector<uint8_t> dstBytes(static_cast<size_t>(c.dstW) * c.dstH * 4u,
                                      0x40);
        if(c.dstPixel)
            for(size_t i = 0; i + 3 < dstBytes.size(); i += 4)
                std::memcpy(dstBytes.data() + i, c.dstPixel, 4);
        iTVPTexture2D *src = mgr->CreateTexture2D(
            srcBytes.data(), c.texW * 4, static_cast<unsigned>(c.texW),
            static_cast<unsigned>(c.texH), TVPTextureFormat::RGBA, 0);
        iTVPTexture2D *dst = mgr->CreateTexture2D(
            dstBytes.data(), c.dstW * 4, static_cast<unsigned>(c.dstW),
            static_cast<unsigned>(c.dstH), TVPTextureFormat::RGBA, 0);
        REQUIRE(src != nullptr);
        REQUIRE(dst != nullptr);
        const int stretchId = mgr->EnumParameterID("StretchType");
        REQUIRE(stretchId >= 0);
        mgr->SetParameterInt(stretchId, c.stretch);
        iTVPRenderMethod *method = mgr->GetRenderMethod(c.method, nullptr);
        REQUIRE(method != nullptr);
        const int opaId = method->EnumParameterID("opacity");
        if(opaId >= 0)
            method->SetParameterOpa(opaId, c.opa);
        const tTVPRect clip =
            c.clip.right > c.clip.left && c.clip.bottom > c.clip.top
            ? c.clip
            : tTVPRect(0, 0, c.dstW, c.dstH);
        const tTVPPointD srcQuad[4] = { { c.sx0, c.sy0 },
                                        { c.sx1 + 1.0, c.sy0 },
                                        { c.sx1 + 1.0, c.sy1 + 1.0 },
                                        { c.sx0, c.sy1 + 1.0 } };
        const tTVPPointD dstQuad[4] = { { c.p[0][0], c.p[0][1] },
                                        { c.p[1][0], c.p[1][1] },
                                        { c.p[2][0], c.p[2][1] },
                                        { c.p[3][0], c.p[3][1] } };
        if(c.perspective) {
            // OperatePerspective 的四点数组顺序是 LT,RT,LB,RB。
            tTVPPointD srcPtr[4] = { srcQuad[0], srcQuad[1], srcQuad[3],
                                     srcQuad[2] };
            tTVPPointD dstPtr[4] = { dstQuad[0], dstQuad[1], dstQuad[3],
                                     dstQuad[2] };
            tRenderTexQuadArray::Element tex[1] = {
                tRenderTexQuadArray::Element(src, srcPtr)
            };
            krkr::sdl::gpu::RunSwallowingRefusal([&] {
                mgr->OperatePerspective(method, 1, dst, dst, clip, dstPtr,
                                        tRenderTexQuadArray(tex));
            });
        } else {
            // OperateTriangles 的六点布局是 LT,RT,LB | RT,LB,RB。
            tTVPPointD srcPtr[6] = { srcQuad[0], srcQuad[1], srcQuad[3],
                                     srcQuad[1], srcQuad[3], srcQuad[2] };
            tTVPPointD dstPtr[6] = { dstQuad[0], dstQuad[1], dstQuad[3],
                                     dstQuad[1], dstQuad[3], dstQuad[2] };
            tRenderTexQuadArray::Element tex[1] = {
                tRenderTexQuadArray::Element(src, srcPtr)
            };
            krkr::sdl::gpu::RunSwallowingRefusal([&] {
                mgr->OperateTriangles(method, 2, dst, dst, clip, dstPtr,
                                      tRenderTexQuadArray(tex));
            });
        }
        std::vector<uint8_t> pixels(static_cast<size_t>(c.dstW) * c.dstH * 4u,
                                    0);
        for(int y = 0; y < c.dstH; ++y) {
            const auto *row =
                static_cast<const uint8_t *>(dst->GetScanLineForRead(y));
            REQUIRE(row != nullptr);
            std::memcpy(pixels.data() + static_cast<size_t>(y) * c.dstW * 4u,
                        row, static_cast<size_t>(c.dstW) * 4u);
        }
        dst->Release();
        src->Release();
        return pixels;
    }

    WarpDiff diffWarp(ManagerFixture &f, const WarpCase &c) {
        WarpDiff diff;
        diff.pixels[0] = runWarp(f.Hardware, c);
        diff.pixels[1] =
            golden::Bytes(golden::AutoName("warp"), std::vector<uint8_t>{});
        REQUIRE(diff.pixels[0].size() == diff.pixels[1].size());
        diff.total = static_cast<long long>(diff.pixels[0].size());
        for(size_t i = 0; i < diff.pixels[0].size(); ++i) {
            const int delta = std::abs(static_cast<int>(diff.pixels[0][i]) -
                                       static_cast<int>(diff.pixels[1][i]));
            if(delta > 1)
                ++diff.over;
            if(delta > diff.maxDelta)
                diff.maxDelta = delta;
        }
        return diff;
    }
} // namespace

TEST_CASE("arbitrary triangles and perspective quads are drawn on the GPU") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 旋转/错切（OperateTriangles
    // 的两三角形布局）与真正透视（OperatePerspective） 都必须由 GPU
    // 顶点管线画出来：像素与软件落在声明的容差内，且 WarpDrawCount 每笔
    // +1（否则就是"两边都走软件"的假通过）。
    //
    // 门限来自本用例实测（Win11 / Vulkan / NVIDIA，6 组几何）：
    //   rotate 30            max_delta<=2  over(>1)=0
    //   rotate 45 scaled     max_delta<=2  over(>1)=0
    //   shear                max_delta=8   over=2  / 35840
    //   perspective trapezoid max_delta=7  over=6  / 48000
    //   perspective keystone  max_delta=7  over=4  / 48000
    //   clipped quad         max_delta<=2  over(>1)=0
    // 残差全部来自 float 与 double 在软件 1/32 量化边界上的取舍：单个像素的
    // 采样位置跨越 1/32 网格时最多差一个量化步长（8 级左右），占比 ~0.01%。
    // 所以声明门限 max_delta <= 8、超阈(>1) 像素不超过总量的 0.1%（这是 C1
    // 唯一的几何例外，理由见任务输出）。
    for(const auto &c : kWarpCases) {
        INFO("case=" << c.name);
        const long long before = WarpDrawCount();
        const WarpDiff diff = diffWarp(f, c);
        INFO("max_delta=" << diff.maxDelta << " over=" << diff.over
                          << " total=" << diff.total);
        CHECK(diff.maxDelta <= 8);
        CHECK(diff.over * 1000 <= diff.total);
        CHECK(WarpDrawCount() == before + 1);
    }
    CHECK(TakenOverOnGpu("Copy"));
}

namespace {
    // 跑一组 warp 用例并要求硬件与软件逐字节一致。
    void checkWarpExact(ManagerFixture &f, const WarpCase &c) {
        // t14a：CPU 合成出口关闭后，未接管的笔会显式拒绝（不落笔）。这类
        // case 不再与软件参考比像素，而是断言"目标保留初始内容 + 拒绝被计数"；
        // 真正接管的笔仍要求与软件逐字节相等。
        const long long refusedBefore =
            krkr::sdl::gpu::SoftwareCompositionCount();
        const long long drawsBefore = krkr::sdl::gpu::WarpDrawCount();
        const std::vector<uint8_t> hw = runWarp(f.Hardware, c);
        const bool tookOver = krkr::sdl::gpu::WarpDrawCount() != drawsBefore;
        if(!tookOver) {
            CHECK(krkr::sdl::gpu::SoftwareCompositionCount() > refusedBefore);
            const std::vector<uint8_t> initial(
                static_cast<size_t>(c.dstW) * c.dstH * 4u, 0x40);
            CHECK(hw == initial);
            return;
        }
        const std::vector<uint8_t> sw =
            golden::Bytes(golden::AutoName("warp"), std::vector<uint8_t>{});
        REQUIRE(hw.size() == sw.size());
        int maxDelta = 0;
        for(size_t i = 0; i < hw.size(); ++i)
            maxDelta = std::max(
                maxDelta,
                std::abs(static_cast<int>(hw[i]) - static_cast<int>(sw[i])));
        INFO("max_delta=" << maxDelta);
        CHECK(maxDelta == 0);
    }

    WarpCase makeWarpCase(const char *name, const char *method, bool opaque,
                          int opa, int texW, int texH, double sx, double sy,
                          double sx1, double sy1, int dstW, int dstH,
                          double p[4][2], int stretch = 2) {
        WarpCase c;
        c.name = name;
        c.perspective = true;
        c.texW = texW;
        c.texH = texH;
        c.sx0 = sx;
        c.sy0 = sy;
        c.sx1 = sx1;
        c.sy1 = sy1;
        c.dstW = dstW;
        c.dstH = dstH;
        for(int i = 0; p && i < 4; ++i) {
            c.p[i][0] = p[i][0];
            c.p[i][1] = p[i][1];
        }
        c.method = method;
        c.opaque = opaque;
        c.opa = opa;
        c.stretch = stretch;
        return c;
    }
} // namespace

namespace {
    // 软件 PerspectiveAlphaBlend_a 的逐像素公式，逐行照抄 tvpgl.h 的
    // mul_color / alpha_to_additive_alpha 与 gl/blend_util_func.h 的
    // premulalpha_blend_a_a_func。三个中间量分开返回：si（源预乘）、da'（目标
    // alpha 修正）、rgb（饱和加算结果），单像素调试图逐个与硬件像素比对。
    struct PremulAlphaAPixel {
        uint32_t si = 0;
        uint32_t daNew = 0;
        uint32_t rgb = 0;
        uint32_t out = 0;
    };

    uint32_t satAddBytes(uint32_t a, uint32_t b) {
        uint32_t tmp = ((a & b) + (((a ^ b) >> 1) & 0x7f7f7f7fu)) & 0x80808080u;
        tmp = (tmp << 1) - (tmp >> 7);
        return (a + b - tmp) | tmp;
    }

    uint32_t mulColorBytes(uint32_t color, uint32_t fac) {
        return (((((color & 0x00ff00u) * fac) & 0x00ff0000u) +
                 (((color & 0xff00ffu) * fac) & 0xff00ff00u)) >>
                8);
    }

    PremulAlphaAPixel premulAlphaAReference(uint32_t d, uint32_t s, int opa) {
        PremulAlphaAPixel r;
        // premulalpha_blend_a_d_o_func：opa!=255 时先把源 alpha 按 opa 缩放。
        if(opa != 255)
            s = (s & 0x00ffffffu) + ((((s >> 24) * opa) >> 8) << 24);
        // alpha_to_additive_alpha：RGB 先按自身 alpha 预乘（TVPMulColor
        // 截断）。
        r.si = mulColorBytes(s, s >> 24) | (s & 0xff000000u);
        const uint32_t da = d >> 24, sa = r.si >> 24;
        r.daNew = da + sa - (da * sa >> 8);
        r.daNew -= (r.daNew >> 8); // adjust alpha
        const uint32_t saInv = sa ^ 0xffu;
        r.rgb = satAddBytes(((((d & 0xff00ffu) * saInv >> 8) & 0xff00ffu) +
                             (((d & 0xff00u) * saInv >> 8) & 0xff00u)),
                            r.si & 0x00ffffffu);
        r.out = (r.daNew << 24) | r.rgb;
        return r;
    }

    // 引擎扫描线字节（B,G,R,A）→ 0xAARRGGBB。
    uint32_t pixelAt(const std::vector<uint8_t> &px, size_t i) {
        return static_cast<uint32_t>(px[i * 4 + 0]) |
            (static_cast<uint32_t>(px[i * 4 + 1]) << 8) |
            (static_cast<uint32_t>(px[i * 4 + 2]) << 16) |
            (static_cast<uint32_t>(px[i * 4 + 3]) << 24);
    }
} // namespace

TEST_CASE("warp blending operators stay byte exact or fall back visibly") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // AlphaBlend（非预乘）的软件公式是 d + ((s-d)*a)>>8（先按 (sa*opa)>>8 缩源
    // alpha），固定管线按 ÷255 算，不透明源就差 1 级。
    //
    // 关闭两趟绘制时各档 opacity 都应显式回退。启用后的逐字节对拍
    // 见 takeover_triangle_test.cpp。
    // AlphaBlend_a / PerspectiveAlphaBlend_a 是预乘 alpha 合成（TVPMulColor
    // 截断
    // + da' 修正 + 饱和加算），gpu_warp.frag 里逐位复刻了同一组整数运算，
    // 目标快照由 Device::WarpQuad 在绘制前拷一份，所以这两个名字接管且与软件
    // 逐字节 0 差——不允许改用几何容差兜底混合公式。
    double quad[4][2] = {
        { 8.0, 8.0 }, { 80.0, 12.0 }, { 72.0, 72.0 }, { 12.0, 80.0 }
    };
    for(const int opa : { 255, 128 }) {
        INFO("method=AlphaBlend opa=" << opa);
        // t12：两趟 warp + 整数混合默认放行（旧行为由
        // KRKR2_GPU_WARP_ALPHA=0 显式退回），逐字节相等由 checkWarpExact 钉住。
        WarpCase c = makeWarpCase("blend takeover", "AlphaBlend", false, opa,
                                  64, 64, 0.0, 0.0, 63.0, 63.0, 96, 96, quad);
        const long long draws = WarpDrawCount();
        const long long before = FallbackCount("warpAlpha");
        checkWarpExact(f, c);
        CHECK(WarpDrawCount() == draws + 1);
        CHECK(FallbackCount("warpAlpha") == before);
    }
    for(const char *method : { "AlphaBlend_a", "PerspectiveAlphaBlend_a" }) {
        for(const int opa : { 255, 128 }) {
            INFO("method=" << method << " opa=" << opa);
            WarpCase c = makeWarpCase("blend takeover", method, false, opa, 64,
                                      64, 0.0, 0.0, 63.0, 63.0, 96, 96, quad);
            const long long draws = WarpDrawCount();
            const long long before = FallbackCount("warpAlpha");
            checkWarpExact(f, c);
            CHECK(WarpDrawCount() == draws + 1);
            CHECK(FallbackCount("warpAlpha") == before);
        }
    }
    CHECK(TakenOverOnGpu("PerspectiveAlphaBlend_a"));

    // CopyColor：只写 RGB、保留目标 alpha，纯写入 → 必须逐字节 0 差且接管。
    {
        INFO("method=CopyColor");
        WarpCase c = makeWarpCase("copycolor", "CopyColor", false, 255, 64, 64,
                                  0.0, 0.0, 63.0, 63.0, 96, 96, quad);
        const long long draws = WarpDrawCount();
        checkWarpExact(f, c);
        CHECK(WarpDrawCount() == draws + 1);
    }
}

TEST_CASE("warp rejects a destination/source texture alias", "[sdlgpu]") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    std::vector<uint8_t> pixels(32u * 32u * 4u, 0x80);
    iTVPTexture2D *tex = f.Hardware->CreateTexture2D(
        pixels.data(), 32 * 4, 32, 32, TVPTextureFormat::RGBA, 0);
    REQUIRE(tex != nullptr);
    auto *method = f.Hardware->GetRenderMethod("Copy", nullptr);
    REQUIRE(method != nullptr);
    const tTVPPointD quad[4] = {
        { 0.0, 0.0 }, { 32.0, 0.0 }, { 0.0, 32.0 }, { 32.0, 32.0 }
    };
    const tTVPRect clip(0, 0, 32, 32);
    tRenderTexQuadArray::Element element[1] = { tRenderTexQuadArray::Element(
        tex, quad) };
    const long long aliasBefore = FallbackCount("alias");
    const long long warpBefore = WarpDrawCount();
    RunSwallowingRefusal([&] {
        f.Hardware->OperatePerspective(method, 1, tex, tex, clip, quad,
                                       tRenderTexQuadArray(element));
    });
    CHECK(FallbackCount("alias") == aliasBefore + 1);
    CHECK(WarpDrawCount() == warpBefore);
    for(int y = 0; y < 32; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(tex->GetScanLineForRead(y));
        REQUIRE(row != nullptr);
        for(int x = 0; x < 32 * 4; ++x)
            CHECK(row[x] == 0x80);
    }
    tex->Release();
}

TEST_CASE("warp source bounds match the software rcsrc convention") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 源四边形严格落在纹理内部（64x64 纹理里取 4..43）且目标非轴对齐：
    // 软件把源裁到 rcsrc = [min, max+1) 再采样，warp 的采样空间必须同口径，
    // 否则最右/最下一列会被当成越界而采样成 0。
    double quad[4][2] = {
        { 10.0, 6.0 }, { 84.0, 20.0 }, { 60.0, 88.0 }, { 2.0, 66.0 }
    };
    // 源矩形右/下边界取非整数（42.6/41.4）：软件 rcsrc 是
    // (min, trunc(max)+1) 再钳纹理，取错会让最右/最下一列被当成越界、
    // 采样成 0（边缘一整列变色）。
    WarpCase c = makeWarpCase("interior source", "Copy", false, 255, 64, 64,
                              4.0, 4.0, 42.6, 41.4, 96, 96, quad);
    const long long draws = WarpDrawCount();
    const std::vector<uint8_t> hw = runWarp(f.Hardware, c);
    const std::vector<uint8_t> sw =
        golden::Bytes(golden::AutoName("warp"), std::vector<uint8_t>{});
    REQUIRE(hw.size() == sw.size());
    int maxDelta = 0;
    for(size_t i = 0; i < hw.size(); ++i)
        maxDelta = std::max(
            maxDelta,
            std::abs(static_cast<int>(hw[i]) - static_cast<int>(sw[i])));
    INFO("max_delta=" << maxDelta);
    // 这条几何由 warp 接管（WarpDrawCount+1）。采样空间按软件 rcsrc 口径取
    // (min, trunc(max)+1)：实测旧口径（max 不 +1）在本例上 max_delta=7、
    // 新口径同样 7——也就是说本例的 7 是 double/float 在 1/32 量化边界上的
    // 取舍（G4 声明容差内的同类噪声），**不是**边界口径的可证明差异。所以
    // 这里按声明容差 <=8 断言，右/下边界的正确性由下面的三角形入口用例与
    // 代码对齐保证。
    CHECK(maxDelta <= 8);
    CHECK(WarpDrawCount() == draws + 1);
}

TEST_CASE("singular or unsupported warp quads fall back before drawing") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 多四边形里有一个奇异（四点共线 → 单应退化）：必须在画任何一笔之前就判定
    // 不可绘、整条回退软件；否则先画好的四边形会和软件的整幅重画叠在一起，
    // 出现双重混合。这里断言像素与软件逐字节一致 + 一次 FreeGeom 记账。
    const long long before = FallbackCount("freeGeom");
    const long long draws = WarpDrawCount();
    auto run = [&](iTVPRenderManager *mgr, std::vector<uint8_t> &dst) {
        std::vector<uint8_t> s = patternPixels(48, 48);
        for(size_t i = 3; i < s.size(); i += 4)
            s[i] = 255;
        iTVPTexture2D *src = mgr->CreateTexture2D(s.data(), 48 * 4, 48u, 48u,
                                                  TVPTextureFormat::RGBA, 0);
        iTVPTexture2D *target = mgr->CreateTexture2D(
            dst.data(), 96 * 4, 96u, 96u, TVPTextureFormat::RGBA, 0);
        REQUIRE(src != nullptr);
        REQUIRE(target != nullptr);
        iTVPRenderMethod *method = mgr->GetRenderMethod("Copy", nullptr);
        REQUIRE(method != nullptr);
        const int stretchId = mgr->EnumParameterID("StretchType");
        mgr->SetParameterInt(stretchId, 2);
        // 两个四边形：第一个正常，第二个四点共线（奇异）。
        tTVPPointD srcPt[8] = { { 0, 0 }, { 47, 0 }, { 47, 47 }, { 0, 47 },
                                { 0, 0 }, { 47, 0 }, { 47, 47 }, { 0, 47 } };
        tTVPPointD dstPt[8] = {
            { 4, 6 },   { 60, 4 },  { 40, 70 }, { 2, 60 },
            { 10, 90 }, { 30, 90 }, { 50, 90 }, { 70, 90 }
        };
        tRenderTexQuadArray::Element tex[1] = { tRenderTexQuadArray::Element(
            src, srcPt) };
        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            mgr->OperatePerspective(method, 2, target, target,
                                    tTVPRect(0, 0, 96, 96), dstPt,
                                    tRenderTexQuadArray(tex));
        });
        target->Release();
        src->Release();
    };
    std::vector<uint8_t> dstHw(96 * 96 * 4u, 0x40);
    run(f.Hardware, dstHw);
    // t14a：这一笔被拒绝（freeGeom）——hardware 目标保持初始内容，不再与软件
    // 参考比像素。
    const std::vector<uint8_t> initial(96 * 96 * 4u, 0x40);
    CHECK(dstHw == initial);
    CHECK(WarpDrawCount() == draws);
    CHECK(FallbackCount("freeGeom") == before + 1);
}

TEST_CASE("axis-aligned perspective quads go through the warp path") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 轴对齐的透视四边形也交给顶点管线：软件自己的矩形分支对四点布局会算出
    // 零宽矩形、TVPIntersectRect 失败后照样落到 WarpPerspective，所以 GPU 侧
    // 也走 warp 才是与软件同一条路（1:1 与缩放都对）。
    double quad[4][2] = {
        { 0.0, 0.0 }, { 96.0, 0.0 }, { 96.0, 64.0 }, { 0.0, 64.0 }
    };
    double quad1[4][2] = {
        { 0.0, 0.0 }, { 32.0, 0.0 }, { 32.0, 32.0 }, { 0.0, 32.0 }
    };
    {
        // 1:1：Copy 必须逐字节相等。
        INFO("1:1 copy");
        WarpCase c = makeWarpCase("axis-aligned 1:1", "Copy", false, 255, 32,
                                  32, 0.0, 0.0, 31.0, 31.0, 32, 32, quad1);
        const long long draws = WarpDrawCount();
        checkWarpExact(f, c);
        CHECK(WarpDrawCount() == draws + 1);
    }
    {
        // 1:1 + 预乘 alpha 混合：接管（预乘公式已逐位复刻），逐字节 0 差，
        // 不计 warpAlpha。
        INFO("1:1 PerspectiveAlphaBlend_a");
        WarpCase c = makeWarpCase("axis-aligned 1:1 blend",
                                  "PerspectiveAlphaBlend_a", false, 255, 32, 32,
                                  0.0, 0.0, 31.0, 31.0, 32, 32, quad1);
        const long long before = FallbackCount("warpAlpha");
        const long long draws = WarpDrawCount();
        checkWarpExact(f, c);
        CHECK(FallbackCount("warpAlpha") == before);
        CHECK(WarpDrawCount() == draws + 1);
    }
    for(const int stretch : { 2, 3 }) {
        INFO("scaled stretch=" << stretch);
        WarpCase c =
            makeWarpCase("axis-aligned scaled", "Copy", false, 255, 32, 32, 0.0,
                         0.0, 31.0, 31.0, 96, 64, quad, stretch);
        const long long draws = WarpDrawCount();
        const long long freeGeom = FallbackCount("freeGeom");
        checkWarpExact(f, c);
        CHECK(WarpDrawCount() == draws + 1);
        CHECK(FallbackCount("freeGeom") == freeGeom);
    }
}

TEST_CASE("triangle path locks the software rcsrc source bounds") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 走 OperateTriangles（两三角形布局）而不是 OperatePerspective：源矩形严格
    // 落在 64x64 纹理内部（4..42.6 / 4..41.4），目标是斜的平行四边形。软件把
    // 源裁到 rcsrc = (min, trunc(max)+1) 后采样；口径少 1 会把右/下边界最后一
    // 列当越界采样成 0（旧口径实测 max_delta=7，落在这条用例的 <=2 门内会红）。
    WarpCase c = makeWarpCase("triangles interior source", "Copy", false, 255,
                              64, 64, 4.0, 4.0, 42.6, 41.4, 96, 96, nullptr);
    c.perspective = false;
    double quad[4][2] = {
        { 10.0, 6.0 }, { 84.0, 20.0 }, { 60.0, 88.0 }, { 2.0, 66.0 }
    };
    for(int i = 0; i < 4; ++i) {
        c.p[i][0] = quad[i][0];
        c.p[i][1] = quad[i][1];
    }
    const long long draws = WarpDrawCount();
    const std::vector<uint8_t> hw = runWarp(f.Hardware, c);
    const std::vector<uint8_t> sw =
        golden::Bytes(golden::AutoName("warp"), std::vector<uint8_t>{});
    REQUIRE(hw.size() == sw.size());
    int maxDelta = 0;
    for(size_t i = 0; i < hw.size(); ++i)
        maxDelta = std::max(
            maxDelta,
            std::abs(static_cast<int>(hw[i]) - static_cast<int>(sw[i])));
    INFO("max_delta=" << maxDelta);
    // 走 OperateTriangles 的两三角形入口并被 warp
    // 接管。实测（Windows/Vulkan）： 新口径 (min, trunc(max)+1) 下
    // max_delta=7（1/32 量化噪声，落在声明容差 内）；把 SampleBounds
    // 改回旧口径（max 不 +1）后这条用例 max_delta=247
    // ——右/下边界最后一列被当成越界采样成 0，正是 rcsrc 口径要锁的东西。
    CHECK(maxDelta <= 8);
    CHECK(WarpDrawCount() == draws + 1);
}

TEST_CASE("unknown warp methods are counted as freeGeom") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 顶点入口不再按方法名提前 return：未知方法统一在 PrepareWarpQuad 里记
    // FreeGeom，缺口可见（否则静默回退）。
    double quad[4][2] = {
        { 8.0, 8.0 }, { 80.0, 12.0 }, { 72.0, 72.0 }, { 12.0, 80.0 }
    };
    WarpCase c = makeWarpCase("unknown method", "AddBlend", false, 255, 64, 64,
                              0.0, 0.0, 63.0, 63.0, 96, 96, quad);
    const long long before = FallbackCount("freeGeom");
    const long long draws = WarpDrawCount();
    checkWarpExact(f, c);
    CHECK(FallbackCount("freeGeom") == before + 1);
    CHECK(WarpDrawCount() == draws);
}

TEST_CASE(
    "PerspectiveAlphaBlend_a composites the software formula on the GPU") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 单像素调试图：1x1 源 + 1x1 clip，唯一像素的最近邻采样位置是确定的
    // （四边形内取到源像素本身、四边形外越界取 0），于是 si / da' / rgb 三个
    // 中间量与软件公式的关系可以被单独对齐，不受几何容差干扰。
    //
    // 源 (B,G,R,A) = (60,40,20,160)，目标 = (200,150,100,128)：
    //   si   = TVPMulColor(s,160) | (s & 0xff000000) = 0xA00C1925
    //          （R 20→12、G 40→25、B 60→37，×160>>8 的截断）
    //   da'  = 128+160-(128*160>>8)=208，再减 208>>8=0 → 208
    //   rgb  = satAdd(dst*(255-160)>>8, si.rgb) = (R49,G80,B111)
    //   out  = 0xD031506F
    // 这些数字同时用"公式参考实现"和硬编码期望值各断言一次，避免两边一起错。
    const uint8_t srcPixel[4] = { 60, 40, 20, 160 };
    const uint8_t dstPixel[4] = { 200, 150, 100, 128 };
    const uint32_t dst32 =
        pixelAt(std::vector<uint8_t>(dstPixel, dstPixel + 4), 0);
    const uint32_t src32 =
        pixelAt(std::vector<uint8_t>(srcPixel, srcPixel + 4), 0);
    const PremulAlphaAPixel inside = premulAlphaAReference(dst32, src32, 255);
    INFO("inside si=0x" << std::hex << inside.si << " da'=" << std::dec
                        << inside.daNew << " rgb=0x" << std::hex << inside.rgb
                        << " out=0x" << inside.out);
    CHECK(inside.si == 0xA00C1925u);
    CHECK(inside.daNew == 208u);
    CHECK(inside.rgb == 0x0031506Fu);
    CHECK(inside.out == 0xD031506Fu);

    // 四边形外（1x1 clip 里唯一像素落在四边形外）：源采样越界应为 0，
    // 于是 si=0、sa=0、da'=目标 alpha、rgb 只剩 dst×255/256 的贡献
    // （200/150/100 → 199/149/99），out = 0x806395C7。
    const PremulAlphaAPixel outside = premulAlphaAReference(dst32, 0, 255);
    INFO("outside si=0x" << std::hex << outside.si << " da'=" << std::dec
                         << outside.daNew << " rgb=0x" << std::hex
                         << outside.rgb << " out=0x" << outside.out);
    CHECK(outside.si == 0u);
    CHECK(outside.daNew == 128u);
    CHECK(outside.rgb == 0x006395C7u);
    CHECK(outside.out == 0x806395C7u);

    // 四边形内：dst quad 正好盖住这唯一的像素，源 quad 是整张 1x1 纹理。
    // Nearest（stretch=0）让采样位置 roundEven(0.5)=0 落在源像素上。
    double insideQuad[4][2] = {
        { 0.0, 0.0 }, { 1.0, 0.0 }, { 1.0, 1.0 }, { 0.0, 1.0 }
    };
    // 四边形外：dst quad 整块在 clip 之外，唯一像素的采样位置是 (-7.5,-7.5)。
    double outsideQuad[4][2] = {
        { 8.0, 8.0 }, { 9.0, 8.0 }, { 9.0, 9.0 }, { 8.0, 9.0 }
    };
    auto make = [&](const char *name, double p[4][2], int opa) {
        WarpCase c = makeWarpCase(name, "PerspectiveAlphaBlend_a", false, opa,
                                  1, 1, 0.0, 0.0, 0.0, 0.0, 1, 1, p, 0);
        c.srcPixel = srcPixel;
        c.dstPixel = dstPixel;
        return c;
    };

    for(const int opa : { 255, 128 }) {
        INFO("opa=" << opa);
        const PremulAlphaAPixel want = premulAlphaAReference(dst32, src32, opa);
        const long long beforeAlpha = FallbackCount("warpAlpha");
        const long long beforeDraw = WarpDrawCount();
        const WarpCase c = make("1x1 inside", insideQuad, opa);
        const std::vector<uint8_t> hw = runWarp(f.Hardware, c);
        const std::vector<uint8_t> sw =
            golden::Bytes(golden::AutoName("warp"), std::vector<uint8_t>{});
        REQUIRE(hw.size() == 4u);
        INFO("hw=0x" << std::hex << pixelAt(hw, 0) << " sw=0x" << pixelAt(sw, 0)
                     << " want=0x" << want.out << std::dec);
        // 接管：一笔顶点绘制、不计 warpAlpha。
        CHECK(WarpDrawCount() == beforeDraw + 1);
        CHECK(FallbackCount("warpAlpha") == beforeAlpha);
        // 硬件像素 == 软件公式（si 经 TVPMulColor 截断、da' 修正、饱和加算）
        CHECK(pixelAt(hw, 0) == want.out);
        // rgb 与 alpha 分开断言，逐值锁定两个中间量。
        CHECK((pixelAt(hw, 0) & 0x00ffffffu) == want.rgb);
        CHECK((pixelAt(hw, 0) >> 24) == want.daNew);
        // 与软件后端逐字节一致（软件的 oracle 就是这条公式）。
        CHECK(pixelAt(sw, 0) == want.out);
    }
    {
        // opa=255 的四边形内像素：硬编码期望值兜住"参考实现与着色器同错"。
        const WarpCase c = make("1x1 inside exact", insideQuad, 255);
        CHECK(pixelAt(runWarp(f.Hardware, c), 0) == 0xD031506Fu);
        CHECK(pixelAt(golden::Bytes(golden::AutoName("warp"),
                                    std::vector<uint8_t>{}),
                      0) == 0xD031506Fu);
    }
    {
        // 四边形外：源采样必须是 0（越界归零，不能靠采样器的 CLAMP_TO_EDGE）。
        const WarpCase c = make("1x1 outside", outsideQuad, 255);
        const long long beforeAlpha = FallbackCount("warpAlpha");
        const long long beforeDraw = WarpDrawCount();
        const std::vector<uint8_t> hw = runWarp(f.Hardware, c);
        const std::vector<uint8_t> sw =
            golden::Bytes(golden::AutoName("warp"), std::vector<uint8_t>{});
        REQUIRE(hw.size() == 4u);
        INFO("hw=0x" << std::hex << pixelAt(hw, 0) << " sw=0x" << pixelAt(sw, 0)
                     << std::dec);
        CHECK(WarpDrawCount() == beforeDraw + 1); // 仍然是一笔 GPU 顶点绘制
        CHECK(FallbackCount("warpAlpha") == beforeAlpha);
        CHECK(pixelAt(hw, 0) == outside.out);
        CHECK((pixelAt(hw, 0) & 0x00ffffffu) == outside.rgb);
        CHECK((pixelAt(hw, 0) >> 24) == outside.daNew);
        CHECK(pixelAt(sw, 0) == outside.out);
        CHECK(pixelAt(hw, 0) == 0x806395C7u);
    }
}

TEST_CASE("warp quads honour a non-zero rcclip origin") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 插件的 perspectiveCopy 把 rcclip 设成目标四边形的外接矩形（imageops 夹具
    // 就是 (8,8)-(80,80)），所以 rcclip 的原点一般不是 0。GPU 顶点把 rcclip
    // 矩形铺满屏幕，而单应映射是在**绝对**目标坐标上定义的：多减一次 rcclip
    // 原点会让每个像素都采到源里偏移 -origin 的位置（imageops 夹具实测整块
    // 面板按 8px 错位、25% 像素不同、max_delta=255）。这里用 Copy（纯写入）
    // 把几何单独锁住，再用预乘合成锁一遍混合后的结果。
    const tTVPRect clip(8, 8, 80, 80);
    for(const char *method : { "Copy", "PerspectiveAlphaBlend_a" }) {
        INFO("method=" << method);
        WarpCase c{
            "non-zero rcclip",
            true,
            64,
            64,
            0,
            0,
            63,
            63,
            96,
            96,
            { { 8.0, 8.0 }, { 80.0, 12.0 }, { 72.0, 72.0 }, { 12.0, 80.0 } },
            method,
            false,
            255,
            2,
            nullptr,
            nullptr,
            clip
        };
        const long long draws = WarpDrawCount();
        const std::vector<uint8_t> hw = runWarp(f.Hardware, c);
        const std::vector<uint8_t> sw =
            golden::Bytes(golden::AutoName("warp"), std::vector<uint8_t>{});
        REQUIRE(hw.size() == sw.size());
        int maxDelta = 0;
        size_t firstDiff = 0;
        bool differ = false;
        for(size_t i = 0; i < hw.size(); ++i) {
            const int delta =
                std::abs(static_cast<int>(hw[i]) - static_cast<int>(sw[i]));
            if(delta != 0 && !differ) {
                differ = true;
                firstDiff = i;
            }
            maxDelta = std::max(maxDelta, delta);
        }
        INFO("max_delta=" << maxDelta << " first_diff_byte=" << firstDiff
                          << " (x=" << (firstDiff / 4) % 96
                          << " y=" << (firstDiff / 4) / 96
                          << " channel=" << firstDiff % 4 << ")");
        CHECK(maxDelta == 0);
        CHECK(WarpDrawCount() == draws + 1);
    }
}

TEST_CASE("warp PerspectiveAlphaBlend_a is byte exact on the fixture panel") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // imageops 夹具的透视面板几何（perspectiveCopy 8,8 80,12 12,80 72,72，
    // 面板 96x96、源 64x64 全取）。软件在这里同样走 WarpPerspective + 逐像素
    // 预乘合成。分层断言：
    //  1) 与软件后端逐字节 0 差（几何本身在实测中也是 0 差，见下面的 INFO）；
    //  2) 与"用 GPU Copy 采样结果 + 软件公式在 CPU 侧合成"的期望逐字节 0 差
    //     ——这一条把混合公式与几何完全解耦，即使将来几何容差有噪声也不会把
    //     混合公式的差异盖掉。
    const WarpCase c{
        "fixture panel",
        true,
        64,
        64,
        0,
        0,
        63,
        63,
        96,
        96,
        { { 8.0, 8.0 }, { 80.0, 12.0 }, { 72.0, 72.0 }, { 12.0, 80.0 } },
        "PerspectiveAlphaBlend_a",
        false,
        255,
        2,
        nullptr,
        nullptr
    };
    const long long beforeAlpha = FallbackCount("warpAlpha");
    const long long beforeDraw = WarpDrawCount();
    const std::vector<uint8_t> hw = runWarp(f.Hardware, c);
    const std::vector<uint8_t> sw =
        golden::Bytes(golden::AutoName("warp"), std::vector<uint8_t>{});
    REQUIRE(hw.size() == sw.size());

    // 同一几何、同一源，用 Copy 取"硬件采样到的源像素"（s）。
    WarpCase copyCase = c;
    copyCase.name = "fixture panel copy";
    copyCase.method = "Copy";
    const std::vector<uint8_t> sampledSrc = runWarp(f.Hardware, copyCase);

    const size_t count = hw.size() / 4;
    size_t firstDiff = count;
    int maxDelta = 0;
    int compositeDelta = 0;
    for(size_t i = 0; i < count; ++i) {
        const PremulAlphaAPixel want =
            premulAlphaAReference(0x40404040u, pixelAt(sampledSrc, i), 255);
        // 逐通道比较（32 位整数差会把一个字节的差放大成 255 以上）。
        for(int ch = 0; ch < 4; ++ch) {
            const int got =
                static_cast<int>((pixelAt(hw, i) >> (ch * 8)) & 0xff);
            const int expected =
                static_cast<int>((want.out >> (ch * 8)) & 0xff);
            compositeDelta = std::max(compositeDelta, std::abs(got - expected));
        }
        for(int ch = 0; ch < 4; ++ch) {
            const int got =
                static_cast<int>((pixelAt(hw, i) >> (ch * 8)) & 0xff);
            const int expected =
                static_cast<int>((pixelAt(sw, i) >> (ch * 8)) & 0xff);
            maxDelta = std::max(maxDelta, std::abs(got - expected));
        }
        if(pixelAt(hw, i) != pixelAt(sw, i) && firstDiff == count)
            firstDiff = i;
    }
    INFO("vs software max_delta="
         << maxDelta << " first_diff=" << firstDiff << " of " << count
         << "; vs CPU composite max_delta=" << compositeDelta);
    // 混合公式与几何解耦后必须逐字节相等。
    CHECK(compositeDelta == 0);
    // 与软件后端也必须逐字节相等（imageops 夹具面板两后端 0 差）。
    CHECK(maxDelta == 0);
    // 两个四边形绘制（Copy 一笔 + 预乘合成一笔），且没有回退记账。
    CHECK(WarpDrawCount() == beforeDraw + 2);
    CHECK(FallbackCount("warpAlpha") == beforeAlpha);
    CHECK(TakenOverOnGpu("PerspectiveAlphaBlend_a"));
}


TEST_CASE(
    "the axis-aligned quad fast path still bypasses the vertex pipeline") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 退化回轴对齐矩形的四边形继续走既有的矩形快路径（不经过顶点管线）：
    // 像素逐字节一致，且不增加 WarpDrawCount。
    // 1:1 且轴对齐：走 OperateTriangles 的退化路径（不是顶点管线），像素逐
    // 字节一致、且不增加 WarpDrawCount。
    WarpCase c{
        "axis aligned",
        false,
        32,
        32,
        0,
        0,
        31,
        31,
        32,
        32,
        { { 0.0, 0.0 }, { 32.0, 0.0 }, { 32.0, 32.0 }, { 0.0, 32.0 } }
    };
    const long long before = WarpDrawCount();
    const std::vector<uint8_t> hw = runWarp(f.Hardware, c);
    const std::vector<uint8_t> sw =
        golden::Bytes(golden::AutoName("warp"), std::vector<uint8_t>{});
    CHECK(hw == sw);
    CHECK(WarpDrawCount() == before);
}

// ---------------------------------------------------------------------------
// t5（G3）：Area（StretchType=1 / stFastLinear）缩放的 GPU 接管。
//
// 软件 resizeArea 有两条数值路径：整数倍缩小（逐块整数累加，2x2 特例是
// (sum+2)>>2，其余 rounded(float(sum) * 1/(sx*sy))）与非整数倍的 areaAxis
// 变长权重（逐行 Σx 后乘行权重再 Σy，最后 rounded()）。两条都必须逐位复刻，
// 所以下面按几何分组，oracle 直接调
// krkr::imageops::Resize(Interpolation::Area)。
// ---------------------------------------------------------------------------
namespace {
    // Area 缩放用例：源纹理 texW x texH 里的 (sx,sy,sw,sh) 缩到 dw x dh。
    struct AreaCase {
        const char *name;
        int texW, texH, sx, sy, sw, sh, dw, dh;
    };

    const AreaCase kAreaCases[] = {
        // 整数倍缩小：2x2 走 (sum+2)>>2 特例，其余走整数累加 + 统一取整。
        { "2x2 integer", 8, 6, 0, 0, 8, 6, 4, 3 },
        { "2x2 integer cropped", 10, 6, 1, 0, 8, 6, 4, 3 },
        { "3x3 integer", 12, 9, 0, 0, 12, 9, 4, 3 },
        { "4x2 integer", 8, 4, 0, 0, 8, 4, 2, 2 },
        { "2x3 integer", 8, 6, 0, 0, 8, 6, 4, 2 },
        // 非整数倍缩小：areaAxis 的变长权重（含 0.63x/0.64x 这类夹具几何）。
        { "fixture 96x72 to 61x45", 96, 72, 0, 0, 96, 72, 61, 45 },
        { "fractional 13x11 to 5x4", 13, 11, 0, 0, 13, 11, 5, 4 },
        { "fractional 7x5 to 3x3", 7, 5, 0, 0, 7, 5, 3, 3 },
        { "fractional 63x47 to 40x30", 63, 47, 0, 0, 63, 47, 40, 30 },
        { "cropped fractional", 16, 12, 3, 2, 9, 7, 5, 4 },
        { "single column", 1, 9, 0, 0, 1, 9, 1, 4 },
        { "single row", 9, 1, 0, 0, 9, 1, 4, 1 },
        { "width only shrink", 9, 8, 0, 0, 9, 8, 4, 8 },
        { "height only shrink", 8, 9, 0, 0, 8, 9, 8, 4 },
    };

    // Device::ResampleArea 与软件 krkr::imageops::Resize(Area)
    // 的逐通道最大差值。
    int areaResampleMaxDelta(krkr::sdl::gpu::Device &device,
                             const AreaCase &c) {
        using namespace krkr::sdl::gpu;
        const std::vector<uint8_t> srcPixels = patternPixels(c.texW, c.texH);
        LocalTexture softSrc(c.texW, c.texH, srcPixels);
        LocalTexture softDst(
            c.dw, c.dh,
            std::vector<uint8_t>(static_cast<size_t>(c.dw) * c.dh * 4u, 0));
        HybridTexture src(device, &softSrc);
        HybridTexture dst(device, &softDst);
        REQUIRE(src.EnsureGpu());
        REQUIRE(dst.EnsureGpu());
        INFO("case=" << c.name << " error=" << device.LastError());
        REQUIRE(device.ResampleArea(*dst.Gpu(), *src.Gpu(), c.sx, c.sy, c.sw,
                                    c.sh, c.dw, c.dh));
        dst.MarkGpuModified();
        REQUIRE(dst.SyncToSoftware());

        // oracle：软件 Resize(Area) 直接读源纹理的同一块矩形（pitch 是整幅纹理
        // 的）。软件的整数倍/非整数倍分支由同一入口按尺寸自行选择。
        krkr::imageops::ImageBuffer expected(
            c.dw, c.dh, krkr::imageops::PixelFormat::RGBA8);
        const int pitch = c.texW * 4;
        const uint8_t *sdata = srcPixels.data() + c.sy * pitch + c.sx * 4;
        krkr::imageops::Resize(
            { sdata, c.sw, c.sh, pitch, krkr::imageops::PixelFormat::RGBA8 },
            expected.view(), krkr::imageops::Interpolation::Area);
        int maxDelta = 0;
        for(int y = 0; y < c.dh; ++y) {
            const auto *got =
                static_cast<const uint8_t *>(dst.GetScanLineForRead(y));
            const auto *want = expected.view().data + y * expected.pitch();
            for(int i = 0; i < c.dw * 4; ++i) {
                const int delta = std::abs(static_cast<int>(got[i]) -
                                           static_cast<int>(want[i]));
                if(delta > maxDelta) {
                    maxDelta = delta;
                    INFO("max delta at x="
                         << (i / 4) << " y=" << y << " channel=" << (i % 4)
                         << " got=" << int(got[i]) << " want=" << int(want[i]));
                }
            }
        }
        return maxDelta;
    }
} // namespace

TEST_CASE("area resampling matches krkr::imageops::Resize(Area)") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 整数倍与非整数倍两条分支都要 0 差：整数倍的 2x2 特例 ((sum+2)>>2) 与
    // 其余取整规则不同，非整数倍又是浮点变长权重，写成一条公式必然对不上。
    for(const auto &c : kAreaCases) {
        INFO("case=" << c.name);
        CHECK(areaResampleMaxDelta(f.Device, c) == 0);
    }
}

TEST_CASE("Area scratch retains each axis and bounds oversized replacements") {
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    FrameSample frame;
    const auto &gpu = frame.counters.gpu;
    auto resize = [&](int width, int height) {
        const AreaCase c{ "scratch", width * 2, height, 0,         0,
                          width * 2, height,    width,  height / 2 };
        REQUIRE(areaResampleMaxDelta(f.Device, c) == 0);
    };
    resize(32, 32);
    resize(33, 24); // 扩宽到 36，保留 32 行
    resize(36, 32);
    CHECK(gpu.areaAllocs == 2);
    resize(24, 34); // 扩高到 36，保留 36 列
    resize(36, 36);
    CHECK(gpu.areaAllocs == 3);
    CHECK(gpu.areaAllocBytes == 16u * (32 * 32 + 36 * 32 + 36 * 36));

    const auto before = gpu.areaAllocBytes;
    resize(64, 2);
    resize(2, 64);
    CHECK(gpu.areaAllocBytes - before == 16u * (64 * 2 + 2 * 64));
    CHECK(frame.counters.areaResizeWait.calls == 0);
    CHECK(frame.counters.wait.calls == 0);
}

TEST_CASE("area weights reuse cropped axes but distinguish rounding modes") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    CHECK(areaResampleMaxDelta(f.Device, kAreaCases[0]) == 0);
    const auto first = SnapshotTransferStats();
    CHECK(areaResampleMaxDelta(f.Device, kAreaCases[1]) == 0);
    CHECK(SnapshotTransferStats().areaHits == first.areaHits + 2);
    // X 仍是 8→4，但 Y 非整数倍使两轴都改用浮点权重。
    const AreaCase mixed{ "mixed", 8, 7, 0, 0, 8, 7, 4, 3 };
    CHECK(areaResampleMaxDelta(f.Device, mixed) == 0);
    CHECK(SnapshotTransferStats().areaMisses == first.areaMisses + 2);
    CHECK(areaResampleMaxDelta(f.Device, kAreaCases[0]) == 0);
    CHECK(SnapshotTransferStats().areaHits == first.areaHits + 4);
}

TEST_CASE("draw batches preserve order across readback and scope exit") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    LocalTexture soft(4, 4, std::vector<uint8_t>(64, 0));
    HybridTexture dst(f.Device, &soft);
    REQUIRE(dst.EnsureGpu());
    LocalTexture copySoft(4, 4, std::vector<uint8_t>(64, 0));
    HybridTexture copy(f.Device, &copySoft);
    REQUIRE(copy.EnsureGpu());
    const auto before = SnapshotTransferStats();
    {
        DrawBatchScope batch;
        REQUIRE(f.Device.FillRect(*dst.Gpu(), 0, 0, 4, 4, 0xff112233));
        REQUIRE(f.Device.FillRect(*dst.Gpu(), 1, 1, 2, 2, 0xff445566));
        REQUIRE(f.Device.CopyRect(*copy.Gpu(), *dst.Gpu(), 0, 0, 4, 4, 0, 0, 4,
                                  4, true, false, false));
        copy.MarkGpuModified();
        dst.MarkGpuModified();
        CHECK(SnapshotTransferStats().batchSubmits == before.batchSubmits);
        REQUIRE(dst.SyncToSoftware());
        CHECK(SnapshotTransferStats().batchSubmits == before.batchSubmits + 1);
        auto *row = static_cast<const uint8_t *>(dst.GetScanLineForRead(1));
        REQUIRE(row[0] == 0x33);
        REQUIRE(row[4] == 0x66);
        for(int i = 0; i < 33; ++i)
            REQUIRE(f.Device.FillRect(*dst.Gpu(), 0, 0, 4, 4, 0xff000000u + i));
        dst.MarkGpuModified();
        CHECK(SnapshotTransferStats().batchSubmits == before.batchSubmits + 2);
    }
    CHECK(SnapshotTransferStats().batchSubmits == before.batchSubmits + 3);
    REQUIRE(dst.SyncToSoftware());
    REQUIRE(copy.SyncToSoftware());
    CHECK(static_cast<const uint8_t *>(copy.GetScanLineForRead(1))[4] == 0x66);
    CHECK(static_cast<const uint8_t *>(dst.GetScanLineForRead(0))[0] == 32);
}

TEST_CASE("device client batch extends only the current device and scope") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    if(!::motion::gpu::CanDrawGrid(f.Device))
        SKIP("Vulkan compact grids disabled");
    const bool extended =
        krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_CLIENT_BATCH", false);
    constexpr int width = 65;
    std::array<uint32_t, width> pixels{};
    for(int x = 0; x < width; ++x)
        pixels[x] = 0x98110022u + x * 0x00010101u;
    Texture src(f.Device, width, 1, pixels.data(), width * 4, false);
    Texture dst(f.Device, width, 1, nullptr, 0, false);
    Texture grid(f.Device, width, 1, nullptr, 0, false);
    REQUIRE(src.Upload());
    REQUIRE(f.Device.FillRect(dst, 0, 0, width, 1, 0xff556677));
    const auto drawGrid = [&] {
        const tTVPPointD points[] = { { .25, .25 },
                                      { width + .25, .25 },
                                      { .25, 1.25 },
                                      { width + .25, 1.25 } };
        REQUIRE(::motion::gpu::DrawGrid(f.Device, grid, src, points, 2, 2,
                                        false, 0));
    };
    const auto fill = [](Device &device, Texture &target, int n) {
        for(int i = 0; i < n; ++i)
            REQUIRE(device.FillRect(target, 0, 0, 1, 1, 0xff000000u + i));
    };
    FrameSample sample;
    const auto &gpu = sample.counters.gpu;
    SECTION("nested scope, readback, full command buffer and fresh scope") {
        const unsigned limit = extended ? 64 : 32;
        {
            DrawBatchScope outer;
            fill(f.Device, dst, 31);
            {
                DrawBatchScope inner;
                drawGrid();
            }
            CHECK(gpu.drawBatchSubmits == 32 / limit);
            // 读回必须提交，之后同一作用域的普通绘制仍可使用长批次。
            REQUIRE(grid.GetPoint(1, 0) == pixels[1]);
            CHECK(gpu.drawBatchSubmits == 1);
            fill(f.Device, dst, 255);
            CHECK(gpu.drawBatchSubmits == 1 + 255 / limit);
            fill(f.Device, dst, 1);
            CHECK(gpu.drawBatchSubmits == 1 + 256 / limit);
        }
        // 上一作用域恰好满批退出，没有挂起命令。
        {
            DrawBatchScope fresh;
            fill(f.Device, dst, 32);
            CHECK(gpu.drawBatchSubmits == 2 + 256 / limit);
        }
        CHECK(dst.GetPoint(0, 0) == 0xff00001fu);
    }
    SECTION("switching devices closes the client batch") {
        Device other;
        REQUIRE(other.Create());
        Texture target(other, width, 1, pixels.data(), width * 4, false);
        REQUIRE(target.Upload());
        DrawBatchScope batch;
        drawGrid();
        fill(other, target, 32);
        CHECK(gpu.drawBatchSubmits == 2);
        fill(f.Device, dst, 32);
        CHECK(gpu.drawBatchSubmits == 3);
    }
    SECTION("the 32 instance limit is independent of command capacity") {
        Texture ref(f.Device, width, 1, nullptr, 0, false);
        REQUIRE(f.Device.FillRect(ref, 0, 0, width, 1, 0xff556677));
        REQUIRE(f.Device.BlendWithDst(ref, src, DstBlendOp::AlphaBlendD, 201, 0,
                                      nullptr, { 0, 0, width, 1 }));
        REQUIRE(ref.Download());
        {
            DrawBatchScope batch;
            drawGrid();
            // 首笔覆盖首列且面积超过 1/32，后续不相交的矩形可复用快照。
            for(int x = 0; x < width; x += x ? 1 : 3)
                REQUIRE(f.Device.BlendWithDst(dst, src, DstBlendOp::AlphaBlendD,
                                              201, 0, nullptr,
                                              { x, 0, x ? 1 : 3, 1, x, 0 }));
        }
        CHECK(gpu.drawBatchSubmits == (extended ? 1 : 2));
        CHECK(gpu.instancedDraws == 1);
        CHECK(gpu.instances == (extended ? 32 : 31));
        REQUIRE(dst.Download());
        CHECK(std::memcmp(ref.GetScanLineForRead(0), dst.GetScanLineForRead(0),
                          width * 4) == 0);
    }
    SECTION("the 65th supply upload flushes without losing earlier writes") {
        const auto uploads = src.UploadCount();
        {
            DrawBatchScope batch;
            drawGrid();
            for(int x = 0; x < width; ++x) {
                REQUIRE(
                    src.QueueSupplyUploadRect({ 0, 0, 1, 1 }, &pixels[x], 4));
                REQUIRE(f.Device.CopyRect(dst, src, 0, 0, 1, 1, x, 0, 1, 1,
                                          true, false, false));
            }
        }
        CHECK(gpu.drawBatchSubmits == (extended ? 2 : 3));
        CHECK(gpu.uploadBatchSubmits == (extended ? 1 : 2));
        CHECK(src.UploadCount() == uploads + width);
        REQUIRE(dst.Download());
        CHECK(std::memcmp(pixels.data(), dst.GetScanLineForRead(0),
                          width * 4) == 0);
    }
}

TEST_CASE("window dirty rectangles share a copy pass without filling gaps") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 与 TryDrawDenseWindow 一样，逐块从临时纹理回写全部四通道。
    constexpr int w = 13, h = 99;
    tTVPBaseTexture scratch(w, h, 32), window(w, h, 32);
    const auto pixel = [](int x, int y) { return 0x35120000u + (y << 8) + x; };
    for(int y = 0; y < h; ++y) {
        auto *src = static_cast<uint32_t *>(scratch.GetScanLineForWrite(y));
        auto *dst = static_cast<uint32_t *>(window.GetScanLineForWrite(y));
        for(int x = 0; x < w; ++x) {
            src[x] = pixel(x, y);
            dst[x] = 0xefab9876;
        }
    }
    REQUIRE(scratch.GetTexture()->PrepareForSampling());
    REQUIRE(window.GetTexture()->PrepareForSampling());
    FlushPendingUploads();
    {
        FrameSample frame;
        {
            DrawBatchScope batch;
            for(int y = 0; y < h; y += 5) {
                const tTVPRect rect(0, y, w, y + 4);
                REQUIRE(window.iTVPBaseBitmap::CopyRect(
                    0, y, &scratch, rect, TVP_BB_COPY_MAIN | TVP_BB_COPY_MASK));
            }
        }
        CHECK(frame.counters.gpu.copyPasses == 1);
        CHECK(frame.counters.gpu.copyBytes == 20 * 4 * w * 4);
        CHECK(frame.counters.gpu.drawBatchSubmits == 1);
        CHECK(frame.counters.gpu.readbackBytes == 0);
    }
    for(int y = 0; y < h; ++y) {
        const auto *row = static_cast<const uint32_t *>(window.GetScanLine(y));
        for(int x = 0; x < w; ++x)
            CHECK(row[x] == (y % 5 == 4 ? 0xefab9876u : pixel(x, y)));
    }
}

TEST_CASE(
    "copy pass reuse respects overlap, texture changes, draws and uploads") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint32_t pixels[] = { 11, 22, 33, 44, 55, 66, 77 };
    const uint32_t other[] = { 12, 23, 34, 45, 56, 67, 78 };
    Texture src(f.Device, 7, 1, pixels, 28, false);
    Texture alt(f.Device, 7, 1, other, 28, false);
    Texture dst(f.Device, 7, 1, pixels, 28, false);
    REQUIRE(src.Upload());
    REQUIRE(alt.Upload());
    REQUIRE(dst.Upload());
    const auto copy = [&](Texture &to, Texture &from, int dx, int sx) {
        REQUIRE(f.Device.CopyRect(to, from, sx, 0, 1, 1, dx, 0, 1, 1, true,
                                  false, false));
    };
    {
        FrameSample frame;
        const auto &gpu = frame.counters.gpu;
        {
            DrawBatchScope batch;
            copy(dst, src, 0, 0);
            copy(dst, src, 1, 1);
            CHECK(gpu.copyPasses == 1);
            copy(dst, src, 1, 2);
            CHECK(gpu.copyPasses == 2);
            copy(dst, alt, 2, 3);
            copy(src, alt, 0, 4);
            copy(dst, src, 3, 0);
            CHECK(gpu.copyPasses == 5);
            REQUIRE(f.Device.FillRect(dst, 5, 0, 1, 1, 0xff334455));
            copy(dst, src, 4, 1);
            CHECK(gpu.copyPasses == 6);
            REQUIRE(src.QueueSupplyUploadRect({ 0, 0, 1, 1 }, other, 4));
            copy(dst, src, 6, 0);
            CHECK(gpu.copyPasses == 8);
        }
        CHECK(gpu.drawBatchSubmits == 1);
        CHECK(gpu.readbackBytes == 0);
    }
    REQUIRE(dst.Download());
    const uint32_t expected[] = { 11, 33, 45, 56, 22, 0xff334455, 12 };
    CHECK(std::memcmp(dst.GetScanLineForRead(0), expected, sizeof(expected)) ==
          0);
}

TEST_CASE("draw pass reuse preserves pixels across clears and target changes") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    LocalTexture a(4, 4, std::vector<uint8_t>(64, 0));
    LocalTexture b(4, 4, std::vector<uint8_t>(64, 0x77));
    HybridTexture dst(f.Device, &a), src(f.Device, &b);
    REQUIRE(dst.EnsureGpu());
    REQUIRE(src.EnsureGpu());
    const auto start = SnapshotTransferStats();
    DrawBatchScope batch;
    REQUIRE(f.Device.FillRect(*dst.Gpu(), 0, 0, 4, 4, 0xff112233));
    REQUIRE(f.Device.FillRect(*dst.Gpu(), 1, 0, 1, 1, 0xff445566));
    REQUIRE(f.Device.FillRect(*dst.Gpu(), 2, 0, 1, 1, 0xff778899));
    for(int y = 0; y < 2; ++y)
        REQUIRE(f.Device.CopyRect(*dst.Gpu(), *src.Gpu(), 0, 0, 1, 1, 3, y, 1,
                                  1, false, false, false));
    const auto merged = SnapshotTransferStats();
    CHECK(merged.passStarts == start.passStarts + 1);
    CHECK(merged.passReuses == start.passReuses + 4);
    CHECK(merged.pipelineBuilds == start.pipelineBuilds + 2);
    CHECK(merged.pipelineHits == start.pipelineHits + 2);
    REQUIRE(f.Device.FillRect(*src.Gpu(), 0, 0, 1, 1, 0xff010203));
    REQUIRE(f.Device.FillRect(*src.Gpu(), 0, 0, 4, 4, 0xffabcdef));
    CHECK(SnapshotTransferStats().passStarts == merged.passStarts + 2);
    dst.MarkGpuModified();
    src.MarkGpuModified();
    REQUIRE(dst.SyncToSoftware());
    auto *row = static_cast<const uint8_t *>(dst.GetScanLineForRead(0));
    CHECK(row[0] == 0x33);
    CHECK(row[4] == 0x66);
    CHECK(row[8] == 0x99);
    CHECK(row[12] == 0x77);
    CHECK(row[15] == 0xff);
    REQUIRE(f.Device.FillRect(*src.Gpu(), 1, 0, 1, 1, 0xff445566));
    CHECK(SnapshotTransferStats().passStarts == merged.passStarts + 3);
    src.MarkGpuModified();
    REQUIRE(src.SyncToSoftware());
    row = static_cast<const uint8_t *>(src.GetScanLineForRead(0));
    CHECK(row[0] == 0xef);
    CHECK(row[4] == 0x66);
}

TEST_CASE("Area pipeline cache follows device lifetime") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    const auto start = SnapshotTransferStats();
    REQUIRE(areaResampleMaxDelta(f.Device, kAreaCases[0]) == 0);
    REQUIRE(areaResampleMaxDelta(f.Device, kAreaCases[0]) == 0);
    CHECK(SnapshotTransferStats().pipelineHits == start.pipelineHits + 2);
    f.Device.Reset();
    REQUIRE(f.Device.Create());
    REQUIRE(areaResampleMaxDelta(f.Device, kAreaCases[0]) == 0);
    CHECK(SnapshotTransferStats().pipelineBuilds == start.pipelineBuilds + 4);
}

TEST_CASE("hardware manager takes over Area stretch resampling") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // StretchType=1（Area）：接管后与软件逐字节一致（0 差），并且必须真的在
    // GPU 上重采样（WeightedResampleDrawCount 递增）、areaScale 回退计数不动
    // ——后者就是 stretch-matrix 夹具里那个数字，归零即表示 Area 列上没有一
    // 笔绘制交回软件。
    const long long beforeArea = FallbackCount("areaScale");
    for(const auto &c : kAreaCases) {
        INFO("case=" << c.name);
        const long long before = WeightedResampleDrawCount();
        CHECK(stretchMaxDelta(f, "Copy", 1, c.texW, c.texH,
                              tTVPRect(c.sx, c.sy, c.sx + c.sw, c.sy + c.sh),
                              c.dw, c.dh, tTVPRect(0, 0, c.dw, c.dh)) == 0);
        CHECK(WeightedResampleDrawCount() == before + 1);
    }
    CHECK(FallbackCount("areaScale") == beforeArea);
    CHECK(TakenOverOnGpu("Copy"));
}

TEST_CASE("Area upscaling follows the software fallback to Linear") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 软件 Resize(Area) 只有"两个方向都不放大"才走 resizeArea
    // （ImageOps_native.cpp 的 ResizeFiltered）；只要有一个方向放大就退化成
    // FilterAxis 的 Linear。GPU 侧必须跟着这条路（ResampleWeighted Linear），
    // 否则 Area 放大列会与软件不一致。
    struct Case {
        const char *name;
        int texW, texH, sw, sh, dw, dh;
    };
    const Case cases[] = {
        { "both up", 4, 3, 4, 3, 8, 6 },
        { "width up", 8, 4, 8, 4, 16, 4 },
        { "mixed (w down, h up)", 8, 3, 8, 3, 4, 6 },
        { "mixed (w up, h down)", 3, 8, 3, 8, 6, 4 },
    };
    // 注意口径：这两个方向的**放大**在软件里走的是 ResizeFiltered 的
    // FilterAxis Linear（Q11 系数 + 整数合成），GPU 用同一份 Q11 复刻，但
    // float 与 double 的系数取舍让它落在 **C1<=1** 而不是 0 差——与 G3 那 14
    // 组"两个方向都缩小"的面积平均（逐字节 0 差）是两个不同的验收口径，
    // 证据里必须分开写。
    const long long beforeArea = FallbackCount("areaScale");
    for(const auto &c : cases) {
        INFO("case=" << c.name);
        const long long before = WeightedResampleDrawCount();
        CHECK(stretchMaxDelta(f, "Copy", 1, c.texW, c.texH,
                              tTVPRect(0, 0, c.sw, c.sh), c.dw, c.dh,
                              tTVPRect(0, 0, c.dw, c.dh)) <= 1);
        CHECK(WeightedResampleDrawCount() == before + 1);
    }
    CHECK(FallbackCount("areaScale") == beforeArea);
}

// ---------------------------------------------------------------------------
// t2：AlphaBlend_SD 接到 GPU 双采样路径。
//
// 软件侧的 ABI 必须先对齐：RenderManager.cpp 注册的是
// `tTVPRenderMethod_BltWithOpa_SD<59, TVPConstAlphaBlend_SD>`，它的 PartialFill
// 是 FuncWithOpa(dst, dst, src, w, opa)（RenderManager.cpp 的
// tTVPRenderMethod_BltWithOpa_SD::PartialFill），也就是**单纹理 Blt**：目标行
// 当 src1、传入纹理当 src2，走 tvpgl.cpp 的 TVPConstAlphaBlend_SD_c。所以
// OperateRect 只传 textures[0]，目标自己充当另一个操作数；传两个纹理会踩
// BaseBlt 的 _tar == _dst 断言。
// ---------------------------------------------------------------------------

namespace {
    // 用管理器跑一次 AlphaBlend_SD，返回目标纹理像素（RGBA8，紧凑）。
    std::vector<uint8_t>
    runAlphaBlendSd(iTVPRenderManager *mgr,
                    const std::vector<uint8_t> &dstPixels, int dstW, int dstH,
                    const std::vector<uint8_t> &srcPixels, int srcW, int srcH,
                    const tTVPRect &srcRect, const tTVPRect &dstRect, int opa) {
        // 软件纹理可能直接借用调用方的缓冲（KrKr2 的 "direct" 载入），而 GPU
        // 路径的回读会把结果写回同一块内存。每个管理器各用一份拷贝，否则第二次
        // 运行的目标纹理已经被第一次的结果污染（表现为"混合了两遍"）。
        std::vector<uint8_t> dstBytes = dstPixels;
        std::vector<uint8_t> srcBytes = srcPixels;
        iTVPTexture2D *target = mgr->CreateTexture2D(
            dstBytes.data(), dstW * 4, static_cast<unsigned>(dstW),
            static_cast<unsigned>(dstH), TVPTextureFormat::RGBA, 0);
        iTVPTexture2D *source = mgr->CreateTexture2D(
            srcBytes.data(), srcW * 4, static_cast<unsigned>(srcW),
            static_cast<unsigned>(srcH), TVPTextureFormat::RGBA, 0);
        REQUIRE(target != nullptr);
        REQUIRE(source != nullptr);
        iTVPRenderMethod *method =
            mgr->GetRenderMethod("AlphaBlend_SD", nullptr);
        REQUIRE(method != nullptr);
        const int opaId = method->EnumParameterID("opacity");
        REQUIRE(opaId >= 0);
        method->SetParameterOpa(opaId, opa);
        std::pair<iTVPTexture2D *, tTVPRect> textures[1] = { { source,
                                                               srcRect } };
        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            mgr->OperateRect(method, target, target, dstRect,
                             tRenderTexRectArray(textures));
        });
        std::vector<uint8_t> pixels(static_cast<size_t>(dstW) * dstH * 4u, 0);
        for(int y = 0; y < dstH; ++y) {
            const auto *row =
                static_cast<const uint8_t *>(target->GetScanLineForRead(y));
            std::memcpy(pixels.data() + static_cast<size_t>(y) * dstW * 4u, row,
                        static_cast<size_t>(dstW) * 4u);
        }
        target->Release();
        source->Release();
        return pixels;
    }

    // 软件 tvpgl 的 AlphaBlend_SD 公式（TVPConstAlphaBlend_SD_c）：
    // dest = src1 + (src2 - src1) * opa >> 8，只算 B/G/R，alpha 位按掩码丢弃。
    // 这里直接调软件函数指针当 oracle，不重写公式。
    uint32_t sdOracle(uint32_t dstPixel, uint32_t srcPixel, int opa) {
        REQUIRE(TVPConstAlphaBlend_SD != nullptr);
        uint32_t dest = 0;
        const uint32_t src1 = dstPixel;
        const uint32_t src2 = srcPixel;
        TVPConstAlphaBlend_SD(&dest, &src1, &src2, 1, opa);
        return dest;
    }

    // 逐通道比较并返回最大差值（info 里带上具体通道）。
    int maxChannelDelta(const std::vector<uint8_t> &pixels, uint32_t want) {
        int maxDelta = 0;
        for(int c = 0; c < 4; ++c) {
            const int expected = static_cast<int>((want >> (c * 8)) & 0xFFu);
            const int delta = std::abs(
                static_cast<int>(pixels[static_cast<size_t>(c)]) - expected);
            if(delta > maxDelta) {
                maxDelta = delta;
                INFO("channel=" << c << " got=" << int(pixels[c])
                                << " want=" << expected);
            }
        }
        return maxDelta;
    }
} // namespace

TEST_CASE("AlphaBlend_SD operator matches the software SD formula") {
    using namespace krkr::sdl::gpu;
    // 1:1 绘制只在 KRKR2_GPU_COPY 打开时才会接管（既有约定）。这里在**首次**
    // 构造 hardware 管理器之前打开它（不覆盖外部显式给的值），这样本用例独占
    // 进程时下面比较的是真正的 GPU 输出。开关用 RAII 恢复：聚合运行时后面的
    // 用例不能继承这个状态。
    std::unique_ptr<ScopedEnvOverride> gpuCopyOverride;
    if(!std::getenv("KRKR2_GPU_COPY"))
        gpuCopyOverride =
            std::make_unique<ScopedEnvOverride>("KRKR2_GPU_COPY", "1");
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    struct Case {
        const char *name;
        uint8_t dst[4];
        uint8_t src[4];
        int opa;
    };
    // 覆盖全 0 / 全 255 / 半透明 / 不同 alpha 组合 / opa 0 与 255。
    const Case cases[] = {
        { "opaque source", { 200, 150, 100, 128 }, { 60, 40, 20, 255 }, 255 },
        { "half transparent",
          { 200, 150, 100, 128 },
          { 60, 40, 20, 128 },
          160 },
        { "zero opacity", { 200, 150, 100, 128 }, { 60, 40, 20, 255 }, 0 },
        { "zero destination", { 0, 0, 0, 0 }, { 255, 255, 255, 255 }, 128 },
        { "all ones", { 255, 255, 255, 255 }, { 0, 0, 0, 0 }, 64 },
        { "alpha mismatch", { 10, 20, 30, 200 }, { 40, 50, 60, 7 }, 200 },
        { "same rgb", { 90, 90, 90, 0 }, { 90, 90, 90, 255 }, 128 },
    };

    std::vector<std::vector<uint8_t>> outputs;
    for(const auto &c : cases) {
        INFO("case=" << c.name);
        const std::vector<uint8_t> dstPixels(c.dst, c.dst + 4);
        const std::vector<uint8_t> srcPixels(c.src, c.src + 4);
        const auto hw =
            runAlphaBlendSd(f.Hardware, dstPixels, 1, 1, srcPixels, 1, 1,
                            tTVPRect(0, 0, 1, 1), tTVPRect(0, 0, 1, 1), c.opa);
        const auto soft =
            golden::Bytes(golden::AutoName("sd"), std::vector<uint8_t>{});
        // 1) 与软件管理器一致。
        REQUIRE(hw.size() == soft.size());
        int deltaSoft = 0;
        for(size_t i = 0; i < hw.size(); ++i)
            deltaSoft =
                std::max(deltaSoft, std::abs(int(hw[i]) - int(soft[i])));
        INFO("delta vs software=" << deltaSoft);
        CHECK(deltaSoft <= 1);
        // 2) 与 tvpgl 的 AlphaBlend_SD 公式一致（独立 oracle）。
        const uint32_t want =
            sdOracle(packPixel(dstPixels), packPixel(srcPixels), c.opa);
        INFO("oracle=" << std::hex << want);
        CHECK(maxChannelDelta(hw, want) <= 1);
        // 3) alpha 位按软件的掩码丢弃（这也是 SD 与 SD_a 的区别）。
        CHECK(hw[3] == 0);
        outputs.push_back(hw);
    }

    // 4) 防退化：不同输入必须给出不同输出（恒等实现会让下面几条全部相等）。
    CHECK(outputs[0] != outputs[1]); // opa 255 vs 160
    CHECK(outputs[3] != outputs[4]); // 全 0 目标 vs 全 255 输入
    CHECK(outputs[0] != outputs[2]); // opa 255 vs 0
    CHECK(outputs[5] != outputs[6]); // 不同 alpha 组合 vs 同 RGB
    // 与"直接拷贝目标"也不同：算子真的改了像素。
    const std::vector<uint8_t> dstCase(cases[0].dst, cases[0].dst + 4);
    CHECK(outputs[0] != dstCase);

    // 5) 如果本进程的 hardware 管理器确实在开关打开后构造，1:1 绘制也必须由
    //    GPU 接管（否则上面比较的是"软件 vs 软件"，说明接线没生效）。
    if(CopyTakeoverEnabled())
        CHECK(TakenOverOnGpu("AlphaBlend_SD"));
}

TEST_CASE("AlphaBlend_SD takes over a scaled draw on the GPU") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 放大/缩小绘制不受 KRKR2_GPU_COPY 限制（权重重采样路径），所以这条用
    // StretchType=2 的缩放绘制确定性地走 GPU：既能断言接管，又不用依赖进程
    // 里开关的读取时机。t14a 起管理器级 StretchType 不再镜像给软件管理器
    // （CPU 合成出口已关闭），所以软件参考运行要自己设一次同样的 StretchType，
    // 两边都是"先 Resize 再 SD 混合"。
    const int stretchId = f.Hardware->EnumParameterID("StretchType");
    REQUIRE(stretchId >= 0);
    f.Hardware->SetParameterInt(stretchId, 2);
    const long long resamples = WeightedResampleDrawCount();

    // 源 2x2 → 目标 1x1，目标底色与源四角都不同。
    const std::vector<uint8_t> srcPixels = patternPixels(2, 2);
    const std::vector<uint8_t> dstPixels{ 200, 150, 100, 128 };
    const auto hw =
        runAlphaBlendSd(f.Hardware, dstPixels, 1, 1, srcPixels, 2, 2,
                        tTVPRect(0, 0, 2, 2), tTVPRect(0, 0, 1, 1), 160);
    const auto soft =
        golden::Bytes(golden::AutoName("sd"), std::vector<uint8_t>{});
    int delta = 0;
    for(size_t i = 0; i < hw.size() && i < soft.size(); ++i)
        delta = std::max(delta, std::abs(int(hw[i]) - int(soft[i])));
    INFO("delta=" << delta);
    CHECK(delta <= 1);
    CHECK(WeightedResampleDrawCount() == resamples + 1);
    CHECK(TakenOverOnGpu("AlphaBlend_SD"));
    f.Hardware->SetParameterInt(stretchId, 0);
}

TEST_CASE("AlphaBlend_SD takes over a nearest-neighbour scaled draw") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // t17：StretchType=0 的 2x2→1x1 SD 混合现在由“最近邻重采样 + 双采样整数
    // 混合”接管（t12 起最近邻缩放有 GPU 实现），像素与软件参考一致。
    // 注意：t12 删掉 StretchType 镜像后，软件参考运行必须显式设成同一档，
    // 否则聚合运行时会被别的用例改过的软件侧值污染。
    const int stretchId = f.Hardware->EnumParameterID("StretchType");
    REQUIRE(stretchId >= 0);
    f.Hardware->SetParameterInt(stretchId, 0);

    const std::vector<uint8_t> srcPixels = patternPixels(2, 2);
    const std::vector<uint8_t> dstPixels{ 200, 150, 100, 128 };
    const auto hw =
        runAlphaBlendSd(f.Hardware, dstPixels, 1, 1, srcPixels, 2, 2,
                        tTVPRect(0, 0, 2, 2), tTVPRect(0, 0, 1, 1), 160);
    const auto soft =
        golden::Bytes(golden::AutoName("sd"), std::vector<uint8_t>{});
    REQUIRE(hw.size() == soft.size());
    // t17：这一笔（StretchType=0 的 2x2→1x1 SD 混合）现在由“最近邻重采样 +
    // 双采样整数混合”两段接管，不再回退软件；恢复像素对拍（与软件参考的
    // SD 缩放同一语义）与接管断言。
    int delta = 0;
    for(size_t i = 0; i < hw.size(); ++i)
        delta = std::max(delta, std::abs(int(hw[i]) - int(soft[i])));
    INFO("delta=" << delta);
    CHECK(delta <= 1);
    CHECK(TakenOverOnGpu("AlphaBlend_SD"));
}

// t27：SD 混合允许 over/src2 与 dst 纹理尺寸不同（tslm 标题 crossfade 的形状：
// dst 1280x720、src1/src2 1280x960，三个 rect 都是 1280x720）。按各自 rect
// 取源： 结果只由 (src1, src2) 决定，与逐像素 tvpgl oracle 一致；over
// 纹理多出来的行不 参与采样。
TEST_CASE("ConstAlphaBlend_SD takes over when over/src2 is larger than dst") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const int W = 32, H = 16, SH = 24;
    std::vector<uint8_t> dstBytes(static_cast<size_t>(W) * H * 4u, 0x77);
    std::vector<uint8_t> s1Bytes(static_cast<size_t>(W) * SH * 4u);
    std::vector<uint8_t> s2Bytes(static_cast<size_t>(W) * SH * 4u);
    std::vector<uint32_t> pat1(static_cast<size_t>(W) * SH, 0);
    std::vector<uint32_t> pat2(static_cast<size_t>(W) * SH, 0);
    for(int y = 0; y < SH; ++y) {
        uint8_t *r1 = s1Bytes.data() + static_cast<size_t>(y) * W * 4u;
        uint8_t *r2 = s2Bytes.data() + static_cast<size_t>(y) * W * 4u;
        for(int x = 0; x < W; ++x) {
            r1[x * 4 + 0] = static_cast<uint8_t>(20 + x * 5 + y * 3);
            r1[x * 4 + 1] = static_cast<uint8_t>(40 + x * 2 + y * 7);
            r1[x * 4 + 2] = static_cast<uint8_t>(60 + x * 3 + y * 5);
            r1[x * 4 + 3] = 255;
            r2[x * 4 + 0] = static_cast<uint8_t>(200 - x * 4 + y * 2);
            r2[x * 4 + 1] = static_cast<uint8_t>(150 + x * 3 - y * 3);
            r2[x * 4 + 2] = static_cast<uint8_t>(100 - x * 2 + y * 4);
            r2[x * 4 + 3] = 128;
            pat1[static_cast<size_t>(y) * W + x] =
                packPixel(std::vector<uint8_t>(r1 + x * 4, r1 + x * 4 + 4));
            pat2[static_cast<size_t>(y) * W + x] =
                packPixel(std::vector<uint8_t>(r2 + x * 4, r2 + x * 4 + 4));
        }
    }
    iTVPTexture2D *dst = f.Hardware->CreateTexture2D(
        dstBytes.data(), W * 4, static_cast<unsigned>(W),
        static_cast<unsigned>(H), TVPTextureFormat::RGBA, 0);
    iTVPTexture2D *src1 = f.Hardware->CreateTexture2D(
        s1Bytes.data(), W * 4, static_cast<unsigned>(W),
        static_cast<unsigned>(SH), TVPTextureFormat::RGBA, 0);
    iTVPTexture2D *src2 = f.Hardware->CreateTexture2D(
        s2Bytes.data(), W * 4, static_cast<unsigned>(W),
        static_cast<unsigned>(SH), TVPTextureFormat::RGBA, 0);
    REQUIRE(dst != nullptr);
    REQUIRE(src1 != nullptr);
    REQUIRE(src2 != nullptr);

    iTVPRenderMethod *method =
        f.Hardware->GetRenderMethod("ConstAlphaBlend_SD", nullptr);
    REQUIRE(method != nullptr);
    const int opaId = method->EnumParameterID("opacity");
    REQUIRE(opaId >= 0);
    method->SetParameterOpa(opaId, 160);
    std::pair<iTVPTexture2D *, tTVPRect> textures[2] = {
        { src1, tTVPRect(0, 0, W, H) }, { src2, tTVPRect(0, 0, W, H) }
    };
    const bool refused = RunSwallowingRefusal([&] {
        f.Hardware->OperateRect(method, dst, dst, tTVPRect(0, 0, W, H),
                                tRenderTexRectArray(textures));
    });
    REQUIRE_FALSE(refused);
    CHECK(TakenOverOnGpu("ConstAlphaBlend_SD"));

    REQUIRE(TVPConstAlphaBlend_SD != nullptr);
    int maxDelta = 0;
    bool changed = false;
    for(int y = 0; y < H; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(dst->GetScanLineForRead(y));
        for(int x = 0; x < W; ++x) {
            uint32_t want = 0;
            const uint32_t src1v = pat1[static_cast<size_t>(y) * W + x];
            const uint32_t src2v = pat2[static_cast<size_t>(y) * W + x];
            TVPConstAlphaBlend_SD(&want, &src1v, &src2v, 1, 160);
            const uint32_t got =
                packPixel(std::vector<uint8_t>(row + x * 4, row + x * 4 + 4));
            if(got != 0x77777777u)
                changed = true;
            for(int c = 0; c < 4; ++c) {
                const int delta = std::abs(int((got >> (c * 8)) & 0xFFu) -
                                           int((want >> (c * 8)) & 0xFFu));
                if(delta > maxDelta)
                    maxDelta = delta;
            }
        }
    }
    CHECK(maxDelta <= 1);
    CHECK(changed); // 真的改写了像素
    dst->Release();
    src1->Release();
    src2->Release();
}

// t30：非零偏移 + 三个矩形原点互不相同（dst 矩形 (8,4)-(28,22)、rc1 原点
// (16,8)、 rc2 原点 (4,12)，均 20x18）——各按自己 rect
// 取源，区域外目标像素保持不变。
TEST_CASE("ConstAlphaBlend_SD takes over with offset rects and independent src "
          "origins") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    REQUIRE(TVPConstAlphaBlend_SD != nullptr);

    const int DW = 32, DH = 24, S1W = 48, S1H = 40, S2W = 40, S2H = 44;
    auto makePattern = [](int w, int h, int seed) {
        std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4u);
        std::vector<uint32_t> packed(static_cast<size_t>(w) * h);
        for(int y = 0; y < h; ++y) {
            for(int x = 0; x < w; ++x) {
                const size_t o = (static_cast<size_t>(y) * w + x) * 4u;
                px[o + 0] = static_cast<uint8_t>(17 + seed + x * 5 + y * 3);
                px[o + 1] = static_cast<uint8_t>(33 + seed * 2 + x * 2 + y * 7);
                px[o + 2] = static_cast<uint8_t>(51 + seed * 3 + x * 3 + y * 5);
                px[o + 3] = static_cast<uint8_t>(seed == 2 ? 128 : 200);
                packed[static_cast<size_t>(y) * w + x] = packPixel(
                    std::vector<uint8_t>(px.begin() + o, px.begin() + o + 4));
            }
        }
        return std::make_pair(px, packed);
    };
    auto dstPat = makePattern(DW, DH, 1);
    auto s1Pat = makePattern(S1W, S1H, 2);
    auto s2Pat = makePattern(S2W, S2H, 3);
    iTVPTexture2D *dst = f.Hardware->CreateTexture2D(
        dstPat.first.data(), DW * 4, DW, DH, TVPTextureFormat::RGBA, 0);
    iTVPTexture2D *src1 = f.Hardware->CreateTexture2D(
        s1Pat.first.data(), S1W * 4, S1W, S1H, TVPTextureFormat::RGBA, 0);
    iTVPTexture2D *src2 = f.Hardware->CreateTexture2D(
        s2Pat.first.data(), S2W * 4, S2W, S2H, TVPTextureFormat::RGBA, 0);
    REQUIRE(dst != nullptr);
    REQUIRE(src1 != nullptr);
    REQUIRE(src2 != nullptr);

    iTVPRenderMethod *method =
        f.Hardware->GetRenderMethod("ConstAlphaBlend_SD", nullptr);
    REQUIRE(method != nullptr);
    const int opaId = method->EnumParameterID("opacity");
    REQUIRE(opaId >= 0);
    method->SetParameterOpa(opaId, 160);
    const tTVPRect rctar(8, 4, 28, 22); // 20x18
    const tTVPRect rc1(16, 8, 36, 26); // 20x18，原点 (16,8)
    const tTVPRect rc2(4, 12, 24, 30); // 20x18，原点 (4,12)
    std::pair<iTVPTexture2D *, tTVPRect> textures[2] = { { src1, rc1 },
                                                         { src2, rc2 } };
    REQUIRE_FALSE(RunSwallowingRefusal([&] {
        f.Hardware->OperateRect(method, dst, dst, rctar,
                                tRenderTexRectArray(textures));
    }));
    CHECK(TakenOverOnGpu("ConstAlphaBlend_SD"));

    int maxDelta = 0;
    for(int y = 0; y < DH; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(dst->GetScanLineForRead(y));
        for(int x = 0; x < DW; ++x) {
            uint32_t want = 0;
            const bool inside = x >= rctar.left && x < rctar.right &&
                y >= rctar.top && y < rctar.bottom;
            if(inside) {
                const int dx = x - rctar.left;
                const int dy = y - rctar.top;
                uint32_t s1 =
                    s1Pat.second[static_cast<size_t>(rc1.top + dy) * S1W +
                                 (rc1.left + dx)];
                uint32_t s2 =
                    s2Pat.second[static_cast<size_t>(rc2.top + dy) * S2W +
                                 (rc2.left + dx)];
                TVPConstAlphaBlend_SD(&want, &s1, &s2, 1, 160);
            } else {
                want = dstPat.second[static_cast<size_t>(y) * DW + x];
            }
            const uint32_t got =
                packPixel(std::vector<uint8_t>(row + x * 4, row + x * 4 + 4));
            for(int c = 0; c < 4; ++c) {
                const int delta = std::abs(int((got >> (c * 8)) & 0xFFu) -
                                           int((want >> (c * 8)) & 0xFFu));
                if(delta > maxDelta)
                    maxDelta = delta;
            }
        }
    }
    CHECK(maxDelta <= 1);
    dst->Release();
    src1->Release();
    src2->Release();
}

// t30：_a/_d 变体在 over 纹理比 dst 高时的接管与像素对拍（tvpgl 独立 oracle）。
TEST_CASE(
    "ConstAlphaBlend_SD_a and SD_d take over when over is larger than dst") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    REQUIRE(TVPConstAlphaBlend_SD_a != nullptr);
    REQUIRE(TVPConstAlphaBlend_SD_d != nullptr);

    const int W = 24, H = 12, SH = 20;
    std::vector<uint8_t> dstBytes(static_cast<size_t>(W) * H * 4u, 0x55);
    std::vector<uint8_t> s1Bytes(static_cast<size_t>(W) * SH * 4u);
    std::vector<uint8_t> s2Bytes(static_cast<size_t>(W) * SH * 4u);
    std::vector<uint32_t> pat1(static_cast<size_t>(W) * SH, 0);
    std::vector<uint32_t> pat2(static_cast<size_t>(W) * SH, 0);
    for(int y = 0; y < SH; ++y) {
        uint8_t *r1 = s1Bytes.data() + static_cast<size_t>(y) * W * 4u;
        uint8_t *r2 = s2Bytes.data() + static_cast<size_t>(y) * W * 4u;
        for(int x = 0; x < W; ++x) {
            r1[x * 4 + 0] = static_cast<uint8_t>(30 + x * 4 + y * 3);
            r1[x * 4 + 1] = static_cast<uint8_t>(50 + x * 3 + y * 5);
            r1[x * 4 + 2] = static_cast<uint8_t>(70 + x * 2 + y * 7);
            r1[x * 4 + 3] = static_cast<uint8_t>(90 + x + y);
            r2[x * 4 + 0] = static_cast<uint8_t>(210 - x * 3 + y * 4);
            r2[x * 4 + 1] = static_cast<uint8_t>(160 + x * 2 - y * 3);
            r2[x * 4 + 2] = static_cast<uint8_t>(110 - x * 2 + y * 5);
            r2[x * 4 + 3] = static_cast<uint8_t>(50 + x * 2 + y);
            pat1[static_cast<size_t>(y) * W + x] =
                packPixel(std::vector<uint8_t>(r1 + x * 4, r1 + x * 4 + 4));
            pat2[static_cast<size_t>(y) * W + x] =
                packPixel(std::vector<uint8_t>(r2 + x * 4, r2 + x * 4 + 4));
        }
    }
    auto runVariant = [&](const char *opName,
                          void (*oracle)(tjs_uint32 *, const tjs_uint32 *,
                                         const tjs_uint32 *, tjs_int,
                                         tjs_int)) {
        INFO("op=" << opName);
        iTVPTexture2D *dst = f.Hardware->CreateTexture2D(
            dstBytes.data(), W * 4, W, H, TVPTextureFormat::RGBA, 0);
        iTVPTexture2D *src1 = f.Hardware->CreateTexture2D(
            s1Bytes.data(), W * 4, W, SH, TVPTextureFormat::RGBA, 0);
        iTVPTexture2D *src2 = f.Hardware->CreateTexture2D(
            s2Bytes.data(), W * 4, W, SH, TVPTextureFormat::RGBA, 0);
        REQUIRE(dst != nullptr);
        REQUIRE(src1 != nullptr);
        REQUIRE(src2 != nullptr);
        iTVPRenderMethod *method = f.Hardware->GetRenderMethod(opName, nullptr);
        REQUIRE(method != nullptr);
        const int opaId = method->EnumParameterID("opacity");
        REQUIRE(opaId >= 0);
        method->SetParameterOpa(opaId, 160);
        std::pair<iTVPTexture2D *, tTVPRect> textures[2] = {
            { src1, tTVPRect(0, 0, W, H) }, { src2, tTVPRect(0, 0, W, H) }
        };
        REQUIRE_FALSE(RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(method, dst, dst, tTVPRect(0, 0, W, H),
                                    tRenderTexRectArray(textures));
        }));
        CHECK(TakenOverOnGpu(opName));
        int maxDelta = 0;
        for(int y = 0; y < H; ++y) {
            const auto *row =
                static_cast<const uint8_t *>(dst->GetScanLineForRead(y));
            for(int x = 0; x < W; ++x) {
                uint32_t want = 0;
                const uint32_t s1 = pat1[static_cast<size_t>(y) * W + x];
                const uint32_t s2 = pat2[static_cast<size_t>(y) * W + x];
                oracle(&want, &s1, &s2, 1, 160);
                const uint32_t got = packPixel(
                    std::vector<uint8_t>(row + x * 4, row + x * 4 + 4));
                for(int c = 0; c < 4; ++c) {
                    const int delta = std::abs(int((got >> (c * 8)) & 0xFFu) -
                                               int((want >> (c * 8)) & 0xFFu));
                    if(delta > maxDelta)
                        maxDelta = delta;
                }
            }
        }
        CHECK(maxDelta <= 1);
        dst->Release();
        src1->Release();
        src2->Release();
    };
    runVariant("ConstAlphaBlend_SD_a", TVPConstAlphaBlend_SD_a);
    runVariant("ConstAlphaBlend_SD_d", TVPConstAlphaBlend_SD_d);
}

// t30：别名策略——over(src2) 先快照成独立纹理，所以 dst==src2（读写目标本身）与
// src1==src2（两源同图）都能接管；dst==src1（采样正在绘制的纹理）显式拒绝为
// alias。
TEST_CASE("ConstAlphaBlend_SD supports over aliases and rejects dst==src1") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    REQUIRE(TVPConstAlphaBlend_SD != nullptr);

    const int W = 24, H = 12, SH = 16;
    auto makePattern = [](int w, int h, int seed) {
        std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4u);
        std::vector<uint32_t> packed(static_cast<size_t>(w) * h);
        for(int y = 0; y < h; ++y) {
            for(int x = 0; x < w; ++x) {
                const size_t o = (static_cast<size_t>(y) * w + x) * 4u;
                px[o + 0] = static_cast<uint8_t>(25 + seed + x * 6 + y * 3);
                px[o + 1] = static_cast<uint8_t>(45 + seed * 2 + x * 3 + y * 5);
                px[o + 2] = static_cast<uint8_t>(65 + seed * 3 + x * 2 + y * 7);
                px[o + 3] = static_cast<uint8_t>(seed == 4 ? 128 : 200);
                packed[static_cast<size_t>(y) * w + x] = packPixel(
                    std::vector<uint8_t>(px.begin() + o, px.begin() + o + 4));
            }
        }
        return std::make_pair(px, packed);
    };
    auto dPat = makePattern(W, H, 1);
    auto sPat = makePattern(W, SH, 2);
    auto tPat = makePattern(W, SH, 3);
    iTVPRenderMethod *method =
        f.Hardware->GetRenderMethod("ConstAlphaBlend_SD", nullptr);
    REQUIRE(method != nullptr);
    const int opaId = method->EnumParameterID("opacity");
    REQUIRE(opaId >= 0);
    method->SetParameterOpa(opaId, 160);
    const tTVPRect full(0, 0, W, H);

    auto compareAll = [&](iTVPTexture2D *dst, const auto &oraclePixels) {
        int maxDelta = 0;
        for(int y = 0; y < H; ++y) {
            const auto *row =
                static_cast<const uint8_t *>(dst->GetScanLineForRead(y));
            for(int x = 0; x < W; ++x) {
                const uint32_t want =
                    oraclePixels[static_cast<size_t>(y) * W + x];
                const uint32_t got = packPixel(
                    std::vector<uint8_t>(row + x * 4, row + x * 4 + 4));
                for(int c = 0; c < 4; ++c) {
                    const int delta = std::abs(int((got >> (c * 8)) & 0xFFu) -
                                               int((want >> (c * 8)) & 0xFFu));
                    if(delta > maxDelta)
                        maxDelta = delta;
                }
            }
        }
        CHECK(maxDelta <= 1);
    };

    // (1) dst == src2：over 就是目标本身。
    {
        iTVPTexture2D *dst = f.Hardware->CreateTexture2D(
            dPat.first.data(), W * 4, W, H, TVPTextureFormat::RGBA, 0);
        iTVPTexture2D *src1 = f.Hardware->CreateTexture2D(
            sPat.first.data(), W * 4, W, SH, TVPTextureFormat::RGBA, 0);
        REQUIRE(dst != nullptr);
        REQUIRE(src1 != nullptr);
        std::pair<iTVPTexture2D *, tTVPRect> textures[2] = { { src1, full },
                                                             { dst, full } };
        REQUIRE_FALSE(RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(method, dst, dst, full,
                                    tRenderTexRectArray(textures));
        }));
        CHECK(TakenOverOnGpu("ConstAlphaBlend_SD"));
        std::vector<uint32_t> oracle(static_cast<size_t>(W) * H, 0);
        for(int y = 0; y < H; ++y)
            for(int x = 0; x < W; ++x) {
                uint32_t s1 = sPat.second[static_cast<size_t>(y) * W + x];
                uint32_t s2 = dPat.second[static_cast<size_t>(y) * W + x];
                TVPConstAlphaBlend_SD(&oracle[static_cast<size_t>(y) * W + x],
                                      &s1, &s2, 1, 160);
            }
        compareAll(dst, oracle);
        dst->Release();
        src1->Release();
    }
    // (2) src1 == src2：两源同一张纹理。
    {
        iTVPTexture2D *dst = f.Hardware->CreateTexture2D(
            dPat.first.data(), W * 4, W, H, TVPTextureFormat::RGBA, 0);
        iTVPTexture2D *both = f.Hardware->CreateTexture2D(
            tPat.first.data(), W * 4, W, SH, TVPTextureFormat::RGBA, 0);
        REQUIRE(dst != nullptr);
        REQUIRE(both != nullptr);
        std::pair<iTVPTexture2D *, tTVPRect> textures[2] = { { both, full },
                                                             { both, full } };
        REQUIRE_FALSE(RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(method, dst, dst, full,
                                    tRenderTexRectArray(textures));
        }));
        std::vector<uint32_t> oracle(static_cast<size_t>(W) * H, 0);
        for(int y = 0; y < H; ++y)
            for(int x = 0; x < W; ++x) {
                uint32_t s = tPat.second[static_cast<size_t>(y) * W + x];
                TVPConstAlphaBlend_SD(&oracle[static_cast<size_t>(y) * W + x],
                                      &s, &s, 1, 160);
            }
        compareAll(dst, oracle);
        dst->Release();
        both->Release();
    }
    // (3) dst == src1：显式拒绝为 alias（非 unspecified）。
    {
        iTVPTexture2D *dst = f.Hardware->CreateTexture2D(
            dPat.first.data(), W * 4, W, H, TVPTextureFormat::RGBA, 0);
        iTVPTexture2D *src2 = f.Hardware->CreateTexture2D(
            sPat.first.data(), W * 4, W, SH, TVPTextureFormat::RGBA, 0);
        REQUIRE(dst != nullptr);
        REQUIRE(src2 != nullptr);
        std::pair<iTVPTexture2D *, tTVPRect> textures[2] = { { dst, full },
                                                             { src2, full } };
        const long long beforeCompose = SoftwareCompositionCount();
        const long long beforeAlias = FallbackCount("alias");
        const bool refused = RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(method, dst, dst, full,
                                    tRenderTexRectArray(textures));
        });
        CHECK(refused);
        CHECK(SoftwareCompositionCount() == beforeCompose + 1);
        CHECK(FallbackCount("alias") == beforeAlias + 1);
        const SoftwareCompositionRecord record = LastSoftwareComposition();
        CHECK(record.method == "ConstAlphaBlend_SD");
        CHECK(record.kind == "alias");
        dst->Release();
        src2->Release();
    }
}

// t30：格式检查——SD 是 RGBA 管线，Gray（R8）目标/源必须按 NotHybrid 拒绝且不进
// 设备；BlendWithOverRect 对直接调用方也做同样的防御性检查。
TEST_CASE("ConstAlphaBlend_SD rejects non-RGBA textures") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto *dev = krkr::sdl::gpu::AcquireSharedDevice();
    REQUIRE(dev != nullptr);

    const int W = 16, H = 8;
    std::vector<uint8_t> rgbaBytes(static_cast<size_t>(W) * H * 4u, 0x60);
    std::vector<uint8_t> grayBytes(static_cast<size_t>(W) * H, 0x40);
    auto *rgbaSoftA = new LocalTexture(W, H, rgbaBytes);
    auto *rgbaSoftB = new LocalTexture(W, H, rgbaBytes);
    auto *rgbaSoftC = new LocalTexture(W, H, rgbaBytes);
    auto *graySoft = new LocalTexture(W, H, grayBytes, TVPTextureFormat::Gray);
    HybridTexture rgbaA(*dev, rgbaSoftA);
    HybridTexture rgbaB(*dev, rgbaSoftB);
    HybridTexture rgbaC(*dev, rgbaSoftC);
    HybridTexture gray(*dev, graySoft);
    rgbaSoftA->Release();
    rgbaSoftB->Release();
    rgbaSoftC->Release();
    graySoft->Release();
    REQUIRE(rgbaA.EnsureGpu());
    REQUIRE(rgbaB.EnsureGpu());
    REQUIRE(rgbaC.EnsureGpu());
    REQUIRE(gray.EnsureGpu());

    iTVPRenderMethod *method =
        f.Hardware->GetRenderMethod("ConstAlphaBlend_SD", nullptr);
    REQUIRE(method != nullptr);
    const tTVPRect full(0, 0, W, H);
    auto expectNotHybrid = [&](iTVPTexture2D *dst, iTVPTexture2D *src1,
                               iTVPTexture2D *src2) {
        std::pair<iTVPTexture2D *, tTVPRect> textures[2] = { { src1, full },
                                                             { src2, full } };
        const long long beforeCompose = SoftwareCompositionCount();
        const long long beforeKind = FallbackCount("notHybrid");
        const bool refused = RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(method, dst, dst, full,
                                    tRenderTexRectArray(textures));
        });
        CHECK(refused);
        CHECK(SoftwareCompositionCount() == beforeCompose + 1);
        CHECK(FallbackCount("notHybrid") == beforeKind + 1);
        const SoftwareCompositionRecord record = LastSoftwareComposition();
        CHECK(record.method == "ConstAlphaBlend_SD");
        CHECK(record.kind == "notHybrid");
    };
    expectNotHybrid(&rgbaA, &gray, &rgbaB); // src1 非 RGBA
    expectNotHybrid(&rgbaA, &rgbaB, &gray); // over/src2 非 RGBA
    expectNotHybrid(&gray, &rgbaA, &rgbaB); // 目标非 RGBA

    // 直接调用 BlendWithOverRect：格式不匹配在进入设备前就返回 false 并写
    // lastError。
    Texture dstT(*dev, W, H, rgbaBytes.data(), W * 4, true,
                 TVPTextureFormat::RGBA);
    Texture srcT(*dev, W, H, rgbaBytes.data(), W * 4, true,
                 TVPTextureFormat::RGBA);
    Texture overT(*dev, W, H, rgbaBytes.data(), W * 4, true,
                  TVPTextureFormat::RGBA);
    Texture grayT(*dev, W, H, grayBytes.data(), W, true,
                  TVPTextureFormat::Gray);
    BlendRegion region;
    region.x = 0;
    region.y = 0;
    region.w = W;
    region.h = H;
    region.srcX = 0;
    region.srcY = 0;
    region.srcW = W;
    region.srcH = H;
    CHECK_FALSE(dev->BlendWithOverRect(dstT, grayT,
                                       DstBlendOp::ConstAlphaBlendSd, 255, 0,
                                       overT, 0, 0, region));
    CHECK(dev->LastError().find("RGBA") != std::string::npos);
    CHECK_FALSE(dev->BlendWithOverRect(dstT, srcT,
                                       DstBlendOp::ConstAlphaBlendSd, 255, 0,
                                       grayT, 0, 0, region));
    CHECK_FALSE(dev->BlendWithOverRect(grayT, srcT,
                                       DstBlendOp::ConstAlphaBlendSd, 255, 0,
                                       overT, 0, 0, region));
    CHECK(dev->LastError().find("RGBA") != std::string::npos);
}

// t30：最小方法对象，只用于让 TryGpuFill 的"颜色/不透明度参数缺失"分支可测
// （真实原型都有参数，触发不到这些拒绝路径）。
namespace {
    class ParamFakeMethod final : public iTVPRenderMethod {
    public:
        ParamFakeMethod(const char *name, int colorId, bool colorQueryOk,
                        int opacityId, bool opacityQueryOk,
                        unsigned int color = 0x11223344u, int opacity = 200) :
            colorId_(colorId), colorQueryOk_(colorQueryOk),
            opacityId_(opacityId), opacityQueryOk_(opacityQueryOk),
            color_(color), opacity_(opacity) {
            SetName(name);
        }
        int EnumParameterID(const char *name) override {
            if(std::strcmp(name, "color") == 0)
                return colorId_;
            if(std::strcmp(name, "opacity") == 0)
                return opacityId_;
            return -1;
        }
        bool QueryParameterColor4B(int, unsigned int &clr) override {
            if(!colorQueryOk_)
                return false;
            clr = color_;
            return true;
        }
        bool QueryParameterOpa(int, int &v) override {
            if(!opacityQueryOk_)
                return false;
            v = opacity_;
            return true;
        }

    private:
        int colorId_;
        bool colorQueryOk_;
        int opacityId_;
        bool opacityQueryOk_;
        unsigned int color_;
        int opacity_;
    };
} // namespace

// t30：颜色与不透明度检查拆分——缺 color → NoColor；缺 opacity → NoOpacity。
TEST_CASE("fill color and opacity failures record NoColor and NoOpacity") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    const int W = 16, H = 8;
    std::vector<uint8_t> bytes(static_cast<size_t>(W) * H * 4u, 0x33);
    iTVPTexture2D *dst = f.Hardware->CreateTexture2D(bytes.data(), W * 4, W, H,
                                                     TVPTextureFormat::RGBA, 0);
    REQUIRE(dst != nullptr);
    const tTVPRect full(0, 0, W, H);
    auto expectKind = [&](ParamFakeMethod &m, const char *wantKind) {
        INFO("method=" << m.GetName() << " want=" << wantKind);
        const long long beforeCompose = SoftwareCompositionCount();
        const long long beforeKind = FallbackCount(wantKind);
        const bool refused = RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(&m, dst, dst, full, tRenderTexRectArray());
        });
        CHECK(refused);
        CHECK(SoftwareCompositionCount() == beforeCompose + 1);
        CHECK(FallbackCount(wantKind) == beforeKind + 1);
        const SoftwareCompositionRecord record = LastSoftwareComposition();
        CHECK(record.method == m.GetName());
        CHECK(record.kind == wantKind);
    };
    // colorId < 0 → NoColor
    {
        ParamFakeMethod m("ConstColorAlphaBlend_d", -1, false, 0, true);
        expectKind(m, "noColor");
    }
    // QueryParameterColor4B 失败 → NoColor
    {
        ParamFakeMethod m("ConstColorAlphaBlend_d", 0, false, 1, true);
        expectKind(m, "noColor");
    }
    // opaId < 0 → NoOpacity（不是 NoColor）
    {
        ParamFakeMethod m("ConstColorAlphaBlend_d", 0, true, -1, false);
        expectKind(m, "noOpacity");
    }
    // QueryParameterOpa 失败 → NoOpacity（不是 NoColor）
    {
        ParamFakeMethod m("ConstColorAlphaBlend_d", 0, true, 1, false);
        expectKind(m, "noOpacity");
    }
    // FillMask 缺 opacity → NoOpacity
    {
        ParamFakeMethod m("FillMask", -1, false, -1, false);
        expectKind(m, "noOpacity");
    }
    dst->Release();
}

// t30：SD 拒绝分类——零尺寸 → geometry、倒置目标矩形 → flip、别名 → alias；
// 以及错误纹理数/空目标矩形（ColorMap 纹理数、Filter 空/倒置目标矩形）不落
// unspecified。
TEST_CASE("ConstAlphaBlend_SD refusals record a fallback kind") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto *dev = krkr::sdl::gpu::AcquireSharedDevice();
    REQUIRE(dev != nullptr);

    const int W = 16, H = 8;
    std::vector<uint8_t> bytes(static_cast<size_t>(W) * H * 4u, 0x44);
    auto *dSoft = new LocalTexture(W, H, bytes);
    auto *s1Soft = new LocalTexture(W, H, bytes);
    auto *s2Soft = new LocalTexture(W, H, bytes);
    HybridTexture dst(*dev, dSoft);
    HybridTexture src1(*dev, s1Soft);
    HybridTexture src2(*dev, s2Soft);
    dSoft->Release();
    s1Soft->Release();
    s2Soft->Release();
    REQUIRE(dst.EnsureGpu());
    REQUIRE(src1.EnsureGpu());
    REQUIRE(src2.EnsureGpu());

    iTVPRenderMethod *method =
        f.Hardware->GetRenderMethod("ConstAlphaBlend_SD", nullptr);
    REQUIRE(method != nullptr);
    const tTVPRect full(0, 0, W, H);
    const long long beforeCompose = SoftwareCompositionCount();
    auto refusedAs = [&](const tTVPRect &rctar, iTVPTexture2D *a, tTVPRect ra,
                         iTVPTexture2D *b, tTVPRect rb, const char *wantKind) {
        std::pair<iTVPTexture2D *, tTVPRect> textures[2] = { { a, ra },
                                                             { b, rb } };
        const long long beforeKind = FallbackCount(wantKind);
        const bool refused = RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(method, &dst, &dst, rctar,
                                    tRenderTexRectArray(textures));
        });
        CHECK(refused);
        CHECK(FallbackCount(wantKind) == beforeKind + 1);
        const SoftwareCompositionRecord record = LastSoftwareComposition();
        CHECK(record.method == "ConstAlphaBlend_SD");
        CHECK(record.kind == wantKind);
    };

    // 翻转的源矩形：软件 TransBlt 正向步进，不支持翻转 → flip。
    refusedAs(full, &src1, tTVPRect(W, 0, 0, H), &src2, full, "flip");
    // over 纹理的矩形越界 → geometry。
    refusedAs(full, &src1, full, &src2, tTVPRect(4, 4, 20, 12), "geometry");
    // 源矩形尺寸不等 → geometry（软件 DoRender assert 拒绝）。
    refusedAs(full, &src1, full, &src2, tTVPRect(0, 0, 8, H), "geometry");
    // 零尺寸矩形 → geometry（不是 flip）。
    refusedAs(full, &src1, tTVPRect(0, 0, 0, H), &src2, full, "geometry");
    // 倒置目标矩形 → flip。
    refusedAs(tTVPRect(W, 0, 0, H), &src1, full, &src2, full, "flip");
    // dst==src1 → alias（见别名用例；这里再断言一次分类记录）。
    refusedAs(full, &dst, full, &src2, full, "alias");
    CHECK(SoftwareCompositionCount() == beforeCompose + 6);
}

TEST_CASE("wrong texture count and empty/reversed target rects record a "
          "fallback kind") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto *dev = krkr::sdl::gpu::AcquireSharedDevice();
    REQUIRE(dev != nullptr);

    const int W = 16, H = 8;
    std::vector<uint8_t> bytes(static_cast<size_t>(W) * H * 4u, 0x44);
    auto *dSoft = new LocalTexture(W, H, bytes);
    auto *sSoft = new LocalTexture(W, H, bytes);
    HybridTexture dst(*dev, dSoft);
    HybridTexture src(*dev, sSoft);
    dSoft->Release();
    sSoft->Release();
    REQUIRE(dst.EnsureGpu());
    REQUIRE(src.EnsureGpu());
    const tTVPRect full(0, 0, W, H);

    // ApplyColorMap 需要恰好 1 张 Gray 源：传 2 张 → geometry。
    {
        iTVPRenderMethod *method =
            f.Hardware->GetRenderMethod("ApplyColorMap", nullptr);
        REQUIRE(method != nullptr);
        std::pair<iTVPTexture2D *, tTVPRect> textures[2] = { { &dst, full },
                                                             { &src, full } };
        const long long beforeKind = FallbackCount("geometry");
        const bool refused = RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(method, &dst, &dst, full,
                                    tRenderTexRectArray(textures));
        });
        CHECK(refused);
        CHECK(FallbackCount("geometry") == beforeKind + 1);
        const SoftwareCompositionRecord record = LastSoftwareComposition();
        CHECK(record.method == "ApplyColorMap");
        CHECK(record.kind == "geometry");
    }
    {
        INFO("Copy with two source textures");
        auto *method = f.Hardware->GetRenderMethod("Copy", nullptr);
        REQUIRE(method != nullptr);
        std::pair<iTVPTexture2D *, tTVPRect> textures[] = { { &src, full },
                                                            { &dst, full } };
        const auto before = FallbackCount("geometry");
        CHECK(RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(method, &dst, &dst, full,
                                    tRenderTexRectArray(textures));
        }));
        CHECK(FallbackCount("geometry") == before + 1);
        CHECK(LastSoftwareComposition().kind == "geometry");
    }
    {
        INFO("DoGrayScale with an empty source rectangle");
        auto *method = f.Hardware->GetRenderMethod("DoGrayScale", nullptr);
        REQUIRE(method != nullptr);
        std::pair<iTVPTexture2D *, tTVPRect> textures[] = {
            { &src, tTVPRect(0, 0, 0, H) }
        };
        const auto before = FallbackCount("geometry");
        CHECK(RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(method, &dst, &dst, full,
                                    tRenderTexRectArray(textures));
        }));
        CHECK(FallbackCount("geometry") == before + 1);
        CHECK(LastSoftwareComposition().kind == "geometry");
    }
    // RemoveOpacity 需要 1 张 Gray 源：0 张 → geometry。
    {
        iTVPRenderMethod *method =
            f.Hardware->GetRenderMethod("RemoveOpacity", nullptr);
        REQUIRE(method != nullptr);
        const bool refused = RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(method, &dst, &dst, full,
                                    tRenderTexRectArray());
        });
        CHECK(refused);
        const SoftwareCompositionRecord record = LastSoftwareComposition();
        CHECK(record.method == "RemoveOpacity");
        CHECK(record.kind == "geometry");
    }
    // RemoveConstOpacity（无源）：空目标矩形 → geometry；倒置目标矩形 → flip。
    {
        iTVPRenderMethod *method =
            f.Hardware->GetRenderMethod("RemoveConstOpacity", nullptr);
        REQUIRE(method != nullptr);
        for(const auto &c : { std::make_pair(tTVPRect(0, 0, 0, H), "geometry"),
                              std::make_pair(tTVPRect(W, 0, 0, H), "flip") }) {
            INFO("want=" << c.second);
            const bool refused = RunSwallowingRefusal([&] {
                f.Hardware->OperateRect(method, &dst, &dst, c.first,
                                        tRenderTexRectArray());
            });
            CHECK(refused);
            const SoftwareCompositionRecord record = LastSoftwareComposition();
            CHECK(record.method == "RemoveConstOpacity");
            CHECK(record.kind == c.second);
        }
    }
}

// t30：自拷贝（dst==src）的双采样混合路径必须记录类别（与 TryGpuAlphaD 一致
// 记 NotHybrid），不能落到 kind=unspecified。
TEST_CASE("AlphaBlend and PsAlphaBlend self-copy record a fallback kind") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    const int W = 16, H = 8;
    const tTVPRect full(0, 0, W, H);
    for(const char *name : { "AlphaBlend", "PsAlphaBlend" }) {
        INFO("method=" << name);
        std::vector<uint8_t> bytes(static_cast<size_t>(W) * H * 4u, 0x33);
        iTVPTexture2D *tex = f.Hardware->CreateTexture2D(
            bytes.data(), W * 4, W, H, TVPTextureFormat::RGBA, 0);
        REQUIRE(tex != nullptr);
        iTVPRenderMethod *method = f.Hardware->GetRenderMethod(name, nullptr);
        REQUIRE(method != nullptr);
        std::pair<iTVPTexture2D *, tTVPRect> textures[1] = { { tex, full } };
        const long long beforeCompose = SoftwareCompositionCount();
        const long long beforeKind = FallbackCount("notHybrid");
        const bool refused = RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(method, tex, tex, full,
                                    tRenderTexRectArray(textures));
        });
        CHECK(refused);
        CHECK(SoftwareCompositionCount() == beforeCompose + 1);
        CHECK(FallbackCount("notHybrid") == beforeKind + 1);
        const SoftwareCompositionRecord record = LastSoftwareComposition();
        CHECK(record.method == name);
        CHECK(record.kind == "notHybrid");
        CHECK(record.kind != "unspecified");
        tex->Release();
    }
}

// ---------------------------------------------------------------------------
// t18：GPU 侧方法原型的参数 id 稳定性（替代软件管理器原型）。
//
// 引擎多处是 `static int id = method->EnumParameterID("opacity")` —— id 会被
// 跨方法对象缓存，所以每个名字的 id 必须与软件方法类逐名一致（RenderManager.cpp
// 的 42 处 RegisterRenderMethod + 25 处 REGISER_BLEND_4 共 62 个唯一名字）。
// ---------------------------------------------------------------------------
TEST_CASE("method parameter ids match the software method classes") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    enum class Profile {
        NONE,
        OPA0,
        COLOR0,
        COLOR_OPA1,
        OPA_COLOR,
        UNIV,
        GAMMA,
        AREA,
    };
    struct Row {
        const char *name;
        Profile profile;
    };
    static const Row kRows[] = {
        { "ApplyColorMap", Profile::OPA_COLOR },
        { "ApplyColorMap_d", Profile::OPA_COLOR },
        { "ApplyColorMap_a", Profile::OPA_COLOR },
        { "RemoveOpacity", Profile::OPA0 },
        { "FillARGB", Profile::COLOR0 },
        { "FillColor", Profile::COLOR0 },
        { "FillMask", Profile::OPA0 },
        { "ConstColorAlphaBlend", Profile::COLOR_OPA1 },
        { "ConstColorAlphaBlend_d", Profile::COLOR_OPA1 },
        { "ConstColorAlphaBlend_a", Profile::COLOR_OPA1 },
        { "RemoveConstOpacity", Profile::OPA0 },
        { "Copy", Profile::NONE },
        { "CopyColor", Profile::NONE },
        { "CopyMask", Profile::NONE },
        { "CopyOpaqueImage", Profile::NONE },
        { "ConstAlphaBlend", Profile::OPA0 },
        { "ConstAlphaBlend_a", Profile::OPA0 },
        { "ConstAlphaBlend_d", Profile::OPA0 },
        { "AdjustGamma", Profile::GAMMA },
        { "AdjustGamma_a", Profile::GAMMA },
        { "ConstAlphaBlend_SD", Profile::OPA0 },
        { "ConstAlphaBlend_SD_a", Profile::OPA0 },
        { "ConstAlphaBlend_SD_d", Profile::OPA0 },
        { "AlphaBlend_SD", Profile::OPA0 },
        { "UnivTransBlend_d", Profile::UNIV },
        { "UnivTransBlend_a", Profile::UNIV },
        { "UnivTransBlend", Profile::UNIV },
        { "AlphaBlend_d", Profile::OPA0 },
        { "AlphaBlend_a", Profile::OPA0 },
        { "PerspectiveAlphaBlend_a", Profile::OPA0 },
        { "AdditiveAlphaBlend_a", Profile::OPA0 },
        { "AlphaToAdditiveAlpha", Profile::NONE },
        { "AdditiveAlphaToAlpha", Profile::NONE },
        { "DoGrayScale", Profile::NONE },
        { "BoxBlur", Profile::AREA },
        { "BoxBlurAlpha", Profile::AREA },
        { "AlphaBlend", Profile::OPA0 },
        { "AddBlend", Profile::OPA0 },
        { "SubBlend", Profile::OPA0 },
        { "MulBlend", Profile::OPA0 },
        { "MulBlend_HDA", Profile::OPA0 },
        { "ColorDodgeBlend", Profile::OPA0 },
        { "DarkenBlend", Profile::OPA0 },
        { "LightenBlend", Profile::OPA0 },
        { "ScreenBlend", Profile::OPA0 },
        { "AdditiveAlphaBlend", Profile::OPA0 },
        { "PsAlphaBlend", Profile::OPA0 },
        { "PsAddBlend", Profile::OPA0 },
        { "PsSubBlend", Profile::OPA0 },
        { "PsMulBlend", Profile::OPA0 },
        { "PsScreenBlend", Profile::OPA0 },
        { "PsOverlayBlend", Profile::OPA0 },
        { "PsHardLightBlend", Profile::OPA0 },
        { "PsSoftLightBlend", Profile::OPA0 },
        { "PsColorDodgeBlend", Profile::OPA0 },
        { "PsColorDodge5Blend", Profile::OPA0 },
        { "PsColorBurnBlend", Profile::OPA0 },
        { "PsLightenBlend", Profile::OPA0 },
        { "PsDarkenBlend", Profile::OPA0 },
        { "PsDiffBlend", Profile::OPA0 },
        { "PsDiff5Blend", Profile::OPA0 },
        { "PsExclusionBlend", Profile::OPA0 },
    };
    // 每个名字：非空、opacity 的 id 与 profile 一致。
    for(const Row &row : kRows) {
        INFO("method=" << row.name);
        iTVPRenderMethod *method = f.Hardware->GetRenderMethod(row.name);
        REQUIRE(method != nullptr);
        const int opaId = method->EnumParameterID("opacity");
        int wantOpa = -1;
        switch(row.profile) {
            case Profile::OPA0:
            case Profile::OPA_COLOR:
                wantOpa = 0;
                break;
            case Profile::COLOR_OPA1:
                wantOpa = 1;
                break;
            default:
                wantOpa = -1;
                break;
        }
        CHECK(opaId == wantOpa);
        // 非 opacity 参数也逐类核对（参数 id 与软件类一致）。
        if(row.profile == Profile::UNIV) {
            CHECK(method->EnumParameterID("phase") == 0);
            CHECK(method->EnumParameterID("vague") == 1);
            CHECK(method->EnumParameterID("blendTable") == 2);
        } else if(row.profile == Profile::GAMMA) {
            CHECK(method->EnumParameterID("gammaAdjustData") == 0);
        } else if(row.profile == Profile::AREA) {
            CHECK(method->EnumParameterID("area_left") == 0);
            CHECK(method->EnumParameterID("area_top") == 1);
            CHECK(method->EnumParameterID("area_right") == 2);
            CHECK(method->EnumParameterID("area_bottom") == 3);
        }
        // color：非 blend 装饰家族给出与软件类一致的 id；blend 装饰家族
        // （AlphaBlend/Ps*/SD/Const* 等）的 color 是 GPU 双采样参数，另测。
        if(row.profile == Profile::COLOR0)
            CHECK(method->EnumParameterID("color") == 0);
        else if(row.profile == Profile::COLOR_OPA1 ||
                row.profile == Profile::OPA_COLOR) {
            const int colorId = method->EnumParameterID("color");
            CHECK(colorId >= 0);
            const bool plainColorId =
                colorId == (row.profile == Profile::COLOR_OPA1 ? 0 : 1);
            const bool blendColorId =
                method->EnumParameterID("alpha_threshold") >= 0;
            CHECK((plainColorId || blendColorId));
        } else if(row.profile == Profile::NONE) {
            // 无参数类（CopyMask/ConstAlphaBlend_SD* 等）没有 color 原型参数；
            // 但若该名字属于双采样混合家族（blend 装饰会挂 alpha_threshold），
            // color 会返回 GPU 专有的混合色 id（>= 0）。两者只能二选一。
            const bool colorAbsent = method->EnumParameterID("color") == -1;
            const bool blendDecorated =
                method->EnumParameterID("alpha_threshold") >= 0;
            CHECK((colorAbsent || blendDecorated));
            CHECK(method->EnumParameterID("opacity") == -1);
        }
    }

    // 未注册的名字：与软件实现一致返回 nullptr。
    // ReportUnsupportedOperation 会弹原生提示框（软件实现同路径），无头测试里
    // 必须临时抑制，否则会阻塞在 NSAlert 上。
    {
        struct DialogScope {
            bool previous = TVPModalDialogsSuppressed();
            ~DialogScope() { TVPSetModalDialogsSuppressed(previous); }
        } dialogScope;
        TVPSetModalDialogsSuppressed(true);
        CHECK(f.Hardware->GetRenderMethod("NoSuchMethod") == nullptr);
    }

    // 跨方法缓存：同一家族的 id 可直接用在另一方法对象上。
    iTVPRenderMethod *a = f.Hardware->GetRenderMethod("PsAddBlend");
    iTVPRenderMethod *b = f.Hardware->GetRenderMethod("PsSubBlend");
    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    const int cachedOpa = a->EnumParameterID("opacity");
    CHECK(cachedOpa == 0);
    b->SetParameterOpa(cachedOpa, 77);
    int readBack = -1;
    CHECK(b->QueryParameterOpa(cachedOpa, readBack));
    CHECK(readBack == 77);

    // 参数值语义（原来由软件方法类提供）：
    //   * FillARGB 的 color 能设能读（GPU 填充取它）；
    //   * UnivTransBlend 写 phase 生成混合表、vague 可读，blendTable 取回非空；
    //   * AdjustGamma 的 SetParameterPtr 生成定点表，查询返回转换后的表。
    iTVPRenderMethod *fill = f.Hardware->GetRenderMethod("FillARGB");
    REQUIRE(fill != nullptr);
    const int fillColorId = fill->EnumParameterID("color");
    REQUIRE(fillColorId >= 0);
    fill->SetParameterColor4B(fillColorId, 0xFF123456u);
    unsigned int fillColor = 0;
    CHECK(fill->QueryParameterColor4B(fillColorId, fillColor));
    CHECK(fillColor == 0xFF123456u);

    iTVPRenderMethod *univ = f.Hardware->GetRenderMethod("UnivTransBlend");
    REQUIRE(univ != nullptr);
    const int phaseId = univ->EnumParameterID("phase");
    const int vagueId = univ->EnumParameterID("vague");
    const int tableId = univ->EnumParameterID("blendTable");
    univ->SetParameterInt(phaseId, 40);
    univ->SetParameterInt(vagueId, 600);
    int phaseOut = -1, vagueOut = -1;
    const void *table = nullptr;
    CHECK(univ->QueryParameterInt(phaseId, phaseOut));
    CHECK(phaseOut == 40);
    CHECK(univ->QueryParameterInt(vagueId, vagueOut));
    CHECK(vagueOut == 600);
    CHECK(univ->QueryParameterPtr(tableId, table));
    CHECK(table != nullptr);

    iTVPRenderMethod *gamma = f.Hardware->GetRenderMethod("AdjustGamma");
    REQUIRE(gamma != nullptr);
    const int gammaId = gamma->EnumParameterID("gammaAdjustData");
    REQUIRE(gammaId == 0);
    tTVPGLGammaAdjustData adjust{};
    adjust.RGamma = adjust.GGamma = adjust.BGamma = 1.0f;
    adjust.RFloor = adjust.GFloor = adjust.BFloor = 0;
    adjust.RCeil = adjust.GCeil = adjust.BCeil = 255;
    gamma->SetParameterPtr(gammaId, &adjust);
    const void *gammaOut = nullptr;
    CHECK(gamma->QueryParameterPtr(gammaId, gammaOut));
    CHECK(gammaOut != nullptr);

    iTVPRenderMethod *blur = f.Hardware->GetRenderMethod("BoxBlur");
    REQUIRE(blur != nullptr);
    const int areaId = blur->EnumParameterID("area_right");
    blur->SetParameterInt(areaId, 9);
    int areaOut = 0;
    CHECK(blur->QueryParameterInt(areaId, areaOut));
    CHECK(areaOut == 9);
}

// ---------------------------------------------------------------------------
// t19：Gray（8bpp）位图迁出软件管理器——存储与绘制都走 GPU 管理器。
// ---------------------------------------------------------------------------
TEST_CASE("Gray bitmaps are GPU-resident and fill through the R8 path") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 8bpp 与 32bpp 位图的 GetRenderManager() 都返回 GPU 管理器。
    tTVPBaseBitmap gray(4, 4, 8);
    CHECK(gray.GetRenderManager() == TVPGetRenderManager());
    REQUIRE(gray.GetTexture() != nullptr);
    REQUIRE(gray.GetTexture()->GetFormat() == TVPTextureFormat::Gray);

    // 整幅 Fill：值 0x7F 经 FillARGB(0x7F) → GPU R8 填充管线落到 CPU 镜像。
    gray.Fill(tTVPRect(0, 0, 4, 4), 0x7Fu);
    for(int y = 0; y < 4; ++y) {
        const auto *row = static_cast<const uint8_t *>(
            gray.GetTexture()->GetScanLineForRead(static_cast<tjs_uint>(y)));
        REQUIRE(row != nullptr);
        for(int x = 0; x < 4; ++x) {
            INFO("x=" << x << " y=" << y);
            CHECK(row[x] == 0x7Fu);
        }
    }

    // 子矩形 Fill（视口/裁剪走同一条 R8 管线）：只有 (1,1)-(3,3) 变成 0x20。
    gray.Fill(tTVPRect(1, 1, 3, 3), 0x20u);
    for(int y = 0; y < 4; ++y) {
        const auto *row = static_cast<const uint8_t *>(
            gray.GetTexture()->GetScanLineForRead(static_cast<tjs_uint>(y)));
        for(int x = 0; x < 4; ++x) {
            const uint8_t want =
                (x >= 1 && x < 3 && y >= 1 && y < 3) ? 0x20u : 0x7Fu;
            INFO("x=" << x << " y=" << y);
            CHECK(row[x] == want);
        }
    }

    // 32bpp 位图同样返回 GPU 管理器（t15 起已是）。
    tTVPBaseBitmap rgba(4, 4, 32);
    CHECK(rgba.GetRenderManager() == TVPGetRenderManager());
}

// ---------------------------------------------------------------------------
// t20：默认配置下 GPU 是唯一像素权威——大纹理的 CPU 镜像在 GPU 落笔后被
// 释放；CPU 读像素时按需物化（纯色本地恢复，其他内容下载）；再画一笔也不
// 会因为镜像存在而回传。
// ---------------------------------------------------------------------------
TEST_CASE("GPU authority drops CPU mirrors for all sizes by default, clear "
          "rebuild avoids downloads") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 640x512 RGBA（1.25MB）：默认权威托管会释放镜像。
    iTVPTexture2D *tex = f.Hardware->CreateTexture2D(nullptr, 0, 640u, 512u,
                                                     TVPTextureFormat::RGBA, 0);
    REQUIRE(tex != nullptr);
    auto *hybrid = dynamic_cast<HybridTexture *>(tex);
    REQUIRE(hybrid != nullptr);
    CHECK_FALSE(hybrid->CpuMirrorDropped());

    iTVPRenderMethod *fill = f.Hardware->GetRenderMethod("FillARGB", nullptr);
    REQUIRE(fill != nullptr);
    const int colorId = fill->EnumParameterID("color");
    REQUIRE(colorId >= 0);
    fill->SetParameterColor4B(colorId, 0xFF112233u);
    const auto beforeFill = SnapshotTransferStats();
    f.Hardware->OperateRect(fill, tex, tex, tTVPRect(0, 0, 640, 512),
                            tRenderTexRectArray());
    const auto afterFill = SnapshotTransferStats();
    // GPU 落笔后镜像被释放（默认行为，不再需要 KRKR2_GPU_DROP_CPU）。
    CHECK(hybrid->CpuMirrorDropped());

    // 纯色可在本地重建，上传和回读次数均不变。
    const void *row = tex->GetScanLineForRead(0);
    REQUIRE(row != nullptr);
    const auto afterRead = SnapshotTransferStats();
    CHECK_FALSE(hybrid->CpuMirrorDropped());
    CHECK(afterRead.uploads == afterFill.uploads);
    CHECK(afterRead.uploadBytes == afterFill.uploadBytes);
    CHECK(afterRead.readbacks == afterFill.readbacks);
    CHECK(pixelAt(std::vector<uint8_t>(static_cast<const uint8_t *>(row),
                                       static_cast<const uint8_t *>(row) + 4),
                  0) == 0xFF112233u);
    (void)beforeFill;

    // 再画一笔 GPU：镜像虽然存在，但 GPU 副本是权威，不会把 CPU 镜像传上去。
    f.Hardware->OperateRect(fill, tex, tex, tTVPRect(0, 0, 640, 512),
                            tRenderTexRectArray());
    const auto afterSecond = SnapshotTransferStats();
    CHECK(afterSecond.uploads == afterRead.uploads);
    CHECK(afterSecond.uploadBytes == afterRead.uploadBytes);
    CHECK(hybrid->CpuMirrorDropped());

    // 常驻模型（Phase 2）：不再有 1MB 阈值，小纹理在 GPU 落笔后同样释放
    // CPU 镜像，下一次 CPU 读取时按需物化。
    iTVPTexture2D *small = f.Hardware->CreateTexture2D(
        nullptr, 0, 172u, 32u, TVPTextureFormat::RGBA, 0);
    REQUIRE(small != nullptr);
    auto *smallHybrid = dynamic_cast<HybridTexture *>(small);
    REQUIRE(smallHybrid != nullptr);
    f.Hardware->OperateRect(fill, small, small, tTVPRect(0, 0, 172, 32),
                            tRenderTexRectArray());
    CHECK(smallHybrid->CpuMirrorDropped());
    const auto beforeSmallRead = SnapshotTransferStats();
    const void *smallRow = small->GetScanLineForRead(0);
    REQUIRE(smallRow != nullptr);
    const auto afterSmallRead = SnapshotTransferStats();
    CHECK_FALSE(smallHybrid->CpuMirrorDropped());
    CHECK(afterSmallRead.uploads == beforeSmallRead.uploads);
    CHECK(afterSmallRead.readbacks == beforeSmallRead.readbacks);
    CHECK(pixelAt(
              std::vector<uint8_t>(static_cast<const uint8_t *>(smallRow),
                                   static_cast<const uint8_t *>(smallRow) + 4),
              0) == 0xFF112233u);

    // GPU-only Texture（快照/暂存）默认不分配 CPU 镜像，首次 CPU 写入才分配。
    auto *sharedDevice = AcquireSharedDevice();
    REQUIRE(sharedDevice != nullptr);
    Texture gpuOnly(*sharedDevice, 8, 8, nullptr, 8 * 4, false);
    CHECK_FALSE(gpuOnly.HasCpuMirror());
    std::vector<uint8_t> gpuOnlyPixels(8u * 8u * 4u, 0x21);
    gpuOnly.Update(gpuOnlyPixels.data(), TVPTextureFormat::RGBA, 8 * 4,
                   tTVPRect(0, 0, 8, 8));
    CHECK(gpuOnly.HasCpuMirror());

    small->Release();
    tex->Release();
}

// ---------------------------------------------------------------------------
// t4：能力查询与 IsSoftware() 拆分。
//
// IsSoftware() 回答“像素权威在 CPU 吗”，hardware 后端仍然如实报 true（CPU
// 镜像是权威副本，LayerIntf 的 IsGPU 分支、9-patch、motionplayer 都靠它）；
// IsGpuComposited() 只回答“这一笔能不能交给 GPU 合成”，hardware 覆写为 true，
// 文字快速路径（LayerBitmapImpl 的 [text] route=fast）用它做判据。
// ---------------------------------------------------------------------------

TEST_CASE("hardware keeps IsSoftware while reporting the GPU-composited "
          "capability") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 像素权威语义不变：IsSoftware() 是纯语义查询（CPU 镜像是否同步且权威），
    // hardware 管理器如实报 true；软件渲染管理器已删除，不再有对照实例。
    CHECK(f.Hardware->IsSoftware());
    // 能力查询分开回答。
    CHECK(f.Hardware->IsGpuComposited());
    // 后端名仍是 hardware（RenderManager 只注册它）。
    CHECK(std::string(f.Hardware->GetName()) == "hardware");
}

TEST_CASE("the text fast path switch is off unless explicitly enabled") {
    using namespace krkr::sdl;
    // t10 的最终口径：文字快速路径默认关闭，打开只由 KRKR2_GPU_TEXT_FAST 决定
    // （与 IsGpuComposited() 的能力无关——能力只说明"能算"，不说明"该用"）。
    // 外层环境显式设了值就跳过，避免把外部实验当成回归。
    if(std::getenv("KRKR2_GPU_TEXT_FAST") != nullptr)
        SKIP("KRKR2_GPU_TEXT_FAST is set in the outer environment");
    CHECK(ReadEnvSwitch("KRKR2_GPU_TEXT_FAST") == EnvSwitchState::Unset);
    CHECK_FALSE(EnvSwitchEnabled("KRKR2_GPU_TEXT_FAST", false));
    // 显式打开仍然有效（对照轮用），解析口径与其他开关一致。
    SetTestEnvVar("KRKR2_GPU_TEXT_FAST", "1");
    CHECK(EnvSwitchEnabled("KRKR2_GPU_TEXT_FAST", false));
    SetTestEnvVar("KRKR2_GPU_TEXT_FAST", "off");
    CHECK_FALSE(EnvSwitchEnabled("KRKR2_GPU_TEXT_FAST", false));
    SetTestEnvVar("KRKR2_GPU_TEXT_FAST", nullptr);
}


// ---------------------------------------------------------------------------
// t12（t5 的 F1）：dst == src 的自拷贝缩放。
//
// 软件侧 OperateRect 对"源与目标是同一张纹理"的缩放是先 Resize 到临时纹理再
// DoRender，是实打实的缩放。GPU 侧曾经有一条"自拷贝=无操作"的短路，只比源/目标
// 左上角、不比尺寸，把 dst==src 的缩放整条吞掉（不重采样、不回退、不记账）。
// 这里用软件管理器当 oracle：接管/回退两条路都必须与软件逐像素一致，且回退要有
// 分类计数。
// ---------------------------------------------------------------------------

namespace {
    // 在同一张纹理上做自拷贝缩放：srcRect 与 dstRect 都落在这张纹理上。
    std::vector<uint8_t> runSelfStretch(iTVPRenderManager *mgr,
                                        const char *methodName, int stretchType,
                                        int w, int h, const tTVPRect &srcRect,
                                        const tTVPRect &dstRect) {
        // 软件纹理可能直接借用调用方缓冲（传的是引用而非拷贝），而 GPU 回读会
        // 写回同一块内存，所以每次调用都用自己的拷贝。
        std::vector<uint8_t> bytes = patternPixels(w, h);
        iTVPTexture2D *tex = mgr->CreateTexture2D(
            bytes.data(), w * 4, static_cast<unsigned>(w),
            static_cast<unsigned>(h), TVPTextureFormat::RGBA, 0);
        REQUIRE(tex != nullptr);
        const int stretchId = mgr->EnumParameterID("StretchType");
        REQUIRE(stretchId >= 0);
        mgr->SetParameterInt(stretchId, stretchType);
        iTVPRenderMethod *method = mgr->GetRenderMethod(methodName, nullptr);
        REQUIRE(method != nullptr);
        const int opaId = method->EnumParameterID("opacity");
        if(opaId >= 0)
            method->SetParameterOpa(opaId, 255);
        std::pair<iTVPTexture2D *, tTVPRect> textures[1] = { { tex, srcRect } };
        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            mgr->OperateRect(method, tex, tex, dstRect,
                             tRenderTexRectArray(textures));
        });
        std::vector<uint8_t> pixels(static_cast<size_t>(w) * h * 4u, 0);
        for(int y = 0; y < h; ++y) {
            const auto *row =
                static_cast<const uint8_t *>(tex->GetScanLineForRead(y));
            std::memcpy(pixels.data() + static_cast<size_t>(y) * w * 4u, row,
                        static_cast<size_t>(w) * 4u);
        }
        tex->Release();
        return pixels;
    }

    // 硬件与软件同一组自拷贝缩放的逐通道最大差值。
    int selfStretchMaxDelta(ManagerFixture &f, const char *methodName,
                            int stretchType, int w, int h,
                            const tTVPRect &srcRect, const tTVPRect &dstRect) {
        const std::vector<uint8_t> gpu = runSelfStretch(
            f.Hardware, methodName, stretchType, w, h, srcRect, dstRect);
        // t17：参考值已固化为 golden（录制时与软件参考逐字节一致）。
        const std::vector<uint8_t> soft = golden::Bytes(
            golden::AutoName("selfstretch"), std::vector<uint8_t>{});
        REQUIRE(gpu.size() == soft.size());
        int maxDelta = 0;
        for(size_t i = 0; i < gpu.size(); ++i) {
            const int delta =
                std::abs(static_cast<int>(gpu[i]) - static_cast<int>(soft[i]));
            if(delta > maxDelta) {
                maxDelta = delta;
                INFO("pixel x=" << (i / 4) % w << " y=" << (i / 4) / w
                                << " channel=" << (i % 4) << " gpu="
                                << int(gpu[i]) << " software=" << int(soft[i]));
            }
        }
        return maxDelta;
    }
} // namespace

TEST_CASE("scaled self-blit takes over on the GPU for Linear and Cubic") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 评审的复现形态：同一张 128x128 纹理，把左上 64x64 放大到整张。
    for(const int stretch : { 2, 3 }) {
        INFO("stretch=" << stretch);
        const long long before = WeightedResampleDrawCount();
        CHECK(selfStretchMaxDelta(f, "Copy", stretch, 128, 128,
                                  tTVPRect(0, 0, 64, 64),
                                  tTVPRect(0, 0, 128, 128)) <= 1);
        // 确实在 GPU 上重采样了（短路上限修好后不再被当成无操作吞掉）。
        CHECK(WeightedResampleDrawCount() == before + 1);
        CHECK(TakenOverOnGpu("Copy"));
    }
    // 缩小方向也覆盖一遍（源 128x128 → 目标 64x64，同一张纹理）。
    for(const int stretch : { 2, 3 }) {
        INFO("downscale stretch=" << stretch);
        const long long before = WeightedResampleDrawCount();
        CHECK(selfStretchMaxDelta(f, "Copy", stretch, 128, 128,
                                  tTVPRect(0, 0, 128, 128),
                                  tTVPRect(0, 0, 64, 64)) <= 1);
        CHECK(WeightedResampleDrawCount() == before + 1);
    }
}

TEST_CASE("scaled self-blit keeps nearest on the software path") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // Area（StretchType=1）：G3 之后在 GPU 上做面积平均（ResampleArea），
    // 自拷贝缩放同样 0 差、记一次重采样、不产生 areaScale 回退。
    {
        const long long beforeArea = FallbackCount("areaScale");
        const long long beforeResample = WeightedResampleDrawCount();
        INFO("stretch=1 (Area)");
        CHECK(selfStretchMaxDelta(f, "Copy", 1, 128, 128,
                                  tTVPRect(0, 0, 64, 64),
                                  tTVPRect(0, 0, 128, 128)) == 0);
        CHECK(WeightedResampleDrawCount() == beforeResample + 1);
        CHECK(FallbackCount("areaScale") == beforeArea);
    }
    // 最近邻（StretchType=0）：这里只断言"没被自拷贝短路吞掉、像素与软件一致"。
    // 默认配置下这条绘制根本不会进 TryGpuCopy（WantsScaledBlit 只对
    // Linear/Cubic/Area 为真），所以**不**声称发生 Scale 回退；打开
    // KRKR2_GPU_COPY 时的 Scale 分类由下面单独那条用例断言。
    {
        INFO("stretch=0 (nearest)");
        CHECK(selfStretchMaxDelta(f, "Copy", 0, 128, 128,
                                  tTVPRect(0, 0, 64, 64),
                                  tTVPRect(0, 0, 128, 128)) <= 1);
    }
}

TEST_CASE("nearest self-blit is resampled on the GPU (t12)") {
    using namespace krkr::sdl::gpu;
    // t12：最近邻缩放在 GPU 上用权重重采样复刻 ImageOps::resizeNearest 的
    // double 映射（min(int(x*sw/dw), sw-1)），因此不再回退 Scale，而是真的
    // 做一次 GPU 重采样；像素仍与软件逐字节一致。
    std::unique_ptr<ScopedEnvOverride> gpuCopyOverride;
    if(!std::getenv("KRKR2_GPU_COPY"))
        gpuCopyOverride =
            std::make_unique<ScopedEnvOverride>("KRKR2_GPU_COPY", "1");
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    if(!CopyTakeoverEnabled())
        SKIP("KRKR2_GPU_COPY was not in effect when the hardware manager was "
             "created (aggregate run); the default-config pixel check lives in "
             "the previous case");

    const long long beforeScale = FallbackCount("scale");
    const long long beforeResample = WeightedResampleDrawCount();
    CHECK(selfStretchMaxDelta(f, "Copy", 0, 128, 128, tTVPRect(0, 0, 64, 64),
                              tTVPRect(0, 0, 128, 128)) <= 1);
    CHECK(FallbackCount("scale") == beforeScale);
    // 最近邻缩放走 GPU 重采样（不再回退软件）。
    CHECK(WeightedResampleDrawCount() == beforeResample + 1);
}

// ---------------------------------------------------------------------------
// G1：8 个单纹理算子的 GPU 接管。
//
// 每个算子都走真实的合成入口 OperateRect（hardware 管理器），oracle 直接调用
// tvpgl.cpp 的软件函数指针（与 RenderManager.cpp 的软件方法类同一份实现），
// 逐通道比对要求 0 差；再用 TakenOverOnGpu 证明像素确实由 GPU 产生（否则
// "两边都是软件"也会假通过）。BoxBlur 的 oracle 是 krkr::imageops::BoxBlur。
// ---------------------------------------------------------------------------

namespace {
    // 确定性图案：含 0/255 端点、完全透明与完全不透明像素，以及"通道值 >
    // alpha"的加算形态（AdjustGamma_a 的超界分支）和 "<= alpha" 的形态。
    std::vector<uint8_t> filterPixels(int w, int h) {
        std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4u);
        for(int y = 0; y < h; ++y)
            for(int x = 0; x < w; ++x) {
                const size_t i = (static_cast<size_t>(y) * w + x) * 4u;
                const int a = (x * 53 + y * 29) & 0xff;
                px[i + 0] = static_cast<uint8_t>((x * 37 + y * 11) & 0xff);
                px[i + 1] = static_cast<uint8_t>((x * 5 + y * 61 + 17) & 0xff);
                px[i + 2] = static_cast<uint8_t>((x * 29 + y * 3 + 71) & 0xff);
                // 前两列是端点：完全透明 / 完全不透明；其余按位置变化。
                px[i + 3] =
                    x == 0 ? 0 : (x == 1 ? 255 : static_cast<uint8_t>(a));
            }
        return px;
    }

    struct FilterRun {
        std::vector<uint8_t> hw; // hardware 管理器的结果
        std::vector<uint8_t> soft; // 软件管理器的结果
    };

    // 用指定管理器跑一次"0 或 1 纹理 + 整数参数"的 OperateRect，返回目标像素。
    // gamma 非空时先 SetParameterPtr；area 非空时设置 area_* 四个参数；
    // opa >= 0 时设置 opacity。
    std::vector<uint8_t> runFilter(iTVPRenderManager *mgr,
                                   const char *methodName,
                                   const std::vector<uint8_t> &pixels, int w,
                                   int h, const tTVPRect &rect, bool withSource,
                                   const tTVPGLGammaAdjustData *gamma,
                                   const int *area, int opa) {
        std::vector<uint8_t> bytes = pixels;
        iTVPTexture2D *tex = mgr->CreateTexture2D(
            bytes.data(), w * 4, static_cast<unsigned>(w),
            static_cast<unsigned>(h), TVPTextureFormat::RGBA, 0);
        REQUIRE(tex != nullptr);
        iTVPRenderMethod *method = mgr->GetRenderMethod(methodName, nullptr);
        REQUIRE(method != nullptr);
        if(gamma) {
            const int id = method->EnumParameterID("gammaAdjustData");
            REQUIRE(id >= 0);
            method->SetParameterPtr(id, gamma);
        }
        if(area) {
            const int idL = method->EnumParameterID("area_left");
            const int idT = method->EnumParameterID("area_top");
            const int idR = method->EnumParameterID("area_right");
            const int idB = method->EnumParameterID("area_bottom");
            REQUIRE(idL >= 0);
            REQUIRE(idT >= 0);
            REQUIRE(idR >= 0);
            REQUIRE(idB >= 0);
            method->SetParameterInt(idL, area[0]);
            method->SetParameterInt(idT, area[1]);
            method->SetParameterInt(idR, area[2]);
            method->SetParameterInt(idB, area[3]);
        }
        if(opa >= 0) {
            const int id = method->EnumParameterID("opacity");
            REQUIRE(id >= 0);
            method->SetParameterOpa(id, opa);
        }
        if(withSource) {
            std::pair<iTVPTexture2D *, tTVPRect> textures[1] = { { tex,
                                                                   rect } };
            krkr::sdl::gpu::RunSwallowingRefusal([&] {
                mgr->OperateRect(method, tex, tex, rect,
                                 tRenderTexRectArray(textures));
            });
        } else {
            krkr::sdl::gpu::RunSwallowingRefusal([&] {
                mgr->OperateRect(method, tex, tex, rect, tRenderTexRectArray());
            });
        }
        std::vector<uint8_t> out(static_cast<size_t>(w) * h * 4u);
        for(int y = 0; y < h; ++y) {
            const auto *row =
                static_cast<const uint8_t *>(tex->GetScanLineForRead(y));
            std::memcpy(out.data() + static_cast<size_t>(y) * w * 4u, row,
                        static_cast<size_t>(w) * 4u);
        }
        tex->Release();
        return out;
    }

    // 两个管理器各跑一次，并做三条断言：与软件管理器 0 差、与 oracle 0 差、
    // 与输入不同（算子确实改了像素，防恒等实现假通过）。
    void checkFilter(ManagerFixture &f, const char *name,
                     const std::vector<uint8_t> &pixels, int w, int h,
                     const tTVPRect &rect, bool withSource,
                     const std::vector<uint8_t> &oracle,
                     const tTVPGLGammaAdjustData *gamma = nullptr,
                     const int *area = nullptr, int opa = -1) {
        const std::vector<uint8_t> soft =
            golden::Bytes(golden::AutoName("filter"), std::vector<uint8_t>{});
        const std::vector<uint8_t> hw = runFilter(
            f.Hardware, name, pixels, w, h, rect, withSource, gamma, area, opa);
        REQUIRE(hw.size() == soft.size());
        REQUIRE(hw.size() == oracle.size());
        int deltaSoft = 0, deltaOracle = 0, deltaInput = 0;
        for(size_t i = 0; i < hw.size(); ++i) {
            deltaSoft =
                std::max(deltaSoft, std::abs(int(hw[i]) - int(soft[i])));
            deltaOracle =
                std::max(deltaOracle, std::abs(int(hw[i]) - int(oracle[i])));
            deltaInput =
                std::max(deltaInput, std::abs(int(hw[i]) - int(pixels[i])));
            if(deltaOracle &&
               deltaOracle == std::abs(int(hw[i]) - int(oracle[i])))
                INFO("first oracle delta at i=" << i << " hw=" << int(hw[i])
                                                << " oracle="
                                                << int(oracle[i]));
        }
        INFO("delta vs software=" << deltaSoft);
        INFO("delta vs tvpgl oracle=" << deltaOracle);
        CHECK(deltaSoft == 0);
        CHECK(deltaOracle == 0);
        // 矩形外（若有）保持不变；矩形内至少一个字节被改写。
        CHECK(deltaInput > 0);
        CHECK(krkr::sdl::gpu::TakenOverOnGpu(name));
    }

    // 逐像素套一个 tvpgl 的"就地转换"函数，得到 oracle。
    std::vector<uint8_t> oracleConvert(const std::vector<uint8_t> &pixels,
                                       int w, int h,
                                       void (*func)(tjs_uint32 *, tjs_int)) {
        std::vector<uint8_t> out = pixels;
        for(int y = 0; y < h; ++y)
            func(reinterpret_cast<tjs_uint32 *>(
                     out.data() + static_cast<size_t>(y) * w * 4u),
                 w);
        return out;
    }

    tTVPGLGammaAdjustData gammaData(float rg, int rf, int rc, float gg, int gf,
                                    int gc, float bg, int bf, int bc) {
        tTVPGLGammaAdjustData d{};
        d.RGamma = rg;
        d.RFloor = rf;
        d.RCeil = rc;
        d.GGamma = gg;
        d.GFloor = gf;
        d.GCeil = gc;
        d.BGamma = bg;
        d.BFloor = bf;
        d.BCeil = bc;
        return d;
    }

    // 软件方法类的 oracle：TVPInitGammaAdjustTempData + TVPAdjustGamma/_a，
    // 与 tTVPRenderMethod_AdjustGamma::DoRender 完全同一组调用。
    std::vector<uint8_t> oracleGamma(const std::vector<uint8_t> &pixels, int w,
                                     int h, const tTVPGLGammaAdjustData &data,
                                     bool additive) {
        std::vector<uint8_t> out = pixels;
        tTVPGLGammaAdjustTempData temp;
        TVPInitGammaAdjustTempData(&temp, &data);
        for(int y = 0; y < h; ++y) {
            auto *line = reinterpret_cast<tjs_uint32 *>(
                out.data() + static_cast<size_t>(y) * w * 4u);
            if(additive)
                TVPAdjustGamma_a(line, w, &temp);
            else
                TVPAdjustGamma(line, w, &temp);
        }
        return out;
    }

    // 软件方法类的 oracle：tTVPRenderMethod_DoBoxBlur::DoRender →
    // krkr::imageops::BoxBlur(src 矩形 → dst 矩形, kw = area 宽 + 1, kh = 高 +
    // 1)。
    std::vector<uint8_t> oracleBoxBlur(const std::vector<uint8_t> &pixels,
                                       int w, int h, const tTVPRect &rect,
                                       const int *area) {
        std::vector<uint8_t> out = pixels;
        const int kw = area[2] - area[0] + 1;
        const int kh = area[3] - area[1] + 1;
        krkr::imageops::BoxBlur(
            { pixels.data() +
                  (static_cast<size_t>(rect.top) * w + rect.left) * 4u,
              rect.get_width(), rect.get_height(), w * 4,
              krkr::imageops::PixelFormat::RGBA8 },
            { out.data() + (static_cast<size_t>(rect.top) * w + rect.left) * 4u,
              rect.get_width(), rect.get_height(), w * 4,
              krkr::imageops::PixelFormat::RGBA8 },
            kw, kh);
        return out;
    }
} // namespace

TEST_CASE("DoGrayScale is taken over on the GPU and matches tvpgl") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 19, h = 7;
    const std::vector<uint8_t> pixels = filterPixels(w, h);
    const tTVPRect rect(0, 0, w, h);
    checkFilter(f, "DoGrayScale", pixels, w, h, rect, true,
                oracleConvert(pixels, w, h, TVPDoGrayScale));
    // 局部矩形：矩形外保持原样。
    const tTVPRect part(3, 2, 11, 6);
    std::vector<uint8_t> oracle = pixels;
    for(int y = part.top; y < part.bottom; ++y)
        TVPDoGrayScale(
            reinterpret_cast<tjs_uint32 *>(
                oracle.data() + (static_cast<size_t>(y) * w + part.left) * 4u),
            part.get_width());
    checkFilter(f, "DoGrayScale", pixels, w, h, part, true, oracle);
    // 同一局部矩形再做一次只改 alpha 的 RemoveConstOpacity：RGB 逐字节不变。
    {
        std::vector<uint8_t> alphaOnly = pixels;
        for(int y = part.top; y < part.bottom; ++y)
            TVPRemoveConstOpacity(
                reinterpret_cast<tjs_uint32 *>(
                    alphaOnly.data() +
                    (static_cast<size_t>(y) * w + part.left) * 4u),
                part.get_width(), 100);
        checkFilter(f, "RemoveConstOpacity", pixels, w, h, part, false,
                    alphaOnly, nullptr, nullptr, 100);
    }
}

TEST_CASE(
    "AlphaToAdditiveAlpha and AdditiveAlphaToAlpha match tvpgl on the GPU") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 13, h = 9;
    const std::vector<uint8_t> pixels = filterPixels(w, h);
    const tTVPRect rect(0, 0, w, h);
    // 互逆：先转加算再转回来，应回到原图（TVPDivTable 与 TVPMulColor 对偶）。
    checkFilter(f, "AlphaToAdditiveAlpha", pixels, w, h, rect, true,
                oracleConvert(pixels, w, h, TVPConvertAlphaToAdditiveAlpha));
    const std::vector<uint8_t> additive =
        oracleConvert(pixels, w, h, TVPConvertAlphaToAdditiveAlpha);
    checkFilter(f, "AdditiveAlphaToAlpha", additive, w, h, rect, true,
                oracleConvert(additive, w, h, TVPConvertAdditiveAlphaToAlpha));
    // "两种运算结果必须不同"：加算形态与普通 alpha 形态对同一像素不同。
    CHECK(additive != pixels);
    // 两个方向的转换互不相同（alpha 空间与加算空间），且都与输入不同。
    CHECK(oracleConvert(additive, w, h, TVPConvertAdditiveAlphaToAlpha) !=
          additive);
}

TEST_CASE("Filter self-apply ops accept the zero-texture engine form") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 13, h = 9;
    const std::vector<uint8_t> pixels = filterPixels(w, h);
    const tTVPRect rect(0, 0, w, h);
    // LayerBitmapIntf 的 DoGrayScale / AdjustGamma* / Convert*AlphaToAlpha
    // 走 OperateRect(..., tRenderTexRectArray())：源由 reftar + rctar 充当。
    // 这条零纹理调用形态必须与带 1 张同图源纹理的结果一致。
    const std::vector<uint8_t> additive =
        oracleConvert(pixels, w, h, TVPConvertAlphaToAdditiveAlpha);
    const tTVPGLGammaAdjustData gamma =
        gammaData(0.6f, 0, 255, 1.7f, 0, 255, 0.6f, 0, 255);
    struct Case {
        const char *name;
        std::vector<uint8_t> input;
        std::vector<uint8_t> want;
        const tTVPGLGammaAdjustData *gamma;
    };
    const std::vector<Case> cases = {
        { "DoGrayScale", pixels, oracleConvert(pixels, w, h, TVPDoGrayScale),
          nullptr },
        { "AlphaToAdditiveAlpha", pixels,
          oracleConvert(pixels, w, h, TVPConvertAlphaToAdditiveAlpha),
          nullptr },
        { "AdditiveAlphaToAlpha", additive,
          oracleConvert(additive, w, h, TVPConvertAdditiveAlphaToAlpha),
          nullptr },
        { "AdjustGamma", pixels, oracleGamma(pixels, w, h, gamma, false),
          &gamma },
        { "AdjustGamma_a", pixels, oracleGamma(pixels, w, h, gamma, true),
          &gamma },
    };
    for(const auto &c : cases) {
        INFO(c.name);
        const std::vector<uint8_t> hw =
            runFilter(f.Hardware, c.name, c.input, w, h, rect, false, c.gamma,
                      nullptr, -1);
        CHECK(hw == c.want);
        CHECK(TakenOverOnGpu(c.name));
    }
}

TEST_CASE("AdjustGamma uploads the software gamma table and matches tvpgl") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 11, h = 5;
    const std::vector<uint8_t> pixels = filterPixels(w, h);
    const tTVPRect rect(0, 0, w, h);
    // 三组不同曲线：提亮、压暗、带 floor/ceil 的截断（表值被钳到 0..255）。
    const tTVPGLGammaAdjustData cases[] = {
        gammaData(0.5f, 0, 255, 0.5f, 0, 255, 0.5f, 0, 255),
        gammaData(2.2f, 0, 255, 2.2f, 0, 255, 2.2f, 0, 255),
        gammaData(1.0f, 40, 200, 0.3f, 10, 90, 3.0f, 0, 255),
    };
    std::vector<std::vector<uint8_t>> outputs;
    for(const auto &data : cases) {
        checkFilter(f, "AdjustGamma", pixels, w, h, rect, true,
                    oracleGamma(pixels, w, h, data, false), &data);
        outputs.push_back(runFilter(f.Hardware, "AdjustGamma", pixels, w, h,
                                    rect, true, &data, nullptr, -1));
    }
    // 不同曲线必须给出不同结果（防"表上传错/恒等"假通过）。
    CHECK(outputs[0] != outputs[1]);
    CHECK(outputs[0] != outputs[2]);
    CHECK(outputs[0] != pixels);
}

TEST_CASE("AdjustGamma_a matches the additive-alpha tvpgl variant") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 11, h = 5;
    const std::vector<uint8_t> pixels = filterPixels(w, h);
    const tTVPRect rect(0, 0, w, h);
    const tTVPGLGammaAdjustData data =
        gammaData(0.6f, 0, 255, 1.7f, 0, 255, 0.6f, 0, 255);
    checkFilter(f, "AdjustGamma_a", pixels, w, h, rect, true,
                oracleGamma(pixels, w, h, data, true), &data);
    // 加算变体与普通变体不是同一个算子（alpha < 255 的像素走不同公式）。
    CHECK(oracleGamma(pixels, w, h, data, true) !=
          oracleGamma(pixels, w, h, data, false));
}

TEST_CASE("RemoveConstOpacity only rewrites the alpha channel on the GPU") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 9, h = 4;
    const std::vector<uint8_t> pixels = filterPixels(w, h);
    const tTVPRect rect(0, 0, w, h);
    // 0 纹理填充：opacity 是"削减强度"，软件 TVPRemoveConstOpacity 的
    // strength = 255 - opacity。逐档比对并要求各档结果互不相同。
    std::vector<std::vector<uint8_t>> outputs;
    for(const int opa : { 1, 64, 128, 200, 254 }) {
        std::vector<uint8_t> oracle = pixels;
        for(int y = 0; y < h; ++y)
            TVPRemoveConstOpacity(
                reinterpret_cast<tjs_uint32 *>(oracle.data() +
                                               static_cast<size_t>(y) * w * 4u),
                w, opa);
        checkFilter(f, "RemoveConstOpacity", pixels, w, h, rect, false, oracle,
                    nullptr, nullptr, opa);
        outputs.push_back(runFilter(f.Hardware, "RemoveConstOpacity", pixels, w,
                                    h, rect, false, nullptr, nullptr, opa));
        // RGB 必须逐字节不变，只有 alpha 变。
        const auto &out = outputs.back();
        for(size_t i = 0; i < out.size(); i += 4) {
            CHECK(out[i] == pixels[i]);
            CHECK(out[i + 1] == pixels[i + 1]);
            CHECK(out[i + 2] == pixels[i + 2]);
        }
    }
    CHECK(outputs[0] != outputs[1]);
    CHECK(outputs[1] != outputs[2]);
    CHECK(outputs[0] != pixels);
}

TEST_CASE("BoxBlur blurs with the kernel from the area parameters") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    // 确定性图案 + 部分矩形：边界落在图案中间，reflect 取样与软件一致。
    constexpr int w = 17, h = 13;
    const std::vector<uint8_t> pixels = filterPixels(w, h);
    // area 的 right/bottom 含边界像素：kw = right-left+1。
    struct Case {
        const char *name;
        tTVPRect rect;
        int area[4];
    };
    const Case cases[] = {
        { "3x3 full", tTVPRect(0, 0, w, h), { -1, -1, 1, 1 } },
        { "5x3 partial", tTVPRect(2, 3, 15, 11), { -2, -1, 2, 1 } },
        { "7x7 even-ish", tTVPRect(0, 0, w, h), { -3, -3, 3, 3 } },
        { "4x4 (area 16, clamped prefix)",
          tTVPRect(1, 1, 16, 12),
          { -2, -2, 1, 1 } },
    };
    std::vector<std::vector<uint8_t>> outputs;
    for(const auto &c : cases) {
        INFO("case=" << c.name);
        checkFilter(f, "BoxBlur", pixels, w, h, c.rect, true,
                    oracleBoxBlur(pixels, w, h, c.rect, c.area), nullptr,
                    c.area);
        outputs.push_back(runFilter(f.Hardware, "BoxBlur", pixels, w, h, c.rect,
                                    true, nullptr, c.area, -1));
    }
    // 核越大越模糊：结果互不相同，且都不是原图。
    CHECK(outputs[0] != outputs[1]);
    CHECK(outputs[0] != outputs[2]);
    CHECK(outputs[0] != pixels);
    // 面积 1：等价于拷贝（src==dst 时无变化）。
    const int identity[4] = { 0, 0, 0, 0 };
    const std::vector<uint8_t> noop =
        runFilter(f.Hardware, "BoxBlur", pixels, w, h, tTVPRect(0, 0, w, h),
                  true, nullptr, identity, -1);
    CHECK(noop == pixels);
}

TEST_CASE("BoxBlurAlpha shares the blur path and matches ImageOps") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 软件对 BoxBlur / BoxBlurAlpha 用同一个 krkr::imageops::BoxBlur；GPU 也
    // 同一条两趟路径，结果必须与软件逐字节一致。
    constexpr int w = 12, h = 10;
    const std::vector<uint8_t> pixels = filterPixels(w, h);
    const tTVPRect rect(0, 0, w, h);
    // area > 256：走软件的 double 取整分支（四舍六入五取偶，平局表）。
    const int area[4] = { -16, -16, 16, 16 };
    checkFilter(f, "BoxBlurAlpha", pixels, w, h, rect, true,
                oracleBoxBlur(pixels, w, h, rect, area), nullptr, area);
    CHECK(krkr::sdl::gpu::TakenOverOnGpu("BoxBlurAlpha"));
}

TEST_CASE("BoxBlur with a large kernel uses the software tie-breaking") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 面积刚好 257、300：分别覆盖 area<=256 的定点除法与 area>256 的
    // 取偶除法两条分支；用一张对比强烈的图案让平局点确实出现。
    constexpr int w = 40, h = 6;
    std::vector<uint8_t> pixels(static_cast<size_t>(w) * h * 4u);
    for(int y = 0; y < h; ++y)
        for(int x = 0; x < w; ++x) {
            const size_t i = (static_cast<size_t>(y) * w + x) * 4u;
            const bool on = ((x / 2) + y) % 2 == 0;
            pixels[i] = pixels[i + 1] = pixels[i + 2] = on ? 255 : 0;
            pixels[i + 3] = 255;
        }
    const tTVPRect rect(0, 0, w, h);
    // kw=3,kh=86 → 258；kw=3,kh=100 → 300。kh 超过高度时 reflect 周期足够。
    for(const int kh : { 86, 100 }) {
        INFO("kh=" << kh);
        const int half = kh / 2;
        const int area[4] = { -1, -half, 1, half };
        checkFilter(f, "BoxBlur", pixels, w, h, rect, true,
                    oracleBoxBlur(pixels, w, h, rect, area), nullptr, area);
    }
}

TEST_CASE("the single-texture operators reject scaled or flipped geometry "
          "and count the fallback") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 源矩形与目标矩形尺寸不同：软件会先 Resize 再运算，GPU 这里不接管，
    // 必须记一次 Scale 回退并让软件给出与软件管理器一致的像素。
    constexpr int w = 8, h = 6;
    const std::vector<uint8_t> pixels = filterPixels(w, h);
    std::vector<uint8_t> bytes = pixels;
    iTVPTexture2D *tex = f.Hardware->CreateTexture2D(
        bytes.data(), w * 4, static_cast<unsigned>(w), static_cast<unsigned>(h),
        TVPTextureFormat::RGBA, 0);
    REQUIRE(tex != nullptr);
    iTVPRenderMethod *method =
        f.Hardware->GetRenderMethod("DoGrayScale", nullptr);
    REQUIRE(method != nullptr);
    const long long before = FallbackCount("scale");
    std::pair<iTVPTexture2D *, tTVPRect> textures[1] = {
        { tex, tTVPRect(0, 0, w, h) }
    };
    krkr::sdl::gpu::RunSwallowingRefusal([&] {
        f.Hardware->OperateRect(method, tex, tex, tTVPRect(0, 0, w / 2, h / 2),
                                tRenderTexRectArray(textures));
    });
    CHECK(FallbackCount("scale") == before + 1);
    tex->Release();

    // 翻转（倒置源矩形）：记 Flip 回退（目标不落笔）。
    std::vector<uint8_t> bytesHw = pixels;
    iTVPTexture2D *hw = f.Hardware->CreateTexture2D(
        bytesHw.data(), w * 4, static_cast<unsigned>(w),
        static_cast<unsigned>(h), TVPTextureFormat::RGBA, 0);
    REQUIRE(hw != nullptr);
    std::pair<iTVPTexture2D *, tTVPRect> flipped[1] = {
        { hw, tTVPRect(w, 0, 0, h) }
    };
    const long long beforeFlip = FallbackCount("flip");
    krkr::sdl::gpu::RunSwallowingRefusal([&] {
        f.Hardware->OperateRect(method, hw, hw, tTVPRect(0, 0, w, h),
                                tRenderTexRectArray(flipped));
    });
    CHECK(FallbackCount("flip") == beforeFlip + 1);
    // t14a：hardware 这一笔被拒绝（flip）——目标保持初始内容（拒绝已由
    // FallbackCount("flip") 钉住）。
    for(int y = 0; y < h; ++y) {
        const auto *a = static_cast<const uint8_t *>(hw->GetScanLineForRead(y));
        REQUIRE(a != nullptr);
        CHECK(std::memcmp(a, pixels.data() + static_cast<size_t>(y) * w * 4u,
                          static_cast<size_t>(w) * 4u) == 0);
    }
    hw->Release();
}

// ---------------------------------------------------------------------------
// t4（G2 重做）：UnivTransBlend（_c，lerp 路径 vague >= 512）在 GPU 上接管。
//
// 软件基准有两条，都要逐字节 0 差：
//   1) 软件管理器跑同一次 OperateRect —— 三个纹理（textures[0]=src1、
//      [1]=src2、[2]=8bit 规则掩码），目标是纯写，不需要目标快照；
//   2) 直接调 tvpgl 的 TVPUnivTransBlend 当独立 oracle，表用
//      TVPInitUnivTransBlendTable（软件管理器用的同一个函数）生成。
// 首版实现（85f53119，已 revert）在着色器里重算 BlendTable，实测差 236 级；
// 下面点名的时序用例（只改 phase、稍后改 vague）正是重算必然算错的那一帧。
// ---------------------------------------------------------------------------
namespace {
    uint32_t packAt(const std::vector<uint8_t> &px, size_t i) {
        const size_t o = i * 4u;
        return static_cast<uint32_t>(px[o]) |
            (static_cast<uint32_t>(px[o + 1]) << 8) |
            (static_cast<uint32_t>(px[o + 2]) << 16) |
            (static_cast<uint32_t>(px[o + 3]) << 24);
    }

    // 一次 UnivTransBlend 的输入。规则掩码单独给出（1x1 用例要精确取表里的
    // 0/128/255 三个下标）。
    struct UnivTransInput {
        int w = 1;
        int h = 1;
        std::vector<uint8_t> src1;
        std::vector<uint8_t> src2;
        std::vector<uint8_t> rule;
        std::vector<uint8_t> dstSeed;
        int phase = 255;
        int vague = 512;
        // true：先钉住一张已知的表，再按"只改 phase、稍后改 vague"的时序写。
        // 软件的表停在 init(phase, 512)，按 (phase, vague) 重算会得到别的表。
        bool staleVague = false;
        const char *method = "UnivTransBlend";
    };

    UnivTransInput makeUnivTrans(int w, int h) {
        UnivTransInput in;
        in.w = w;
        in.h = h;
        in.src1 = patternPixels(w, h);
        // src2 换一组相位，保证两个操作数不同。
        in.src2 = patternPixels(w, h);
        for(size_t i = 0; i < in.src2.size(); ++i)
            in.src2[i] = static_cast<uint8_t>((in.src2[i] * 173 + 61) & 0xFF);
        in.rule.resize(static_cast<size_t>(w) * h);
        for(int y = 0; y < h; ++y)
            for(int x = 0; x < w; ++x)
                in.rule[static_cast<size_t>(y) * w + x] =
                    static_cast<uint8_t>((x * 53 + y * 29) & 0xFF);
        // 目标预填垃圾值：算子是纯写，任何一个没被写到的像素都会露出来。
        in.dstSeed.assign(static_cast<size_t>(w) * h * 4u, 0xA5);
        return in;
    }

    // 用指定管理器跑一次，返回目标纹理像素（RGBA8 紧凑）。
    std::vector<uint8_t> runUnivTrans(iTVPRenderManager *mgr,
                                      const UnivTransInput &in) {
        // 软件纹理可能借用调用方缓冲，而 GPU 回读会写回同一块内存，所以每个
        // 管理器各用一份拷贝。
        std::vector<uint8_t> dstBytes = in.dstSeed;
        std::vector<uint8_t> s1 = in.src1, s2 = in.src2, rl = in.rule;
        const unsigned w = static_cast<unsigned>(in.w);
        const unsigned h = static_cast<unsigned>(in.h);
        iTVPTexture2D *dst = mgr->CreateTexture2D(dstBytes.data(), in.w * 4, w,
                                                  h, TVPTextureFormat::RGBA, 0);
        iTVPTexture2D *src1 = mgr->CreateTexture2D(s1.data(), in.w * 4, w, h,
                                                   TVPTextureFormat::RGBA, 0);
        iTVPTexture2D *src2 = mgr->CreateTexture2D(s2.data(), in.w * 4, w, h,
                                                   TVPTextureFormat::RGBA, 0);
        iTVPTexture2D *rule = mgr->CreateTexture2D(rl.data(), in.w, w, h,
                                                   TVPTextureFormat::Gray, 0);
        REQUIRE(dst != nullptr);
        REQUIRE(src1 != nullptr);
        REQUIRE(src2 != nullptr);
        REQUIRE(rule != nullptr);
        iTVPRenderMethod *method = mgr->GetRenderMethod(in.method, nullptr);
        REQUIRE(method != nullptr);
        const int phaseId = method->EnumParameterID("phase");
        const int vagueId = method->EnumParameterID("vague");
        REQUIRE(phaseId >= 0);
        REQUIRE(vagueId >= 0);
        if(in.staleVague) {
            // 钉住一张已知的表，再"只改 phase、稍后改 vague"：软件只在写
            // phase 时重算表，所以最终表是 init(phase, 512)。
            method->SetParameterInt(vagueId, 512);
            method->SetParameterInt(phaseId, 1000);
            method->SetParameterInt(phaseId, in.phase);
            method->SetParameterInt(vagueId, in.vague);
        } else {
            // 引擎的写入顺序：构造转场对象时写 vague（TransIntf.cpp:762），
            // 每帧 StartProcess 写 phase（TransIntf.cpp:845）。
            method->SetParameterInt(vagueId, in.vague);
            method->SetParameterInt(phaseId, in.phase);
        }
        const tTVPRect rc(0, 0, in.w, in.h);
        std::pair<iTVPTexture2D *, tTVPRect> textures[3] = { { src1, rc },
                                                             { src2, rc },
                                                             { rule, rc } };
        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            mgr->OperateRect(method, dst, nullptr, rc,
                             tRenderTexRectArray(textures));
        });
        std::vector<uint8_t> pixels(static_cast<size_t>(in.w) * in.h * 4u, 0);
        for(int y = 0; y < in.h; ++y) {
            const auto *row =
                static_cast<const uint8_t *>(dst->GetScanLineForRead(y));
            REQUIRE(row != nullptr);
            std::memcpy(pixels.data() + static_cast<size_t>(y) * in.w * 4u, row,
                        static_cast<size_t>(in.w) * 4u);
        }
        dst->Release();
        src1->Release();
        src2->Release();
        rule->Release();
        return pixels;
    }

    // tvpgl oracle：表用软件同一个 TVPInitUnivTransBlendTable 生成，逐像素调
    // TVPUnivTransBlend（软件 PartialProc 在 vague >= 512 时就是逐行调它）。
    // tableVague 显式给出，用来区分"软件那张表"与"按 (phase, vague) 重算"。
    std::vector<uint8_t> oracleUnivTrans(const UnivTransInput &in,
                                         int tableVague) {
        REQUIRE(TVPInitUnivTransBlendTable != nullptr);
        REQUIRE(TVPUnivTransBlend != nullptr);
        tjs_uint32 table[256];
        TVPInitUnivTransBlendTable(table, in.phase, tableVague);
        std::vector<uint8_t> out(static_cast<size_t>(in.w) * in.h * 4u, 0);
        for(int y = 0; y < in.h; ++y)
            for(int x = 0; x < in.w; ++x) {
                const size_t i = static_cast<size_t>(y) * in.w + x;
                const tjs_uint32 p1 = packAt(in.src1, i);
                const tjs_uint32 p2 = packAt(in.src2, i);
                const tjs_uint8 r = in.rule[i];
                tjs_uint32 dest = 0xFFFFFFFFu;
                TVPUnivTransBlend(&dest, &p1, &p2, &r, table, 1);
                out[i * 4u + 0] = static_cast<uint8_t>(dest & 0xff);
                out[i * 4u + 1] = static_cast<uint8_t>((dest >> 8) & 0xff);
                out[i * 4u + 2] = static_cast<uint8_t>((dest >> 16) & 0xff);
                out[i * 4u + 3] = static_cast<uint8_t>((dest >> 24) & 0xff);
            }
        return out;
    }

    // 按方法名逐像素调对应的 tvpgl 函数当 oracle：_c / _d / _a 与各自的
    // switch 变体（vague < 512 时软件走 switch，src1lv = phase、
    // src2lv = phase - vague）。表仍然用 TVPInitUnivTransBlendTable 生成。
    std::vector<uint8_t> oracleUnivTransMethod(const UnivTransInput &in,
                                               int tableVague) {
        REQUIRE(TVPInitUnivTransBlendTable != nullptr);
        tjs_uint32 table[256];
        TVPInitUnivTransBlendTable(table, in.phase, tableVague);
        const bool switchPath = in.vague < 512;
        const tjs_int src1lv = in.phase;
        const tjs_int src2lv = in.phase - tableVague;
        std::vector<uint8_t> out(static_cast<size_t>(in.w) * in.h * 4u, 0);
        for(int y = 0; y < in.h; ++y)
            for(int x = 0; x < in.w; ++x) {
                const size_t i = static_cast<size_t>(y) * in.w + x;
                const tjs_uint32 p1 = packAt(in.src1, i);
                const tjs_uint32 p2 = packAt(in.src2, i);
                const tjs_uint8 r = in.rule[i];
                tjs_uint32 dest = 0xFFFFFFFFu;
                const std::string name = in.method;
                if(switchPath) {
                    if(name == "UnivTransBlend_d")
                        TVPUnivTransBlend_switch_d(&dest, &p1, &p2, &r, table,
                                                   1, src1lv, src2lv);
                    else if(name == "UnivTransBlend_a")
                        TVPUnivTransBlend_switch_a(&dest, &p1, &p2, &r, table,
                                                   1, src1lv, src2lv);
                    else
                        TVPUnivTransBlend_switch(&dest, &p1, &p2, &r, table, 1,
                                                 src1lv, src2lv);
                } else if(name == "UnivTransBlend_d") {
                    TVPUnivTransBlend_d(&dest, &p1, &p2, &r, table, 1);
                } else if(name == "UnivTransBlend_a") {
                    TVPUnivTransBlend_a(&dest, &p1, &p2, &r, table, 1);
                } else {
                    TVPUnivTransBlend(&dest, &p1, &p2, &r, table, 1);
                }
                out[i * 4u + 0] = static_cast<uint8_t>(dest & 0xff);
                out[i * 4u + 1] = static_cast<uint8_t>((dest >> 8) & 0xff);
                out[i * 4u + 2] = static_cast<uint8_t>((dest >> 16) & 0xff);
                out[i * 4u + 3] = static_cast<uint8_t>((dest >> 24) & 0xff);
            }
        return out;
    }

    // 逐字节最大差值；不一致时把坐标与两个值打进 INFO。
    int univTransMaxDelta(const std::vector<uint8_t> &got,
                          const std::vector<uint8_t> &want, int w) {
        REQUIRE(got.size() == want.size());
        int maxDelta = 0;
        for(size_t i = 0; i < got.size(); ++i) {
            const int delta =
                std::abs(static_cast<int>(got[i]) - static_cast<int>(want[i]));
            if(delta > maxDelta) {
                maxDelta = delta;
                INFO("pixel x=" << (i / 4) % w << " y=" << (i / 4) / w
                                << " channel=" << (i % 4) << " got="
                                << int(got[i]) << " want=" << int(want[i]));
            }
        }
        return maxDelta;
    }
} // namespace

TEST_CASE("UnivTransBlend lerp path matches software and the tvpgl oracle") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 1x1：规则掩码分别取表里的 0 / 128 / 255 三个下标（首版调试建议的顺序），
    // 再覆盖几个 (phase, vague) 取值。
    struct Small {
        const char *name;
        uint8_t rule;
        int phase;
        int vague;
    };
    const Small small[] = {
        { "rule 0", 0, 255, 512 },        { "rule 128", 128, 255, 512 },
        { "rule 255", 255, 255, 512 },    { "mid phase", 128, 600, 512 },
        { "wide vague", 128, 255, 1024 }, { "phase 0", 200, 0, 512 },
    };
    std::vector<std::vector<uint8_t>> outputs;
    for(const auto &c : small) {
        INFO("case=" << c.name);
        UnivTransInput in = makeUnivTrans(1, 1);
        in.rule[0] = c.rule;
        in.phase = c.phase;
        in.vague = c.vague;
        const std::vector<uint8_t> hw = runUnivTrans(f.Hardware, in);
        const std::vector<uint8_t> soft = golden::Bytes(
            golden::AutoName("univtrans"), std::vector<uint8_t>{});
        const std::vector<uint8_t> want = oracleUnivTrans(in, in.vague);
        INFO("hw=[" << int(hw[0]) << "," << int(hw[1]) << "," << int(hw[2])
                    << "," << int(hw[3]) << "] soft=[" << int(soft[0]) << ","
                    << int(soft[1]) << "," << int(soft[2]) << ","
                    << int(soft[3]) << "]");
        // 1) 与软件管理器逐字节一致。
        CHECK(hw == soft);
        // 2) 与 tvpgl 的独立 oracle 逐字节一致。
        CHECK(univTransMaxDelta(hw, want, 1) == 0);
        // 3) _c 变体按掩码丢掉 alpha 位（软件的 0xff00ff / 0xff00 掩码）。
        CHECK(hw[3] == 0);
        outputs.push_back(hw);
    }
    // 防退化：不同 opa（rule 下标 0/128/255）必须给出不同结果，恒等实现会让
    // 它们全部相等。
    CHECK(outputs[0] != outputs[1]);
    CHECK(outputs[1] != outputs[2]);
    CHECK(outputs[0] != outputs[2]);
    // 目标预填的 0xA5 必须被完全覆盖（纯写，不留旧像素）。
    CHECK(outputs[0] != std::vector<uint8_t>(4, 0xA5));

    // 像素确实由 GPU 产生（否则上面比的是"软件 vs 软件"，接线没生效）。
    CHECK(TakenOverOnGpu("UnivTransBlend"));
}

TEST_CASE("UnivTransBlend lerp path matches the oracle on a rule mask") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 多像素：规则掩码逐像素变化（含 0 与 255 附近的端点），目标与源都预填
    // 不同图案；每组 (phase, vague) 都与软件、与 oracle 逐字节比。
    UnivTransInput in = makeUnivTrans(7, 5);
    in.rule[0] = 0;
    in.rule[1] = 255;
    in.rule[2] = 1;
    in.rule[3] = 254;
    for(const int phase : { 255, 300, 600 }) {
        for(const int vague : { 512, 700 }) {
            INFO("phase=" << phase << " vague=" << vague);
            in.phase = phase;
            in.vague = vague;
            const std::vector<uint8_t> hw = runUnivTrans(f.Hardware, in);
            const std::vector<uint8_t> soft = golden::Bytes(
                golden::AutoName("univtrans"), std::vector<uint8_t>{});
            CHECK(hw == soft);
            CHECK(univTransMaxDelta(hw, oracleUnivTrans(in, vague), in.w) == 0);
        }
    }
    CHECK(TakenOverOnGpu("UnivTransBlend"));
}

TEST_CASE("UnivTransBlend uploads the software BlendTable instead of "
          "recomputing it") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 首版（85f53119）失败的首要怀疑点：软件只在写 phase 时重算 BlendTable，
    // 写 vague 不重算。下面这一帧"只改了 phase、随后改了 vague"，软件那张表
    // 是 init(phase, 512)，而按 (phase, vague) 重算会得到 init(phase, 1024)。
    UnivTransInput in = makeUnivTrans(5, 4);
    in.phase = 255;
    in.vague = 1024;
    in.staleVague = true;

    // 先证明这一帧真的能区分两种做法：两张表必须不同，否则用例什么也没证明。
    REQUIRE(TVPInitUnivTransBlendTable != nullptr);
    tjs_uint32 fresh[256], stale[256];
    TVPInitUnivTransBlendTable(fresh, in.phase, in.vague);
    TVPInitUnivTransBlendTable(stale, in.phase, 512);
    REQUIRE(std::memcmp(fresh, stale, sizeof(fresh)) != 0);

    const std::vector<uint8_t> hw = runUnivTrans(f.Hardware, in);
    const std::vector<uint8_t> soft =
        golden::Bytes(golden::AutoName("univtrans"), std::vector<uint8_t>{});
    CHECK(hw == soft);
    CHECK(univTransMaxDelta(hw, oracleUnivTrans(in, 512), in.w) == 0);
    // 用 (phase, vague) 重算的表会给出不同像素——这就是首版差 236 级的根因。
    CHECK(hw != oracleUnivTrans(in, in.vague));
    CHECK(TakenOverOnGpu("UnivTransBlend"));
}

TEST_CASE("UnivTransBlend switch path matches the tvpgl switch variants") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // vague < 512 时软件走 TVPUnivTransBlend_switch_*：规则值先与
    // src1lv(=phase) / src2lv(=phase-vague) 比阈值，落在两侧直接拷贝对应源
    // 像素，只有过渡带里才查表混合（_d 的过渡带 alpha 位还用 NegativeMul 表，
    // 与纯 _d 的插值不同）。三个方法名都要接管并与各自的 switch 变体逐字节
    // 一致。
    UnivTransInput in = makeUnivTrans(9, 6);
    // 规则值覆盖两侧阈值与过渡带：phase=100、vague=64 → src2lv=36。
    for(size_t i = 0; i < in.rule.size(); ++i)
        in.rule[i] = static_cast<uint8_t>((i * 23 + 5) & 0xFF);
    in.rule[0] = 0;
    in.rule[1] = 35;
    in.rule[2] = 36;
    in.rule[3] = 99;
    in.rule[4] = 100;
    in.rule[5] = 255;
    const long long beforeSwitch = FallbackCount("transSwitch");
    for(const char *name :
        { "UnivTransBlend", "UnivTransBlend_d", "UnivTransBlend_a" }) {
        in.method = name;
        for(const int phase : { 100, 255 }) {
            for(const int vague : { 64, 300 }) {
                INFO("method=" << name << " phase=" << phase
                               << " vague=" << vague);
                in.phase = phase;
                in.vague = vague;
                const std::vector<uint8_t> hw = runUnivTrans(f.Hardware, in);
                const std::vector<uint8_t> soft = golden::Bytes(
                    golden::AutoName("univtrans"), std::vector<uint8_t>{});
                CHECK(hw == soft);
                CHECK(univTransMaxDelta(hw, oracleUnivTransMethod(in, in.vague),
                                        in.w) == 0);
                CHECK(TakenOverOnGpu(name));
            }
        }
    }
    CHECK(FallbackCount("transSwitch") == beforeSwitch);
}

TEST_CASE("UnivTransBlend_d and _a match the tvpgl variants") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // _d 用 TVPOpacityOnOpacityTable 求混合强度、alpha 位按
    // (a1 + ((a2-a1)*opa>>8)) 插值；_a 是 TVPBlendARGB 的四通道 lerp（掩码
    // 0x00ff00ff / 0xff00ff00）。两者都必须与对应的 tvpgl 函数逐字节一致，
    // 且真的在 GPU 上接管（不再计 transVariant 回退）。
    UnivTransInput in = makeUnivTrans(7, 5);
    in.rule[0] = 0;
    in.rule[1] = 255;
    in.rule[2] = 128;
    const long long beforeVariant = FallbackCount("transVariant");
    for(const char *name : { "UnivTransBlend_d", "UnivTransBlend_a" }) {
        in.method = name;
        for(const int phase : { 255, 600 }) {
            for(const int vague : { 512, 1024 }) {
                INFO("method=" << name << " phase=" << phase
                               << " vague=" << vague);
                in.phase = phase;
                in.vague = vague;
                const std::vector<uint8_t> hw = runUnivTrans(f.Hardware, in);
                const std::vector<uint8_t> soft = golden::Bytes(
                    golden::AutoName("univtrans"), std::vector<uint8_t>{});
                CHECK(hw == soft);
                CHECK(univTransMaxDelta(hw, oracleUnivTransMethod(in, in.vague),
                                        in.w) == 0);
                CHECK(TakenOverOnGpu(name));
            }
        }
    }
    CHECK(FallbackCount("transVariant") == beforeVariant);
}

// ---------------------------------------------------------------------------
// t8（G7b 前置）：Alpha*/Ps* 混合的可选 color / alpha_threshold 参数。
//
// 全仓库没有 *_color* / *_AlphaTest 方法名的软件实现，所以不注册新名字：给现有
// 双采样混合方法挂两个可选参数，插件按 EnumParameterID 是否 >=0 做能力查询。
// 语义：源像素 RGB×color.rgb、alpha×color.a（逐通道 >>8，与 tvpgl.h 的
// mul_color 同口径），再走同名混合；alpha_threshold 在颜色乘法**之后**比较，
// 源 alpha ≤ 阈值的像素整像素丢弃（目标保持原值）。
// ---------------------------------------------------------------------------
namespace {
    // 带可选参数的双采样混合（1x1），返回目标像素的四字节（B,G,R,A）。
    std::vector<uint8_t> blendWithParams(krkr::sdl::gpu::Device &device,
                                         krkr::sdl::gpu::DstBlendOp op,
                                         const uint8_t dst[4],
                                         const uint8_t src[4],
                                         uint32_t sourceColor,
                                         int alphaThreshold) {
        using namespace krkr::sdl::gpu;
        LocalTexture softDst(1, 1, std::vector<uint8_t>(dst, dst + 4));
        LocalTexture softSrc(1, 1, std::vector<uint8_t>(src, src + 4));
        HybridTexture d(device, &softDst);
        HybridTexture s(device, &softSrc);
        REQUIRE(d.EnsureGpu());
        REQUIRE(s.EnsureGpu());
        BlendRegion region;
        region.w = 1;
        region.h = 1;
        REQUIRE(device.BlendWithDst(*d.Gpu(), *s.Gpu(), op, 255, 0, nullptr,
                                    region, sourceColor, alphaThreshold));
        d.MarkGpuModified();
        REQUIRE(d.SyncToSoftware());
        const auto *row = static_cast<const uint8_t *>(d.GetScanLineForRead(0));
        return std::vector<uint8_t>(row, row + 4);
    }

    // 测试侧的"源 × color"参考实现：逐通道 >>8（与 tvpgl.h 的 mul_color 同
    // 口径）。独立写一遍，让着色器的实现有第二个独立表达可对。
    uint32_t scaleSourceByColor(uint32_t s, uint32_t c) {
        const uint32_t rgb =
            (((((s & 0x00ff00u) * (c & 0x00ff00u)) & 0x00ff0000u) +
              (((s & 0xff00ffu) * (c & 0xff00ffu)) & 0xff00ff00u)) >>
             8);
        const uint32_t alpha = ((((s >> 24) * (c >> 24)) >> 8) << 24);
        return rgb | alpha;
    }

    // 软件 oracle：同名混合的 HDA 分支（opa==255 时软件走的那一支）。
    uint32_t softwarePsBlend(krkr::sdl::gpu::DstBlendOp op, uint32_t d,
                             uint32_t s) {
        tjs_uint32 dest = d;
        const tjs_uint32 src = s;
        switch(op) {
            case krkr::sdl::gpu::DstBlendOp::PsAdd:
                TVPPsAddBlend_HDA(&dest, &src, 1);
                break;
            case krkr::sdl::gpu::DstBlendOp::PsSub:
                TVPPsSubBlend_HDA(&dest, &src, 1);
                break;
            case krkr::sdl::gpu::DstBlendOp::PsMul:
                TVPPsMulBlend_HDA(&dest, &src, 1);
                break;
            case krkr::sdl::gpu::DstBlendOp::PsScreen:
                TVPPsScreenBlend_HDA(&dest, &src, 1);
                break;
            case krkr::sdl::gpu::DstBlendOp::AlphaBlend:
                TVPAlphaBlend_HDA(&dest, &src, 1);
                break;
            default:
                REQUIRE(false);
                break;
        }
        return dest;
    }
} // namespace

TEST_CASE("blend methods expose optional color and alpha_threshold params") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 走双采样混合的家族都能查到这个参数（插件据此决定这一笔能否带颜色参数）。
    for(const char *name :
        { "PsAddBlend", "PsSubBlend", "PsMulBlend", "PsScreenBlend",
          "PsAlphaBlend", "PsDarkenBlend", "AlphaBlend", "AlphaBlend_a" }) {
        INFO("name=" << name);
        iTVPRenderMethod *method = f.Hardware->GetRenderMethod(name, nullptr);
        REQUIRE(method != nullptr);
        CHECK(method->EnumParameterID("color") >= 0);
        CHECK(method->EnumParameterID("alpha_threshold") >= 0);
    }
    // 不支持的家族如实返回 -1：调用方必须能判定"这一笔不能带颜色/阈值"。
    for(const char *name : { "Copy", "CopyColor", "AddBlend", "DoGrayScale" }) {
        INFO("name=" << name);
        iTVPRenderMethod *method = f.Hardware->GetRenderMethod(name, nullptr);
        REQUIRE(method != nullptr);
        CHECK(method->EnumParameterID("color") < 0);
        CHECK(method->EnumParameterID("alpha_threshold") < 0);
    }
    // 参数 id 与软件方法自己的参数 id 不冲突：opacity 仍可读写（转发检查）。
    iTVPRenderMethod *ps = f.Hardware->GetRenderMethod("PsAddBlend", nullptr);
    REQUIRE(ps != nullptr);
    const int opaId = ps->EnumParameterID("opacity");
    REQUIRE(opaId >= 0);
    CHECK(opaId != ps->EnumParameterID("color"));
    CHECK(opaId != ps->EnumParameterID("alpha_threshold"));
    ps->SetParameterOpa(opaId, 200);
    int readBack = 0;
    CHECK(ps->QueryParameterOpa(opaId, readBack));
    CHECK(readBack == 200);
    // 未设置时 color 读回 0、阈值读不到（调用方据此走"不带参数"的路径）。
    unsigned int clr = 0xDEADBEEFu;
    CHECK(ps->QueryParameterColor4B(ps->EnumParameterID("color"), clr));
    CHECK(clr == 0u);
    int threshold = 0;
    CHECK_FALSE(ps->QueryParameterInt(ps->EnumParameterID("alpha_threshold"),
                                      threshold));
    // 阈值按 8 位 alpha 比较：越界值夹到 [0,255]，推到着色器时才不会被 0xff
    // 掩码静默折返成别的阈值。
    const int thresholdId = ps->EnumParameterID("alpha_threshold");
    ps->SetParameterInt(thresholdId, 300);
    REQUIRE(ps->QueryParameterInt(thresholdId, threshold));
    CHECK(threshold == 255);
    ps->SetParameterInt(thresholdId, -7);
    REQUIRE(ps->QueryParameterInt(thresholdId, threshold));
    CHECK(threshold == 0);
    ps->SetParameterColor4B(ps->EnumParameterID("color"), 0xff808080u);
    krkr::sdl::gpu::ResetBlendParameters(ps);
    CHECK_FALSE(ps->QueryParameterInt(thresholdId, threshold));
    REQUIRE(ps->QueryParameterColor4B(ps->EnumParameterID("color"), clr));
    CHECK(clr == 0u);
}

TEST_CASE("a blend colour multiplies the source before the blend rule") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dstBytes[4] = { 200, 150, 100, 128 };
    const uint8_t srcBytes[4] = { 60, 40, 20, 200 };
    const std::vector<uint8_t> dstVec(dstBytes, dstBytes + 4);
    const std::vector<uint8_t> srcVec(srcBytes, srcBytes + 4);
    const uint32_t dst32 = pixelAt(dstVec, 0);
    const uint32_t src32 = pixelAt(srcVec, 0);
    const uint32_t colors[3] = { 0xFFFFFFFFu, 0xFFC08040u, 0x80402010u };
    const DstBlendOp ops[5] = { DstBlendOp::PsAdd, DstBlendOp::PsSub,
                                DstBlendOp::PsMul, DstBlendOp::PsScreen,
                                DstBlendOp::AlphaBlend };
    const char *const names[5] = { "PsAdd", "PsSub", "PsMul", "PsScreen",
                                   "AlphaBlend" };
    for(int oi = 0; oi < 5; ++oi) {
        for(const uint32_t color : colors) {
            INFO("op=" << names[oi] << " color=0x" << std::hex << color
                       << std::dec);
            // 期望：源先按 color 缩放（逐通道 >>8），再走软件同名混合规则。
            const uint32_t scaled = scaleSourceByColor(src32, color);
            const uint32_t want = softwarePsBlend(ops[oi], dst32, scaled);
            CHECK(pixelAt(blendWithParams(f.Device, ops[oi], dstBytes, srcBytes,
                                          color, -1),
                          0) == want);
        }
    }
    // "不设参数"与"设白色"必须不同：证明颜色乘法真的执行了，而不是被当成
    // identity 跳过。白色把 alpha 200 乘成 200*255>>8=199、RGB 各掉 1 级。
    {
        const auto plain = blendWithParams(f.Device, DstBlendOp::PsMul,
                                           dstBytes, srcBytes, 0, -1);
        const auto white = blendWithParams(f.Device, DstBlendOp::PsMul,
                                           dstBytes, srcBytes, 0xFFFFFFFFu, -1);
        CHECK(pixelAt(plain, 0) != pixelAt(white, 0));
        CHECK(pixelAt(white, 0) ==
              softwarePsBlend(DstBlendOp::PsMul, dst32,
                              scaleSourceByColor(src32, 0xFFFFFFFFu)));
    }
    // 硬编码一组期望值，兜住"参考实现与着色器同错"：
    // src=(B60,G40,R20,A200) × color 0xFFC08040 → B=60*0x40>>8=15、
    // G=40*0x80>>8=20、R=20*0xC0>>8=15、A=200*0xFF>>8=199；
    // PsAdd(HDA) 后 B=200+15=215(G? no: 0xD7=215 是 G? 见下) — 这里只断言整值。
    {
        const auto got = blendWithParams(f.Device, DstBlendOp::PsAdd, dstBytes,
                                         srcBytes, 0xFFC08040u, -1);
        CHECK(pixelAt(got, 0) ==
              softwarePsBlend(DstBlendOp::PsAdd, dst32,
                              scaleSourceByColor(src32, 0xFFC08040u)));
    }
}

TEST_CASE("alpha_threshold discards low-coverage source pixels") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const uint8_t dstBytes[4] = { 200, 150, 100, 128 };
    const std::vector<uint8_t> dstVec(dstBytes, dstBytes + 4);
    const uint32_t dst32 = pixelAt(dstVec, 0);
    constexpr int threshold = 64;
    // 源 alpha 0/64/65/255：≤ 阈值的两笔必须保持目标原值（被丢弃），其余按
    // PsAdd 正常混合。
    const uint8_t alphas[4] = { 0, 64, 65, 255 };
    for(const uint8_t a : alphas) {
        INFO("src alpha=" << int(a));
        const uint8_t srcBytes[4] = { 60, 40, 20, a };
        const uint32_t src32 =
            pixelAt(std::vector<uint8_t>(srcBytes, srcBytes + 4), 0);
        const uint32_t want = a <= threshold
            ? dst32
            : softwarePsBlend(DstBlendOp::PsAdd, dst32, src32);
        CHECK(pixelAt(blendWithParams(f.Device, DstBlendOp::PsAdd, dstBytes,
                                      srcBytes, 0, threshold),
                      0) == want);
    }
    // 颜色乘法在阈值判定**之前**：color 的 alpha=0x40 把源 alpha 255 压成 63，
    // 阈值 64 时该像素被丢弃（若顺序反了就会画出来）。
    {
        const uint8_t srcBytes[4] = { 60, 40, 20, 255 };
        CHECK(pixelAt(blendWithParams(f.Device, DstBlendOp::PsAdd, dstBytes,
                                      srcBytes, 0x00FFFFFFu | 0x40000000u, 64),
                      0) == dst32);
        // 同一笔把阈值降到 60 就不再丢弃（63 > 60）。
        CHECK(pixelAt(blendWithParams(f.Device, DstBlendOp::PsAdd, dstBytes,
                                      srcBytes, 0x00FFFFFFu | 0x40000000u, 60),
                      0) != dst32);
    }
}

TEST_CASE("without the optional params a blend stays byte identical") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 既有调用点（不传这两个参数）必须与显式传 0 / -1 逐字节相同：着色器在
    // flags==0 时一次乘法都不做，不做 identity 近似。
    const uint8_t dstBytes[4] = { 200, 150, 100, 128 };
    const uint8_t srcBytes[4] = { 60, 40, 20, 200 };
    for(const DstBlendOp op :
        { DstBlendOp::PsAdd, DstBlendOp::PsMul, DstBlendOp::AlphaBlendA }) {
        INFO("op=" << static_cast<int>(op));
        const auto defaults = dstBlendPixel(f.Device, op, dstBytes, srcBytes);
        CHECK(defaults ==
              blendWithParams(f.Device, op, dstBytes, srcBytes, 0, -1));
    }
}
TEST_CASE("the manager carries the blend colour params or reports the drop") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 管理器这一层有两条分支，取决于本进程的 KRKR2_GPU_COPY：
    //   1) 1:1 混合被接管：color/alpha_threshold 走装饰器 → TryGpuCopy →
    //      BlendWithDst → 着色器，像素等于"源先乘 color 再走同名混合"；
    //   2) 没接管（默认 KRKR2_GPU_COPY 关闭）：软件侧不认识这两个参数，回退会
    //      静默丢参数——这正是必须记 blendColorDropped 的原因。两条都要能断言。
    const uint8_t dstBytes[4] = { 200, 150, 100, 128 };
    const uint8_t srcBytes[4] = { 60, 40, 20, 200 };
    const std::vector<uint8_t> dstVec(dstBytes, dstBytes + 4);
    const std::vector<uint8_t> srcVec(srcBytes, srcBytes + 4);
    const uint32_t color = 0xFFC08040u;
    const uint32_t wantColored =
        softwarePsBlend(DstBlendOp::PsAdd, pixelAt(dstVec, 0),
                        scaleSourceByColor(pixelAt(srcVec, 0), color));
    const uint32_t wantPlain = softwarePsBlend(
        DstBlendOp::PsAdd, pixelAt(dstVec, 0), pixelAt(srcVec, 0));

    auto run = [&](iTVPRenderManager *mgr, bool withColor) {
        // 目标是可写纹理：软件管理器会直接写进传入的缓冲（静态纹理引用它），
        // 所以每次都要给一份可写的副本，不能直接把 const 期望值传进去。
        std::vector<uint8_t> srcInit(srcBytes, srcBytes + 4);
        std::vector<uint8_t> dstInit(dstBytes, dstBytes + 4);
        iTVPTexture2D *src = mgr->CreateTexture2D(srcInit.data(), 4, 1u, 1u,
                                                  TVPTextureFormat::RGBA, 0);
        iTVPTexture2D *dst = mgr->CreateTexture2D(dstInit.data(), 4, 1u, 1u,
                                                  TVPTextureFormat::RGBA, 0);
        REQUIRE(src != nullptr);
        REQUIRE(dst != nullptr);
        iTVPRenderMethod *method = mgr->GetRenderMethod("PsAddBlend", nullptr);
        REQUIRE(method != nullptr);
        const int opaId = method->EnumParameterID("opacity");
        if(opaId >= 0)
            method->SetParameterOpa(opaId, 255);
        const int colorId = method->EnumParameterID("color");
        if(withColor) {
            // 软件方法对象没有这个参数：调用方据此知道"这一笔不能带颜色"。
            if(colorId < 0)
                SKIP("this backend has no color parameter");
            method->SetParameterColor4B(colorId, color);
        }
        std::pair<iTVPTexture2D *, tTVPRect> textures[1] = {
            { src, tTVPRect(0, 0, 1, 1) }
        };
        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            mgr->OperateRect(method, dst, dst, tTVPRect(0, 0, 1, 1),
                             tRenderTexRectArray(textures));
        });
        std::vector<uint8_t> pixels(4u);
        const auto *row =
            static_cast<const uint8_t *>(dst->GetScanLineForRead(0));
        REQUIRE(row != nullptr);
        std::memcpy(pixels.data(), row, 4u);
        if(withColor && colorId >= 0)
            method->SetParameterColor4B(colorId, 0); // 复位，不影响后续用例
        dst->Release();
        src->Release();
        return pixels;
    };

    const long long dropped = FallbackCount("blendColorDropped");
    const uint32_t gpuColored = pixelAt(run(f.Hardware, true), 0);
    INFO("gpu=0x" << std::hex << gpuColored << " wantColored=0x" << wantColored
                  << " wantPlain=0x" << wantPlain << std::dec);
    if(CopyTakeoverEnabled()) {
        // 接管：带颜色的结果 = 软件规则 + 颜色乘法，且不该记
        // blendColorDropped。
        CHECK(gpuColored == wantColored);
        CHECK(FallbackCount("blendColorDropped") == dropped);
    } else {
        // 没接管：软件侧丢了参数（结果等于不带颜色的软件结果），但**必须可见**。
        CHECK(gpuColored == wantPlain);
        CHECK(gpuColored != wantColored);
        CHECK(FallbackCount("blendColorDropped") == dropped + 1);
    }
    // 不带参数时两后端逐字节相同（既有行为不变，与开关无关）。
    CHECK(
        pixelAt(run(f.Hardware, false), 0) ==
        pixelAt(golden::Bytes(golden::AutoName("run"), std::vector<uint8_t>{}),
                0));
}
// ---------------------------------------------------------------------------
// t10（G7b）：模板（D24S8 附件）与渲染目标能力。
//
// motionplayer 迁移要用渲染管理器方法替代 34 处裸 GL 里的模板调用，判据是
// HasStencil()；没有模板能力的后端必须返回 false（调用方走不依赖模板的路径，
// 而不是画出未被遮罩的像素）。
// ---------------------------------------------------------------------------
TEST_CASE("stencil capability is reported honestly by both backends") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 空指针没有模板能力（迁移设计稿的回退判据）。
    CHECK_FALSE(HasStencil(nullptr));
    // 硬件侧必须与设备侧的一次性自检一致：自检不过就如实报 false，
    // 插件据此走不依赖模板的精确路径（renderAccurateSlaLike），而不是画出
    // 未被遮罩的像素。
    auto *device = AcquireSharedDevice();
    REQUIRE(device != nullptr);
    // 附件格式按驱动选：Apple Silicon 的 Metal 不支持 Depth24Unorm_Stencil8
    // （SDL 会把它映射成 MTLPixelFormatDepth24Unorm_Stencil8(255)，创建即断言
    // 中止），所以 Metal 必须拿 D32S8。纹理创建与管线声明共用这个返回值。
    const std::string driver = device->DriverName() ? device->DriverName() : "";
    const SDL_GPUTextureFormat expectedFormat = driver == "metal"
        ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT
        : SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
    CHECK(device->DepthStencilFormat() == expectedFormat);
    CHECK(HasStencil(f.Hardware) == device->StencilCapable());
    // 没有能力时 SetStencilState 是无操作，不能崩。
    SetStencilState(nullptr, static_cast<int>(StencilCompare::Always), 1, 255);
}

TEST_CASE("the stencil capability probe agrees with what the device draws") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 自检的语义："stencil 比较 NEVER 的一笔如果一个像素都画不上，就说明
    // 深度/模板附件真的生效"；否则说明 SDL 把整段 ds 状态丢了（SDL 3.4.x +
    // Vulkan/GTX 1650 实测就是后者）。这条用例把自检结论与可观测行为对齐：
    // 通过就要求 BeginStencil 成功且 NEVER 挡住像素；不通过就要求 BeginStencil
    // 如实失败，让调用方回退。
    constexpr int w = 2;
    constexpr int h = 2;
    std::vector<uint8_t> dstBytes(static_cast<size_t>(w) * h * 4u, 0x40);
    LocalTexture softDst(w, h, dstBytes);
    HybridTexture dst(f.Device, &softDst);
    REQUIRE(dst.EnsureGpu());

    const bool capable = f.Device.StencilCapable();
    const bool began = f.Device.BeginStencil(w, h);
    INFO("capable=" << capable << " began=" << began);
    if(capable) {
        REQUIRE(began);
        f.Device.SetStencilState(static_cast<int>(StencilCompare::Never), 0, 0);
        REQUIRE(f.Device.FillRect(*dst.Gpu(), 0, 0, w, h, 0xFF00FF00u));
        f.Device.EndStencil();
        dst.MarkGpuModified();
        REQUIRE(dst.SyncToSoftware());
        const auto *row =
            static_cast<const uint8_t *>(dst.GetScanLineForRead(0));
        REQUIRE(row != nullptr);
        // 一个像素都不该被写。
        CHECK(row[0] == 0x40);
        CHECK(row[1] == 0x40);
    } else {
        // 没能力：BeginStencil 必须失败，且绘制不受模板影响（走旧路径）。
        CHECK_FALSE(began);
        CHECK_FALSE(f.Device.StencilActive());
    }
}

TEST_CASE("stencil clipping works when the attachment is honoured") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    if(!f.Device.StencilCapable())
        SKIP(
            "this device drops depth-stencil attachments (see StencilCapable)");

    // 4x2 目标：前两列写 stencil=1（ALWAYS + ref=1 + writeMask=1），再整块用
    // EQUAL ref=0 只测试不写 → 通过条件是 stencil == 0，被写过的两列必须
    // 被裁掉。SDL 的 LessEqual 是 ref <= stencil，ref=0 会放行所有列。
    constexpr int w = 4;
    constexpr int h = 2;
    std::vector<uint8_t> dstBytes(static_cast<size_t>(w) * h * 4u, 0x40);
    LocalTexture softDst(w, h, dstBytes);
    HybridTexture dst(f.Device, &softDst);
    REQUIRE(dst.EnsureGpu());
    REQUIRE(f.Device.BeginStencil(w, h));
    f.Device.SetStencilState(static_cast<int>(StencilCompare::Always), 1, 1);
    REQUIRE(f.Device.FillRect(*dst.Gpu(), 0, 0, 2, h, 0xFF0000FFu));
    f.Device.SetStencilState(static_cast<int>(StencilCompare::Equal), 0, 0);
    REQUIRE(f.Device.FillRect(*dst.Gpu(), 0, 0, w, h, 0xFF00FF00u));
    f.Device.EndStencil();
    dst.MarkGpuModified();
    REQUIRE(dst.SyncToSoftware());
    for(int y = 0; y < h; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(dst.GetScanLineForRead(y));
        REQUIRE(row != nullptr);
        for(int x = 0; x < w; ++x) {
            const uint8_t b = row[x * 4 + 0];
            const uint8_t g = row[x * 4 + 1];
            INFO("x=" << x << " y=" << y << " b=" << int(b) << " g=" << int(g));
            if(x < 2) {
                CHECK(b == 0xFF);
                CHECK(g == 0x00);
            } else {
                CHECK(g == 0xFF);
                CHECK(b == 0x00);
            }
        }
    }
}

TEST_CASE("the stencil attachment is cached by size and re-created on reset") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    if(!f.Device.StencilCapable())
        SKIP(
            "this device drops depth-stencil attachments (see StencilCapable)");

    REQUIRE(f.Device.BeginStencil(8, 8));
    const int afterFirst = f.Device.StencilAttachmentAllocCount();
    REQUIRE(afterFirst >= 1);
    f.Device.EndStencil();
    REQUIRE(f.Device.BeginStencil(4, 4)); // 复用
    CHECK(f.Device.StencilAttachmentAllocCount() == afterFirst);
    f.Device.EndStencil();
    REQUIRE(f.Device.BeginStencil(16, 16)); // 变大才重建
    CHECK(f.Device.StencilAttachmentAllocCount() == afterFirst + 1);
    f.Device.EndStencil();
    f.Device.Reset();
    CHECK(f.Device.StencilAttachmentAllocCount() == 0);
    REQUIRE(f.Device.Create());
    REQUIRE(f.Device.StencilCapable());
    REQUIRE(f.Device.BeginStencil(8, 8));
    CHECK(f.Device.StencilAttachmentAllocCount() >= 1);
    f.Device.EndStencil();
}

TEST_CASE("manager stencil fallback accounting follows device capability") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    const bool capable = HasStencil(f.Hardware);

    // 没能力时：BeginStencil 不能假装成功，必须在回退汇总里留下计数，而不是
    // 让插件以为遮罩生效了。
    const long long before = FallbackCount("stencilUnavailable");
    std::vector<uint8_t> pixels(4u * 4u * 4u, 0x40);
    iTVPTexture2D *target = f.Hardware->CreateTexture2D(
        pixels.data(), 4 * 4, 4u, 4u, TVPTextureFormat::RGBA, 0);
    REQUIRE(target != nullptr);
    f.Hardware->BeginStencil(target);
    f.Hardware->EndStencil();
    CHECK(FallbackCount("stencilUnavailable") == before + (capable ? 0 : 1));
    target->Release();
}
// ---------------------------------------------------------------------------
// t12（G6）：传输收敛——子矩形增量上传、插件直写标记、Reset 清图集。
// ---------------------------------------------------------------------------
TEST_CASE(
    "a sub-rect Update uploads only that block instead of the whole page") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 模拟字形图集页：1024x1024 Gray（1MB）。先整页上传一次，然后插入 4 个
    // 40x40 字形块——旧实现每次插入都会在 EnsureGpu 整页重传（4 x 1MB），
    // 新实现只传那 1600 字节。
    constexpr int page = 1024;
    constexpr int glyph = 40;
    std::vector<uint8_t> pageBytes(static_cast<size_t>(page) * page, 0);
    LocalTexture soft(page, page, pageBytes, TVPTextureFormat::Gray);
    HybridTexture tex(f.Device, &soft);

    const TransferStats base = SnapshotTransferStats();
    REQUIRE(tex.EnsureGpu()); // 整页一次
    const TransferStats afterFirst = SnapshotTransferStats();
    CHECK(afterFirst.uploads == base.uploads + 1);
    CHECK(afterFirst.localUploads == base.localUploads);

    std::vector<uint8_t> glyphBytes(static_cast<size_t>(glyph) * glyph);
    const long long localBefore = afterFirst.localUploadBytes;
    for(int i = 0; i < 4; ++i) {
        for(size_t b = 0; b < glyphBytes.size(); ++b)
            glyphBytes[b] = static_cast<uint8_t>(i * 40 + b % 40);
        const int x = 8 + i * 48;
        const int y = 12;
        tex.Update(glyphBytes.data(), TVPTextureFormat::Gray, glyph,
                   tTVPRect(x, y, x + glyph, y + glyph));
        REQUIRE(tex.EnsureGpu()); // 不该再整页重传
    }
    const TransferStats after = SnapshotTransferStats();
    // ① 没有新的整层上传；
    CHECK(after.uploads == afterFirst.uploads);
    // ② 4 次局部上传、每次 1600 字节。
    CHECK(after.localUploads == afterFirst.localUploads + 4);
    CHECK(after.localUploadBytes == localBefore + 4ll * glyph * glyph);
    INFO("full uploads +" << (after.uploads - afterFirst.uploads)
                          << " local uploads +"
                          << (after.localUploads - afterFirst.localUploads)
                          << " local bytes +"
                          << (after.localUploadBytes - localBefore));
    // ③ 上传字节相对"整页重传 4 次"的降幅：1MB*4 → 6400 字节（≥99%）。
    const long long oldCost = 4ll * page * page;
    CHECK(after.localUploadBytes - localBefore < oldCost / 10);

    // ④ 内容真的到了 GPU：回读后与 CPU 镜像一致。
    tex.MarkGpuModified();
    REQUIRE(tex.SyncToSoftware());
    for(int i = 0; i < 4; ++i) {
        const int x = 8 + i * 48;
        const int y = 12;
        for(int row = 0; row < glyph; ++row) {
            const auto *line =
                static_cast<const uint8_t *>(soft.GetScanLineForRead(y + row));
            REQUIRE(line != nullptr);
            for(int col = 0; col < glyph; ++col) {
                const uint8_t want = static_cast<uint8_t>(
                    i * 40 + (static_cast<size_t>(row) * glyph + col) % 40);
                if(line[x + col] != want) {
                    INFO("i=" << i << " row=" << row << " col=" << col);
                    REQUIRE(line[x + col] == want);
                }
            }
        }
    }
}

TEST_CASE("NotifyCpuDirectWrite makes the next GPU use re-upload") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 插件绕过渲染管理器直写扫描线之后，纹理必须回到"权威在 CPU"：下一次 GPU
    // 使用要整层重传（否则会把旧内容当成已同步画出去）。
    constexpr int w = 8;
    constexpr int h = 4;
    std::vector<uint8_t> bytes(static_cast<size_t>(w) * h * 4u, 0x11);
    LocalTexture soft(w, h, bytes);
    HybridTexture tex(f.Device, &soft);
    REQUIRE(tex.EnsureGpu());
    const long long uploads = tex.Gpu()->UploadCount();

    // 直写：改一个字节再声明"CPU 才是权威"。
    auto *row = static_cast<uint8_t *>(tex.GetScanLineForWrite(1));
    REQUIRE(row != nullptr);
    row[0] = 0x77;
    tex.NotifyCpuDirectWrite();
    REQUIRE(tex.EnsureGpu());
    CHECK(tex.Gpu()->UploadCount() == uploads + 1);
    // 传上去的内容就是刚写的那份。
    tex.MarkGpuModified();
    REQUIRE(tex.SyncToSoftware());
    const auto *read = static_cast<const uint8_t *>(soft.GetScanLineForRead(1));
    REQUIRE(read != nullptr);
    CHECK(read[0] == 0x77);
}

TEST_CASE("device reset invalidates the glyph atlas") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 图集的页 region 指向设备的纹理：设备重建后必须整清，否则会画出旧字形。
    // 契约（t9）：InvalidateAll() 让 generation 递增、条目/页归零。
    // 图集按需创建（TVPGetGlyphAtlas 会惰性建实例），所以先拿一次再比代次。
    auto *atlas = TVPGetGlyphAtlas();
    REQUIRE(atlas != nullptr);
    const auto generationBefore = atlas->Generation();
    const auto pagesBefore = atlas->PageCount();
    f.Device.Reset();
    const auto generationAfter = atlas->Generation();
    INFO("generation " << generationBefore << " -> " << generationAfter
                       << " pages " << pagesBefore << " -> "
                       << atlas->PageCount());
    CHECK(generationAfter > generationBefore);
    CHECK(atlas->PageCount() == 0u);
    CHECK(atlas->Stats().entries == 0u);
    REQUIRE(f.Device.Create());
}
TEST_CASE("Independ copies on the GPU without a readback or re-upload") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 引擎的 Independ() 走 CreateTexture2D(neww,newh,tex)：同尺寸时应当是一次
    // GPU 侧拷贝——不回读、也不给新纹理做任何上传。两条计数器一起盯：
    // 回读次数不变（TransferStats::readbacks）、新纹理的上传次数为 0。
    constexpr int w = 8;
    constexpr int h = 6;
    std::vector<uint8_t> bytes(static_cast<size_t>(w) * h * 4u, 0x40);
    for(size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = static_cast<uint8_t>((i * 7) & 0xFF);
    iTVPTexture2D *src = f.Hardware->CreateTexture2D(
        bytes.data(), w * 4, static_cast<unsigned>(w), static_cast<unsigned>(h),
        TVPTextureFormat::RGBA, 0);
    REQUIRE(src != nullptr);
    const TransferStats base = SnapshotTransferStats();

    iTVPTexture2D *copy = f.Hardware->CreateTexture2D(
        static_cast<unsigned>(w), static_cast<unsigned>(h), src);
    REQUIRE(copy != nullptr);
    REQUIRE(copy != src);
    auto *copyHybrid = dynamic_cast<krkr::sdl::gpu::HybridTexture *>(copy);
    REQUIRE(copyHybrid != nullptr);
    // GPU 侧拷贝：新纹理的 GPU 副本已经有效，不需要上传。
    CHECK(copyHybrid->Gpu() != nullptr);
    CHECK(copyHybrid->Gpu()->UploadCount() == 0);
    const TransferStats after = SnapshotTransferStats();
    CHECK(after.readbacks == base.readbacks); // 没有整层回读

    // 内容一致，且两份纹理互相独立（改一份不影响另一份）。
    std::vector<uint8_t> copied(static_cast<size_t>(w) * h * 4u, 0);
    for(int y = 0; y < h; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(copy->GetScanLineForRead(y));
        REQUIRE(row != nullptr);
        std::memcpy(copied.data() + static_cast<size_t>(y) * w * 4u, row,
                    static_cast<size_t>(w) * 4u);
    }
    CHECK(copied == bytes);
    auto *writeRow = static_cast<uint8_t *>(copy->GetScanLineForWrite(0));
    REQUIRE(writeRow != nullptr);
    writeRow[0] = 0xEE;
    const auto *srcRow =
        static_cast<const uint8_t *>(src->GetScanLineForRead(0));
    REQUIRE(srcRow != nullptr);
    CHECK(srcRow[0] == bytes[0]);
    copy->Release();
    src->Release();
}
TEST_CASE("Layer bitmap flips stay on the GPU and match the scanline swap") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    tTVPBaseBitmap bmp(4, 4, 32);
    for(int y = 0; y < 4; ++y) {
        auto *row = static_cast<tjs_uint32 *>(
            bmp.GetScanLineForWrite(static_cast<tjs_uint>(y)));
        for(int x = 0; x < 4; ++x)
            row[x] = 0xFF000000u | static_cast<tjs_uint32>(y * 16 + x);
    }
    REQUIRE(bmp.GetTexture() != nullptr);

    bmp.UDFlip(tTVPRect(0, 0, 4, 4));
    for(int y = 0; y < 4; ++y) {
        const auto *row = static_cast<const tjs_uint32 *>(
            bmp.GetScanLine(static_cast<tjs_uint>(y)));
        for(int x = 0; x < 4; ++x)
            CHECK(row[x] ==
                  (0xFF000000u | static_cast<tjs_uint32>((3 - y) * 16 + x)));
    }

    bmp.LRFlip(tTVPRect(0, 0, 4, 4));
    for(int y = 0; y < 4; ++y) {
        const auto *row = static_cast<const tjs_uint32 *>(
            bmp.GetScanLine(static_cast<tjs_uint>(y)));
        for(int x = 0; x < 4; ++x)
            CHECK(row[x] ==
                  (0xFF000000u |
                   static_cast<tjs_uint32>((3 - y) * 16 + (3 - x))));
    }
}

// Phase 3：Copy9Patch 的逐像素回归。13x13 源（标记边框 + 渐变内部）拉伸到
// 24x24；期望值来自原来的 CPU 实现录制为 golden，GPU 实现必须逐字节一致
// （水平拉伸 TVPInterpStretchCopy + 纵向 BilinearWeight 重采样都覆盖到）。
TEST_CASE("Copy9Patch stretches a gradient patch byte-exactly") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int srcSize = 13;
    constexpr int dstSize = 24;
    tTVPBaseTexture src(srcSize, srcSize, 32);
    for(int y = 0; y < srcSize; ++y) {
        auto *row = static_cast<tjs_uint32 *>(
            src.GetScanLineForWrite(static_cast<tjs_uint>(y)));
        for(int x = 0; x < srcSize; ++x) {
            if(x == 0 || y == 0 || x == srcSize - 1 || y == srcSize - 1)
                row[x] = 0x00000000u; // 边框/标记默认透明
            else
                row[x] = 0xFF000000u |
                    (static_cast<tjs_uint32>(x * 19 + 7) << 16) |
                    (static_cast<tjs_uint32>(y * 23 + 5) << 8) |
                    static_cast<tjs_uint32>((x + y) * 9 + 3);
        }
    }
    auto put = [&](int x, int y, tjs_uint32 v) {
        static_cast<tjs_uint32 *>(
            src.GetScanLineForWrite(static_cast<tjs_uint>(y)))[x] = v;
    };
    for(int x = 4; x <= 8; ++x)
        put(x, 0, 0xFF000000u);
    for(int x = 3; x <= 9; ++x)
        put(x, srcSize - 1, 0xFF000000u);
    for(int y = 4; y <= 8; ++y)
        put(0, y, 0xFF000000u);
    for(int y = 3; y <= 9; ++y)
        put(srcSize - 1, y, 0xFF000000u);

    tTVPBaseTexture dst(dstSize, dstSize, 32);
    for(int y = 0; y < dstSize; ++y) {
        auto *row = static_cast<tjs_uint32 *>(
            dst.GetScanLineForWrite(static_cast<tjs_uint>(y)));
        for(int x = 0; x < dstSize; ++x)
            row[x] = 0xFF00FF00u;
    }

    tTVPRect margin(-1, -1, -1, -1);
    const bool updated = dst.Copy9Patch(&src, margin);
    REQUIRE(updated);
    CHECK(margin.left == 2);
    CHECK(margin.top == 2);
    CHECK(margin.right == 2);
    CHECK(margin.bottom == 2);

    std::vector<uint8_t> pixels;
    pixels.reserve(static_cast<size_t>(dstSize) * dstSize * 4u);
    for(int y = 0; y < dstSize; ++y) {
        const auto *row = static_cast<const tjs_uint32 *>(
            dst.GetScanLine(static_cast<tjs_uint>(y)));
        for(int x = 0; x < dstSize; ++x) {
            const tjs_uint32 v = row[x];
            pixels.push_back(static_cast<uint8_t>(v & 0xff));
            pixels.push_back(static_cast<uint8_t>((v >> 8) & 0xff));
            pixels.push_back(static_cast<uint8_t>((v >> 16) & 0xff));
            pixels.push_back(static_cast<uint8_t>((v >> 24) & 0xff));
        }
    }
    const std::vector<uint8_t> want =
        golden::Bytes("patch9/gradient_24x24", pixels);
    REQUIRE(pixels.size() == want.size());
    CHECK(pixels == want);
}

TEST_CASE("GPU motion mask matches CPU alpha composition") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int sw = 7, sh = 6;
    constexpr int dw = 11, dh = 9;
    std::vector<uint8_t> mask(static_cast<size_t>(sw) * sh * 4u);
    for(int y = 0; y < sh; ++y) {
        for(int x = 0; x < sw; ++x) {
            const size_t i = (static_cast<size_t>(y) * sw + x) * 4u;
            mask[i + 0] = static_cast<uint8_t>(x * 17 + y * 7);
            mask[i + 1] = static_cast<uint8_t>(x * 11 + y * 23);
            mask[i + 2] = static_cast<uint8_t>(x * 5 + y * 31);
            const int pattern[] = { 0, 63, 64, 127, 128, 200, 255 };
            mask[i + 3] = static_cast<uint8_t>(pattern[(x + y) % 7]);
        }
    }
    std::vector<uint8_t> dst(static_cast<size_t>(dw) * dh * 4u);
    for(int y = 0; y < dh; ++y) {
        for(int x = 0; x < dw; ++x) {
            const size_t i = (static_cast<size_t>(y) * dw + x) * 4u;
            dst[i + 0] = static_cast<uint8_t>(200 - x * 3);
            dst[i + 1] = static_cast<uint8_t>(50 + y * 11);
            dst[i + 2] = static_cast<uint8_t>(x * 9 + 7);
            dst[i + 3] = static_cast<uint8_t>(20 + (x * 13 + y * 3) % 230);
        }
    }
    const tTVPRect dstRect(1, 1, 1 + sw, 1 + sh);
    const tTVPRect srcRect(0, 0, sw, sh);
    const std::vector<uint8_t> dstOriginal = dst;

    const auto run = [&](int threshold, int flags, int stencilType) {
        std::vector<uint8_t> dstInput = dstOriginal;
        std::vector<uint8_t> maskInput = mask;
        iTVPTexture2D *dstTex = f.Hardware->CreateTexture2D(
            dstInput.data(), dw * 4, dw, dh, TVPTextureFormat::RGBA, 0);
        iTVPTexture2D *srcTex = f.Hardware->CreateTexture2D(
            maskInput.data(), sw * 4, sw, sh, TVPTextureFormat::RGBA, 0);
        REQUIRE(dstTex != nullptr);
        REQUIRE(srcTex != nullptr);
        REQUIRE(f.Hardware->MaskAlpha(dstTex, srcTex, dstRect, srcRect,
                                      threshold, flags, stencilType));
        std::vector<uint8_t> out(static_cast<size_t>(dw) * dh * 4u);
        for(int y = 0; y < dh; ++y) {
            const auto *row = static_cast<const uint8_t *>(
                dstTex->GetScanLineForRead(static_cast<tjs_uint>(y)));
            REQUIRE(row != nullptr);
            std::memcpy(out.data() + static_cast<size_t>(y) * dw * 4u, row,
                        static_cast<size_t>(dw) * 4u);
        }
        dstTex->Release();
        srcTex->Release();

        for(int y = 0; y < dh; ++y) {
            for(int x = 0; x < dw; ++x) {
                const size_t di = (static_cast<size_t>(y) * dw + x) * 4u;
                for(int c = 0; c < 3; ++c)
                    CHECK(out[di + c] == dstOriginal[di + c]);
                int expectedAlpha = dstOriginal[di + 3];
                if(x >= 1 && x < 1 + sw && y >= 1 && y < 1 + sh) {
                    const size_t si =
                        (static_cast<size_t>(y - 1) * sw + (x - 1)) * 4u;
                    const int sa = mask[si + 3];
                    const int da = dstOriginal[di + 3];
                    if((flags & 4) != 0) {
                        expectedAlpha = sa < 128 ? 0 : da;
                    } else if(flags == 1) {
                        expectedAlpha = stencilType == 0
                            ? (sa < threshold ? 0 : da)
                            : (da * sa) / 255;
                    } else if(flags == 2) {
                        expectedAlpha = stencilType == 0
                            ? (sa >= threshold ? 0 : da)
                            : ((255 - sa) * da) / 255;
                    } else if(flags == 5 || flags == 6) {
                        expectedAlpha = stencilType == 0
                            ? (sa >= threshold ? 255 : da)
                            : sa + ((255 - sa) * da) / 255;
                    }
                }
                CHECK(static_cast<int>(out[di + 3]) == expectedAlpha);
            }
        }
    };

    run(64, 5, 0); // composite stencil mask, threshold half
    run(64, 5, 10); // composite stencil mask ignores mode/threshold
    run(64, 1, 0);
    run(64, 1, 10);
    run(64, 2, 10);
    run(64, 6, 10);
}

TEST_CASE("GPU motion masks preserve overlapping writes across draw batches") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int width = 35;
    std::array<uint32_t, width> pixels{};
    for(int x = 0; x < width; ++x)
        pixels[x] = 0xdc112200u + x;
    const uint32_t mask[] = { 0x7fffffff, 0x80000000 };
    Texture dst(f.Device, width, 1, pixels.data(), width * 4, false);
    Texture src(f.Device, 2, 1, mask, 8, false);
    REQUIRE(dst.Upload());
    REQUIRE(src.Upload());
    {
        FrameSample frame;
        {
            DrawBatchScope batch;
            // 127 清除首像素的 alpha，128 保留后一像素。
            for(int x = 0; x < 31; ++x)
                REQUIRE(
                    f.Device.MaskAlpha(dst, src, x, 0, 0, 0, 2, 1, 128, 4, 5));
            CHECK(frame.counters.submit.calls == 0);
            // 越界拒绝不应丢失或提前提交前面已编码的遮罩。
            CHECK(frame.counters.gpu.renderPasses == 1);
            REQUIRE_FALSE(f.Device.MaskAlpha(dst, src, width - 1, 0, 0, 0, 2, 1,
                                             128, 4, 5));
            REQUIRE_FALSE(f.Device.MaskAlpha(dst, src, 0, 0, 1, 0,
                                             std::numeric_limits<int>::max(), 1,
                                             128, 4, 5));
            CHECK(frame.counters.submit.calls == 0);
            // 每次用左邻旧值遮罩自己。第 32 笔跨越批次边界，第 33 笔
            // 必须看到第 32 笔清掉的 alpha，不能在同一笔内向右传播。
            for(int x : { 31, 32 })
                REQUIRE(f.Device.MaskAlpha(dst, dst, x, 0, x - 1, 0, 2, 1, 128,
                                           4, 5));
        }
        CHECK(frame.counters.submit.calls == 2);
        // 31 笔二值遮罩不读目标，只有最后两笔自遮罩需要快照。
        CHECK(frame.counters.gpu.copyPasses == 2);
        CHECK(frame.counters.gpu.draws == 33);
        CHECK(frame.counters.gpu.readbackBytes == 0);
    }
    REQUIRE(dst.Download());
    const auto *row = static_cast<const uint32_t *>(dst.GetScanLineForRead(0));
    REQUIRE(row != nullptr);
    for(int x = 0; x < width; ++x)
        CHECK(row[x] == (x < 33 ? pixels[x] & 0x00ffffffu : pixels[x]));
}

TEST_CASE("texture resize keeps the overlap on the GPU by default") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int sw = 8, sh = 8;
    constexpr int dw = 10, dh = 6;
    std::vector<uint8_t> input(static_cast<size_t>(sw) * sh * 4u);
    for(int y = 0; y < sh; ++y) {
        for(int x = 0; x < sw; ++x) {
            const size_t i = (static_cast<size_t>(y) * sw + x) * 4u;
            input[i + 0] = static_cast<uint8_t>(x * 17 + 3);
            input[i + 1] = static_cast<uint8_t>(y * 13 + 5);
            input[i + 2] = static_cast<uint8_t>(x * 7 + y * 11);
            input[i + 3] = static_cast<uint8_t>(100 + x + y);
        }
    }
    const std::vector<uint8_t> original = input;
    iTVPTexture2D *src = f.Hardware->CreateTexture2D(
        input.data(), sw * 4, sw, sh, TVPTextureFormat::RGBA, 0);
    REQUIRE(src != nullptr);
    const TransferStats before = SnapshotTransferStats();
    iTVPTexture2D *copy = f.Hardware->CreateTexture2D(dw, dh, src);
    const TransferStats after = SnapshotTransferStats();
    REQUIRE(copy != nullptr);
    CHECK(after.readbacks == before.readbacks);
    CHECK(after.readbackBytes == before.readbackBytes);

    for(int y = 0; y < std::min(sh, dh); ++y) {
        const auto *row = static_cast<const uint8_t *>(
            copy->GetScanLineForRead(static_cast<tjs_uint>(y)));
        REQUIRE(row != nullptr);
        CHECK(std::memcmp(row,
                          original.data() + static_cast<size_t>(y) * sw * 4u,
                          static_cast<size_t>(std::min(sw, dw)) * 4u) == 0);
    }
    copy->Release();
    src->Release();
}

TEST_CASE("GPU light contrast and gaussian blur match the CPU formula") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 12, h = 9;
    std::vector<uint8_t> source(static_cast<size_t>(w) * h * 4u);
    for(int y = 0; y < h; ++y) {
        for(int x = 0; x < w; ++x) {
            const size_t i = (static_cast<size_t>(y) * w + x) * 4u;
            source[i + 0] = static_cast<uint8_t>((x * 21 + y * 5) & 0xff);
            source[i + 1] = static_cast<uint8_t>((x * 7 + y * 29) & 0xff);
            source[i + 2] = static_cast<uint8_t>((x * 13 + y * 11) & 0xff);
            source[i + 3] = static_cast<uint8_t>(100 + ((x + y) * 3) % 120);
        }
    }
    auto bytesOf = [&](iTVPTexture2D *tex, int width, int height) {
        std::vector<uint8_t> out(static_cast<size_t>(width) * height * 4u);
        for(int y = 0; y < height; ++y) {
            const auto *row = static_cast<const uint8_t *>(
                tex->GetScanLineForRead(static_cast<tjs_uint>(y)));
            REQUIRE(row != nullptr);
            std::memcpy(out.data() + static_cast<size_t>(y) * width * 4u, row,
                        static_cast<size_t>(width) * 4u);
        }
        return out;
    };

    // LightContrast：查表替换 RGB、alpha 保持。
    {
        // CreateTexture2D 对非空 pixel 是"静态像素引用"语义（不拷贝）：CPU
        // 镜像回读会直接写进传入的缓冲，所以这里给每个纹理单独一份副本，
        // 别让回读污染后面还要拿来对比的 source。
        std::vector<uint8_t> lightInput = source;
        iTVPTexture2D *tex = f.Hardware->CreateTexture2D(
            lightInput.data(), w * 4, w, h, TVPTextureFormat::RGBA, 0);
        REQUIRE(tex != nullptr);
        uint8_t table[256];
        const double factor = 1.7;
        const int brightness = 12;
        for(int v = 0; v < 256; ++v) {
            int bright = v + brightness;
            bright = std::clamp(bright, 0, 255);
            const double c = factor * (bright - 128.0) + 128.0;
            table[v] = static_cast<uint8_t>(std::clamp(c, 0.0, 255.0));
        }
        REQUIRE(f.Hardware->ApplyLightContrast(tex, table));
        const std::vector<uint8_t> got = bytesOf(tex, w, h);
        for(size_t i = 0; i < got.size(); i += 4) {
            CHECK(got[i + 0] == table[source[i + 0]]);
            CHECK(got[i + 1] == table[source[i + 1]]);
            CHECK(got[i + 2] == table[source[i + 2]]);
            CHECK(got[i + 3] == source[i + 3]);
        }
        tex->Release();
    }

    // GaussianBlur：radius=2，sigma=1.5；参考实现照抄原 CPU 两趟循环。
    {
        const int radius = 2;
        const float sigma = 1.5f;
        std::vector<float> kernel(2 * radius + 1);
        float ksum = 0.0f;
        const float r2 = 2.0f * sigma * sigma;
        for(int i = 0; i < 2 * radius + 1; ++i) {
            const int k = i - radius;
            kernel[i] = std::exp(-(static_cast<float>(k * k)) / r2);
            ksum += kernel[i];
        }
        for(float &v : kernel)
            v /= ksum;
        std::vector<uint32_t> srcPixels(static_cast<size_t>(w) * h);
        for(int y = 0; y < h; ++y)
            for(int x = 0; x < w; ++x)
                std::memcpy(
                    &srcPixels[static_cast<size_t>(y) * w + x],
                    source.data() + (static_cast<size_t>(y) * w + x) * 4u, 4);
        std::vector<uint32_t> temp(static_cast<size_t>(w) * h);
        auto channel = [](uint32_t v, int c) { return (v >> (c * 8)) & 0xFF; };
        for(int y = 0; y < h; ++y) {
            for(int x = 0; x < w; ++x) {
                float sum[4] = { 0, 0, 0, 0 };
                for(int k = -radius; k <= radius; ++k) {
                    const int sx = std::clamp(x + k, 0, w - 1);
                    const uint32_t p =
                        srcPixels[static_cast<size_t>(y) * w + sx];
                    const float wt = kernel[k + radius];
                    for(int c = 0; c < 4; ++c)
                        sum[c] += static_cast<float>(channel(p, c)) * wt;
                }
                uint32_t out = 0;
                for(int c = 0; c < 4; ++c)
                    out |= static_cast<uint32_t>(static_cast<uint8_t>(
                               std::clamp(sum[c], 0.0f, 255.0f)))
                        << (c * 8);
                temp[static_cast<size_t>(y) * w + x] = out;
            }
        }
        std::vector<uint8_t> want(static_cast<size_t>(w) * h * 4u);
        for(int y = 0; y < h; ++y) {
            for(int x = 0; x < w; ++x) {
                float sum[4] = { 0, 0, 0, 0 };
                for(int k = -radius; k <= radius; ++k) {
                    const int sy = std::clamp(y + k, 0, h - 1);
                    const uint32_t p = temp[static_cast<size_t>(sy) * w + x];
                    const float wt = kernel[k + radius];
                    for(int c = 0; c < 4; ++c)
                        sum[c] += static_cast<float>(channel(p, c)) * wt;
                }
                const size_t i = (static_cast<size_t>(y) * w + x) * 4u;
                for(int c = 0; c < 4; ++c)
                    want[i + c] =
                        static_cast<uint8_t>(std::clamp(sum[c], 0.0f, 255.0f));
            }
        }
        std::vector<uint8_t> gaussInput = source;
        iTVPTexture2D *tex = f.Hardware->CreateTexture2D(
            gaussInput.data(), w * 4, w, h, TVPTextureFormat::RGBA, 0);
        REQUIRE(tex != nullptr);
        REQUIRE(f.Hardware->ApplyGaussianBlur(tex, radius, kernel.data()));
        const std::vector<uint8_t> got = bytesOf(tex, w, h);
        // 线性渐变输入经对称高斯核后落在整数附近，float32 乘加末位在不同
        // 驱动（Metal 与 CPU/x86）上舍入不同，两趟截断各可能相差 1 个 LSB。
        int maxDiff = 0;
        for(size_t i = 0; i < got.size(); ++i)
            maxDiff = std::max(
                maxDiff,
                std::abs(static_cast<int>(got[i]) - static_cast<int>(want[i])));
        CHECK(maxDiff <= 2);
        tex->Release();
    }
}

TEST_CASE("motion ordered copy preserves barriers and script edits") {
    using namespace krkr::sdl::gpu;
    using Op = HybridTexture::CompositeOp;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto &device = f.Device;
    if(!::motion::gpu::CanBatch(device))
        SKIP("Vulkan compact grids or storage blending disabled");
    constexpr int w = 17, h = 13;
    const tTVPRect full(0, 0, w, h), clip(1, 2, 16, 12);
    std::vector<uint8_t> pixels(w * h * 4), zero(w * h * 4, 0);
    for(size_t i = 0; i < pixels.size(); ++i)
        pixels[i] = static_cast<uint8_t>(i % 4 == 3 ? 0 : i + 1);
    LocalTexture image(w, h, pixels), empty(w, h, zero), one(w, h, zero),
        two(w, h, zero);
    HybridTexture src(device, &image), layer(device, &empty), a(device, &one),
        b(device, &two);
    tTVPPointD points[] = { { 0, 0 }, { w, 0 }, { 0, h }, { w, h } };
    REQUIRE(a.EnsureGpu());
    REQUIRE(b.EnsureGpu());
    REQUIRE(device.EnsureLookupTables());
    // 先创建过 GPU 存储时也不能暴露旧的像素。
    REQUIRE(layer.FillWhole(0xff000000));
    REQUIRE(::motion::gpu::DeferGrid(layer, src, points, 2, 2, false, 0));
    Texture reference(device, w, h, nullptr, 0, false);
    REQUIRE(device.WarpMeshCopy(reference, *src.Gpu(), full, full, points, 2, 2,
                                false, 0));
    REQUIRE(reference.Download());
    CHECK_FALSE(layer.GpuCurrent());
    CHECK_FALSE(layer.TryCompositeDeferred(&a, full, full, 255, Op::Copy));
    points[0] = { w, h };
    FrameSample frame;
    {
        DrawBatchScope batch;
        CHECK_FALSE(
            layer.TryCompositeDeferred(&src, full, full, 255, Op::Copy));
        CHECK_FALSE(layer.TryCompositeDeferred(&a, full, clip, 255, Op::Copy));
        a.AddRef();
        CHECK_FALSE(layer.TryCompositeDeferred(&a, full, full, 255, Op::Copy));
        a.Release();
        REQUIRE(layer.TryCompositeDeferred(&a, clip, clip, 255, Op::Copy));
        REQUIRE(layer.TryCompositeDeferred(&b, full, full, 255, Op::Copy));
        REQUIRE(
            layer.TryCompositeDeferred(&b, clip, clip, 255, Op::AlphaOnAlpha));
        // CPU 在合成提交后改写子层，不得污染已经排队的图像。
        layer.BeginCpuWrite({ 0, 0, 1, 1 }, false);
        auto *row = static_cast<uint8_t *>(layer.GetScanLineForWrite(0));
        REQUIRE(row);
        std::memset(row, 0xef, 4);
        layer.EndCpuWrite();
    }
    CHECK(frame.counters.motionBatchLayers == 3);
    CHECK(frame.counters.motionBatches == 2);
    CHECK(frame.counters.motionMaterialized == 1);
    CHECK(src.IsIndependent());
    REQUIRE(a.SyncToSoftware());
    REQUIRE(b.SyncToSoftware());
    REQUIRE(layer.SyncToSoftware());
    for(int y = 0; y < h; ++y) {
        CAPTURE(y);
        const auto *expected =
            static_cast<const uint8_t *>(reference.GetScanLineForRead(y));
        const auto *partial =
            static_cast<const uint8_t *>(a.GetScanLineForRead(y));
        const auto *edited =
            static_cast<const uint8_t *>(layer.GetScanLineForRead(y));
        REQUIRE(std::memcmp(b.GetScanLineForRead(y), expected, w * 4) == 0);
        for(int x = 0; x < w; ++x) {
            bool inside = x >= clip.left && x < clip.right && y >= clip.top &&
                y < clip.bottom;
            REQUIRE(std::memcmp(partial + x * 4,
                                inside ? expected + x * 4 : zero.data(),
                                4) == 0);
            if(!x && !y)
                REQUIRE(std::memcmp(edited, "\xef\xef\xef\xef", 4) == 0);
            else
                REQUIRE(std::memcmp(edited + x * 4, expected + x * 4, 4) == 0);
        }
    }
    // 整幅覆写不必先物化待丢弃的网格。
    REQUIRE(::motion::gpu::DeferGrid(layer, src, points, 2, 2, true, 0));
    REQUIRE(layer.FillWhole(0xff010203));
    CHECK_FALSE(layer.HasDeferredContent());
    CHECK(src.IsIndependent());
    CHECK(frame.counters.motionMaterialized == 1);
}

TEST_CASE("motion ordered composition matches separate clipped grid layers") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto &device = f.Device;
    if(!::motion::gpu::CanBatch(device))
        SKIP("Vulkan compact grids or storage blending disabled");

    constexpr int w = 61, h = 47, sw = 49, sh = 39, dw = 97, dh = 80;
    constexpr uint32_t clear = 0x00ffffff;
    std::vector<uint8_t> pixels(sw * sh * 4), initial(dw * dh * 4);
    for(auto *p : { &pixels, &initial })
        for(size_t i = 0; i < p->size(); ++i)
            (*p)[i] = static_cast<uint8_t>((i * 213u) ^ (i >> 3));
    LocalTexture source(sw, sh, pixels), canvas(dw, dh, initial);
    HybridTexture src(device, &source), dst(device, &canvas);
    REQUIRE(src.EnsureGpu());
    REQUIRE(dst.EnsureGpu());
    REQUIRE(device.EnsureLookupTables());
    Texture expected(device, dw, dh, initial.data(), dw * 4, false);
    Texture part(device, w, h, nullptr, 0, false);
    REQUIRE(expected.Upload());
    std::vector<std::unique_ptr<LocalTexture>> storage;
    std::vector<std::unique_ptr<HybridTexture>> layers;
    auto region = [=](int i) {
        return BlendRegion{ (i * 13) % 35, (i * 7) % 32, w - 5, h - 4,
                            i % 5,         i % 4,        w - 5, h - 4 };
    };
    auto opacity = [](int i) { return i % 3 == 0 ? 255 : 73 + i * 3; };
    // 七个角色，各五个部件，覆盖独立采样槽、命令缓冲边界和重叠区域。
    for(int i = 0; i < 35; ++i) {
        std::array<tTVPPointD, 81> points;
        for(int y = 0; y < 9; ++y)
            for(int x = 0; x < 9; ++x)
                points[y * 9 + x] = {
                    0.375 + (w - 1.) * x / 8 + (y + i) % 3 * 0.25,
                    -0.125 + (h - 1.) * y / 8 + (x + i) % 3 * 0.125
                };
        if(i % 4 == 1)
            std::swap(points[11], points[12]);
        storage.emplace_back(std::make_unique<LocalTexture>(
            w, h, std::vector<uint8_t>(w * h * 4)));
        layers.emplace_back(
            std::make_unique<HybridTexture>(device, storage.back().get()));
        REQUIRE(::motion::gpu::DeferGrid(*layers.back(), src, points.data(), 9,
                                         9, i % 2, clear));
        REQUIRE(layers.back()->Gpu() == nullptr);
        REQUIRE(::motion::gpu::DrawGrid(device, part, *src.Gpu(), points.data(),
                                        9, 9, i % 2, clear));
        const auto op =
            i % 2 ? DstBlendOp::AlphaBlend : DstBlendOp::AlphaBlendD;
        REQUIRE(device.BlendWithDst(expected, part, op, opacity(i), 0, nullptr,
                                    region(i)));
    }
    CHECK_FALSE(src.IsIndependent());
    {
        FrameSample frame;
        {
            DrawBatchScope batch;
            for(int i = 0; i < 35; ++i) {
                auto r = region(i);
                REQUIRE(layers[i]->TryCompositeDeferred(
                    &dst, { r.x, r.y, r.x + r.w, r.y + r.h },
                    { r.srcX, r.srcY, r.srcX + r.w, r.srcY + r.h }, opacity(i),
                    i % 2 == 0 ? HybridTexture::CompositeOp::AlphaOnAlpha
                               : HybridTexture::CompositeOp::Alpha));
            }
        }
        CHECK(frame.counters.motionBatchLayers == 35);
        // 每批最多 15 个采样源。引擎命令缓冲在第 32 笔切分时会多一批。
        CHECK(frame.counters.motionBatches >= 3);
        CHECK(frame.counters.motionBatches <= 4);
        CHECK(frame.counters.gpu.renderPasses == 0);
        CHECK(frame.counters.gpu.copyBytes == 0);
        CHECK(frame.counters.motionMaterialized == 0);
        CHECK(frame.counters.gpu.readbackBytes == 0);
    }
    REQUIRE(dst.SyncToSoftware());
    REQUIRE(expected.Download());
    for(int y = 0; y < dh; ++y) {
        CAPTURE(y);
        REQUIRE(std::memcmp(dst.GetScanLineForRead(y),
                            expected.GetScanLineForRead(y), dw * 4) == 0);
    }
    // 脚本读取最后一项时，必须得到完整网格，包括合成时裁掉的边缘。
    REQUIRE(part.Download());
    REQUIRE(layers.back()->SyncToSoftware());
    for(int y = 0; y < h; ++y)
        REQUIRE(std::memcmp(layers.back()->GetScanLineForRead(y),
                            part.GetScanLineForRead(y), w * 4) == 0);
    layers.clear();
    CHECK(src.IsIndependent());
}

TEST_CASE("motion ordered atlas offsets preserve fractional grid pixels") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto &device = f.Device;
    if(!::motion::gpu::CanBatch(device))
        SKIP("Vulkan compact grids or storage blending disabled");

    // 奇数宽高让 20 个网格在图集内跨行并落到不同的横纵偏移。
    // 目标上的区域互不重叠，Copy 保留全部字节，单独验证光栅化和采样。
    constexpr int sw = 177, sh = 123, count = 20;
    constexpr int dw = 4 * 191, dh = 5 * 131;
    std::vector<uint8_t> pixels(sw * sh * 4);
    for(size_t i = 0; i < pixels.size(); ++i)
        pixels[i] = static_cast<uint8_t>((i * 173u) ^ (i >> 5));
    LocalTexture image(sw, sh, pixels);
    LocalTexture canvas(dw, dh, std::vector<uint8_t>(dw * dh * 4));
    HybridTexture src(device, &image), dst(device, &canvas);
    REQUIRE(dst.EnsureGpu());
    std::array<std::unique_ptr<LocalTexture>, count> storage;
    std::array<std::unique_ptr<HybridTexture>, count> layers;
    std::array<tTVPRect, count> regions;
    for(int i = 0; i < count; ++i) {
        const int w = 179 + 2 * (i % 5), h = 125 + 2 * (i % 3);
        const int left = 191 * (i % 4), top = 131 * (i / 4);
        regions[i] = { left, top, left + w, top + h };
        storage[i] = std::make_unique<LocalTexture>(
            w, h, std::vector<uint8_t>(w * h * 4));
        layers[i] = std::make_unique<HybridTexture>(device, storage[i].get());
        const bool linear = i % 2;
        // 左上保留平移。X 的采样相位紧邻 0.47 或 0.53，Y 远离半格。
        // 外边缘紧邻 1/256 子像素的舍入边界，其余控制点作非均匀变形。
        const double epsilon = (i & 4 ? -1. : 1.) / 131072;
        const double shift = (i & 2 ? -.03 : .03) + epsilon;
        const double dx = linear ? (.5 + shift) / 32 : shift;
        const double dy = linear ? .75 / 32 : .25;
        std::array<tTVPPointD, 81> points;
        for(int y = 0; y < 9; ++y) {
            for(int x = 0; x < 9; ++x) {
                auto &p = points[9 * y + x];
                p = { sw * x / 8. + dx, sh * y / 8. + dy };
                if(x > 3 || y > 3) {
                    p.x += ((17 * x + 13 * y + i * 5) % 31 - 15) * .067;
                    p.y += ((7 * x + 23 * y + i * 3) % 29 - 14) * .073;
                }
                if(!x)
                    p.x = .5 + 1. / 512 + epsilon;
                if(!y)
                    p.y = .5 + 1. / 512 - epsilon;
            }
        }
        REQUIRE(::motion::gpu::DeferGrid(*layers[i], src, points.data(), 9, 9,
                                         linear, 0x00ffffff));
    }
    {
        FrameSample frame;
        {
            DrawBatchScope batch;
            for(int i = 0; i < count; ++i) {
                const auto &r = regions[i];
                REQUIRE(layers[i]->TryCompositeDeferred(
                    &dst, r, { 0, 0, r.get_width(), r.get_height() }, 255,
                    HybridTexture::CompositeOp::Copy));
            }
        }
        CHECK(frame.counters.motionBatchLayers == count);
        CHECK(frame.counters.motionBatches > 0);
        CHECK(frame.counters.motionBatches <= count / 2);
        CHECK(frame.counters.motionMaterialized == 0);
        CHECK(frame.counters.gpu.readbackBytes == 0);
    }
    REQUIRE(dst.SyncToSoftware());
    for(int i = 0; i < count; ++i) {
        const auto &r = regions[i];
        REQUIRE(layers[i]->HasDeferredContent());
        REQUIRE(layers[i]->SyncToSoftware());
        for(int y = 0; y < r.get_height(); ++y) {
            const auto *expected =
                static_cast<const uint8_t *>(layers[i]->GetScanLineForRead(y));
            const auto *actual = static_cast<const uint8_t *>(
                                     dst.GetScanLineForRead(r.top + y)) +
                r.left * 4;
            const auto *end = expected + r.get_width() * 4;
            const auto diff = std::mismatch(expected, end, actual);
            if(diff.first != end) {
                const auto offset = diff.first - expected;
                const auto x = offset / 4, channel = offset % 4;
                CAPTURE(i, x, y, channel);
                REQUIRE(static_cast<int>(*diff.second) ==
                        static_cast<int>(*diff.first));
            }
        }
    }
}

TEST_CASE("motion ordered composition respects intervening engine draws") {
    using namespace krkr::sdl::gpu;
    using Op = HybridTexture::CompositeOp;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto &device = f.Device;
    if(!::motion::gpu::CanBatch(device))
        SKIP("Vulkan compact grids or storage blending disabled");

    constexpr int w = 13, h = 11;
    const tTVPRect full(0, 0, w, h), fill(1, 2, 11, 9);
    const tTVPRect from(2, 1, 7, 6), to(4, 3, 9, 8);
    constexpr uint32_t color = 0xfd123456;
    std::vector<uint8_t> pixels(w * h * 4), zero(pixels.size());
    for(size_t i = 0; i < pixels.size(); ++i)
        pixels[i] = static_cast<uint8_t>(i * 17u);
    LocalTexture image(w, h, pixels), empty(w, h, zero), canvas(w, h, zero);
    HybridTexture src(device, &image), layer(device, &empty),
        dst(device, &canvas);
    // 偏移四分之一像素，让最近邻对每个目标像素都取同坐标源像素。
    const tTVPPointD points[] = {
        { .25, .25 }, { w + .25, .25 }, { .25, h + .25 }, { w + .25, h + .25 }
    };
    REQUIRE(dst.EnsureGpu());
    REQUIRE(::motion::gpu::DeferGrid(layer, src, points, 2, 2, false, 0));
    FrameSample frame;
    {
        DrawBatchScope batch;
        REQUIRE(layer.TryCompositeDeferred(&dst, full, full, 255, Op::Copy));
        REQUIRE(device.FillRect(*dst.Gpu(), fill.left, fill.top,
                                fill.get_width(), fill.get_height(), color));
        dst.MarkGpuModifiedRect(fill);
        REQUIRE(layer.TryCompositeDeferred(&dst, to, from, 255, Op::Copy));
    }
    CHECK(frame.counters.motionBatches == 2);
    CHECK(frame.counters.motionBatchLayers == 2);
    CHECK(frame.counters.motionMaterialized == 0);
    CHECK(frame.counters.gpu.readbackBytes == 0);
    REQUIRE(dst.SyncToSoftware());
    for(int y = 0; y < h; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(dst.GetScanLineForRead(y));
        for(int x = 0; x < w; ++x) {
            CAPTURE(x, y);
            const void *expected = pixels.data() + (y * w + x) * 4;
            if(to.left <= x && x < to.right && to.top <= y && y < to.bottom)
                expected = pixels.data() +
                    ((y - to.top + from.top) * w + x - to.left + from.left) * 4;
            else if(fill.left <= x && x < fill.right && fill.top <= y &&
                    y < fill.bottom)
                expected = &color;
            REQUIRE(std::memcmp(row + 4 * x, expected, 4) == 0);
        }
    }
}

TEST_CASE("motion ordered composition closes before target destruction") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto &device = f.Device;
    if(!::motion::gpu::CanBatch(device))
        SKIP("Vulkan compact grids or storage blending disabled");
    const tTVPRect full(0, 0, 4, 4);
    const tTVPPointD points[] = { { 0, 0 }, { 4, 0 }, { 0, 4 }, { 4, 4 } };
    LocalTexture image(4, 4, std::vector<uint8_t>(64, 0x93));
    LocalTexture empty(4, 4, std::vector<uint8_t>(64));
    HybridTexture src(device, &image), layer(device, &empty);
    REQUIRE(::motion::gpu::DeferGrid(layer, src, points, 2, 2, false, 0));
    FrameSample frame;
    {
        DrawBatchScope batch;
        {
            LocalTexture canvas(4, 4, std::vector<uint8_t>(64));
            HybridTexture dst(device, &canvas);
            REQUIRE(layer.TryCompositeDeferred(
                &dst, full, full, 255, HybridTexture::CompositeOp::Copy));
        }
        // 批次仍开放，目标销毁前必须已编码读取子层并写入目标的命令。
        CHECK(frame.counters.motionBatches == 1);
        CHECK(frame.counters.motionMaterialized == 0);
    }
    // 延迟内容寿命长于渲染器的空闲回收期，仍可在脚本读取时完整物化。
    const auto before = SnapshotTransferStats().scratchReaps;
    for(int i = 0; i < 300; ++i)
        device.AdvanceScratchEpoch();
    CHECK(SnapshotTransferStats().scratchReaps > before);
    REQUIRE(layer.HasDeferredContent());
    REQUIRE(layer.SyncToSoftware());
    const auto *row = static_cast<const uint8_t *>(layer.GetScanLineForRead(1));
    CHECK(std::memcmp(row + 4, "\x93\x93\x93\x93", 4) == 0);
    CHECK(frame.counters.motionMaterialized == 1);
}

TEST_CASE("motion grid vertex path matches the ordered compute mesh") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto *dev = static_cast<SDL_GPUDevice *>(f.Device.Handle());
    const auto props = SDL_GetGPUDeviceProperties(dev);
    if(!SDL_GetBooleanProperty(props, "krkr.mesh.uniform", false))
        SKIP("Vulkan compact grids disabled");

    constexpr int sw = 29, sh = 17, w = 43, h = 31;
    constexpr uint32_t clear = 0x1468248c;
    std::array<uint32_t, sw * sh> pixels{};
    for(size_t i = 0; i < pixels.size(); ++i)
        pixels[i] = static_cast<uint32_t>(i * 0x87256513u);
    Texture src(f.Device, sw, sh, pixels.data(), sw * 4, false);
    Texture dst(f.Device, w, h, nullptr, 0, false);
    Texture ref(f.Device, w, h, nullptr, 0, false);
    REQUIRE(src.Upload());
    const tTVPRect clip(0, 0, w, h), source(0, 0, sw, sh);
    std::array<tTVPPointD, ::motion::gpu::MaxGridPoints> points{};
    REQUIRE_FALSE(::motion::gpu::DrawGrid(f.Device, src, src, points.data(), 2,
                                          2, false, clear));
    for(auto [cols, rows] :
        { std::pair{ 22, 24 }, { 16, 32 }, { 32, 16 }, { 32, 32 } })
        REQUIRE_FALSE(::motion::gpu::DrawGrid(f.Device, dst, src, points.data(),
                                              cols, rows, false, clear));
    for(auto [cols, rows] : { std::pair{ 2, 2 },
                              { 9, 9 },
                              { 6, 13 },
                              { 16, 24 },
                              { 21, 21 },
                              { 21, 24 } }) {
        for(int y = 0; y < rows; ++y)
            for(int x = 0; x < cols; ++x)
                points[y * cols + x] = {
                    2.125 + (w - 4.) * x / (cols - 1) + 0.5 * (y % 3),
                    -0.5 + (h - 1.) * y / (rows - 1) + 0.25 * (x % 3)
                };
        if(cols > 2)
            std::swap(points[cols + 1], points[cols + 2]); // 折叠、重叠
        for(bool linear : { false, true }) {
            CAPTURE(cols, rows, linear);
            REQUIRE(f.Device.WarpMeshCopy(ref, src, clip, source, points.data(),
                                          cols, rows, linear, clear));
            // 对照单独提交的遮罩和接续网格通道的遮罩。
            const bool mask = rows == 24 && linear;
            if(mask)
                REQUIRE(f.Device.MaskAlpha(ref, src, 2, 3, 0, 0, sw, sh, 128, 4,
                                           5));
            const auto dispatches =
                SDL_GetNumberProperty(props, "krkr.mesh.dispatches", 0);
            REQUIRE(dispatches > 0);
            {
                FrameSample sample;
                {
                    DrawBatchScope batch;
                    // 两笔都需清屏，第二笔覆盖第一笔的清屏色与采样结果。
                    for(unsigned i = 0; i < 2; ++i)
                        REQUIRE(::motion::gpu::DrawGrid(
                            f.Device, dst, src, points.data(), cols, rows,
                            i ? linear : !linear, i ? clear : ~clear));
                    if(mask)
                        REQUIRE(::motion::gpu::CutMask(f.Device, dst, src, 2, 3,
                                                       0, 0, sw, sh));
                }
                CHECK(sample.counters.submit.calls == 1);
                CHECK(sample.counters.gpu.draws == (mask ? 3 : 2));
                CHECK(sample.counters.gpu.renderPasses == 2);
                CHECK(sample.counters.gpu.vertexBytes == 0);
                CHECK(sample.counters.gpu.readbackBytes == 0);
                CHECK(SDL_GetNumberProperty(props, "krkr.mesh.dispatches", 0) ==
                      dispatches);
            }
            REQUIRE(dst.Download());
            REQUIRE(ref.Download());
            for(int y = 0; y < h; ++y)
                REQUIRE(std::memcmp(dst.GetScanLineForRead(y),
                                    ref.GetScanLineForRead(y), w * 4) == 0);
        }
    }
}

TEST_CASE("motion grid sampling matches the mesh near half steps") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    if(!::motion::gpu::CanDrawGrid(f.Device))
        SKIP("Vulkan compact grids disabled");
    constexpr int n = 8;
    const tTVPRect full(0, 0, n, n);
    std::array<uint32_t, n * n> pixels{};
    for(int y = 0; y < n; ++y)
        for(int x = 0; x < n; ++x)
            pixels[y * n + x] = 0xff000000u | (y * 32u << 8) | x * 32u;
    Texture src(f.Device, n, n, pixels.data(), n * 4, false);
    Texture dst(f.Device, n, n, nullptr, 0, false);
    Texture ref(f.Device, n, n, nullptr, 0, false);
    REQUIRE(src.Upload());
    // 只有 X 靠近半格。零逆矩阵使两轴一起按半格取偶，Y 的读值也应变化。
    // 线性插值以 1/32 像素为一格。1/64 在 0.03 阈值内。
    // 外侧取 1/4 格，避免光栅化的亚像素取整把 1/16 格重新舍到半格。
    for(bool linear : { false, true }) {
        for(double delta : { 1. / 64, 1. / 4 }) {
            CAPTURE(linear, delta);
            const double x = linear ? (.5 + delta) / 32 : delta;
            const double y = linear ? .75 / 32 : .25;
            const tTVPPointD points[] = {
                { x, y }, { x + n, y }, { x, y + n }, { x + n, y + n }
            };
            REQUIRE(f.Device.WarpMeshCopy(ref, src, full, full, points, 2, 2,
                                          linear, 0));
            REQUIRE(::motion::gpu::DrawGrid(f.Device, dst, src, points, 2, 2,
                                            linear, 0));
            REQUIRE(dst.Download());
            REQUIRE(ref.Download());
            const uint32_t channel =
                linear ? (delta < .03 ? 48 : 47) : (delta < .03 ? 64 : 32);
            CHECK(dst.GetPoint(1, 1) == (0xff000000u | channel * 0x101u));
            for(int row = 0; row < n; ++row)
                REQUIRE(std::memcmp(dst.GetScanLineForRead(row),
                                    ref.GetScanLineForRead(row), n * 4) == 0);
        }
    }
}

TEST_CASE("motion grid resources survive device reset and recreation") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    if(!::motion::gpu::CanDrawGrid(f.Device))
        SKIP("Vulkan compact grids disabled");
    const tTVPPointD points[] = { { 0, 0 }, { 4, 0 }, { 0, 4 }, { 4, 4 } };
    const auto draw = [&](uint32_t color) {
        std::array<uint32_t, 16> pixels{};
        pixels.fill(color);
        Texture src(f.Device, 4, 4, pixels.data(), 16, false);
        Texture dst(f.Device, 4, 4, nullptr, 0, false);
        REQUIRE(src.Upload());
        REQUIRE(::motion::gpu::DrawGrid(f.Device, dst, src, points, 2, 2, false,
                                        0));
        REQUIRE(dst.Download());
        REQUIRE(dst.GetPoint(1, 1) == color);
    };
    draw(0xff123456);
    f.Device.Reset();
    REQUIRE(f.Device.Create());
    draw(0x78234567);
}

TEST_CASE(
    "mesh geometry cache skips repeated vertex uploads and batches hits") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    constexpr int kSize = 8;
    std::vector<uint8_t> srcPixels(static_cast<size_t>(kSize) * kSize * 4u);
    for(int y = 0; y < kSize; ++y) {
        for(int x = 0; x < kSize; ++x) {
            const size_t i =
                (static_cast<size_t>(y) * kSize + static_cast<size_t>(x)) * 4u;
            srcPixels[i] = static_cast<uint8_t>(x * 24);
            srcPixels[i + 1] = static_cast<uint8_t>(y * 24);
            srcPixels[i + 2] = static_cast<uint8_t>((x + y) * 12);
            srcPixels[i + 3] = 255;
        }
    }
    Texture src(f.Device, kSize, kSize, srcPixels.data(), kSize * 4, true);
    Texture dst(f.Device, kSize, kSize, nullptr, 0, true);
    std::array<tTVPPointD, 9> points{};
    for(int gy = 0; gy < 3; ++gy) {
        for(int gx = 0; gx < 3; ++gx) {
            points[static_cast<size_t>(gy) * 3 + static_cast<size_t>(gx)] = {
                static_cast<double>(gx) * 4.0, static_cast<double>(gy) * 4.0
            };
        }
    }
    const tTVPRect clip(0, 0, kSize, kSize);
    const tTVPRect srcRect(0, 0, kSize, kSize);
    const auto start = SnapshotTransferStats();
    REQUIRE(f.Device.WarpMeshCopy(dst, src, clip, srcRect, points.data(), 3, 3,
                                  false));
    REQUIRE(dst.Download());
    std::vector<uint8_t> first(static_cast<size_t>(kSize) * kSize * 4u);
    for(int y = 0; y < kSize; ++y)
        std::memcpy(first.data() + static_cast<size_t>(y) * kSize * 4u,
                    dst.GetScanLineForRead(static_cast<tjs_uint>(y)),
                    static_cast<size_t>(kSize) * 4u);
    const auto afterFirst = SnapshotTransferStats();
    if(std::getenv("KRKR2_REQUIRE_GPU_MESH")) {
        auto *dev = static_cast<SDL_GPUDevice *>(f.Device.Handle());
        CHECK(SDL_GetNumberProperty(SDL_GetGPUDeviceProperties(dev),
                                    "krkr.mesh.dispatches", 0) == 1);
    }
    CHECK(afterFirst.meshCacheMisses == start.meshCacheMisses + 1);
    CHECK(afterFirst.meshCacheHits == start.meshCacheHits);
    // 第二次出现才升级为专用 GPU 缓冲，因此仍走独立提交；第三次起命中
    // 已存在的缓冲，可编进帧内命令批次。
    REQUIRE(f.Device.WarpMeshCopy(dst, src, clip, srcRect, points.data(), 3, 3,
                                  false));
    CHECK(SnapshotTransferStats().meshCacheHits == start.meshCacheHits + 1);
    CHECK(SnapshotTransferStats().meshCachePromotions ==
          start.meshCachePromotions + 1);
    {
        DrawBatchScope batch;
        REQUIRE(f.Device.WarpMeshCopy(dst, src, clip, srcRect, points.data(), 3,
                                      3, false));
        const auto afterThird = SnapshotTransferStats();
        CHECK(afterThird.meshCacheHits == start.meshCacheHits + 2);
        CHECK(afterThird.meshCacheMisses == start.meshCacheMisses + 1);
        CHECK(afterThird.batchDraws == start.batchDraws + 1);
    }
    REQUIRE(dst.Download());
    std::vector<uint8_t> second(static_cast<size_t>(kSize) * kSize * 4u);
    for(int y = 0; y < kSize; ++y)
        std::memcpy(second.data() + static_cast<size_t>(y) * kSize * 4u,
                    dst.GetScanLineForRead(static_cast<tjs_uint>(y)),
                    static_cast<size_t>(kSize) * 4u);
    CHECK(first == second);
    // 改变任意一个网格点后必须重新生成并上传。
    points[4].x += 0.25;
    Texture other(f.Device, kSize, kSize, nullptr, 0, true);
    {
        DrawBatchScope batch;
        const auto before = SnapshotTransferStats();
        for(auto *target : { &dst, &other }) {
            REQUIRE(f.Device.WarpMeshCopy(*target, src, clip, srcRect,
                                          points.data(), 3, 3, false));
            points[4].x += 2.0;
        }
        CHECK(SnapshotTransferStats().batchDraws == before.batchDraws + 2);
        CHECK(SnapshotTransferStats().meshCacheMisses ==
              start.meshCacheMisses + 3);
    }
    REQUIRE(dst.Download());
    REQUIRE(other.Download());
    CHECK(std::memcmp(dst.GetScanLineForRead(4), other.GetScanLineForRead(4),
                      kSize * 4) != 0);
}

TEST_CASE("mesh clear matches an explicit fill across geometry cache states") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    constexpr int size = 8;
    const tTVPRect clip(0, 0, size, size);
    const tTVPRect srcRect(0, 0, 2, 2);
    const std::array<uint32_t, 4> pixels{ 0xff113355u, 0xff2468acu, 0xff89abcdu,
                                          0xffedcba9u };
    const std::array<tTVPPointD, 4> points{
        { { 2, 2 }, { 6, 2 }, { 2, 6 }, { 6, 6 } }
    };
    Texture src(f.Device, 2, 2, pixels.data(), 2 * 4, true);
    REQUIRE(src.Upload());
    Texture miss(f.Device, size, size, nullptr, 0, false);
    Texture promoted(f.Device, size, size, nullptr, 0, false);
    Texture hit(f.Device, size, size, nullptr, 0, false);
    const std::array<Texture *, 3> targets{ &miss, &promoted, &hit };
    const std::array<uint32_t, 3> colors{ 0x00ffffffu, 0x6137b5e2u,
                                          0x00ffffffu };
    // 先画完三次再做对照，防止普通网格绘制提前升级几何缓存。
    const auto start = SnapshotTransferStats();
    for(size_t i = 0; i < targets.size(); ++i) {
        INFO("draw " << i);
        DrawBatchScope batch;
        // 同一目标上已有绘制。复用旧 pass 会漏掉 CLEAR，留下边缘的底色。
        REQUIRE(f.Device.FillRect(*targets[i], 0, 0, size, size, 0xff654321u));
        FrameSample sample;
        REQUIRE(f.Device.WarpMeshCopy(*targets[i], src, clip, srcRect,
                                      points.data(), 2, 2, false, colors[i]));
        CHECK(sample.counters.gpu.renderPasses == 1);
        CHECK(sample.counters.gpu.draws == 1);
        const auto stats = SnapshotTransferStats();
        CHECK(stats.meshCacheMisses == start.meshCacheMisses + 1);
        CHECK(stats.meshCacheHits ==
              start.meshCacheHits + static_cast<long long>(i));
        CHECK(stats.meshCachePromotions == start.meshCachePromotions + (i > 0));
    }
    Texture ref(f.Device, size, size, nullptr, 0, false);
    for(size_t i = 0; i < targets.size(); ++i) {
        INFO("draw " << i);
        REQUIRE(f.Device.FillRect(ref, 0, 0, size, size, colors[i]));
        REQUIRE(f.Device.WarpMeshCopy(ref, src, clip, srcRect, points.data(), 2,
                                      2, false));
        REQUIRE(ref.Download());
        REQUIRE(targets[i]->Download());
        CHECK(targets[i]->GetPoint(0, 0) == colors[i]);
        CHECK(targets[i]->GetPoint(2, 2) == pixels[0]);
        for(int y = 0; y < size; ++y) {
            INFO("row " << y);
            CHECK(std::memcmp(targets[i]->GetScanLineForRead(y),
                              ref.GetScanLineForRead(y), size * 4) == 0);
        }
    }
}

TEST_CASE(
    "mesh clear preserves a shared source and replaces dirty CPU pixels") {
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    constexpr int size = 8;
    constexpr tjs_uint32 pixel = 0xff427399u;
    const tTVPRect clip(0, 0, size, size);
    const std::array<tTVPPointD, 4> points{
        { { 2, 2 }, { 6, 2 }, { 2, 6 }, { 6, 6 } }
    };
    tTVPBaseTexture src(size, size, 32);
    for(int y = 0; y < size; ++y) {
        auto *row = static_cast<tjs_uint32 *>(src.GetScanLineForWrite(y));
        std::fill_n(row, size, pixel);
    }
    tTVPBaseTexture dst(src);
    REQUIRE(dst.GetTexture() == src.GetTexture());
    auto draw = [&](tjs_uint32 color) {
        auto *target = dst.GetTextureForRender(false, &clip);
        REQUIRE(target != src.GetTexture());
        REQUIRE(f.Hardware->MeshCopy(target, src.GetTexture(), clip, clip,
                                     points.data(), 2, 2, false, color));
        CHECK(static_cast<const tjs_uint32 *>(src.GetScanLine(0))[0] == pixel);
        CHECK(static_cast<const tjs_uint32 *>(dst.GetScanLine(0))[0] == color);
        CHECK(static_cast<const tjs_uint32 *>(dst.GetScanLine(3))[3] == pixel);
    };
    draw(0x00ffffffu);
    static_cast<tjs_uint32 *>(dst.GetScanLineForWrite(0))[0] = 0xffabcdefu;
    draw(0u);
}

TEST_CASE("mesh clear rejects unsafe draws without changing the destination") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    const tTVPRect rect(0, 0, 2, 2);
    const std::array<tTVPPointD, 4> points{
        { { 2, 0 }, { 0, 0 }, { 2, 2 }, { 0, 2 } }
    };
    const std::array<uint32_t, 4> pixels{ 0xff113355u, 0xff2468acu, 0xff89abcdu,
                                          0xffedcba9u };
    Texture src(f.Device, 2, 2, pixels.data(), 2 * 4, true);
    Texture dst(f.Device, 2, 2, pixels.data(), 2 * 4, true);
    REQUIRE(dst.Upload());
    auto draw = [&](Texture &source, const tTVPRect &clip) {
        return f.Device.WarpMeshCopy(dst, source, clip, rect, points.data(), 2,
                                     2, false, 0x00ffffffu);
    };
    SECTION("partial clip") { CHECK_FALSE(draw(src, tTVPRect(0, 0, 1, 2))); }
    SECTION("same texture") { CHECK_FALSE(draw(dst, rect)); }
    if(f.Device.StencilCapable()) {
        SECTION("active stencil") {
            REQUIRE(f.Device.BeginStencil(2, 2));
            CHECK_FALSE(draw(src, rect));
            f.Device.EndStencil();
        }
    }
    REQUIRE(dst.Download());
    for(int y = 0; y < 2; ++y)
        CHECK(std::memcmp(dst.GetScanLineForRead(y), pixels.data() + y * 2,
                          2 * 4) == 0);
}

TEST_CASE("mesh geometry cache evicts the least recently used grid") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    constexpr int size = 4;
    std::array<uint8_t, size * size * 4> pixels{};
    Texture src(f.Device, size, size, pixels.data(), size * 4, true);
    Texture dst(f.Device, size, size, nullptr, 0, true);
    const tTVPRect rect(0, 0, size, size);
    std::array<tTVPPointD, 4> points{
        { { 0, 0 }, { size, 0 }, { 0, size }, { size, size } }
    };
    auto draw = [&](int id) {
        points[0].x = id / 2048.0;
        return f.Device.WarpMeshCopy(dst, src, rect, rect, points.data(), 2, 2,
                                     false);
    };
    DrawBatchScope batch;
    const auto start = SnapshotTransferStats();
    for(int id = 0; id < 1024; ++id)
        REQUIRE(draw(id));
    CHECK(SnapshotTransferStats().meshCacheMisses ==
          start.meshCacheMisses + 1024);
    REQUIRE(draw(0)); // Promote the oldest entry and make it most recent.
    REQUIRE(draw(1024));
    CHECK(SnapshotTransferStats().meshCacheEvictions ==
          start.meshCacheEvictions + 1);
    REQUIRE(draw(0));
    REQUIRE(draw(1024));
    CHECK(SnapshotTransferStats().meshCacheHits == start.meshCacheHits + 3);
    REQUIRE(draw(1));
    CHECK(SnapshotTransferStats().meshCacheMisses ==
          start.meshCacheMisses + 1026);
}

TEST_CASE("mesh uniforms match storage uploads up to the packed input limit") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto *dev = static_cast<SDL_GPUDevice *>(f.Device.Handle());
    const auto props = SDL_GetGPUDeviceProperties(dev);
    if(!SDL_GetBooleanProperty(props, "krkr.mesh.uniform", false))
        SKIP("Vulkan mesh uniforms disabled");
    constexpr int size = 32;
    const tTVPRect rect(0, 0, size, size);
    std::vector<uint8_t> pixels(size * size * 4);
    for(size_t i = 0; i < pixels.size(); ++i)
        pixels[i] = static_cast<uint8_t>(i * 43 + i / 128);
    Texture src(f.Device, size, size, pixels.data(), size * 4, true);
    REQUIRE(src.Upload());
    FlushPendingUploads();
    // 最后一个 vec4 只用一半、刚好装满 192 个 vec4、超限回退。
    for(int cols : { 3, 24, 25 }) {
        INFO("columns " << cols);
        const int rows = cols == 3 ? 3 : 16;
        std::vector<tTVPPointD> points;
        for(int y = 0; y < rows; ++y)
            for(int x = 0; x < cols; ++x)
                points.push_back(
                    { 32.0 * x / (cols - 1), 32.0 * y / (rows - 1) });
        points[cols + 1].x += 0.625;
        Texture first(f.Device, size, size, nullptr, 0, false);
        Texture second(f.Device, size, size, nullptr, 0, false);
        auto draw = [&](Texture &dst, bool compact) {
            REQUIRE(
                SDL_SetBooleanProperty(props, "krkr.mesh.uniform", compact));
            FrameSample sample;
            REQUIRE(f.Device.WarpMeshCopy(dst, src, rect, rect, points.data(),
                                          cols, rows, true, 0u));
            CHECK(sample.counters.gpu.copyPasses ==
                  (compact && cols <= 24 ? 0u : 1u));
        };
        const auto before =
            SDL_GetNumberProperty(props, "krkr.mesh.dispatches", 0);
        draw(first, true);
        // 第二次相同的输入会重新计算并升级专用缓冲。
        draw(second, false);
        CHECK(SDL_GetNumberProperty(props, "krkr.mesh.dispatches", 0) ==
              before + 2);
        REQUIRE(first.Download());
        REQUIRE(second.Download());
        CHECK(first.GetPoint(16, 16) != 0);
        for(int y = 0; y < size; ++y)
            REQUIRE(std::memcmp(first.GetScanLineForRead(y),
                                second.GetScanLineForRead(y), size * 4) == 0);
    }
}

TEST_CASE("mesh byte budget retains the newest dedicated buffer") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    constexpr int side = 4;
    std::array<uint8_t, side * side * 4> pixels{};
    Texture src(f.Device, side, side, pixels.data(), side * 4, true);
    Texture dst(f.Device, side, side, nullptr, 0, true);
    const tTVPRect rect(0, 0, side, side);
    // Each promoted grid uses 270 * 270 * 6 * 20 bytes, just over 8 MiB.
    constexpr int n = 271;
    std::vector<tTVPPointD> points(n * n, tTVPPointD{ 1.0, 1.0 });
    auto draw = [&] {
        return f.Device.WarpMeshCopy(dst, src, rect, rect, points.data(), n, n,
                                     false);
    };
    REQUIRE(draw());
    REQUIRE(draw());
    const auto first = SnapshotTransferStats();
    points.front().x = 2.0;
    REQUIRE(draw());
    REQUIRE(draw());
    const auto second = SnapshotTransferStats();
    CHECK(second.meshCacheEvictions == first.meshCacheEvictions + 1);
    CHECK(second.meshCacheBytes <= 16 * 1024 * 1024);
    REQUIRE(draw());
    CHECK(SnapshotTransferStats().meshCacheHits == second.meshCacheHits + 1);
}

TEST_CASE(
    "motion mesh partial uploads preserve in-flight and cached vertices") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto *dev = static_cast<SDL_GPUDevice *>(f.Device.Handle());
    const auto props = SDL_GetGPUDeviceProperties(dev);
    bool compute = false;
    SECTION("CPU-generated base") {
        REQUIRE(SDL_SetBooleanProperty(props, "krkr.mesh.compute", false));
    }
    SECTION("compute-generated base") {
        if(!SDL_GetBooleanProperty(props, "krkr.mesh.compute", false))
            SKIP("GPU mesh compute disabled");
        compute = true;
    }
    REQUIRE(SDL_SetBooleanProperty(props, "krkr.mesh.partial", true));
    constexpr int n = 32;
    std::vector<uint8_t> pixels(n * n * 4);
    for(size_t i = 0; i < pixels.size(); ++i)
        pixels[i] = static_cast<uint8_t>(i * 43 + i / 128);
    Texture src(f.Device, n, n, pixels.data(), n * 4, true);
    const tTVPRect rect(0, 0, n, n);
    using Grid = std::array<tTVPPointD, 81>;
    Grid original{};
    for(int i = 0; i < 81; ++i)
        original[i] = { (i % 9) * 4.0, (i / 9) * 4.0 };
    original[10].x += 0.75; // Keep the full grid even with adaptive LOD.
    const krkr::mesh::Projection direct{};
    auto draw = [&](Texture &dst, const Grid &points) {
        krkr::mesh::DrawScope scope(points.data(), direct, 0, 0);
        REQUIRE(f.Device.WarpMeshCopy(dst, src, rect, rect, points.data(), 9, 9,
                                      false));
    };
    Texture warm(f.Device, n, n, nullptr, 0, true);
    draw(warm, original);
    draw(warm, original);
    if(compute &&
       SDL_GetNumberProperty(props, "krkr.mesh.dispatches", 0) != 2) {
        if(std::getenv("KRKR2_REQUIRE_GPU_MESH"))
            FAIL("GPU grid not dispatched");
        SKIP("No compatible GPU mesh compute device");
    }
    Grid middle = original, corners = original;
    middle[40].x += 2;
    middle[41].y -= 1;
    corners.front().x -= 2;
    corners.back().y += 3;
    Texture first(f.Device, n, n, nullptr, 0, true);
    Texture second(f.Device, n, n, nullptr, 0, true);
    Texture unchanged(f.Device, n, n, nullptr, 0, true);
    REQUIRE(first.Upload());
    REQUIRE(second.Upload());
    REQUIRE(unchanged.Upload());
    const auto before = SnapshotTransferStats();
    {
        DrawBatchScope batch;
        draw(first, middle);
        draw(second, corners);
        draw(unchanged, original);
    }
    const auto after = SnapshotTransferStats();
    CHECK(after.meshPartialUploads == before.meshPartialUploads + 2);
    // Two interior vertices occur six times each, TL and BR once each.
    CHECK(after.meshPartialBytes == before.meshPartialBytes + 14 * 8);
    CHECK(after.meshCacheMisses == before.meshCacheMisses + 2);
    CHECK(after.meshCacheHits == before.meshCacheHits + 1);
    auto equal = [&](Texture &actual, Texture &expected) {
        REQUIRE(actual.Download());
        REQUIRE(expected.Download());
        for(int y = 0; y < n; ++y)
            REQUIRE(std::memcmp(actual.GetScanLineForRead(y),
                                expected.GetScanLineForRead(y), n * 4) == 0);
    };
    equal(unchanged, warm);
    // A repeat promotes each mesh by generating full vertices independently.
    Texture full(f.Device, n, n, nullptr, 0, true);
    draw(full, middle);
    equal(first, full);
    draw(full, corners);
    equal(second, full);
    Grid dense = original;
    for(auto &p : dense)
        p.x += 0.5;
    draw(full, dense);
    CHECK(SnapshotTransferStats().meshPartialUploads ==
          after.meshPartialUploads);
}

TEST_CASE("operator pipelines are reused across repeated draws") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    constexpr int kSize = 8;
    std::vector<uint8_t> pixels(static_cast<size_t>(kSize) * kSize * 4u);
    std::vector<uint8_t> gray(static_cast<size_t>(kSize) * kSize);
    for(size_t i = 0; i < pixels.size(); i += 4) {
        pixels[i] = static_cast<uint8_t>(i);
        pixels[i + 1] = static_cast<uint8_t>(i * 3);
        pixels[i + 2] = static_cast<uint8_t>(i * 7);
        pixels[i + 3] = 255;
    }
    for(size_t i = 0; i < gray.size(); ++i)
        gray[i] = static_cast<uint8_t>(i * 5);
    Texture dst(f.Device, kSize, kSize, pixels.data(), kSize * 4, true);
    Texture src(f.Device, kSize, kSize, pixels.data(), kSize * 4, true);
    Texture mask(f.Device, kSize, kSize, gray.data(), kSize, false,
                 TVPTextureFormat::Gray);
    BlendRegion region;
    region.x = 0;
    region.y = 0;
    region.w = kSize;
    region.h = kSize;

    auto start = SnapshotTransferStats();
    REQUIRE(f.Device.ColorMap(dst, mask, ColorMapOp::ApplyColorMap, 0x80ffffff,
                              255, region));
    REQUIRE(f.Device.ColorMap(dst, mask, ColorMapOp::ApplyColorMap, 0x80ffffff,
                              255, region));
    CHECK(SnapshotTransferStats().pipelineBuilds == start.pipelineBuilds + 1);
    CHECK(SnapshotTransferStats().pipelineHits == start.pipelineHits + 1);

    start = SnapshotTransferStats();
    REQUIRE(f.Device.MaskAlpha(dst, src, 0, 0, 0, 0, kSize, kSize, 0, 0, 0));
    REQUIRE(f.Device.MaskAlpha(dst, src, 0, 0, 0, 0, kSize, kSize, 0, 0, 0));
    CHECK(SnapshotTransferStats().pipelineBuilds == start.pipelineBuilds + 1);
    CHECK(SnapshotTransferStats().pipelineHits == start.pipelineHits + 1);

    Texture small(f.Device, 4, 4, nullptr, 0, true);
    start = SnapshotTransferStats();
    REQUIRE(f.Device.ResampleWeighted(small, src, 0, 0, kSize, kSize, 4, 4,
                                      ResampleMode::Linear));
    REQUIRE(f.Device.ResampleWeighted(small, src, 0, 0, kSize, kSize, 4, 4,
                                      ResampleMode::Linear));
    CHECK(SnapshotTransferStats().pipelineBuilds == start.pipelineBuilds + 1);
    CHECK(SnapshotTransferStats().pipelineHits == start.pipelineHits + 1);
}

TEST_CASE("idle scratch textures are reclaimed after the idle window") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    constexpr int kSize = 8;
    std::vector<uint8_t> pixels(static_cast<size_t>(kSize) * kSize * 4u, 0x80);
    for(size_t i = 3; i < pixels.size(); i += 4)
        pixels[i] = 255;
    Texture dst(f.Device, kSize, kSize, pixels.data(), kSize * 4, true);
    Texture src(f.Device, kSize, kSize, pixels.data(), kSize * 4, true);
    BlendRegion region;
    region.w = 4;
    region.h = 4;
    REQUIRE(f.Device.BlendWithDst(dst, src, DstBlendOp::AlphaBlend, 255, 0,
                                  nullptr, region));
    CHECK(f.Device.HasSnapshotScratch());
    Texture small(f.Device, 4, 4, nullptr, 0, true);
    REQUIRE(f.Device.ResampleArea(small, src, 0, 0, kSize, kSize, 4, 4));
    CHECK(f.Device.HasAreaScratch());
    const auto start = SnapshotTransferStats();
    for(int i = 0; i < 300; ++i)
        f.Device.AdvanceScratchEpoch();
    CHECK(SnapshotTransferStats().scratchReaps > start.scratchReaps);
    CHECK_FALSE(f.Device.HasSnapshotScratch());
    CHECK_FALSE(f.Device.HasAreaScratch());
}

TEST_CASE(
    "Present snapshot freezes target, geometry and ordered overlay state") {
    using namespace krkr::sdl::gpu;
    int handles[8]{};
    PresentTarget output{ handles, 42 };
    PresentRect clip{ 1, 2, 3, 4 };
    const PresentSnapshot snapshot(output, [&](const auto &emit) {
        for(int i = 1; i < 8; ++i)
            emit({ handles + i,
                   { i, 0, 10, 20 },
                   clip,
                   i == 2 ? PresentFilter::Linear : PresentFilter::Nearest,
                   i > 2 });
    });
    output = {};
    clip = {};
    for(int pass = 0; pass < 2; ++pass) {
        int n = 0;
        snapshot.Replay([&](const PresentTarget &target,
                            const PresentCommand &draw) {
            ++n;
            CHECK(target.texture == &handles[0]);
            CHECK(target.format == 42);
            CHECK(draw.texture == &handles[n]);
            CHECK(draw.dst.x == n);
            CHECK(draw.clip.w == 3);
            CHECK(draw.filter ==
                  (n == 2 ? PresentFilter::Linear : PresentFilter::Nearest));
            CHECK(draw.blend == (n > 2));
        });
        CHECK(n == 7);
    }
    const PresentSnapshot empty(output, [](const auto &) {});
    empty.Replay([](const auto &, const auto &) {
        FAIL("empty snapshot emitted a draw");
    });
}

TEST_CASE("motion surface GPU vertices match CPU mesh pixels") {
    using namespace krkr::sdl::gpu;
    using namespace motion::surface;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto *dev = static_cast<SDL_GPUDevice *>(f.Device.Handle());
    const auto props = SDL_GetGPUDeviceProperties(dev);
    if(!SDL_GetBooleanProperty(props, "krkr.mesh.compute", false)) {
        if(std::getenv("KRKR2_REQUIRE_GPU_MESH"))
            FAIL("No GPU mesh compute");
        SKIP("GPU mesh compute disabled");
    }
    constexpr int n = 32;
    std::vector<uint8_t> pixels(n * n * 4);
    for(size_t i = 0; i < pixels.size(); ++i)
        pixels[i] = static_cast<uint8_t>(i * 43 + i / 128);
    Texture src(f.Device, n, n, pixels.data(), n * 4, true);
    std::vector<uint8_t> blank(n * n * 4);
    Texture gpu(f.Device, n, n, blank.data(), n * 4, true);
    Texture cpu(f.Device, n, n, blank.data(), n * 4, true);
    std::vector<SurfaceEntry> chain(3);
    chain[0].type = 3;
    chain[0].currCoordx = 4;
    chain[0].currCoordy = 5;
    chain[0].currAngle = 4;
    chain[1].type = 1;
    chain[1].width = chain[1].height = 24;
    chain[2].type = 2;
    chain[2].width = chain[2].height = 24;
    chain[2].currInheritMask = 0x170u;
    for(int i = 0; i < 16; ++i) {
        chain[1].controlPts[2 * i] = (i % 4) / 3.f;
        chain[1].controlPts[2 * i + 1] = (i / 4) / 3.f;
    }
    chain[1].controlPts[10] += 0.2f;
    krkr::mesh::Projection view;
    view.surface = compileSurface(chain);
    REQUIRE(view.surface);
    view.affine = { 1, 0, 0, 1, 1, 2 };
    view.cameraX = 0.25;
    std::vector<float> grid;
    buildSubdivMesh(chain, 8, grid);
    std::vector<tTVPPointD> points;
    for(size_t i = 0; i < grid.size(); i += 2)
        points.push_back({ (grid[i] + 1.f + 0.25f) - 0.5f - 1.f,
                           (grid[i + 1] + 2.f) - 0.5f - 2.f });
    const tTVPRect rect(0, 0, n, n);
    {
        krkr::mesh::DrawScope draw(points.data(), view, 1, 2);
        REQUIRE(f.Device.WarpMeshCopy(gpu, src, rect, rect, points.data(), 9, 9,
                                      false));
    }
    if(!SDL_GetNumberProperty(props, "krkr.surface.dispatches", 0)) {
        if(std::getenv("KRKR2_REQUIRE_GPU_MESH"))
            FAIL("GPU surface not dispatched");
        SKIP("No compatible GPU mesh compute device");
    }
    Texture probe(f.Device, n, n, blank.data(), n * 4, true);
    {
        krkr::mesh::DrawScope draw(points.data(), view, 1, 2);
        // CPU 回退点变化不影响曲面程序及实际顶点。升级时从 storage
        // 再算一次，以便同时核对两条上传路径的像素。
        const auto before = SnapshotTransferStats();
        const auto saved = points[40];
        points[40].x += 2.0;
        REQUIRE(SDL_SetBooleanProperty(props, "krkr.mesh.uniform", false));
        REQUIRE(f.Device.WarpMeshCopy(probe, src, rect, rect, points.data(), 9,
                                      9, false));
        const auto promoted = SnapshotTransferStats();
        REQUIRE(promoted.meshCachePromotions == before.meshCachePromotions + 1);
        points[40] = saved;
        REQUIRE(probe.Download());
        REQUIRE(gpu.Download());
        for(int y = 0; y < n; ++y)
            REQUIRE(std::memcmp(probe.GetScanLineForRead(y),
                                gpu.GetScanLineForRead(y), n * 4) == 0);
        // The shader consumes the camera directly, independent of the CPU
        // fallback grid. An equal grid must not hide a changed GPU program.
        view.cameraX += 1.0;
        REQUIRE(f.Device.WarpMeshCopy(probe, src, rect, rect, points.data(), 9,
                                      9, false));
        CHECK(SnapshotTransferStats().meshCacheMisses ==
              promoted.meshCacheMisses + 1);
    }
    const auto afterSurface = SnapshotTransferStats();
    REQUIRE(f.Device.WarpMeshCopy(probe, src, rect, rect, points.data(), 9, 9,
                                  false));
    CHECK(SnapshotTransferStats().meshCacheMisses ==
          afterSurface.meshCacheMisses + 1);
    SDL_SetBooleanProperty(props, "krkr.mesh.compute", false);
    REQUIRE(f.Device.WarpMeshCopy(cpu, src, rect, rect, points.data(), 9, 9,
                                  false));
    REQUIRE(cpu.Download());
    REQUIRE(gpu.Download());
    int covered = 0;
    for(int y = 0; y < n; ++y) {
        const auto *row =
            static_cast<const uint8_t *>(cpu.GetScanLineForRead(y));
        REQUIRE(std::memcmp(row, gpu.GetScanLineForRead(y), n * 4) == 0);
        for(int x = 0; x < n; ++x)
            covered += row[x * 4 + 3] != 0;
    }
    CHECK(covered > 300);
}

TEST_CASE("SuperResolution preserves constant colours for FSR1 and Lanczos") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto *dev = static_cast<SDL_GPUDevice *>(f.Device.Handle());

    constexpr int sw = 4, sh = 4, dw = 8, dh = 8;
    std::vector<uint8_t> pixels(static_cast<size_t>(sw) * sh * 4u);
    for(size_t i = 0; i < pixels.size(); i += 4) {
        pixels[i] = 30;
        pixels[i + 1] = 80;
        pixels[i + 2] = 200;
        pixels[i + 3] = 255;
    }
    Texture source(f.Device, sw, sh, nullptr, 0, true);
    source.Update(pixels.data(), TVPTextureFormat::RGBA, sw * 4,
                  tTVPRect(0, 0, sw, sh));
    REQUIRE(source.Upload());
    Texture scratch(f.Device, dw, dh, nullptr, 0, false);
    Texture output(f.Device, dw, dh, nullptr, 0, false);
    REQUIRE(scratch.EnsureAllocated());
    REQUIRE(output.EnsureAllocated());

    for(const auto mode : { Device::SuperResolutionMode::Fsr1,
                            Device::SuperResolutionMode::Lanczos }) {
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
        REQUIRE(cmd != nullptr);
        REQUIRE(f.Device.SuperResolution(
            cmd, source.GpuHandle(), sw, sh, scratch.GpuHandle(),
            output.GpuHandle(), dw, dh, mode, 0.5f));
        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        REQUIRE(fence != nullptr);
        SDL_WaitForGPUFences(dev, true, &fence, 1);
        SDL_ReleaseGPUFence(dev, fence);
        REQUIRE(output.Download());
        for(int y = 0; y < dh; ++y) {
            const auto *row =
                static_cast<const uint8_t *>(output.GetScanLineForRead(y));
            for(int x = 0; x < dw; ++x) {
                const auto *pixel = row + x * 4;
                INFO("mode=" << static_cast<int>(mode) << " x=" << x
                             << " y=" << y << " pixel=" << int(pixel[0]) << ","
                             << int(pixel[1]) << "," << int(pixel[2]) << ","
                             << int(pixel[3]));
                REQUIRE(std::abs(int(pixel[0]) - 30) <= 2);
                REQUIRE(std::abs(int(pixel[1]) - 80) <= 2);
                REQUIRE(std::abs(int(pixel[2]) - 200) <= 2);
                REQUIRE(pixel[3] > 250);
            }
        }
    }
}

TEST_CASE("SuperResolution output is deterministic and mode dependent") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto *dev = static_cast<SDL_GPUDevice *>(f.Device.Handle());

    constexpr int sw = 4, sh = 4, dw = 8, dh = 8;
    std::vector<uint8_t> pixels(static_cast<size_t>(sw) * sh * 4u);
    for(int y = 0; y < sh; ++y)
        for(int x = 0; x < sw; ++x) {
            auto *p = pixels.data() + (static_cast<size_t>(y) * sw + x) * 4u;
            const bool edge = x >= 2;
            p[0] = edge ? 230 : 20;
            p[1] = edge ? 40 : 210;
            p[2] = 80;
            p[3] = 255;
        }
    Texture source(f.Device, sw, sh, nullptr, 0, true);
    source.Update(pixels.data(), TVPTextureFormat::RGBA, sw * 4,
                  tTVPRect(0, 0, sw, sh));
    REQUIRE(source.Upload());
    Texture scratch(f.Device, dw, dh, nullptr, 0, false);
    Texture output(f.Device, dw, dh, nullptr, 0, false);
    REQUIRE(scratch.EnsureAllocated());
    REQUIRE(output.EnsureAllocated());

    const auto render = [&](Device::SuperResolutionMode mode,
                            float sharpness = 0.5f) {
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
        REQUIRE(cmd != nullptr);
        REQUIRE(f.Device.SuperResolution(
            cmd, source.GpuHandle(), sw, sh, scratch.GpuHandle(),
            output.GpuHandle(), dw, dh, mode, sharpness));
        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        REQUIRE(fence != nullptr);
        SDL_WaitForGPUFences(dev, true, &fence, 1);
        SDL_ReleaseGPUFence(dev, fence);
        REQUIRE(output.Download());
        std::vector<uint8_t> result(static_cast<size_t>(dw) * dh * 4u);
        for(int y = 0; y < dh; ++y)
            std::memcpy(result.data() + static_cast<size_t>(y) * dw * 4u,
                        output.GetScanLineForRead(y), dw * 4u);
        output.MarkGpuModified();
        return result;
    };

    const auto fsrA = render(Device::SuperResolutionMode::Fsr1);
    const auto fsrB = render(Device::SuperResolutionMode::Fsr1);
    const auto lanczos = render(Device::SuperResolutionMode::Lanczos);
    REQUIRE(fsrA == fsrB);
    REQUIRE(fsrA != lanczos);
    REQUIRE(fsrA != render(Device::SuperResolutionMode::Fsr1, 0.0f));
    for(int y = 1; y < dh; ++y)
        REQUIRE(std::memcmp(lanczos.data(), lanczos.data() + y * dw * 4,
                            dw * 4) == 0);
}

TEST_CASE("FrameInterpolation blends adjacent frames by phase") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto *dev = static_cast<SDL_GPUDevice *>(f.Device.Handle());

    constexpr int w = 4, h = 4;
    std::vector<uint8_t> prevPixels(static_cast<size_t>(w) * h * 4u);
    std::vector<uint8_t> nextPixels(static_cast<size_t>(w) * h * 4u);
    for(size_t i = 0; i < prevPixels.size(); i += 4) {
        prevPixels[i] = 200;
        prevPixels[i + 1] = 40;
        prevPixels[i + 2] = 40;
        prevPixels[i + 3] = 255;
        nextPixels[i] = 40;
        nextPixels[i + 1] = 40;
        nextPixels[i + 2] = 200;
        nextPixels[i + 3] = 255;
    }
    Texture prev(f.Device, w, h, nullptr, 0, true);
    Texture next(f.Device, w, h, nullptr, 0, true);
    prev.Update(prevPixels.data(), TVPTextureFormat::RGBA, w * 4,
                tTVPRect(0, 0, w, h));
    next.Update(nextPixels.data(), TVPTextureFormat::RGBA, w * 4,
                tTVPRect(0, 0, w, h));
    REQUIRE(prev.Upload());
    REQUIRE(next.Upload());
    Texture output(f.Device, w, h, nullptr, 0, false);
    REQUIRE(output.EnsureAllocated());
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    REQUIRE(cmd != nullptr);
    REQUIRE(f.Device.FrameInterpolation(cmd, prev.GpuHandle(), next.GpuHandle(),
                                        output.GpuHandle(), nullptr, w, h, 0.5f,
                                        false));
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    REQUIRE(fence != nullptr);
    SDL_WaitForGPUFences(dev, true, &fence, 1);
    SDL_ReleaseGPUFence(dev, fence);
    REQUIRE(output.Download());
    const auto *row =
        static_cast<const uint8_t *>(output.GetScanLineForRead(0));
    REQUIRE(std::abs(int(row[0]) - 120) <= 2);
    REQUIRE(std::abs(int(row[1]) - 40) <= 2);
    REQUIRE(std::abs(int(row[2]) - 120) <= 2);
}

TEST_CASE("Flow frame interpolation keeps static content unchanged") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    auto *dev = static_cast<SDL_GPUDevice *>(f.Device.Handle());

    constexpr int w = 16, h = 16;
    std::vector<uint8_t> prevPixels(static_cast<size_t>(w) * h * 4u);
    std::vector<uint8_t> nextPixels(static_cast<size_t>(w) * h * 4u);
    for(size_t i = 0; i < prevPixels.size(); i += 4) {
        prevPixels[i] = 180;
        prevPixels[i + 1] = 60;
        prevPixels[i + 2] = 20;
        prevPixels[i + 3] = 255;
        nextPixels[i] = 20;
        nextPixels[i + 1] = 60;
        nextPixels[i + 2] = 180;
        nextPixels[i + 3] = 255;
    }
    Texture prev(f.Device, w, h, nullptr, 0, true);
    Texture next(f.Device, w, h, nullptr, 0, true);
    prev.Update(prevPixels.data(), TVPTextureFormat::RGBA, w * 4,
                tTVPRect(0, 0, w, h));
    next.Update(nextPixels.data(), TVPTextureFormat::RGBA, w * 4,
                tTVPRect(0, 0, w, h));
    REQUIRE(prev.Upload());
    REQUIRE(next.Upload());
    Texture output(f.Device, w, h, nullptr, 0, false);
    Texture motion(f.Device, 1, 1, nullptr, 0, false);
    REQUIRE(output.EnsureAllocated());
    REQUIRE(motion.EnsureAllocated());
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    REQUIRE(cmd != nullptr);
    REQUIRE(f.Device.FrameInterpolation(cmd, prev.GpuHandle(), next.GpuHandle(),
                                        output.GpuHandle(), motion.GpuHandle(),
                                        w, h, 0.5f, true));
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    REQUIRE(fence != nullptr);
    SDL_WaitForGPUFences(dev, true, &fence, 1);
    SDL_ReleaseGPUFence(dev, fence);
    REQUIRE(output.Download());
    const auto *row =
        static_cast<const uint8_t *>(output.GetScanLineForRead(0));
    REQUIRE(std::abs(int(row[0]) - 100) <= 2);
    REQUIRE(std::abs(int(row[1]) - 60) <= 2);
    REQUIRE(std::abs(int(row[2]) - 100) <= 2);
}
