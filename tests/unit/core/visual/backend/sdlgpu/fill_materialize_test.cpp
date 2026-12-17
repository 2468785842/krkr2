#include "TVPPlatform.h"
#include <catch2/catch_test_macros.hpp>

// t15：FillARGB 的物化路径回归（给 t12 的修复补一条**会真的变红**的钉子）。
//
// 背景（t12）：t8 曾把 "FillARGB" 也算成纯覆写（`IsPureOverwrite`），于是软件
// 回退落笔时 `SoftwareFallbackScope` 传 `materialize=false`、跳过目标的
// `EnsureCpuRect`。像素门限抓到了它——无头截帧 `shot-9-opening-late` 与 software
// 稳定差 57 px / max_delta 181（bbox x355-1034 y270-284），t12 把该分类撤掉后
// 两跑都归零。但 t12 的两版单测尝试都空转（一版撞上"整层物化清空待回读"、
// 一版撞上"零纹理的 FillARGB 没真落笔"），删掉等于没覆盖，所以这里重做：
//
//   1. **行为**：1280x720 双驻留纹理 + 一笔 GPU 绘制留下 gpuNewer，再让
//      FillARGB 走软件回退只盖一小块；与"没落笔的孪生纹理"整幅对比——
//      落笔矩形外必须逐字节相同（不能变陈），矩形内必须真的被填（insideFilled>0）。
//   2. **分类**：`WouldClassifyPureOverwrite("FillARGB", …)` 必须为 false、
//      `"Copy"` 必须为 true。这条是本用例真正会变红的地方——把 FillARGB 重新
//      算进纯覆写，它立刻失败（生产判据与这里共用同一份 `IsPureOverwrite`，
//      所以不会漂移）。
//
// 为什么不构造 tTJSNI_BaseLayer：`new tTVPBaseTexture()` 取的是**全局当前**
// 渲染管理器（`TVPGetRenderManager()`），而单测进程里那个选择由渲染宿主决定、
// 且进程内只解析一次；在这里改它会污染同进程的其它用例。所以夹具按"图层
// 纹理链"造：双驻留纹理 + 真实渲染方法 + 真实管理器派发，覆盖的正是 t12
// 出问题的那几层（Scope → BeginCpuWrite → EnsureCpuRect / 上传标脏）。

#include <SDL3/SDL.h>

#include <cstring>
#include <string>
#include <vector>

#include "SdlGpu.h"
#include "cpu_texture.h"
#include "SdlGpuRenderManager.h"
#include "tjs2/tjsString.h"
#include "golden.h"

namespace krkr::sdl::gpu {
    // 定义在 SdlGpuRenderManager.cpp；与其它测试钩子同一做法（前置声明，不扩
    // 公共头）：只读判定，不落笔、不改状态，不进生产路径。
    bool WouldClassifyPureOverwrite(const char *methodName,
                                    iTVPTexture2D *target,
                                    iTVPTexture2D *source);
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

    constexpr int kWidth = 1280;
    constexpr int kHeight = 720;

    // 目标矩形（GPU 新内容）与落笔矩形（软件 FillARGB 只盖这一块）。
    const tTVPRect kGpuRect(64, 64, 1216, 656);
    const tTVPRect kFillRect(300, 270, 900, 285);

    // 造一张 1280x720 的双驻留纹理并写入确定图案。
    // 注意必须走 `CreateTexture2D(nullptr, …)` + `Update()`：像素版重载对软件
    // 纹理是"引用调用方缓冲"，传临时 vector 会立刻悬垂（t12 就踩过）。
    iTVPTexture2D *MakeTarget(iTVPRenderManager *mgr) {
        iTVPTexture2D *tex = mgr->CreateTexture2D(
            nullptr, 0, static_cast<unsigned>(kWidth),
            static_cast<unsigned>(kHeight), TVPTextureFormat::RGBA, 0);
        REQUIRE(tex != nullptr);
        std::vector<uint8_t> px(static_cast<size_t>(kWidth) * kHeight * 4u);
        for(int y = 0; y < kHeight; ++y)
            for(int x = 0; x < kWidth; ++x) {
                const size_t i = (static_cast<size_t>(y) * kWidth + x) * 4u;
                px[i + 0] = static_cast<uint8_t>((x * 7 + y * 3) & 0xFF);
                px[i + 1] = static_cast<uint8_t>((x * 5 + y * 11) & 0xFF);
                px[i + 2] = static_cast<uint8_t>((x * 13 + y * 17) & 0xFF);
                px[i + 3] = static_cast<uint8_t>((x + y) & 0xFF);
            }
        tex->Update(px.data(), TVPTextureFormat::RGBA, kWidth * 4,
                    tTVPRect(0, 0, kWidth, kHeight));
        return tex;
    }

