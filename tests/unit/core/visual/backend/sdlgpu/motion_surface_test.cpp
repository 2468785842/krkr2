#include "TVPPlatform.h"
#include "FrameDiagnostics.h"
#include "MotionGpuRenderer.h"
#include "MotionGpuSurface.h"
#include "SdlGpu.h"
#include "cpu_texture.h"
#include <catch2/catch_test_macros.hpp>
#include <SDL3/SDL.h>

#include <array>
#include <cstring>
#include <memory>

namespace {
    using namespace krkr::sdl::gpu;
    using namespace motion::gpu;

    struct Video {
        bool active = SDL_InitSubSystem(SDL_INIT_VIDEO);
        ~Video() {
            if(active)
                SDL_QuitSubSystem(SDL_INIT_VIDEO);
        }
    };

    struct SurfaceTest {
        Video video;
        Device device;

        SurfaceTest() {
            if(!Supported() || !video.active || !device.Create())
                SKIP("SDL_GPU unavailable");
            if(!device.SupportsStorageTargets())
                SKIP("Vulkan storage textures unavailable");
        }

        std::unique_ptr<HybridTexture> image(int width, int height) {
            auto *cpu = test_support::MakeCpuTexture(width, height, false);
            auto result = std::make_unique<HybridTexture>(device, cpu);
            cpu->Release();
            return result;
        }
    };

    struct BlendSample {
        krkr::frame_stats::Counters counters;
        krkr::frame_stats::Counters *previous = krkr::frame_stats::current;
        BlendSample() { krkr::frame_stats::current = &counters; }
        ~BlendSample() { krkr::frame_stats::current = previous; }
    };

    TEST_CASE("motion surface counts one command per ordered blend dispatch") {
        SurfaceTest f;
        if(!CanBatch(f.device))
            SKIP("Vulkan compact grids disabled");
        using Op = HybridTexture::CompositeOp;
        constexpr int w = 9, h = 7, count = 67;
        auto src = f.image(w, h);
        auto layer = f.image(w, h);
        auto dst = f.image(w, h);
        const tTVPPointD points[] = { { .25, .25 },
                                      { w + .25, .25 },
                                      { .25, h + .25 },
                                      { w + .25, h + .25 } };
        for(int y = 0; y < h; ++y)
            for(int x = 0; x < w; ++x)
                src->SetPoint(x, y, 0x3d5a72b1u * (1 + y * w + x));
        REQUIRE(f.device.EnsureLookupTables());
        REQUIRE(DeferGrid(*layer, *src, points, 2, 2, false, 0));
        std::array<uint32_t, w * h> pixels;
        pixels.fill(0xad213254u);
        REQUIRE(Clear(dst.get(), { 0, 0, w, h }, pixels[0]));
        Texture expected(f.device, w, h, pixels.data(), w * 4, false);
        REQUIRE(expected.Upload());
        const auto region = [](int i) {
            return BlendRegion{ i % 4, i % 3, 6, 5, i % 2, (i / 3) % 3, 6, 5 };
        };
        const auto opacity = [](int i) { return i % 5 ? 47 + 3 * i : 255; };
        {
            DrawBatchScope batch;
            for(int i = 0; i < count; ++i)
                REQUIRE(f.device.BlendWithDst(
                    expected, *src->Gpu(),
                    i % 2 ? DstBlendOp::AlphaBlend : DstBlendOp::AlphaBlendD,
                    opacity(i), 0, nullptr, region(i)));
        }
        BlendSample frame;
        {
            DrawBatchScope batch;
            for(int i = 0; i < count; ++i) {
                const auto r = region(i);
                REQUIRE(layer->TryCompositeDeferred(
                    dst.get(), { r.x, r.y, r.x + r.w, r.y + r.h },
                    { r.srcX, r.srcY, r.srcX + r.w, r.srcY + r.h }, opacity(i),
                    i % 2 ? Op::Alpha : Op::AlphaOnAlpha));
            }
        }
        CHECK(frame.counters.motionBatchLayers == count);
        CHECK(frame.counters.motionBatches == 5);
        CHECK(frame.counters.gpu.drawBatchSubmits == 1);
        CHECK(frame.counters.gpu.readbackBytes == 0);
        REQUIRE(expected.Download());
        REQUIRE(dst->SyncToSoftware());
        for(int y = 0; y < h; ++y)
            REQUIRE(std::memcmp(dst->GetScanLineForRead(y),
                                expected.GetScanLineForRead(y), w * 4) == 0);
    }

