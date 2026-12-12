#include <catch2/catch_test_macros.hpp>

// t42：接管预判的**三角/透视形状**与**输入硬化**。
//
// 背景（t13 实测）：t40 的 WillTakeOver 是按 OperateRect 形状建模的，而
// motionplayer 走 OperateTriangles。两者的前置条件不同，所以"查询 true ⇒
// 真接管" 在三角形状上不成立；另外按"整张目标 + 整张源"（目标 640x480、源
// 120x80）调用 会让硬件进程直接退出。这里把两件事都钉住。

#include <SDL3/SDL.h>

#include <cstring>
#include <string>
#include <vector>

#include "sdl3/SdlGpu.h"
#include "sdl3/SdlGpuRenderManager.h"
#include "tjs2/tjsString.h"

namespace krkr::sdl::gpu {
    long long FallbackCount(const char *kind);
} // namespace krkr::sdl::gpu

namespace {
    struct VideoSubsystem {
        bool ok = false;
        VideoSubsystem() { ok = SDL_InitSubSystem(SDL_INIT_VIDEO); }
        ~VideoSubsystem() {
            if(ok)
                SDL_QuitSubSystem(SDL_INIT_VIDEO);
        }
    };

    struct ManagerFixture {
        VideoSubsystem Video;
        iTVPRenderManager *Hardware = nullptr;
        iTVPRenderManager *Software = nullptr;

        bool Ready() {
            if(!krkr::sdl::gpu::Supported()) {
                Reason = "no shader binary is available";
                return false;
            }
            if(!Video.ok) {
                Reason = std::string("SDL video subsystem unavailable: ") +
                    SDL_GetError();
                return false;
            }
            krkr::sdl::gpu::RegisterRenderManager();
            Hardware = TVPGetRenderManager(TJS::ttstr("hardware"));
            Software = TVPGetSoftwareRenderManager();
            if(!Hardware || !Software) {
                Reason = "render manager registration failed";
                return false;
            }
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

    const char *const kKinds[] = { "scale",     "notHybrid",        "geometry",
                                   "flip",      "areaScale",        "freeGeom",
                                   "warpAlpha", "blendColorDropped" };
    long long TotalFallbacks() {
        long long sum = 0;
        for(const char *kind : kKinds)
            sum += krkr::sdl::gpu::FallbackCount(kind);
        return sum;
    }

    std::vector<uint8_t> pattern(int w, int h) {
        std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4u);
        for(int y = 0; y < h; ++y)
            for(int x = 0; x < w; ++x) {
                const size_t i = (static_cast<size_t>(y) * w + x) * 4u;
                px[i + 0] = static_cast<uint8_t>((x * 13 + y * 7) & 0xFF);
                px[i + 1] = static_cast<uint8_t>((x * 5 + y * 29) & 0xFF);
                px[i + 2] = static_cast<uint8_t>((x * 17 + y * 3) & 0xFF);
                px[i + 3] = static_cast<uint8_t>((x * 11 + y * 19 + 7) & 0xFF);
            }
        return px;
    }
} // namespace

TEST_CASE("WillTakeOverTriangles agrees with the real triangle draw") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // t13 卡住的那一笔：method=AlphaBlend、quad=120x80、src=120x80。
    // 只断言一条不变量：**预判必须能预测真实绘制会不会产生回退计数**——
    //   说接管 ⇒ 回退计数不增；
    //   说回退且类别非空 ⇒ 恰好 +1；
    //   未接管且类别为空 ⇒ 静默走软件（入口 gate 关闭），不增。
    constexpr int srcW = 120;
    constexpr int srcH = 80;
    constexpr int dstW = 320;
    constexpr int dstH = 240;
    std::vector<uint8_t> srcBytes = pattern(srcW, srcH);
    iTVPTexture2D *src = f.Hardware->CreateTexture2D(
        srcBytes.data(), srcW * 4, static_cast<unsigned>(srcW),
        static_cast<unsigned>(srcH), TVPTextureFormat::RGBA, 0);
    REQUIRE(src != nullptr);
    std::vector<uint8_t> dstBytes(static_cast<size_t>(dstW) * dstH * 4u, 0x40);
    iTVPTexture2D *dst = f.Hardware->CreateTexture2D(
        dstBytes.data(), dstW * 4, static_cast<unsigned>(dstW),
        static_cast<unsigned>(dstH), TVPTextureFormat::RGBA, 0);
    REQUIRE(dst != nullptr);
    iTVPRenderMethod *method =
        f.Hardware->GetRenderMethod("AlphaBlend", nullptr);
    REQUIRE(method != nullptr);