    // 在目标上留一块"GPU 新内容"（待回读），这是 t12 回归的必要前提。
    void DrawOnGpu(iTVPRenderManager *mgr, iTVPTexture2D *dst) {
        iTVPTexture2D *src = mgr->CreateTexture2D(
            nullptr, 0, static_cast<unsigned>(kWidth),
            static_cast<unsigned>(kHeight), TVPTextureFormat::RGBA, 0);
        REQUIRE(src != nullptr);
        std::vector<uint8_t> px(static_cast<size_t>(kWidth) * kHeight * 4u,
                                0x40);
        src->Update(px.data(), TVPTextureFormat::RGBA, kWidth * 4,
                    tTVPRect(0, 0, kWidth, kHeight));
        // AlphaBlend_d 不受 KRKR2_GPU_COPY 限制，一定在 GPU 上完成。
        iTVPRenderMethod *method =
            mgr->GetRenderMethod("AlphaBlend_d", nullptr);
        REQUIRE(method != nullptr);
        tRenderTexRectArray::Element tex[1] = { tRenderTexRectArray::Element(
            src, kGpuRect) };
        mgr->OperateRect(method, dst, dst, kGpuRect, tRenderTexRectArray(tex));
        src->Release();
    }

    std::vector<uint8_t> ReadAll(iTVPTexture2D *tex) {
        std::vector<uint8_t> out(static_cast<size_t>(kWidth) * kHeight * 4u, 0);
        for(int y = 0; y < kHeight; ++y)
            std::memcpy(out.data() + static_cast<size_t>(y) * kWidth * 4u,
                        tex->GetScanLineForRead(static_cast<tjs_uint>(y)),
                        static_cast<size_t>(kWidth) * 4u);
        return out;
    }
} // namespace

TEST_CASE(
    "software FillARGB keeps the target fresh outside its own rectangle") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 孪生纹理：probe 只跑 GPU 绘制（期望值），subject 再叠一笔软件 FillARGB。
    iTVPTexture2D *probe = MakeTarget(f.Hardware);
    iTVPTexture2D *subject = MakeTarget(f.Hardware);
    DrawOnGpu(f.Hardware, probe);
    DrawOnGpu(f.Hardware, subject);

    // 默认档（GPU_COPY/AUTHORITY 都关）FillARGB 不会被接管，走软件回退。
    iTVPRenderMethod *fill = f.Hardware->GetRenderMethod("FillARGB", nullptr);
    REQUIRE(fill != nullptr);
    const int colorId = fill->EnumParameterID("color");
    REQUIRE(colorId >= 0);
    fill->SetParameterColor4B(colorId, 0x11223344u);
    f.Hardware->OperateRect(fill, subject, subject, kFillRect,
                            tRenderTexRectArray());

    const std::vector<uint8_t> expected = ReadAll(probe);
    const std::vector<uint8_t> actual = ReadAll(subject);
    REQUIRE(expected.size() == actual.size());

    long long outsideDiff = 0;
    long long insideFilled = 0;
    for(int y = 0; y < kHeight; ++y) {
        for(int x = 0; x < kWidth; ++x) {
            const size_t i = (static_cast<size_t>(y) * kWidth + x) * 4u;
            const bool inside = x >= kFillRect.left && x < kFillRect.right &&
                y >= kFillRect.top && y < kFillRect.bottom;
            if(inside) {
                for(int c = 0; c < 4; ++c)
                    if(actual[i + c] != expected[i + c]) {
                        ++insideFilled;
                        break;
                    }
                continue;
            }
            for(int c = 0; c < 4; ++c)
                if(actual[i + c] != expected[i + c]) {
                    ++outsideDiff;
                    break;
                }
        }
    }
    INFO("outsideDiff=" << outsideDiff << " insideFilled=" << insideFilled);
    // 落笔矩形之外一个像素都不许变（变陈 = t12 的回归形态）。
    CHECK(outsideDiff == 0);
    // 落笔矩形里每个像素都必须真的被填（纯填充，不是"部分落笔"）——空转的
    // 断言（t12 那版 insideFilled=0）就死在这条上。
    CHECK(insideFilled ==
          static_cast<long long>(kFillRect.get_width()) *
              kFillRect.get_height());

    probe->Release();
    subject->Release();
}

TEST_CASE("FillARGB is not classified as a pure overwrite, Copy still is") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    iTVPTexture2D *target = MakeTarget(f.Hardware);
    // 源用纯 CPU 纹理：不是 HybridTexture，因此 Copy 不会走 GPU 快路径。
    std::vector<uint8_t> softPx(static_cast<size_t>(kWidth) * kHeight * 4u,
                                0x80);
    iTVPTexture2D *softSrc = test_support::MakeCpuTextureStatic(
        softPx.data(), kWidth * 4, static_cast<unsigned>(kWidth),
        static_cast<unsigned>(kHeight), false);
    REQUIRE(softSrc != nullptr);

    // 这一对断言就是 t12 修复的钉子：把 "FillARGB" 重新算进 IsPureOverwrite，
    // 第一条立刻变红（两条共用生产路径里同一份判据）。
    CHECK_FALSE(WouldClassifyPureOverwrite("FillARGB", target, nullptr));
    CHECK(WouldClassifyPureOverwrite("Copy", target, softSrc));
    // 反例：FillColor 只写 RGB、保留目标 alpha，必须读目标 → 从来不算纯覆写。
    CHECK_FALSE(WouldClassifyPureOverwrite("FillColor", target, nullptr));

    softSrc->Release();
    target->Release();
}

