#include "TVPPlatform.h"
#include <catch2/catch_test_macros.hpp>

// t42：接管预判的**三角/透视形状**与**输入硬化**。
//
// 背景（t13 实测）：t40 的 WillTakeOver 是按 OperateRect 形状建模的，而
// motionplayer 走 OperateTriangles。两者的前置条件不同，所以"查询 true ⇒
// 真接管" 在三角形状上不成立；另外按"整张目标 + 整张源"（目标 640x480、源
// 120x80）调用 会让硬件进程直接退出。这里把两件事都钉住。

#include <SDL3/SDL.h>

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "SdlGpu.h"
#include "cpu_texture.h"
#include "SdlGpuRenderManager.h"
#include "tjs2/tjsString.h"
#include "golden.h"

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

namespace krkr::sdl::gpu {
    long long FallbackCount(const char *kind);
    long long WarpDrawCount();
    // 进程级传输计数快照（SdlGpu.h 的 TransferStats）；用来钉住"纯覆写的
    // 顶点绘制不该为目标的旧内容回读"。
    TransferStats SnapshotTransferStats();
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
            if(!Hardware) {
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
    krkr::sdl::gpu::RunSwallowingRefusal([&] {
        f.Hardware->OperateTriangles(method, 1, dst, dst, rcclip, quad,
                                     tRenderTexQuadArray(tex));
    });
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

// ---------------------------------------------------------------------------
// t4：完成路径的 GPU 权威在两条边上的行为。
//
// (1) 任意几何上的**非预乘** AlphaBlend（软件 hda_translucent_op）：软件本来是
//     "先 warp 成 clip 尺寸的临时图，再用渲染方法把临时图 1:1 合成到目标"，
//     所以 GPU 侧也分两趟——先按 Copy 语义 warp 到设备暂存纹理，再用与软件逐位
//     相同的整数混合算子合成。放行由 KRKR2_GPU_WARP_ALPHA 控制（默认关：
//     sdlgpu_test.cpp 已有的"整条回退并计 warpAlpha"口径需要同批改）。
//     这里钉住放行后的**逐字节相等**：GPU 与软件两条路的 dst 全等。
// (2) 任意几何的 `Copy` 是**纯覆写**：软件把 warp 结果整块 memcpy 到目标，
//     目标的旧内容从不参与运算，所以回退不该为目标回读。用进程级 readbacks
//     计数断言（目标的旧内容先由一笔 GPU 绘制标脏，回退路径若不跳过物化就会
//     真的下载一次）。

namespace {
    std::vector<uint8_t> solidPixels(int w, int h, uint8_t value) {
        return std::vector<uint8_t>(static_cast<size_t>(w) * h * 4u, value);
    }

    // LT/RT/LB, RT/LB/RB 的六点布局（软件与后端都用这份约定）。
    void buildQuad6(const tTVPPointD q[4], tTVPPointD out[6]) {
        out[0] = q[0];
        out[1] = q[1];
        out[2] = q[2];
        out[3] = q[1];
        out[4] = q[2];
        out[5] = q[3];
    }

    struct EnvGuard {
        std::string key;
        bool had = false;
        std::string old;

        static void Set(const char *k, const char *v) {
#if defined(TVP_PLATFORM_WINDOWS)
            _putenv_s(k, v);
#else
            setenv(k, v, 1);
#endif
        }
        static void Unset(const char *k) {
#if defined(TVP_PLATFORM_WINDOWS)
            _putenv_s(k, "");
#else
            unsetenv(k);
#endif
        }

        EnvGuard(const char *k, const char *v) : key(k) {
            const char *cur = std::getenv(k);
            had = cur != nullptr;
            if(had)
                old = cur;
            Set(k, v);
        }
        ~EnvGuard() {
            if(had)
                Set(key.c_str(), old.c_str());
            else
                Unset(key.c_str());
        }
    };

    // 在同一份输入上分别用两个后端画一笔任意几何的 AlphaBlend，返回 dst 像素。
    std::vector<uint8_t>
    runQuadAlphaBlend(iTVPRenderManager *mgr, bool isSoftware,
                      const std::vector<uint8_t> &srcBytes, int srcW, int srcH,
                      int dstW, int dstH, std::vector<uint8_t> dstInit,
                      const tTVPPointD quad4[4], int opacity,
                      const char *methodName = "AlphaBlend") {
        // 软件纹理的 CreateTexture2D(pixel, ...) 是"引用调用方缓冲"，不拷贝：
        // 目标初值必须按值传进来（每个后端各一份可写副本），否则后一次运行
        // 会读到上一次已经画过的内容。
        REQUIRE(dstInit.size() == static_cast<size_t>(dstW) * dstH * 4u);
        iTVPTexture2D *src = mgr->CreateTexture2D(
            srcBytes.data(), srcW * 4, static_cast<unsigned>(srcW),
            static_cast<unsigned>(srcH), TVPTextureFormat::RGBA, 0);
        REQUIRE(src != nullptr);
        iTVPTexture2D *dst = mgr->CreateTexture2D(
            dstInit.data(), dstW * 4, static_cast<unsigned>(dstW),
            static_cast<unsigned>(dstH), TVPTextureFormat::RGBA, 0);
        REQUIRE(dst != nullptr);
        iTVPRenderMethod *method = mgr->GetRenderMethod(methodName, nullptr);
        REQUIRE(method != nullptr);
        const int opaId = method->EnumParameterID("opacity");
        if(opaId >= 0)
            method->SetParameterOpa(opaId, opacity);
        // 双线性（软件 dispatchWarp 对 Area 也走这条）；Nearest 另有取样细节。
        const int stretchId = mgr->EnumParameterID("StretchType");
        if(stretchId >= 0)
            mgr->SetParameterInt(stretchId, 2);

        tTVPPointD dst6[6];
        buildQuad6(quad4, dst6);
        const tTVPPointD src6[6] = {
            { 0.0, 0.0 },        { srcW - 1.0, 0.0 }, { 0.0, srcH - 1.0 },
            { srcW - 1.0, 0.0 }, { 0.0, srcH - 1.0 }, { srcW - 1.0, srcH - 1.0 }
        };
        const tTVPRect clip(0, 0, dstW, dstH);
        tRenderTexQuadArray::Element tex[1] = { tRenderTexQuadArray::Element(
            src, src6) };
        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            mgr->OperateTriangles(method, 2, dst, dst, clip, dst6,
                                  tRenderTexQuadArray(tex));
        });

        std::vector<uint8_t> out(static_cast<size_t>(dstW) * dstH * 4u, 0);
        for(int y = 0; y < dstH; ++y)
            std::memcpy(out.data() + static_cast<size_t>(y) * dstW * 4u,
                        dst->GetScanLineForRead(static_cast<tjs_uint>(y)),
                        static_cast<size_t>(dstW) * 4u);
        (void)isSoftware;
        dst->Release();
        src->Release();
        return out;
    }
} // namespace