    TEST_CASE("motion surface preserves uploads and reads between blends") {
        SurfaceTest f;
        if(!CanBatch(f.device))
            SKIP("Vulkan compact grids disabled");
        constexpr uint32_t original = 0xff273645u, supplied = 0x87364527u;
        const tTVPRect full(0, 0, 4, 3), second(2, 1, 3, 2);
        const tTVPPointD points[] = {
            { .25, .25 }, { 4.25, .25 }, { .25, 3.25 }, { 4.25, 3.25 }
        };
        auto src = f.image(4, 3);
        auto layer = f.image(4, 3);
        auto dst = f.image(4, 3);
        REQUIRE(Clear(src.get(), full, original));
        REQUIRE(DeferGrid(*layer, *src, points, 2, 2, false, 0));
        REQUIRE(dst->EnsureGpu());
        const auto copy = [&](const tTVPRect &rect) {
            return layer->TryCompositeDeferred(
                dst.get(), rect, rect, 255, HybridTexture::CompositeOp::Copy);
        };
        BlendSample frame;
        {
            DrawBatchScope batch;
            REQUIRE(copy(full));
            const uint32_t row[] = { supplied, supplied };
            REQUIRE(dst->Gpu()->QueueSupplyUploadRect({ 1, 1, 3, 2 }, row, 8));
            REQUIRE(copy(second));
            REQUIRE_FALSE(UploadBatchPending());
            REQUIRE(dst->SyncToSoftware());
            CHECK(dst->GetPoint(1, 1) == supplied);
            CHECK(dst->GetPoint(2, 1) == original);
            REQUIRE(copy(full));
        }
        CHECK(frame.counters.motionBatches == 3);
        CHECK(dst->GetPoint(1, 1) == original);
    }

    TEST_CASE(
        "motion surface clears and copies only selected channels and regions") {
        SurfaceTest f;
        auto dst = f.image(13, 7);
        auto src = f.image(4, 3);
        const tTVPRect full(0, 0, 13, 7), part(2, 3, 6, 6), origin(0, 0, 4, 3);
        {
            DrawBatchScope batch;
            REQUIRE(Clear(dst.get(), full, 0xaabbccddu));
            REQUIRE(Clear(src.get(), origin, 0x78123456u));
            REQUIRE(
                Composite(dst.get(), src.get(), part, origin, SurfaceOp::Copy));
            REQUIRE(Clear(dst.get(), { 3, 4, 5, 5 }, 0xff334455u, true));
            REQUIRE(ClearAlpha(dst.get(), { 4, 4, 6, 6 }));
            REQUIRE(Composite(dst.get(), src.get(), { 0, 0, 4, 3 }, origin,
                              SurfaceOp::CopyColor));
        }
        REQUIRE(dst->SyncToSoftware());
        CHECK(dst->GetPoint(0, 0) == 0xaa123456u);
        CHECK(dst->GetPoint(2, 3) == 0x78123456u);
        CHECK(dst->GetPoint(3, 4) == 0x78334455u);
        CHECK(dst->GetPoint(4, 4) == 0x00334455u);
        CHECK(dst->GetPoint(5, 5) == 0x00123456u);
        CHECK(dst->GetPoint(6, 5) == 0xaabbccddu);
        CHECK(dst->GetPoint(12, 6) == 0xaabbccddu);
        CHECK_FALSE(Clear(dst.get(), { -1, 0, 2, 1 }, 0));
        CHECK_FALSE(Composite(dst.get(), src.get(), part, { 0, 0, 5, 3 },
                              SurfaceOp::Copy));
    }

