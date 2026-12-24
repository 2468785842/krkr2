#include <catch2/catch_test_macros.hpp>

// t35（F1 补强）：给 scene_matrix 标为 blocked/blank、且**确实没有单测 oracle**
// 的高风险方法补逐值断言。
//
// 先说清楚 scene_matrix 的 blank/blocked 到底反映什么：它反映的是"这个渲染方法
// 名有没有被场景矩阵里的某个场景断言到"，**不是**单测覆盖。例如 ApplyColorMap
// 族与 RemoveOpacity 在 scene_matrix 里是 blank，但 t6 已经用软件函数指针
// （TVPApplyColorMap_HDA/_o、_d/_do、_a/_ao、TVPRemoveOpacity/_o）做了 273
// 条逐值 对拍——那部分不需要重复劳动。这里只补真正没有 oracle 的四个：
//   AlphaBlend_a、ConstColorAlphaBlend、CopyMask、FillMask。
// 每个都直接用对应 **软件函数指针** 当 oracle（tvpgl.h 里软件渲染管理器用的就是
// 它们），而不是抄一份公式。

#include <SDL3/SDL.h>

#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "tvpgl.h"
#include "SdlGpu.h"
#include "SdlGpuRenderManager.h"
#include "tjs2/tjsString.h"
#include "golden.h"

extern "C" {
// tvpgl.cpp 的 TVPCreateTable() 与这些函数指针对单测进程要先初始化。
extern void TVPInitTVPGL();
}

namespace krkr::sdl::gpu {
    long long FallbackCount(const char *kind);
    bool TakenOverOnGpu(const char *name);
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

    struct LookupTablesInit {
        LookupTablesInit() { TVPInitTVPGL(); }
    };
    LookupTablesInit gLookupTablesInit;

    // 最小软件纹理：只实现双驻留层用到的 CPU 接口。
    class LocalTexture final : public iTVPTexture2D {
    public:
        LocalTexture(int w, int h, const std::vector<uint8_t> &pixels) :
            iTVPTexture2D(w, h), Data(pixels), Pitch(w * 4) {}
        TVPTextureFormat::e GetFormat() const override {
            return TVPTextureFormat::RGBA;
        }
        const void *GetScanLineForRead(tjs_uint l) override {
            return Data.data() + static_cast<size_t>(l) * Pitch;
        }
        void *GetScanLineForWrite(tjs_uint l) override {
            return Data.data() + static_cast<size_t>(l) * Pitch;
        }
        tjs_int GetPitch() const override { return Pitch; }
        void Update(const void *, TVPTextureFormat::e, int,
                    const tTVPRect &) override {}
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
        int Pitch;
    };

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

    // 引擎扫描线字节（B,G,R,A）→ 0xAARRGGBB，与软件 tjs_uint32 像素一致。
    uint32_t packPixel(const std::vector<uint8_t> &px) {
        return static_cast<uint32_t>(px[0]) |
            (static_cast<uint32_t>(px[1]) << 8) |
            (static_cast<uint32_t>(px[2]) << 16) |
            (static_cast<uint32_t>(px[3]) << 24);
    }

    std::vector<uint8_t> unpackPixel(uint32_t v) {
        return { static_cast<uint8_t>(v & 0xff),
                 static_cast<uint8_t>((v >> 8) & 0xff),
                 static_cast<uint8_t>((v >> 16) & 0xff),
                 static_cast<uint8_t>((v >> 24) & 0xff) };
    }
} // namespace

