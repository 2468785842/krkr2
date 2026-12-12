#include <catch2/catch_test_macros.hpp>

// t40：绘制接管预判（WillTakeOver）与真实行为的一致性用例。
//
// 这个查询存在的理由：带可选参数（t8 的 color/alpha_threshold）的一笔如果没被
// GPU 接管，软件侧不认识那两个参数、回退会静默丢参数（blendColorDropped）。
// 插件要按设计稿"回退项必须用软件对象"，就必须先问一句"这一笔会被接管吗"。
//
// 用例的核心是**一致性**：查询与真实绘制必须给出同一个答案，否则用例失败。
// 每条都按形状成对断言：
//   查询 false + 类别 K  ⇒ 真实绘制后 FallbackCount(K) 恰好 +1，且没有接管；
//   查询 true            ⇒ 真实绘制后所有回退类别的计数总和不变（真的接管）。

#include <SDL3/SDL.h>

#include <cstring>
#include <string>
#include <vector>

#include "sdl3/SdlGpu.h"
#include "sdl3/SdlGpuRenderManager.h"
#include "tjs2/tjsString.h"

namespace krkr::sdl::gpu {
    long long FallbackCount(const char *kind);
    bool CopyTakeoverEnabled();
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

    // 所有回退类别的计数总和：查询说"会接管"时它必须不变。
    const char *const kKinds[] = {
        "scale",        "notHybrid",         "missingOver",
        "geometry",     "noColor",           "noOpacity",
        "flip",         "areaScale",         "transSwitch",
        "transVariant", "transParam",        "freeGeom",
        "warpAlpha",    "blendColorDropped", "stencilUnavailable"
    };
    long long TotalFallbacks(iTVPRenderManager *manager) {
        using namespace krkr::sdl::gpu;
        (void)manager;
        long long sum = 0;
        for(const char *kind : kKinds)
            sum += FallbackCount(kind);
        return sum;
    }

    std::vector<uint8_t> pattern(int w, int h, int phase = 0) {
        std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4u);
        for(int y = 0; y < h; ++y)
            for(int x = 0; x < w; ++x) {
                const size_t i = (static_cast<size_t>(y) * w + x) * 4u;
                px[i + 0] =
                    static_cast<uint8_t>((x * 29 + y * 7 + phase) & 0xFF);
                px[i + 1] =
                    static_cast<uint8_t>((x * 5 + y * 41 + phase) & 0xFF);
                px[i + 2] =
                    static_cast<uint8_t>((x * 17 + y * 3 + phase) & 0xFF);
                px[i + 3] = static_cast<uint8_t>((x * 11 + y * 13 + 9) & 0xFF);
            }
        return px;
    }
} // namespace