    TEST_CASE(
        "motion surface snapshots overlapping mask sources before writing") {
        SurfaceTest f;
        const std::array<uint32_t, 6> alpha{ 0, 255, 127, 128, 240, 131 };
        for(int flags : { 1, 2, 4, 5, 6 }) {
            for(int stencil : { 0, 5 }) {
                CAPTURE(flags, stencil);
                auto dst = f.image(6, 1);
                for(int x = 0; x < 6; ++x)
                    dst->SetPoint(x, 0, (alpha[x] << 24) | (0x123400u + x));
                REQUIRE(Mask(dst.get(), dst.get(), { 1, 0, 6, 1 },
                             { 0, 0, 5, 1 }, 200, flags, stencil));
                REQUIRE(dst->SyncToSoftware());
                for(int x = 1; x < 6; ++x) {
                    auto a = alpha[x - 1], d = alpha[x];
                    if(flags & 4)
                        d = a < 128 ? 0 : d;
                    else if(!stencil)
                        d = (flags == 1 ? a < 200 : a >= 200) ? 0 : d;
                    else
                        d = d * (flags == 1 ? a : 255 - a) / 255;
                    CHECK(dst->GetPoint(x, 0) == ((d << 24) | (0x123400u + x)));
                }
            }
        }
    }

    TEST_CASE("motion surface applies cut and continuous masks with offsets") {
        SurfaceTest f;
        auto dst = f.image(5, 3);
        auto src = f.image(4, 1);
        src->SetPoint(1, 0, 0x7f010203u);
        src->SetPoint(2, 0, 0x80040302u);
        src->SetPoint(3, 0, 0xfe070503u);
        REQUIRE(Clear(dst.get(), { 0, 0, 5, 3 }, 0x80123456u));
        REQUIRE(Mask(dst.get(), src.get(), { 1, 1, 4, 2 }, { 1, 0, 4, 1 }, 192,
                     6, 3));
        REQUIRE(Mask(dst.get(), src.get(), { 0, 2, 3, 3 }, { 1, 0, 4, 1 }, 192,
                     1, 3));
        REQUIRE(dst->SyncToSoftware());
        CHECK(dst->GetPoint(0, 1) == 0x80123456u);
        CHECK(dst->GetPoint(1, 1) == 0x00123456u);
        CHECK(dst->GetPoint(2, 1) == 0x80123456u);
        CHECK(dst->GetPoint(3, 1) == 0x80123456u);
        CHECK(dst->GetPoint(0, 2) == 0x3f123456u);
        CHECK(dst->GetPoint(1, 2) == 0x40123456u);
        CHECK(dst->GetPoint(2, 2) == 0x7f123456u);
    }

    TEST_CASE("motion surface blend modes match the existing byte equations") {
        SurfaceTest f;
        struct Pair {
            SurfaceOp op;
            DstBlendOp reference;
        };
        const Pair modes[]{
            { SurfaceOp::Alpha, DstBlendOp::AlphaBlend },
            { SurfaceOp::AlphaOnAlpha, DstBlendOp::AlphaBlendD },
            { SurfaceOp::AlphaOnAddAlpha, DstBlendOp::AlphaBlendA },
            { SurfaceOp::PsAdd, DstBlendOp::PsAdd },
            { SurfaceOp::PsSub, DstBlendOp::PsSub },
            { SurfaceOp::PsMul, DstBlendOp::PsMul },
            { SurfaceOp::PsScreen, DstBlendOp::PsScreen },
        };
        constexpr int w = 19, h = 11;
        const tTVPRect rect(0, 0, w, h);
        std::array<uint32_t, w * h> input{}, background{};
        for(size_t i = 0; i < input.size(); ++i) {
            input[i] = uint32_t(i) * 0x81234567u;
            background[i] = uint32_t(i + 1) * 0x39215647u;
        }
        input[1] |= 0xff000000u;
        background[2] &= 0x00ffffffu;
        Texture src(f.device, w, h, input.data(), 4 * w, false);
        for(auto [op, ref] : modes) {
            for(int opacity : { 139, 255 }) {
                CAPTURE(op, opacity);
                Texture expected(f.device, w, h, background.data(), 4 * w,
                                 false);
                REQUIRE(f.device.BlendWithDst(expected, src, ref, opacity));
                REQUIRE(expected.Download());
                auto dst = f.image(w, h);
                dst->Update(background.data(), TVPTextureFormat::RGBA, 4 * w,
                            rect);
                REQUIRE(Composite(dst.get(), &src, rect, rect, op, opacity));
                REQUIRE(dst->SyncToSoftware());
                for(int y = 0; y < h; ++y)
                    REQUIRE(std::memcmp(dst->GetScanLineForRead(y),
                                        expected.GetScanLineForRead(y),
                                        4 * w) == 0);
            }
        }
    }