TEST_CASE("AlphaBlend_a matches the software TVPAlphaBlend_a on the GPU") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // oracle = 软件渲染管理器 opa==255 走的那支（TVPAlphaBlend_a）与 opa<255 的
    // _ao 变体。1x1 逐值比对，覆盖不透明/半透明/零 alpha 与饱和边界。
    const uint32_t dsts[4] = { 0x80C89664u, 0xFFFFFFFFu, 0x00100818u,
                               0x7F123456u };
    const uint32_t srcs[4] = { 0xFF3C2814u, 0x80403C28u, 0x00000000u,
                               0xFF000000u };
    for(const uint32_t d : dsts) {
        for(const uint32_t s : srcs) {
            for(const int opa : { 255, 160 }) {
                INFO("d=0x" << std::hex << d << " s=0x" << s << std::dec
                            << " opa=" << opa);
                tjs_uint32 want = d;
                const tjs_uint32 src = s;
                if(opa == 255)
                    TVPAlphaBlend_a(&want, &src, 1);
                else
                    TVPAlphaBlend_ao(&want, &src, 1, opa);

                LocalTexture softDst(1, 1, unpackPixel(d));
                LocalTexture softSrc(1, 1, unpackPixel(s));
                HybridTexture dst(f.Device, &softDst);
                HybridTexture tex(f.Device, &softSrc);
                REQUIRE(dst.EnsureGpu());
                REQUIRE(tex.EnsureGpu());
                BlendRegion region;
                region.w = 1;
                region.h = 1;
                REQUIRE(f.Device.BlendWithDst(*dst.Gpu(), *tex.Gpu(),
                                              DstBlendOp::AlphaBlendA, opa, 0,
                                              nullptr, region));
                dst.MarkGpuModified();
                REQUIRE(dst.SyncToSoftware());
                const auto *row =
                    static_cast<const uint8_t *>(dst.GetScanLineForRead(0));
                REQUIRE(row != nullptr);
                CHECK(packPixel(std::vector<uint8_t>(row, row + 4)) == want);
            }
        }
    }
}

TEST_CASE("ConstColorAlphaBlend matches the software TVPConstColorAlphaBlend") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // oracle：软件
    // tTVPRenderMethod_FillWithColorOpa<...TVPConstColorAlphaBlend>
    // （RenderManager.cpp 的 "ConstColorAlphaBlend" 注册）。
    const uint32_t dsts[3] = { 0x80C89664u, 0xFFFFFFFFu, 0x00100818u };
    const uint32_t colors[2] = { 0xFF4080C8u, 0x00102030u };
    for(const uint32_t d : dsts) {
        for(const uint32_t color : colors) {
            for(const int opa : { 255, 160, 1 }) {
                INFO("d=0x" << std::hex << d << " color=0x" << color << std::dec
                            << " opa=" << opa);
                tjs_uint32 want = d;
                TVPConstColorAlphaBlend(&want, 1, color, opa);

                LocalTexture softDst(1, 1, unpackPixel(d));
                HybridTexture dst(f.Device, &softDst);
                REQUIRE(dst.EnsureGpu());
                REQUIRE(f.Device.FillWithDstBlend(
                    *dst.Gpu(), 0, 0, 1, 1, DstBlendOp::ConstColorAlphaBlend,
                    color, opa));
                dst.MarkGpuModified();
                REQUIRE(dst.SyncToSoftware());
                const auto *row =
                    static_cast<const uint8_t *>(dst.GetScanLineForRead(0));
                REQUIRE(row != nullptr);
                CHECK(packPixel(std::vector<uint8_t>(row, row + 4)) == want);
            }
        }
    }
}

TEST_CASE("CopyMask matches the software TVPCopyMask") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // oracle：软件 tTVPRenderMethod_Copy<...TVPCopyMask>（"CopyMask" 注册）。
    // 语义是"目标的 RGB 保留、alpha 取源的 alpha"，所以 RGB 取错也测不出来，
    // 这里 alpha 单独覆盖 0/中间/255 三档。
    const uint32_t dsts[3] = { 0x80C89664u, 0xFF123456u, 0x00402010u };
    const uint32_t srcs[4] = { 0xFF000000u, 0x80000000u, 0x00FFFFFFu,
                               0x7F00FF00u };
    for(const uint32_t d : dsts) {
        for(const uint32_t s : srcs) {
            INFO("d=0x" << std::hex << d << " s=0x" << s << std::dec);
            tjs_uint32 want = d;
            const tjs_uint32 src = s;
            TVPCopyMask(&want, &src, 1);

            LocalTexture softDst(1, 1, unpackPixel(d));
            LocalTexture softSrc(1, 1, unpackPixel(s));
            HybridTexture dst(f.Device, &softDst);
            HybridTexture tex(f.Device, &softSrc);
            REQUIRE(dst.EnsureGpu());
            REQUIRE(tex.EnsureGpu());
            BlendRegion region;
            region.w = 1;
            region.h = 1;
            REQUIRE(f.Device.BlendWithDst(*dst.Gpu(), *tex.Gpu(),
                                          DstBlendOp::CopyMask, 255, 0, nullptr,
                                          region));
            dst.MarkGpuModified();
            REQUIRE(dst.SyncToSoftware());
            const auto *row =
                static_cast<const uint8_t *>(dst.GetScanLineForRead(0));
            REQUIRE(row != nullptr);
            CHECK(packPixel(std::vector<uint8_t>(row, row + 4)) == want);
        }
    }
}