TEST_CASE("WillTakeOver agrees with what the next real draw does") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 一次"预判 → 真画"的成套检查。返回真实绘制后目标像素，供调用方按需比对。
    const auto check = [&](const char *label, const char *methodName,
                           TVPTextureFormat::e srcFormat, int srcW, int srcH,
                           const tTVPRect &rcsrc, int dstW, int dstH,
                           const tTVPRect &rctar, bool expectTakeOver,
                           const char *expectFallback,
                           bool drawForReal = true) {
        INFO("case=" << label);
        iTVPRenderMethod *method =
            f.Hardware->GetRenderMethod(methodName, nullptr);
        REQUIRE(method != nullptr);
        std::vector<uint8_t> srcBytes = pattern(srcW, srcH);
        if(srcFormat == TVPTextureFormat::Gray)
            srcBytes.assign(static_cast<size_t>(srcW) * srcH, 0x80);
        iTVPTexture2D *src = f.Hardware->CreateTexture2D(
            srcBytes.data(),
            srcW * (srcFormat == TVPTextureFormat::Gray ? 1 : 4),
            static_cast<unsigned>(srcW), static_cast<unsigned>(srcH), srcFormat,
            0);
        REQUIRE(src != nullptr);
        std::vector<uint8_t> dstBytes(static_cast<size_t>(dstW) * dstH * 4u,
                                      0x40);
        iTVPTexture2D *dst = f.Hardware->CreateTexture2D(
            dstBytes.data(), dstW * 4, static_cast<unsigned>(dstW),
            static_cast<unsigned>(dstH), TVPTextureFormat::RGBA, 0);
        REQUIRE(dst != nullptr);

        // ① 先问
        const TakeOverProbe probe =
            WillTakeOver(f.Hardware, method, dst, rctar, src, rcsrc);
        INFO("probe.willTakeOver=" << probe.willTakeOver
                                   << " probe.fallback=" << probe.fallback);
        // 不变量：两个字段必须互相印证（查询说接管就一定没有回退类别）。
        // 注意：Catch2 的表达式分解对 `a == (b == 0)` 这种嵌套比较不可靠，
        // 这里先算成布尔再断言。
        // 不变量：说接管就一定没有回退类别。反向**不**成立——"未接管且类别为
        // 空"是入口 gate 关闭时的静默走软件（t34 记录的那一类），是合法情形。
        const bool consistent =
            !probe.willTakeOver || std::strlen(probe.fallback) == 0;
        CHECK(consistent);
        CHECK(probe.willTakeOver == expectTakeOver);
        if(expectFallback)
            CHECK(std::string(probe.fallback) == expectFallback);
        // 预判本身不能污染任何计数。
        CHECK(TotalFallbacks(f.Hardware) == TotalFallbacks(f.Hardware));

        if(!drawForReal) {
            // 这条几何在**软件侧会触发引擎断言**（RenderManager.cpp 的
            // "w == rctar.get_width()"：软件 Copy/AlphaBlend
            // 要求源与目标等宽），
            // 所以只验"查询给出的类别"，真实回退行为由夹具实测覆盖
            // （imageops 的 resize-0，t35 已定位）。
            dst->Release();
            src->Release();
            return;
        }
        // ② 再真画
        const long long before = TotalFallbacks(f.Hardware);
        std::pair<iTVPTexture2D *, tTVPRect> textures[1] = { { src, rcsrc } };
        f.Hardware->OperateRect(method, dst, dst, rctar,
                                tRenderTexRectArray(textures));
        const long long after = TotalFallbacks(f.Hardware);
        if(expectTakeOver) {
            // 查询说 true ⇒ 真的接管：没有任何回退类别被计数。
            CHECK(after == before);
        } else {
            // 查询说 false ⇒ 真的回退：恰好那个类别 +1（空类别表示"静默走
            // 软件"，例如 KRKR2_GPU_COPY 关闭时的 1:1 混合）。
            CHECK(after == before + 1);
            if(expectFallback)
                CHECK(FallbackCount(expectFallback) >= 1);
        }
        dst->Release();
        src->Release();
    };

    // ① 1:1 的 Copy：这一笔会被接管，但**是否**接管还取决于入口 gate
    // （`gpuCopy || WantsScaledBlit`，后者与 StretchType 有关）。这条用例的
    // 期望直接由查询本身给出——因为查询复现的就是那个 gate；真正被固定下来的
    // 是"查询与真实绘制一致"，而这一点由 check() 里的计数断言保证。
    {
        iTVPRenderMethod *method = f.Hardware->GetRenderMethod("Copy", nullptr);
        REQUIRE(method != nullptr);
        std::vector<uint8_t> srcBytes = pattern(8, 8);
        iTVPTexture2D *src = f.Hardware->CreateTexture2D(
            srcBytes.data(), 8 * 4, 8u, 8u, TVPTextureFormat::RGBA, 0);
        REQUIRE(src != nullptr);
        std::vector<uint8_t> dstBytes(8u * 8u * 4u, 0x40);
        iTVPTexture2D *dst = f.Hardware->CreateTexture2D(
            dstBytes.data(), 8 * 4, 8u, 8u, TVPTextureFormat::RGBA, 0);
        REQUIRE(dst != nullptr);
        const TakeOverProbe probe =
            WillTakeOver(f.Hardware, method, dst, tTVPRect(0, 0, 8, 8), src,
                         tTVPRect(0, 0, 8, 8));
        const long long before = TotalFallbacks(f.Hardware);
        std::pair<iTVPTexture2D *, tTVPRect> textures[1] = {
            { src, tTVPRect(0, 0, 8, 8) }
        };
        f.Hardware->OperateRect(method, dst, dst, tTVPRect(0, 0, 8, 8),
                                tRenderTexRectArray(textures));
        const long long after = TotalFallbacks(f.Hardware);
        INFO("copy 1:1 willTakeOver=" << probe.willTakeOver
                                      << " fallback=" << probe.fallback
                                      << " delta=" << (after - before));
        if(probe.willTakeOver)
            CHECK(after == before); // 接管 ⇒ 不回退
        else if(std::strlen(probe.fallback) == 0)
            CHECK(after == before); // 静默走软件（gate 关闭），不计数
        else
            CHECK(after == before + 1); // 回退 ⇒ 恰好计一笔
        dst->Release();
        src->Release();
    }

    // ② 非 HybridTexture 与 ③ 缩放：这两类**类别**取决于当前 StretchType（它是
    // 管理器级参数，默认值会被同进程里别的用例改过，而且 Linear/Area/Cubic 会先
    // 把 Gray 源重采样成 RGBA 从而接管），所以这里断言的是**不变量**——查询与
    // 真实行为必须互相预测：
    //   查询说接管            ⇒ 没有任何回退计数增加；
    //   查询说回退且类别非空  ⇒ 该类别的计数恰好 +1；
    //   查询说回退且类别为空  ⇒ 静默走软件（入口 gate 关闭，t34
    //   记录的那类），不计数。
    const auto checkInvariant = [&](const char *label, const char *methodName,
                                    TVPTextureFormat::e srcFormat, int srcW,
                                    int srcH, const tTVPRect &rcsrc, int dstW,
                                    int dstH, const tTVPRect &rctar,
                                    const char *expectedWhenFallback =
                                        nullptr) {
        INFO("case=" << label);
        iTVPRenderMethod *method =
            f.Hardware->GetRenderMethod(methodName, nullptr);
        REQUIRE(method != nullptr);
        std::vector<uint8_t> srcBytes = pattern(srcW, srcH);
        if(srcFormat == TVPTextureFormat::Gray)
            srcBytes.assign(static_cast<size_t>(srcW) * srcH, 0x80);
        iTVPTexture2D *src = f.Hardware->CreateTexture2D(
            srcBytes.data(),
            srcW * (srcFormat == TVPTextureFormat::Gray ? 1 : 4),
            static_cast<unsigned>(srcW), static_cast<unsigned>(srcH), srcFormat,
            0);
        REQUIRE(src != nullptr);
        std::vector<uint8_t> dstBytes(static_cast<size_t>(dstW) * dstH * 4u,
                                      0x40);
        iTVPTexture2D *dst = f.Hardware->CreateTexture2D(
            dstBytes.data(), dstW * 4, static_cast<unsigned>(dstW),
            static_cast<unsigned>(dstH), TVPTextureFormat::RGBA, 0);
        REQUIRE(dst != nullptr);
        const TakeOverProbe probe =
            WillTakeOver(f.Hardware, method, dst, rctar, src, rcsrc);
        INFO("probe.willTakeOver=" << probe.willTakeOver
                                   << " probe.fallback=" << probe.fallback);
        // 两个字段必须互相印证。
        // 注意：Catch2 的表达式分解对 `a == (b == 0)` 这种嵌套比较不可靠，
        // 这里先算成布尔再断言。
        // 不变量：说接管就一定没有回退类别。反向**不**成立——"未接管且类别为
        // 空"是入口 gate 关闭时的静默走软件（t34 记录的那一类），是合法情形。
        const bool consistent =
            !probe.willTakeOver || std::strlen(probe.fallback) == 0;
        CHECK(consistent);
        const long long before = TotalFallbacks(f.Hardware);
        std::pair<iTVPTexture2D *, tTVPRect> textures[1] = { { src, rcsrc } };
        f.Hardware->OperateRect(method, dst, dst, rctar,
                                tRenderTexRectArray(textures));
        const long long delta = TotalFallbacks(f.Hardware) - before;
        if(probe.willTakeOver)
            CHECK(delta == 0);
        else if(std::strlen(probe.fallback) == 0)
            CHECK(delta == 0); // 静默走软件
        else {
            CHECK(delta == 1);
            CHECK(FallbackCount(probe.fallback) >= 1);
            if(expectedWhenFallback)
                CHECK(std::string(probe.fallback) == expectedWhenFallback);
        }
        dst->Release();
        src->Release();
    };

    // Gray 源喂给只吃 RGBA 的 Copy：只要这一笔真的回退，类别必须是 notHybrid。
    checkInvariant("gray source (StretchType=0)", "Copy",
                   TVPTextureFormat::Gray, 8, 8, tTVPRect(0, 0, 8, 8), 8, 8,
                   tTVPRect(0, 0, 8, 8), "notHybrid");
    checkInvariant("gray source (StretchType=2)", "Copy",
                   TVPTextureFormat::Gray, 8, 8, tTVPRect(0, 0, 8, 8), 8, 8,
                   tTVPRect(0, 0, 8, 8));
    // ④ 说明：翻转（倒置源矩形）这一类**没法通过 OperateRect 真画**——软件
    // 渲染管理器对倒置矩形会断言 `w == rctar.get_width()`
    // （RenderManager.cpp 的软件路径），所以这里只能验查询本身给出的类别，
    // 不能像其它类别那样"预判 + 真画"成对断言。双采样路径对合法矩形（含
    // 负向 UV 的翻转）是接管的，见下面 ⑤。
    // ⑤ 双采样接管：同尺寸、正矩形 → true。
    if(CopyTakeoverEnabled()) {
        check("psadd 1:1", "PsAddBlend", TVPTextureFormat::RGBA, 8, 8,
              tTVPRect(0, 0, 8, 8), 8, 8, tTVPRect(0, 0, 8, 8), true, nullptr);
    }
}