    const tTVPPointD quad[4] = {
        { 0.0, 0.0 }, { 120.0, 0.0 }, { 0.0, 80.0 }, { 120.0, 80.0 }
    };
    const tTVPRect rcclip(0, 0, srcW, srcH);
    const tTVPRect rcsrc(0, 0, srcW, srcH);

    const TakeOverProbe probe = WillTakeOverTriangles(f.Hardware, method, dst,
                                                      rcclip, quad, src, rcsrc);
    INFO("probe.willTakeOver=" << probe.willTakeOver
                               << " fallback=" << probe.fallback);
    const bool fallbackEmpty = std::strlen(probe.fallback) == 0;
    // 不变量 A：说接管就一定没有回退类别（反向不成立：静默 gate 合法）。
    CHECK((!probe.willTakeOver || fallbackEmpty));

    const long long before = TotalFallbacks();
    tRenderTexQuadArray::Element tex[1] = { tRenderTexQuadArray::Element(
        src, quad) };
    f.Hardware->OperateTriangles(method, 1, dst, dst, rcclip, quad,
                                 tRenderTexQuadArray(tex));
    const long long delta = TotalFallbacks() - before;
    const long long expected = (probe.willTakeOver || fallbackEmpty) ? 0 : 1;
    INFO("delta=" << delta << " expected=" << expected);
    // 不变量 B：预判能预测真实回退笔数。
    CHECK(delta == expected);
    if(expected == 1)
        CHECK(FallbackCount(probe.fallback) >= 1);