TEST_CASE("FillMask goes through the GPU and matches TVPFillMask") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // FillMask 是 FillWithOpacity：把矩形内的目标 alpha 写成 opacity 参数值
    // （RGB 不动）。它走 TryGpuFill，不受 KRKR2_GPU_COPY 限制，所以这条能同时
    // 断言"接管"与"逐值正确"。
    constexpr int w = 4;
    constexpr int h = 3;
    const long long before = FallbackCount("notHybrid") +
        FallbackCount("geometry") + FallbackCount("scale");
    auto run = [&](iTVPRenderManager *mgr, int mask) {
        std::vector<uint8_t> bytes(static_cast<size_t>(w) * h * 4u);
        for(size_t i = 0; i < bytes.size(); i += 4) {
            bytes[i + 0] = static_cast<uint8_t>((i * 7) & 0xFF);
            bytes[i + 1] = static_cast<uint8_t>((i * 11) & 0xFF);
            bytes[i + 2] = static_cast<uint8_t>((i * 13) & 0xFF);
            bytes[i + 3] = static_cast<uint8_t>(0x40 + (i * 3) % 0x80);
        }
        iTVPTexture2D *dst = mgr->CreateTexture2D(
            bytes.data(), w * 4, static_cast<unsigned>(w),
            static_cast<unsigned>(h), TVPTextureFormat::RGBA, 0);
        REQUIRE(dst != nullptr);
        iTVPRenderMethod *method = mgr->GetRenderMethod("FillMask", nullptr);
        REQUIRE(method != nullptr);
        const int opaId = method->EnumParameterID("opacity");
        REQUIRE(opaId >= 0);
        method->SetParameterOpa(opaId, mask);
        mgr->OperateRect(method, dst, dst, tTVPRect(0, 0, w, h),
                         tRenderTexRectArray());
        std::vector<uint8_t> pixels(static_cast<size_t>(w) * h * 4u, 0);
        for(int y = 0; y < h; ++y) {
            const auto *row =
                static_cast<const uint8_t *>(dst->GetScanLineForRead(y));
            REQUIRE(row != nullptr);
            std::memcpy(pixels.data() + static_cast<size_t>(y) * w * 4u, row,
                        static_cast<size_t>(w) * 4u);
        }
        dst->Release();
        return pixels;
    };

    for(const int mask : { 255, 128, 1, 0 }) {
        INFO("mask=" << mask);
        const std::vector<uint8_t> hw = run(f.Hardware, mask);
        // t16：参考值固化为 golden（录制时来自软件实现，逐字节一致）。
        const std::vector<uint8_t> sw =
            golden::Bytes("f1_coverage/run_mask_" + std::to_string(mask), {});
        REQUIRE(hw.size() == sw.size());
        // 与软件函数指针逐值比对（不是只跟软件管理器比，避免两边同错）。
        for(int y = 0; y < h; ++y) {
            for(int x = 0; x < w; ++x) {
                const size_t i = (static_cast<size_t>(y) * w + x) * 4u;
                std::vector<uint8_t> start(sw.begin() + i, sw.begin() + i + 4);
                tjs_uint32 want = packPixel(start);
                TVPFillMask(&want, 1, static_cast<tjs_uint32>(mask));
                const std::vector<uint8_t> got(hw.begin() + i,
                                               hw.begin() + i + 4);
                INFO("x=" << x << " y=" << y << " got=0x" << std::hex
                          << packPixel(got) << " want=0x" << want);
                CHECK(packPixel(got) == want);
                // 与软件管理器也必须一致（FillMask 不动 RGB）。
                CHECK(packPixel(got) == packPixel(start));
            }
        }
    }
    // 收尾断言：这一笔确实由 GPU 接管，且没有记任何拒绝类别。
    CHECK(TakenOverOnGpu("FillMask"));
    CHECK(FallbackCount("notHybrid") + FallbackCount("geometry") +
              FallbackCount("scale") ==
          before);
}