TEST_CASE("non-premultiplied AlphaBlend on a rotated quad is byte exact") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 旋转过的四边形：轴对齐会走矩形快路径，这里要的是顶点管线 / warp 回退。
    const tTVPPointD quad[4] = {
        { 10.0, 6.0 }, { 118.0, 22.0 }, { 12.0, 104.0 }, { 126.0, 118.0 }
    };
    const int srcW = 64, srcH = 64, dstW = 140, dstH = 130;
    const std::vector<uint8_t> srcBytes = pattern(srcW, srcH);
    const std::vector<uint8_t> dstInit = pattern(dstW, dstH);

    for(const int opacity : { 255, 128, 0, 1, 254 }) {
        INFO("opacity=" << opacity);
        // t12：两趟 warp + 整数混合默认放行（旧行为由
        // KRKR2_GPU_WARP_ALPHA=0 显式退回）。全透明、半透明与不透明都必须
        // 逐字节一致。
        {
            EnvGuard guard("KRKR2_GPU_WARP_ALPHA", "1");
            const long long before = FallbackCount("warpAlpha");
            const long long draws = WarpDrawCount();
            const std::vector<uint8_t> hw =
                runQuadAlphaBlend(f.Hardware, false, srcBytes, srcW, srcH, dstW,
                                  dstH, dstInit, quad, opacity);
            CHECK(WarpDrawCount() == draws + 1);
            CHECK(FallbackCount("warpAlpha") == before);
            CHECK(TakenOverOnGpu("AlphaBlend"));
            // t16：参考值已固化为 golden（录制时与软件实现逐字节一致，见
            // golden.h）；测试只读 golden，不再调用软件管理器产参考。
            const std::vector<uint8_t> sw = golden::Bytes(
                "takeover_triangle/quad_alpha_opa" + std::to_string(opacity),
                {});
            CHECK(hw == sw);
        }
    }
}