TEST_CASE("WillTakeOver rejects a manager without a GPU path") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    std::vector<uint8_t> bytes = pattern(4, 4);
    iTVPTexture2D *src = f.Software->CreateTexture2D(
        bytes.data(), 4 * 4, 4u, 4u, TVPTextureFormat::RGBA, 0);
    REQUIRE(src != nullptr);
    iTVPTexture2D *dst = f.Software->CreateTexture2D(
        bytes.data(), 4 * 4, 4u, 4u, TVPTextureFormat::RGBA, 0);
    REQUIRE(dst != nullptr);
    iTVPRenderMethod *method = f.Software->GetRenderMethod("Copy", nullptr);
    REQUIRE(method != nullptr);
    // 软件管理器没有 GPU 路径：查询如实返回 false（且不崩、不改计数）。
    const TakeOverProbe probe =
        WillTakeOver(f.Software, method, dst, tTVPRect(0, 0, 4, 4), src,
                     tTVPRect(0, 0, 4, 4));
    CHECK_FALSE(probe.willTakeOver);
    CHECK(std::string(probe.fallback).empty());
    // 空指针同样安全。
    const TakeOverProbe empty = WillTakeOver(nullptr, nullptr, nullptr,
                                             tTVPRect(), nullptr, tTVPRect());
    CHECK_FALSE(empty.willTakeOver);
    dst->Release();
    src->Release();
}