TEST_CASE("Gray (R8) targets take over FillMask and ConstColorAlphaBlend*") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 4;
    constexpr int h = 3;
    auto makeGray = [&]() {
        std::vector<uint8_t> px(static_cast<size_t>(w) * h);
        for(int y = 0; y < h; ++y)
            for(int x = 0; x < w; ++x)
                px[static_cast<size_t>(y) * w + x] =
                    static_cast<uint8_t>((x * 37 + y * 71) & 0xff);
        iTVPTexture2D *tex = f.Hardware->CreateTexture2D(
            nullptr, 0, static_cast<unsigned>(w), static_cast<unsigned>(h),
            TVPTextureFormat::Gray, 0);
        REQUIRE(tex != nullptr);
        REQUIRE(tex->GetFormat() == TVPTextureFormat::Gray);
        tex->Update(px.data(), TVPTextureFormat::Gray, w, tTVPRect(0, 0, w, h));
        return std::make_pair(tex, px);
    };
    auto readGray = [&](iTVPTexture2D *tex) {
        std::vector<uint8_t> out(static_cast<size_t>(w) * h);
        for(int y = 0; y < h; ++y) {
            const auto *row = static_cast<const uint8_t *>(
                tex->GetScanLineForRead(static_cast<tjs_uint>(y)));
            REQUIRE(row != nullptr);
            std::memcpy(out.data() + static_cast<size_t>(y) * w, row, w);
        }
        return out;
    };

    // FillMask：R8 的唯一通道就是覆盖率，写成 opacity 参数值。
    {
        auto item = makeGray();
        iTVPTexture2D *tex = item.first;
        std::vector<uint8_t> want = item.second;
        iTVPRenderMethod *method =
            f.Hardware->GetRenderMethod("FillMask", nullptr);
        REQUIRE(method != nullptr);
        const int opaId = method->EnumParameterID("opacity");
        REQUIRE(opaId >= 0);
        const tTVPRect rect(1, 1, 3, 3);
        method->SetParameterOpa(opaId, 0x5a);
        const long long before = FallbackCount("notHybrid");
        f.Hardware->OperateRect(method, tex, tex, rect, tRenderTexRectArray());
        CHECK(TakenOverOnGpu("FillMask"));
        CHECK(FallbackCount("notHybrid") == before);
        for(int y = 1; y < 3; ++y)
            for(int x = 1; x < 3; ++x)
                want[static_cast<size_t>(y) * w + x] = 0x5a;
        CHECK(readGray(tex) == want);
        tex->Release();
    }

    // ConstColorAlphaBlend 族：R8 上把覆盖率当 alpha 通道处理。
    struct GrayCase {
        const char *name;
        bool cover; // true: ConstColorAlphaBlend，false: _d/_a
    };
    for(const int opa : { 255, 160, 1 }) {
        for(const char *name :
            { "ConstColorAlphaBlend", "ConstColorAlphaBlend_d",
              "ConstColorAlphaBlend_a" }) {
            INFO("method=" << name << " opa=" << opa);
            auto item = makeGray();
            iTVPTexture2D *tex = item.first;
            std::vector<uint8_t> want = item.second;
            iTVPRenderMethod *method =
                f.Hardware->GetRenderMethod(name, nullptr);
            REQUIRE(method != nullptr);
            const int colorId = method->EnumParameterID("color");
            const int opaId = method->EnumParameterID("opacity");
            REQUIRE(colorId >= 0);
            REQUIRE(opaId >= 0);
            method->SetParameterColor4B(colorId, 0xFF4080C8u);
            method->SetParameterOpa(opaId, opa);
            const long long before = FallbackCount("notHybrid");
            f.Hardware->OperateRect(method, tex, tex, tTVPRect(0, 0, w, h),
                                    tRenderTexRectArray());
            CHECK(TakenOverOnGpu(name));
            CHECK(FallbackCount("notHybrid") == before);
            for(size_t i = 0; i < want.size(); ++i) {
                const unsigned d = item.second[i];
                unsigned n = d;
                if(std::strcmp(name, "ConstColorAlphaBlend_d") == 0) {
                    n = 255u -
                        ((255u - d) * (255u - static_cast<unsigned>(opa)) >> 8);
                } else if(std::strcmp(name, "ConstColorAlphaBlend_a") == 0) {
                    n = d + static_cast<unsigned>(opa) -
                        (d * static_cast<unsigned>(opa) >> 8);
                    n -= n >> 8;
                }
                want[i] = static_cast<uint8_t>(n);
            }
            CHECK(readGray(tex) == want);
            tex->Release();
        }
    }
}