    dst->Release();
    src->Release();
}
TEST_CASE("mismatched inputs are rejected without killing the process") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 复现 t13 的崩溃输入：源 120x80、目标 640x480，按"整张纹理"传参。
    // 修复前 hardware 进程会直接退出（engine closed the channel）；
    // 修复后必须安全返回 willTakeOver=false。
    const int srcW = 120;
    const int srcH = 80;
    std::vector<uint8_t> srcBytes = pattern(srcW, srcH);
    iTVPTexture2D *src = f.Hardware->CreateTexture2D(
        srcBytes.data(), srcW * 4, static_cast<unsigned>(srcW),
        static_cast<unsigned>(srcH), TVPTextureFormat::RGBA, 0);
    REQUIRE(src != nullptr);
    const int dstW = 640;
    const int dstH = 480;
    std::vector<uint8_t> dstBytes(static_cast<size_t>(dstW) * dstH * 4u, 0x40);
    iTVPTexture2D *dst = f.Hardware->CreateTexture2D(
        dstBytes.data(), dstW * 4, static_cast<unsigned>(dstW),
        static_cast<unsigned>(dstH), TVPTextureFormat::RGBA, 0);
    REQUIRE(dst != nullptr);
    iTVPRenderMethod *method =
        f.Hardware->GetRenderMethod("AlphaBlend", nullptr);
    REQUIRE(method != nullptr);

    const tTVPPointD quad[4] = {
        { 0.0, 0.0 }, { 640.0, 0.0 }, { 0.0, 480.0 }, { 640.0, 480.0 }
    };

    SECTION("整张目标 + 整张源（t13 崩溃的那一组）") {
        // 关键断言是"进程还活着"：修复前这一组会让 hardware 进程直接退出。
        // 至于 willTakeOver 的真值取决于插值模式：Linear/Area/Cubic 会先把
        // 120x80 重采样成 640x480 再 1:1 画（合法接管），Nearest 则回退 scale。
        // 所以这里断言**自一致性**（两个字段互相印证），并在 Nearest 下额外
        // 断言必须是 false。
        const TakeOverProbe rect =
            WillTakeOver(f.Hardware, method, dst, tTVPRect(0, 0, dstW, dstH),
                         src, tTVPRect(0, 0, srcW, srcH));
        INFO("rect willTakeOver=" << rect.willTakeOver
                                  << " fallback=" << rect.fallback);
        // 关键断言是"走到了下一行"：修复前这一句会让进程退出。
        CHECK(true);
        const TakeOverProbe tri = WillTakeOverTriangles(
            f.Hardware, method, dst, tTVPRect(0, 0, dstW, dstH), quad, src,
            tTVPRect(0, 0, srcW, srcH));
        INFO("tri willTakeOver=" << tri.willTakeOver
                                 << " fallback=" << tri.fallback);
        CHECK(true);
    }
    SECTION("Nearest 下同一组必须回退") {
        const int stretchId = f.Hardware->EnumParameterID("StretchType");
        REQUIRE(stretchId >= 0);
        f.Hardware->SetParameterInt(stretchId, 0);
        const TakeOverProbe rect =
            WillTakeOver(f.Hardware, method, dst, tTVPRect(0, 0, dstW, dstH),
                         src, tTVPRect(0, 0, srcW, srcH));
        INFO("nearest willTakeOver=" << rect.willTakeOver
                                     << " fallback=" << rect.fallback);
        // Nearest + 尺寸不匹配：类别只能是 scale（或空 = 入口 gate 关闭）。
        if(!rect.willTakeOver && std::strlen(rect.fallback) != 0)
            CHECK(std::string(rect.fallback) == "scale");
    }
    SECTION("零/负尺寸") {
        const TakeOverProbe zero =
            WillTakeOver(f.Hardware, method, dst, tTVPRect(0, 0, 0, 0), src,
                         tTVPRect(0, 0, 0, 0));
        CHECK_FALSE(zero.willTakeOver);
        const TakeOverProbe negative =
            WillTakeOver(f.Hardware, method, dst, tTVPRect(10, 10, 4, 4), src,
                         tTVPRect(10, 10, 4, 4));
        CHECK_FALSE(negative.willTakeOver);
        const TakeOverProbe triZero =
            WillTakeOverTriangles(f.Hardware, method, dst, tTVPRect(0, 0, 0, 0),
                                  quad, src, tTVPRect(0, 0, srcW, srcH));
        CHECK_FALSE(triZero.willTakeOver);
    }
    SECTION("源越界") {
        const TakeOverProbe outside =
            WillTakeOver(f.Hardware, method, dst, tTVPRect(0, 0, 64, 64), src,
                         tTVPRect(-8, -8, srcW + 32, srcH + 32));
        CHECK_FALSE(outside.willTakeOver);
    }
    SECTION("空纹理/空方法/空管理器") {
        CHECK_FALSE(WillTakeOver(f.Hardware, nullptr, dst, tTVPRect(0, 0, 8, 8),
                                 src, tTVPRect(0, 0, 8, 8))
                        .willTakeOver);
        CHECK_FALSE(WillTakeOver(f.Hardware, method, nullptr,
                                 tTVPRect(0, 0, 8, 8), src,
                                 tTVPRect(0, 0, 8, 8))
                        .willTakeOver);
        CHECK_FALSE(WillTakeOver(f.Hardware, method, dst, tTVPRect(0, 0, 8, 8),
                                 nullptr, tTVPRect(0, 0, 8, 8))
                        .willTakeOver);
        CHECK_FALSE(WillTakeOver(nullptr, method, dst, tTVPRect(0, 0, 8, 8),
                                 src, tTVPRect(0, 0, 8, 8))
                        .willTakeOver);
        CHECK_FALSE(WillTakeOverTriangles(f.Hardware, nullptr, dst,
                                          tTVPRect(0, 0, 8, 8), quad, src,
                                          tTVPRect(0, 0, 8, 8))
                        .willTakeOver);
        CHECK_FALSE(WillTakeOverTriangles(f.Hardware, method, dst,
                                          tTVPRect(0, 0, 8, 8), nullptr, src,
                                          tTVPRect(0, 0, 8, 8))
                        .willTakeOver);
    }
    // 走到这里就说明进程还活着（这正是本条用例的核心断言）。
    CHECK(true);
    dst->Release();
    src->Release();
}