// ---------------------------------------------------------------------------
// t8：CPU 合成回退的显式化与严格模式。
//
// 未接管的算子在 GPU 路径上最后会落到 `soft->Operate*`（软件管理器逐笔合成）。
// 默认路径不再静默：每次都有计数，且最近一条记录带方法名/类别/矩形；
// KRKR2_GPU_STRICT=1 时改为显式失败（抛错），不把像素悄悄交给 CPU 合成。
// ---------------------------------------------------------------------------
namespace {
    void SetStrictEnv(const char *value) {
#if defined(TVP_PLATFORM_WINDOWS)
        _putenv_s("KRKR2_GPU_STRICT", value ? value : "");
#else
        if(value)
            (void)setenv("KRKR2_GPU_STRICT", value, 1);
        else
            (void)unsetenv("KRKR2_GPU_STRICT");
#endif
    }

    // 构造一笔"尺寸不匹配"的 AlphaBlend：源 40x30 → 目标 20x15（StretchType=0
    // 的最近邻缩放不被接管，按 FallbackKind::Scale 走 CPU 合成）。
    // 造一笔**必然**要 CPU 合成的绘制：源纹理用纯 CPU 纹理（不是
    // HybridTexture），hardware 路径会以 NotHybrid 回退。t12 起最近邻/Area
    // 缩放都能在 GPU 上逐字节复刻，缩放不再等于回退，所以这里改用"不可双驻留
    // 的源"来稳定复现 CPU 合成出口（用例意图不变：计数带 method/kind/rect，
    // 严格模式拒绝而不是偷偷画）。
    bool DrawScaledAlphaBlend(ManagerFixture &f, const tTVPRect &dstRect,
                              const tTVPRect &srcRect) {
        iTVPTexture2D *dst = MakeTarget(f.Hardware);
        std::vector<uint8_t> bytes(
            static_cast<size_t>(srcRect.get_width()) *
                static_cast<size_t>(srcRect.get_height()) * 4u,
            0x40);
        iTVPTexture2D *src = test_support::MakeCpuTextureStatic(
            bytes.data(), srcRect.get_width() * 4,
            static_cast<unsigned>(srcRect.get_width()),
            static_cast<unsigned>(srcRect.get_height()), false);
        iTVPRenderMethod *blend =
            f.Hardware->GetRenderMethod("AlphaBlend", nullptr);
        if(!blend || !src) {
            dst->Release();
            if(src)
                src->Release();
            return false;
        }
        tRenderTexRectArray::Element tex[1] = { tRenderTexRectArray::Element(
            src, tTVPRect(0, 0, srcRect.get_width(), srcRect.get_height())) };
        f.Hardware->OperateRect(blend, dst, dst, dstRect,
                                tRenderTexRectArray(tex));
        dst->Release();
        src->Release();
        return true;
    }
} // namespace

TEST_CASE("CPU composition is counted with method, kind and rect") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    // t14a：严格语义是唯一行为，没有"默认档偷偷 CPU 合成"这条路径。
    CHECK(GpuStrictModeEnabled());
    const long long before = SoftwareCompositionCount();
    CHECK_THROWS_AS(DrawScaledAlphaBlend(f, tTVPRect(10, 10, 30, 25),
                                         tTVPRect(0, 0, 40, 30)),
                    std::runtime_error);
    CHECK(SoftwareCompositionCount() == before + 1);
    const SoftwareCompositionRecord record = LastSoftwareComposition();
    CHECK(record.Valid());
    CHECK(record.method == "AlphaBlend");
    CHECK(record.kind == "notHybrid");
    CHECK(record.left == 10);
    CHECK(record.top == 10);
    CHECK(record.right == 30);
    CHECK(record.bottom == 25);
}

TEST_CASE("strict mode refuses CPU composition instead of drawing on CPU") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    CHECK(GpuStrictModeEnabled());
    const long long before = SoftwareCompositionCount();
    bool threw = false;
    std::string message;
    try {
        DrawScaledAlphaBlend(f, tTVPRect(10, 10, 30, 25),
                             tTVPRect(0, 0, 40, 30));
    } catch(const std::exception &error) {
        threw = true;
        message = error.what();
    }
    CHECK(threw);
    // 显式失败要带方法名、类别与矩形，才能定位到具体哪一笔没被接管。
    CHECK(message.find("AlphaBlend") != std::string::npos);
    CHECK(message.find("kind=notHybrid") != std::string::npos);
    CHECK(message.find("rect=(10,10,30,25)") != std::string::npos);
    // 被拒绝的这笔同样计入 CPU 合成统计（便于"严格模式回退为 0"的验收）。
    CHECK(SoftwareCompositionCount() == before + 1);
}