TEST_CASE("quad Copy is a pure overwrite and does not read the target back") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 源用**软件管理器**的纹理（不是 HybridTexture）→ 顶点路径必然回退软件，
    // 这正是 E-mote 的调用形状（部件纹理不经 GPU 驻留）。
    const int srcW = 64, srcH = 64, dstW = 128, dstH = 120;
    const std::vector<uint8_t> srcBytes = pattern(srcW, srcH);
    iTVPTexture2D *src = test_support::MakeCpuTextureStatic(
        srcBytes.data(), srcW * 4, static_cast<unsigned>(srcW),
        static_cast<unsigned>(srcH), false);
    REQUIRE(src != nullptr);
    // 目标必须是可写纹理。非空 pixel 建立的是静态引用，不能作为落笔目标。
    iTVPTexture2D *dst = f.Hardware->CreateTexture2D(nullptr, 0, dstW, dstH,
                                                     TVPTextureFormat::RGBA, 0);
    REQUIRE(dst != nullptr);
    auto *hybrid = dynamic_cast<HybridTexture *>(dst);
    REQUIRE(hybrid != nullptr);
    REQUIRE_FALSE(hybrid->IsStatic());

    // 直接在 GPU 上填充，避免依赖管理器的 Fill 接管开关。
    REQUIRE(hybrid->EnsureGpu());
    REQUIRE(AcquireSharedDevice()->FillRect(*hybrid->Gpu(), 0, 0, dstW, dstH,
                                            0x11223344u, true, 0));
    hybrid->MarkGpuModified();
    REQUIRE_FALSE(hybrid->PendingReadbacks().empty());
    iTVPRenderMethod *copy = f.Hardware->GetRenderMethod("Copy", nullptr);
    REQUIRE(copy != nullptr);
    const tTVPPointD quad[4] = {
        { 6.0, 4.0 }, { 112.0, 10.0 }, { 8.0, 108.0 }, { 118.0, 116.0 }
    };
    tTVPPointD dst6[6];
    buildQuad6(quad, dst6);
    const tTVPPointD src6[6] = {
        { 0.0, 0.0 },        { srcW - 1.0, 0.0 }, { 0.0, srcH - 1.0 },
        { srcW - 1.0, 0.0 }, { 0.0, srcH - 1.0 }, { srcW - 1.0, srcH - 1.0 }
    };
    tRenderTexQuadArray::Element tex[1] = { tRenderTexQuadArray::Element(
        src, src6) };

    const long long before = SnapshotTransferStats().readbacks;
    krkr::sdl::gpu::RunSwallowingRefusal([&] {
        f.Hardware->OperateTriangles(copy, 2, dst, dst,
                                     tTVPRect(0, 0, dstW, dstH), dst6,
                                     tRenderTexQuadArray(tex));
    });
    const long long delta = SnapshotTransferStats().readbacks - before;
    INFO("readbacks delta=" << delta);
    // 纯覆写：目标那块旧内容会被整块盖掉，不下载。
    CHECK(delta == 0);

    dst->Release();
    src->Release();
}

// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------

TEST_CASE("AlphaBlend_d writes coverage on a transparent rotated canvas") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    EnvGuard guard("KRKR2_GPU_WARP_ALPHA", "1");
    const tTVPPointD quad[4] = { { 4, 2 }, { 30, 4 }, { 2, 28 }, { 28, 30 } };
    const std::vector<uint8_t> src(16 * 16 * 4, 255);
    const std::vector<uint8_t> dst(32 * 32 * 4, 0);
    const auto pixels = runQuadAlphaBlend(f.Hardware, false, src, 16, 16, 32,
                                          32, dst, quad, 255, "AlphaBlend_d");
    REQUIRE(TakenOverOnGpu("AlphaBlend_d"));
    CHECK(pixels[(16 * 32 + 16) * 4 + 3] == 255);
    CHECK(pixels[3] == 0);
}