    TEST_CASE(
        "motion surface nearest scaling follows the double axis mapping") {
        SurfaceTest f;
        auto dst = f.image(15, 9);
        auto src = f.image(9, 5);
        for(int y = 0; y < 5; ++y)
            for(int x = 0; x < 9; ++x)
                src->SetPoint(x, y, 0xff000000u | (x + 10 * y));
        const tTVPRect to(1, 2, 14, 9), from(1, 1, 9, 5);
        REQUIRE(Composite(dst.get(), src.get(), to, from, SurfaceOp::Copy));
        REQUIRE(dst->SyncToSoftware());
        for(int y = 0; y < 7; ++y)
            for(int x = 0; x < 13; ++x)
                CHECK(dst->GetPoint(1 + x, 2 + y) ==
                      src->GetPoint(1 + int(x * (1. / (13. / 8))),
                                    1 + int(y * (1. / (7. / 4)))));
        CHECK_FALSE(Composite(dst.get(), src.get(), { 0, 0, 3, 3 }, from,
                              SurfaceOp::Copy, 255, true));
    }

    TEST_CASE("motion surface scaled AlphaBlend_d samples pixel centers") {
        SurfaceTest f;
        constexpr int w = 41, h = 27, sw = 123, sh = 84;
        const tTVPRect full(0, 0, w, h), to(3, 2, 39, 26), from(1, 2, 121, 82);
        const BlendRegion region{ 3, 2, 36, 24, 1, 2, 120, 80 };
        std::array<uint32_t, sw * sh> source{};
        std::array<uint32_t, w * h> initial{};
        initial.fill(0x8a12b3c4u);
        for(size_t i = 0; i < source.size(); ++i)
            source[i] = uint32_t(i) * 0x7137ab39u;
        Texture src(f.device, sw, sh, source.data(), sw * 4, false);
        Texture expected(f.device, w, h, initial.data(), w * 4, false);
        REQUIRE(f.device.BlendAlphaD(expected, src, 255, region));
        REQUIRE(expected.Download());
        auto dst = f.image(w, h);
        REQUIRE(Clear(dst.get(), full, initial[0]));
        REQUIRE(Composite(dst.get(), &src, to, from, SurfaceOp::AlphaOnAlpha));
        REQUIRE(dst->SyncToSoftware());
        for(int y = 0; y < h; ++y)
            REQUIRE(std::memcmp(dst->GetScanLineForRead(y),
                                expected.GetScanLineForRead(y), 4 * w) == 0);
    }

    TEST_CASE("motion surface fast linear scaling matches Q11 axis filters") {
        SurfaceTest f;
        auto src = f.image(11, 7);
        for(int y = 0; y < 7; ++y)
            for(int x = 0; x < 11; ++x)
                src->SetPoint(x, y, 0xa1b27349u * (x + y * 11));
        REQUIRE(src->EnsureGpu());
        const tTVPRect from(2, 1, 10, 6);
        for(auto to : { tTVPRect(0, 0, 13, 7), tTVPRect(0, 0, 8, 13),
                        tTVPRect(0, 0, 5, 9), tTVPRect(0, 0, 13, 3) }) {
            const int w = to.right, h = to.bottom;
            CAPTURE(w, h);
            Texture expected(f.device, w, h, nullptr, 0, false);
            REQUIRE(expected.EnsureAllocated());
            REQUIRE(f.device.ResampleWeighted(expected, *src->Gpu(), 2, 1, 8, 5,
                                              w, h, ResampleMode::AreaUpscale));
            REQUIRE(expected.Download());
            auto dst = f.image(w, h);
            REQUIRE(Composite(dst.get(), src.get(), to, from, SurfaceOp::Copy,
                              255, true));
            REQUIRE(dst->SyncToSoftware());
            for(int y = 0; y < h; ++y)
                REQUIRE(std::memcmp(dst->GetScanLineForRead(y),
                                    expected.GetScanLineForRead(y),
                                    4 * w) == 0);
        }
    }
} // namespace