TEST_CASE("Gray (R8) 1:1 Copy takes over on the GPU") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int kW = 4;
    constexpr int kH = 3;
    constexpr int kDstW = 8;
    constexpr int kDstH = 5;
    std::vector<uint8_t> srcPx(static_cast<size_t>(kW) * kH);
    for(int y = 0; y < kH; ++y)
        for(int x = 0; x < kW; ++x)
            srcPx[static_cast<size_t>(y) * kW + x] =
                static_cast<uint8_t>((x * 37 + y * 71 + 3) & 0xff);
    std::vector<uint8_t> dstPx(static_cast<size_t>(kDstW) * kDstH, 0x11);

    iTVPTexture2D *src = f.Hardware->CreateTexture2D(nullptr, 0, kW, kH,
                                                     TVPTextureFormat::Gray, 0);
    iTVPTexture2D *dst = f.Hardware->CreateTexture2D(nullptr, 0, kDstW, kDstH,
                                                     TVPTextureFormat::Gray, 0);
    REQUIRE(src != nullptr);
    REQUIRE(dst != nullptr);
    REQUIRE(src->GetFormat() == TVPTextureFormat::Gray);
    REQUIRE(dst->GetFormat() == TVPTextureFormat::Gray);
    src->Update(srcPx.data(), TVPTextureFormat::Gray, kW,
                tTVPRect(0, 0, kW, kH));
    dst->Update(dstPx.data(), TVPTextureFormat::Gray, kDstW,
                tTVPRect(0, 0, kDstW, kDstH));

    iTVPRenderMethod *copy = f.Hardware->GetRenderMethod("Copy", nullptr);
    REQUIRE(copy != nullptr);
    const tTVPRect dstRect(2, 1, 2 + kW, 1 + kH);
    tRenderTexRectArray::Element elem(src, tTVPRect(0, 0, kW, kH));
    const long long before = FallbackCount("notHybrid");
    f.Hardware->OperateRect(copy, dst, dst, dstRect,
                            tRenderTexRectArray(&elem, 1));
    CHECK(TakenOverOnGpu("Copy"));
    CHECK(FallbackCount("notHybrid") == before);

    for(int y = 0; y < kDstH; ++y) {
        const auto *row = static_cast<const uint8_t *>(
            dst->GetScanLineForRead(static_cast<tjs_uint>(y)));
        REQUIRE(row != nullptr);
        std::vector<uint8_t> want(static_cast<size_t>(kDstW), 0x11);
        if(y >= 1 && y < 1 + kH) {
            for(int x = 0; x < kW; ++x)
                want[static_cast<size_t>(x + 2)] =
                    srcPx[static_cast<size_t>(y - 1) * kW + x];
        }
        CHECK(std::vector<uint8_t>(row, row + kDstW) == want);
    }
    dst->Release();
    src->Release();
}
