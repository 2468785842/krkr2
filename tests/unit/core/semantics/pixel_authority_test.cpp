// G7（IsSoftware() 语义拆分）前置夹具：脚本可见像素出口的"今日行为"。
//
// 背景：`.agents/notes/archived/architecture/2026-12-09-issoftware-forwarding.md`
// 的 「2026-12-12 全量复核」一节记着 getPixel / Layer.mainImageBuffer* /
// copy9Patch 今天没有任何夹具，任何语义改动都没有回归网。本文件只**记录现状**：
//
//   * 断言里的数字都是 2026-12-12 在 `full-gpu-backend` 上的实测值；
//   * 不预设 G7 之后应有的语义——会用 IsSoftware() 改到的分支在注释里标 `G7:`；
//   * 不改生产代码：9-patch 的非软件分支仍是半成品，IsSoftware() 仍如实转发。
//
// 脚本入口对照（夹具断言的正是这些脚本函数最终调到的同一批实现）：
//   Bitmap.getPixel  → tTJSNI_Bitmap::GetPixel → iTVPBaseBitmap::GetPoint
//                      （BitmapIntf.cpp:51-58 / LayerBitmapIntf.cpp:166-171）
//   Bitmap.setPixel  → tTJSNI_Bitmap::SetPixel → iTVPBaseBitmap::SetPointMain
//   Layer.mainImageBuffer / mainImageBufferForWrite / mainImageBufferPitch
//                    →
//                    tTJSNI_BaseLayer::GetMainImagePixelBuffer*（LayerIntf.cpp:2996-3015）
//                    →
//                    MainImage->GetScanLine*(0)（LayerBitmapImpl.cpp:643-650）
//   Layer.copy9Patch → tTJSNI_BaseLayer::Copy9Patch（LayerIntf.cpp:4646-4660）
//                    →
//                    iTVPBaseBitmap::Copy9Patch（LayerBitmapIntf.cpp:1157-1406）
//   脚本把 copy9Patch 的 false 变成 null（LayerIntf.cpp:8917-8927 的
//   result->Clear()）， 所以"返回 false"与"脚本拿到 null"是同一个事实。
//
// 进程级约束：全局渲染管理器是进程级单例（RenderManager.cpp:5047 的
// static），一个 进程只能是一种后端。catch_discover_tests
// 为每个用例单开一个进程，因此每个用例 自己声明所需后端；后端不匹配时 SKIP
// 并写明原因（同进程顺序执行时看到的是明确的
// skip，而不是拿错后端算出来的期望值）。

#include "TVPPlatform.h"
#include <catch2/catch_test_macros.hpp>

#include "cpu_texture.h"

#include <SDL3/SDL.h>

#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "tjsCommHead.h"

#include "FrameDiagnostics.h"
#include "LayerBitmapIntf.h"
#include "LayerIntf.h"
#include "LayerManager.h"
#include "RenderManager.h"
#include "settings/Settings.h"
#include "storage/StorageIntf.h"
#include "SdlGpu.h"
#include "SysInitIntf.h"
#include "WindowImpl.h"

namespace {

    // 引擎在 SysInitIntf.cpp:53 调用 TVPInitTVPGL()；单测进程必须自己来一次，
    // 否则 tvpgl 的函数指针（TVPFillARGB、TVPCopyColor、TVPInterpStretchCopy…）
    // 全是空指针，Fill / Copy9Patch 一进去就段错误。做法与
    // sdlgpu_test.cpp:1716-1732 一致。
    extern "C" void TVPInitTVPGL();
    struct GLDispatchInit {
        GLDispatchInit() { TVPInitTVPGL(); }
    };
    GLDispatchInit gGLDispatchInit;

    // -----------------------------------------------------------------------
    // 后端选择
    // -----------------------------------------------------------------------
    enum class Backend {
        // t17：只剩真实的 GPU 管理器；软件后端与"非软件替身"已随 golden 迁移
        // 移除（非软件分支在 IsSoftware() 恒 true 后不可达）。
        Hardware,
    };

    struct VideoSubsystem {
        bool ok = false;
        VideoSubsystem() { ok = SDL_InitSubSystem(SDL_INIT_VIDEO); }
        ~VideoSubsystem() {
            if(ok)
                SDL_QuitSubSystem(SDL_INIT_VIDEO);
        }
    };

    // 后端作用域：安装设置 → （可选）注册替身 → 取全局管理器。
    // 注意：全局管理器一旦创建就固化在 RenderManager.cpp:5047 的 static
    // 里，所以
    // 后端必须在**第一次**取管理器之前确定；本对象只能在测试体最前面使用。
    struct BackendScope {
        iTVPRenderManager *Manager = nullptr;
        std::string Reason;

        bool Ensure(Backend want) {
            (void)want;
            // t17：只有真实 GPU 管理器（backend 名 "hardware"）。
            Manager = TVPGetRenderManager();
            if(!Manager) {
                Reason = "no render manager";
                return false;
            }
            const char *expected = "hardware";
            // 软件管理器的 GetName() 是 "Software"（RenderManager.cpp:3187），
            // 后端注册名是 "software"；这里按大小写不敏感比较，两边都算命中。
            const char *actual = Manager->GetName();
            const size_t n = std::strlen(expected);
            bool matches = std::strlen(actual) == n;
            for(size_t i = 0; matches && i < n; ++i)
                matches = std::tolower(static_cast<unsigned char>(actual[i])) ==
                    std::tolower(static_cast<unsigned char>(expected[i]));
            if(!matches) {
                Reason = std::string("global render manager is already '") +
                    actual + "', need '" + expected +
                    "' (run this case in its own process; ctest does)";
                return false;
            }
            return true;
        }
    };

    // -----------------------------------------------------------------------
    // 9-patch 语料
    // -----------------------------------------------------------------------
    // 13x13：1px 标记边框 + 内部图像。标记按 Copy9Patch 的解析方式布置
    // （LayerBitmapIntf.cpp:1234-1273）：
    //   顶行 x=4..8 不透明  → scale.left=4，scale.right=9（中心可拉伸宽 5）
    //   底行 x=3..9 不透明  → margin.left=2，margin.right=2
    //   左列 y=4..8 不透明  → scale.top=4，scale.bottom=9
    //   右列 y=3..9 不透明  → margin.top=2，margin.bottom=2
    constexpr tjs_int kPatchSrcSize = 13;
    constexpr tjs_int kPatchDstSize = 24;
    constexpr tjs_uint32 kPatchBorder = 0x00000000; // 标记边框：全透明
    constexpr tjs_uint32 kPatchCorner = 0xFF112233; // 内部四角
    constexpr tjs_uint32 kPatchCenter = 0xFF204060; // 内部中心
    constexpr tjs_uint32 kDestSentinel = 0xFF00FF00; // 目标初值：未被写过的位置

    // 原始 32 位写入：Copy9Patch 的标记解析与拷贝都是逐 uint32 的（它直接读
    // GetScanLine 的 uint32*），所以夹具也按原始值写/读，避免 Fill/SetPointMain
    // 里的 TVP_REVRGB 通道序把标记字节换位。
    void RawSet(iTVPBaseBitmap &bmp, tjs_int x, tjs_int y, tjs_uint32 value) {
        auto *row = static_cast<tjs_uint32 *>(
            bmp.GetScanLineForWrite(static_cast<tjs_uint>(y)));
        row[x] = value;
    }

    void RawFill(iTVPBaseBitmap &bmp, tjs_int w, tjs_int h, tjs_uint32 value) {
        for(tjs_int y = 0; y < h; ++y) {
            auto *row = static_cast<tjs_uint32 *>(
                bmp.GetScanLineForWrite(static_cast<tjs_uint>(y)));
            for(tjs_int x = 0; x < w; ++x)
                row[x] = value;
        }
    }

    void BuildPatchSource(iTVPBaseBitmap &src) {
        RawFill(src, kPatchSrcSize, kPatchSrcSize, kPatchBorder);
        for(tjs_int y = 1; y < kPatchSrcSize - 1; ++y)
            for(tjs_int x = 1; x < kPatchSrcSize - 1; ++x)
                RawSet(src, x, y, kPatchCenter);
        // 内部四角给一个不同颜色，用来分辨"哪块区域被画过"。
        const tjs_int c = 1, e = kPatchSrcSize - 2;
        RawSet(src, c, c, kPatchCorner);
        RawSet(src, e, c, kPatchCorner);
        RawSet(src, c, e, kPatchCorner);
        RawSet(src, e, e, kPatchCorner);
        // 标记边框（写在内部填充之后，避免被覆盖）。alpha=0xFF 表示"这里"。
        for(tjs_int x = 4; x <= 8; ++x)
            RawSet(src, x, 0, 0xFF000000);
        for(tjs_int x = 3; x <= 9; ++x)
            RawSet(src, x, kPatchSrcSize - 1, 0xFF000000);
        for(tjs_int y = 4; y <= 8; ++y)
            RawSet(src, 0, y, 0xFF000000);
        for(tjs_int y = 3; y <= 9; ++y)
            RawSet(src, kPatchSrcSize - 1, y, 0xFF000000);
    }

    struct PatchStats {
        int untouched = 0; // 仍是 kDestSentinel 的像素
        int drawn = 0; // 被写过的像素
        int maxXWritten = -1;
        int maxYWritten = -1;
    };

    PatchStats MeasurePatchDest(iTVPBaseBitmap &dest) {
        PatchStats stats;
        for(tjs_int y = 0; y < kPatchDstSize; ++y) {
            const auto *row = static_cast<const tjs_uint32 *>(
                dest.GetScanLine(static_cast<tjs_uint>(y)));
            for(tjs_int x = 0; x < kPatchDstSize; ++x) {
                if(row[x] == kDestSentinel) {
                    ++stats.untouched;
                } else {
                    ++stats.drawn;
                    stats.maxXWritten = x;
                    stats.maxYWritten = y;
                }
            }
        }
        return stats;
    }

    void FillDestSentinel(iTVPBaseBitmap &dest) {
        RawFill(dest, kPatchDstSize, kPatchDstSize, kDestSentinel);
    }

    // -----------------------------------------------------------------------
    // GPU 合成：把颜色在 GPU 上搬到目标纹理，并让 CPU 镜像失效。
    // 用的是 Device::CopyPixels（SdlGpu.h:384），也就是渲染管理器接管 Copy 时走
    // 的那条搬运路径（SdlGpuRenderManager.cpp:276-278）。
    // -----------------------------------------------------------------------
    struct GpuCopyRig {
        VideoSubsystem Video;
        krkr::sdl::gpu::Device *Device = nullptr;

        bool Ready(std::string &why) {
            if(!krkr::sdl::gpu::Supported()) {
                why = "no shader binary for this platform's GPU backend";
                return false;
            }
            if(!Video.ok) {
                why = std::string("SDL video subsystem unavailable: ") +
                    SDL_GetError();
                return false;
            }
            Device = krkr::sdl::gpu::AcquireSharedDevice();
            if(!Device) {
                why = "no SDL_GPU device backend: " +
                    krkr::sdl::gpu::SharedDeviceLastError();
                return false;
            }
            return true;
        }

        // 把 `srcPixel`（原始 32 位值）搬到 `dst` 的 GPU 副本，然后标记 CPU
        // 镜像失效。
        bool Compose(krkr::sdl::gpu::HybridTexture &dst, tjs_uint32 srcPixel,
                     int texSize) {
            // t17：纯 CPU 纹理（测试侧工厂），不再经软件渲染管理器。
            iTVPTexture2D *srcSoft = test_support::MakeCpuTexture(
                static_cast<unsigned>(texSize), static_cast<unsigned>(texSize),
                false);
            if(!srcSoft)
                return false;
            srcSoft->SetPoint(3, 2, srcPixel);
            krkr::sdl::gpu::HybridTexture src(*Device, srcSoft);
            srcSoft->Release();
            if(!src.EnsureGpu() || !dst.EnsureGpu())
                return false;
            if(!Device->CopyPixels(*dst.Gpu(), *src.Gpu()))
                return false;
            dst.MarkGpuModified(); // CPU 镜像从此失效，下一次读要物化
            return true;
        }
    };

    iTVPTexture2D *NewCpuTexture(int w, int h) {
        return test_support::MakeCpuTexture(static_cast<unsigned>(w),
                                            static_cast<unsigned>(h), false);
    }

    // 设置进程环境变量：开关在管理器构造时读取（EnvSwitch.h），所以必须在
    // 第一次取管理器之前设好。
    void SetEnv(const char *name, const char *value) {
#if defined(TVP_PLATFORM_WINDOWS)
        _putenv_s(name, value ? value : "");
#else
        if(value)
            setenv(name, value, 1);
        else
            unsetenv(name);
#endif
    }

} // namespace

// ---------------------------------------------------------------------------
// getPixel：CPU 权威路径与 GPU 合成路径取同一像素，今天两者相等。
//
// CPU 侧用的是脚本 `Bitmap` 的真实类型
// tTVPBaseBitmap（BitmapIntf.cpp:41），它的
// 纹理来自软件管理器（LayerBitmapIntf.cpp:4798-4800），所以 getPixel 直接读 CPU
// 像素；GPU 侧先让 Device 把同一颜色搬进双驻留纹理、标记 CPU
// 镜像失效，再用同一个 GetPoint 取值——HybridTexture::GetPoint 会先
// EnsureCpu()（SdlGpu.h:269-272）。
// ---------------------------------------------------------------------------
TEST_CASE("getPixel keeps the CPU-authoritative and GPU-composed pixel equal",
          "[semantics][pixel]") {
    constexpr tjs_uint32 kScriptColor = 0x003366CC; // Bitmap.setPixel 的入参
    constexpr tjs_int kX = 3, kY = 2, kSize = 8;

    // 1) CPU 权威：script Bitmap 的对象类型。
    tTVPBaseBitmap cpu(kSize, kSize, 32);
    cpu.Fill(tTVPRect(0, 0, kSize, kSize), 0xFF000000u);
    cpu.SetPointMain(kX, kY, TVPToActualColor(kScriptColor));
    const tjs_uint32 cpuPixel = cpu.GetPoint(kX, kY);
    const tjs_uint32 cpuScriptPixel = TVPFromActualColor(cpuPixel & 0xffffff);
    std::fprintf(stderr,
                 "[pixel-authority] getPixel cpu raw=0x%08x script=0x%06x\n",
                 cpuPixel, cpuScriptPixel);

    // 记的是今天的实际取值，不是"应该"取值：
    //   * 原始像素 0xFFCC6633 —— SetPointMain 内部对入参做 TVP_REVRGB
    //     （LayerBitmapIntf.cpp:206），所以 0x3366CC 存成 0xCC6633；
    //   * 脚本 getPixel 回给脚本的是 0xCC6633，与 setPixel 的入参 0x3366CC
    //     差一个 R/B 交换：tTJSNI_Bitmap::GetPixel 只做 TVPFromActualColor
    //     （LayerImpl.cpp:33-36，恒等）没有再换回来。这是脚本可见的现状，
    //     与 IsSoftware() 无关，登记在这里免得以后误以为是回归。
    CHECK(cpuPixel == 0xFFCC6633u);
    CHECK(cpuScriptPixel == 0x00CC6633u);

    // 2) GPU 合成路径。
    GpuCopyRig rig;
    std::string why;
    if(!rig.Ready(why))
        SKIP(why);

    iTVPTexture2D *dstSoft = NewCpuTexture(kSize, kSize);
    REQUIRE(dstSoft != nullptr);
    krkr::sdl::gpu::HybridTexture dst(*rig.Device, dstSoft);
    dstSoft->Release();

    REQUIRE(rig.Compose(dst, cpuPixel, kSize));
    const tjs_uint32 gpuPixel = dst.GetPoint(kX, kY);
    std::fprintf(stderr,
                 "[pixel-authority] getPixel gpu raw=0x%08x (after GPU copy + "
                 "CPU mirror "
                 "invalidation)\n",
                 gpuPixel);

    // G7: 两条路径取值相等是今天的事实（2026-12-12 实测两侧都是 0xFFCC6633）；
    // 任何把合成改到 GPU 权威模型的改动都必须让这一条继续成立，否则脚本
    // getPixel 会看到不同的像素。
    CHECK(gpuPixel == cpuPixel);
}

// ---------------------------------------------------------------------------
// Layer.mainImageBuffer*：脚本读的是**图层纹理**的 CPU 侧，不是另一份拷贝。
//
// 脚本的三个属性走同一条链路：tTJSNI_BaseLayer::GetMainImagePixelBuffer*
// （LayerIntf.cpp:2996-3015）→ MainImage->GetScanLine*(0)。hardware
// 后端下图层的 纹理是双驻留的 HybridTexture（tTVPBaseTexture
// 用全局管理器，LayerBitmapIntf.cpp: 4809），GPU 副本参与绘制、CPU
// 镜像是权威副本。
//
// 本用例走默认配置（KRKR2_GPU_COPY 未开）：1:1 的 Copy 绘制由软件回退完成，写入
// 直接落在 CPU 镜像上，所以"读到的 == 合成的"是确定的。GPU 真接管之后的读法见
// 下一个用例（只记录现状，不做像素断言）。
// ---------------------------------------------------------------------------
TEST_CASE("Layer.mainImageBuffer reads the composed pixel through the layer "
          "texture",
          "[semantics][mainImage]") {
    constexpr tjs_int kSize = 24;
    constexpr tjs_int kX = 5, kY = 5;
    constexpr tjs_uint32 kInitial = 0x00000000; // 夹具先把 CPU 侧清成透明黑
    constexpr tjs_uint32 kComposed = 0xFF00CC66; // 合成进去的颜色
    constexpr tjs_uint32 kWritten = 0xFF0000FF; // 直接写 CPU 缓冲的颜色

    VideoSubsystem video;
    BackendScope backend;
    if(!backend.Ensure(Backend::Hardware))
        SKIP(backend.Reason);
    // 结构前提：hardware 后端必须真的在 GPU 上合成，图层纹理才是
    // HybridTexture。
    // 没有设备时后端落回软件合成（IsGpuComposited()==false），如实跳过，不把
    // "这台机器没有 GPU"当成缺陷。
    if(!backend.Manager->IsGpuComposited())
        SKIP("hardware backend reports no GPU compositing on this platform");

    // 图层纹理换成硬件管理器的双驻留纹理：脚本可见的 mainImageBuffer* 就是它的
    // CPU 侧。用公开成员 MainImage（LayerIntf.h:419），不走
    // GetMainImage()——后者 会先 ApplyFont() 拉进字体光栅器，与本夹具无关。
    tTJSNI_BaseLayer layer; // 构造即分配默认图（32x32），不需要 TJS 上下文
    REQUIRE(layer.MainImage != nullptr);
    iTVPTexture2D *tex = backend.Manager->CreateTexture2D(
        nullptr, 0, kSize, kSize, TVPTextureFormat::RGBA);
    REQUIRE(tex != nullptr);
    layer.MainImage->AssignTexture(tex);
    tex->Release(); // 之后由图层持有唯一引用

    auto *hybrid = dynamic_cast<krkr::sdl::gpu::HybridTexture *>(
        layer.MainImage->GetTexture());
    // 结构事实：hardware 下图层的像素对象就是双驻留纹理（GPU 副本 + CPU
    // 镜像）。没有拿到 SDL_GPU 设备时 Wrap() 只返回软件纹理（CI 的 Linux
    // runner 就是这种情况），这台机器无法验证该结构，如实跳过。
    if(hybrid == nullptr)
        SKIP("no SDL_GPU device on this host: layer texture is not a "
             "HybridTexture");
    REQUIRE(hybrid->EnsureGpu());

    // 初值清成透明黑，走脚本同一个属性（mainImageBufferForWrite）。
    {
        const tjs_int pitch = layer.GetMainImagePixelBufferPitch();
        REQUIRE(pitch == kSize * 4);
        auto *writable =
            static_cast<tjs_uint8 *>(layer.GetMainImagePixelBufferForWrite());
        REQUIRE(writable != nullptr);
        for(tjs_int y = 0; y < kSize; ++y)
            std::memset(writable + static_cast<size_t>(y) * pitch, 0,
                        static_cast<size_t>(kSize) * 4u);
    }

    // 合成前：脚本看到的 CPU 缓冲是初值。
    const auto *before =
        static_cast<const tjs_uint32 *>(layer.GetMainImagePixelBuffer());
    REQUIRE(before != nullptr);
    const tjs_int pitch = layer.GetMainImagePixelBufferPitch();
    REQUIRE(pitch == kSize * 4);
    const tjs_uint32 beforePixel = before[kY * kSize + kX];
    CHECK(beforePixel == kInitial);

    // 合成：把 kComposed 铺进源纹理，再由渲染管理器 Copy 进图层纹理。
    iTVPTexture2D *srcTex = backend.Manager->CreateTexture2D(
        nullptr, 0, kSize, kSize, TVPTextureFormat::RGBA);
    REQUIRE(srcTex != nullptr);
    for(tjs_int y = 0; y < kSize; ++y) {
        auto *row = static_cast<tjs_uint32 *>(
            srcTex->GetScanLineForWrite(static_cast<tjs_uint>(y)));
        for(tjs_int x = 0; x < kSize; ++x)
            row[x] = kComposed;
    }
    iTVPRenderMethod *method = backend.Manager->GetRenderMethod("Copy");
    REQUIRE(method != nullptr);
    const int opaId = method->EnumParameterID("opacity");
    if(opaId >= 0)
        method->SetParameterOpa(opaId, 255);
    const tTVPRect rect(0, 0, kSize, kSize);
    tRenderTexRectArray::Element srcElem(srcTex, rect);
    tRenderTexRectArray textures(&srcElem, 1);
    backend.Manager->OperateRect(method, layer.MainImage->GetTexture(),
                                 layer.MainImage->GetTexture(), rect, textures);
    srcTex->Release();

    // 读三个属性：mainImageBuffer / mainImageBufferPitch /
    // mainImageBufferForWrite。
    const auto *after =
        static_cast<const tjs_uint32 *>(layer.GetMainImagePixelBuffer());
    REQUIRE(after != nullptr);
    const tjs_uint32 composedPixel = after[kY * kSize + kX];
    std::fprintf(
        stderr,
        "[pixel-authority] mainImageBuffer before=0x%08x composed=0x%08x "
        "pitch=%d\n",
        beforePixel, composedPixel, pitch);
    // G7: 脚本读到的就是合成结果（默认配置下合成写在 CPU 镜像上）。
    CHECK(composedPixel == kComposed);
    CHECK(composedPixel != beforePixel);
    CHECK(layer.GetMainImagePixelBufferPitch() == pitch);

    // 反方向：脚本写 mainImageBufferForWrite，再读回来应与写入值一致。
    auto *writable =
        static_cast<tjs_uint32 *>(layer.GetMainImagePixelBufferForWrite());
    REQUIRE(writable != nullptr);
    writable[kY * kSize + kX] = kWritten;
    const tjs_uint32 writtenBack = static_cast<const tjs_uint32 *>(
        layer.GetMainImagePixelBuffer())[kY * kSize + kX];
    std::fprintf(stderr,
                 "[pixel-authority] mainImageBufferForWrite wrote=0x%08x "
                 "read=0x%08x\n",
                 kWritten, writtenBack);
    CHECK(writtenBack == kWritten);
}

// ---------------------------------------------------------------------------
// Layer.mainImageBuffer*（GPU 真接管之后的时序）：只记录现状，不做像素断言。
//
// G7: 这是"GPU 刚合成、CPU 镜像可能过期"的那个态。2026-12-12 实测：
// HybridTexture 的 CPU 镜像是按需物化的（EnsureCpu→SyncToSoftware→Texture::
// Download），而 KRKR2_GPU_COPY=1 下由 Device
// 侧写进纹理后，读回来的是**未初始化 内存**（MSVC debug 填充值
// 0xCDCDCDCD），不是合成结果。也就是说脚本读 mainImageBuffer 与 getPixel
// 都能拿到指针且不崩，但内容与 GPU 合成无关—— 这条回读链（Texture::Download 的
// transfer buffer/usage）属 G6 收敛范围， 归 renderer
// 侧；本夹具只把现象钉成可复现的观测，等 G6 修好再把断言补成 pixel ==
// composed。
// ---------------------------------------------------------------------------
TEST_CASE("Layer.mainImageBuffer after a real GPU take-over is recorded as-is",
          "[semantics][mainImage]") {
    constexpr tjs_int kSize = 16;
    constexpr tjs_uint32 kComposed = 0xFF8000FF;

    SetEnv("KRKR2_GPU_COPY", "1");
    // 让引擎打出 `[gpu] 接管 Copy…`：本用例靠它自证"这一笔真的在 GPU 上合成"，
    // 而不是软件回退（C5 口径）。
    SetEnv("KRKR2_GPU_STATS", "1");
    VideoSubsystem video;
    BackendScope backend;
    if(!backend.Ensure(Backend::Hardware))
        SKIP(backend.Reason);
    // 结构前提：hardware 后端必须真的在 GPU 上合成，图层纹理才是
    // HybridTexture。
    // 没有设备时后端落回软件合成（IsGpuComposited()==false），如实跳过，不把
    // "这台机器没有 GPU"当成缺陷。
    if(!backend.Manager->IsGpuComposited())
        SKIP("hardware backend reports no GPU compositing on this platform");

    tTJSNI_BaseLayer layer;
    iTVPTexture2D *tex = backend.Manager->CreateTexture2D(
        nullptr, 0, kSize, kSize, TVPTextureFormat::RGBA);
    REQUIRE(tex != nullptr);
    layer.MainImage->AssignTexture(tex);
    tex->Release();
    auto *hybrid = dynamic_cast<krkr::sdl::gpu::HybridTexture *>(
        layer.MainImage->GetTexture());
    if(hybrid == nullptr)
        SKIP("no SDL_GPU device on this host: layer texture is not a "
             "HybridTexture");
    REQUIRE(hybrid->EnsureGpu());

    iTVPTexture2D *srcTex = backend.Manager->CreateTexture2D(
        nullptr, 0, kSize, kSize, TVPTextureFormat::RGBA);
    REQUIRE(srcTex != nullptr);
    for(tjs_int y = 0; y < kSize; ++y) {
        auto *row = static_cast<tjs_uint32 *>(
            srcTex->GetScanLineForWrite(static_cast<tjs_uint>(y)));
        for(tjs_int x = 0; x < kSize; ++x)
            row[x] = kComposed;
    }
    iTVPRenderMethod *method = backend.Manager->GetRenderMethod("Copy");
    REQUIRE(method != nullptr);
    const int opaId = method->EnumParameterID("opacity");
    if(opaId >= 0)
        method->SetParameterOpa(opaId, 255);
    const tTVPRect rect(0, 0, kSize, kSize);
    tRenderTexRectArray::Element srcElem(srcTex, rect);
    tRenderTexRectArray textures(&srcElem, 1);
    backend.Manager->OperateRect(method, layer.MainImage->GetTexture(),
                                 layer.MainImage->GetTexture(), rect, textures);
    srcTex->Release();

    const auto *row =
        static_cast<const tjs_uint32 *>(layer.GetMainImagePixelBuffer());
    REQUIRE(row != nullptr);
    const tjs_uint32 pixel = row[8 * (kSize) + 8];
    std::fprintf(stderr,
                 "[pixel-authority] mainImageBuffer after GPU take-over "
                 "(GPU_COPY=1): pixel=0x%08x expected=0x%08x\n",
                 pixel, kComposed);
    // G7: 这条就是"GPU 刚合成、CPU 镜像可能过期"的时序——纹理被 GPU 写过之后，
    // 脚本读 mainImageBuffer 会在读路径上整幅物化（Texture::Download 回读），
    // 2026-12-12 实测读到 0xFF8000FF，与合成值一致。G6 收敛传输之后仍必须成立。
    CHECK(pixel == kComposed);
    CHECK(layer.GetMainImagePixelBufferPitch() == kSize * 4);
}

// ---------------------------------------------------------------------------
// copy9Patch（真实 hardware 后端）：仍然走 CPU 分支。
//
// t17：GPU 管理器的 IsSoftware() 恒 true（CPU 镜像权威），所以 Copy9Patch 走
// CPU 分支；旧"半成品非软件分支"在真实后端不可达，其替身用例已随 golden 迁移
// 删除。这条用例继续钉住"远端 9 区全画满 + margin=2,2,2,2"。
// ---------------------------------------------------------------------------
TEST_CASE("copy9Patch still takes the CPU branch on the hardware backend "
          "(IsSoftware forwards)",
          "[semantics][9Patch]") {
    VideoSubsystem video; // hardware 管理器的构造与设备探测需要视频子系统
    BackendScope backend;
    if(!backend.Ensure(Backend::Hardware))
        SKIP(backend.Reason);
    // t17：GPU 管理器 IsSoftware() 恒 true（不再转发软件管理器）。
    CHECK(backend.Manager->IsSoftware());

    tTVPBaseTexture src(kPatchSrcSize, kPatchSrcSize, 32);
    BuildPatchSource(src);
    tTVPBaseTexture dest(kPatchDstSize, kPatchDstSize, 32);
    FillDestSentinel(dest);

    tTVPRect margin(-1, -1, -1, -1);
    const bool updated = dest.Copy9Patch(&src, margin);
    const PatchStats stats = MeasurePatchDest(dest);

    std::fprintf(stderr,
                 "[pixel-authority] copy9Patch hardware updated=%d "
                 "margin=(%d,%d,%d,%d) drawn=%d untouched=%d\n",
                 int(updated), margin.left, margin.top, margin.right,
                 margin.bottom, stats.drawn, stats.untouched);

    CHECK(updated == true);
    CHECK(margin.left == 2);
    CHECK(margin.top == 2);
    CHECK(margin.right == 2);
    CHECK(margin.bottom == 2);
    CHECK(stats.untouched == 0);
}

TEST_CASE("Dense window composition preserves holes and off-origin bounds",
          "[semantics][window][composition]") {
    // LayerManager 首次查询命令行会经 TVPGetAppPath 读取项目目录。
    // 本测试不启动宿主，先给它一个可转为系统路径的文件目录。
    auto path = std::filesystem::temp_directory_path().generic_u8string();
    if(path.back() != '/')
        path.push_back('/');
    TVPProjectDir = TVPNormalizeStorageName(ttstr(path.c_str()));
    VideoSubsystem video;
    BackendScope backend;
    if(!backend.Ensure(Backend::Hardware))
        SKIP(backend.Reason);
    if(!backend.Manager->IsGpuComposited())
        SKIP("hardware backend reports no GPU compositing on this platform");

    // 直接接入窗口的图层树，无需创建宿主窗口。子层按声明的逆序脱离父层。
    struct Layer : tTJSNI_BaseLayer {
        ~Layer() override { Invalidate(); }
    };
    tTJSNI_Window window;
    Layer root, group;
    std::array<Layer, 8> leaves;
    constexpr int w = 120, h = 80;
    const tTVPRect full(0, 0, w, h);
    const auto attach = [&](Layer &layer, Layer *parent, tjs_uint32 color) {
        REQUIRE(TJS_SUCCEEDED(layer.ConstructResolvedTreeOwnerLike_0x800438(
            &window, parent, nullptr, tTJSVariantClosure(nullptr, nullptr))));
        layer.SetSize(w, h);
        layer.SetImageSize(w, h);
        RawFill(*layer.MainImage, w, h, color);
        layer.SetVisible(true);
    };
    attach(root, nullptr, 0xFF162534u);
    attach(group, &root, 0x413B2C1Du);
    group.SetOpacity(179);
    for(int i = 0; i < static_cast<int>(leaves.size()); ++i) {
        auto &leaf = leaves[i];
        attach(leaf, &group, 0x90504030u + i * 0x000B0802u);
        leaf.SetPosition(i * 3, -i);
        leaf.SetOpacity(128 + i * 13);
    }

    auto *manager = root.GetManager();
    REQUIRE(manager);
    auto &region = manager->GetUpdateRegionForCompletion();
    auto *target = manager->GetOrCreateDrawBuffer();
    REQUIRE(target);
    const auto complete = [&] {
        struct Metrics {
            krkr::render_metrics::Counters counters;
            krkr::render_metrics::Counters *saved =
                krkr::render_metrics::current;
            Metrics() { krkr::render_metrics::current = &counters; }
            ~Metrics() { krkr::render_metrics::current = saved; }
        } metrics;
        {
            krkr::sdl::gpu::DrawBatchScope batch;
            manager->UpdateToDrawDevice();
        }
        REQUIRE(region.GetCount() == 0);
        return metrics.counters.layers.draws;
    };
    constexpr tjs_uint32 sentinel = 0x59112233u;
    for(bool holdAlpha : { false, true }) {
        CAPTURE(holdAlpha);
        manager->SetHoldAlpha(holdAlpha);
        RawFill(*target, w, h, sentinel);
        region.Clear();
        region.Or(full);
        const unsigned fullDraws = complete();
        REQUIRE(fullDraws >= 2 + leaves.size());
        std::vector<tjs_uint32> reference(w * h);
        // 按整行读镜像。逐点请求会对每个未同步像素分别等待 GPU。
        for(int y = 0; y < h; ++y)
            std::memcpy(reference.data() + y * w, target->GetScanLine(y),
                        w * sizeof(tjs_uint32));
        REQUIRE(reference[(h / 2) * w + w / 2] != sentinel);

        // 三个等高内孔将更新区切成六块。孔宽之和为包围盒宽的一半，
        // 孔高为包围盒高的一半时，覆盖率恰好 75%。多挖一行测试回退。
        const auto check = [&](const tTVPRect &bounds, int extra, bool cached) {
            CAPTURE(bounds.left, bounds.top, extra, cached);
            group.SetCached(cached);
            RawFill(*target, w, h, sentinel);
            region.Clear();
            const int span = bounds.get_width() / 3;
            const int top = bounds.top + bounds.get_height() / 4;
            const int bottom = bounds.bottom - bounds.get_height() / 4 + extra;
            region.Or(bounds);
            for(int i = 0; i < 3; ++i) {
                const int x = bounds.left + i * span + span / 4;
                region.Sub(tTVPRect(x, top, x + span / 2, bottom));
            }
            REQUIRE(region.GetCount() == 6);
            const unsigned draws = complete();
            if(krkr::sdl::EnvSwitchEnabled("KRKR2_WINDOW_DENSE", true)) {
                if(cached || extra)
                    CHECK(draws > fullDraws);
                else
                    CHECK(draws == fullDraws);
            }
            for(int y = 0; y < h; ++y) {
                const auto *row =
                    static_cast<const tjs_uint32 *>(target->GetScanLine(y));
                for(int x = 0; x < w; ++x) {
                    const int offset = (x - bounds.left) % span;
                    const bool hole = y >= top && y < bottom &&
                        offset >= span / 4 && offset < 3 * span / 4;
                    const bool dirty = !hole && x >= bounds.left &&
                        x < bounds.right && y >= bounds.top &&
                        y < bounds.bottom;
                    const auto expected =
                        dirty ? reference[y * w + x] : sentinel;
                    const auto actual = row[x];
                    if(actual != expected) {
                        CAPTURE(x, y, dirty);
                        REQUIRE(actual == expected);
                    }
                }
            }
            group.SetCached(false);
        };
        const tTVPRect local(11, 7, 107, 71);
        check(full, 0, false);
        check(local, 0, false);
        check(local, 1, false);
        check(local, 0, true);
    }
}

// ---------------------------------------------------------------------------
// 共享纹理的 CPU 写作用域必须先独立（copy-on-write）。
//
// 图形缓存命中和 Layer/Bitmap 之间会共享同一张纹理；tTVPMainImageWriteScope
// 是插件（shrinkCopy、layerExRaster 等）整层写 CPU 镜像的入口，必须像
// GetScanLineForWrite 一样先 Independ，否则会把共享纹理（以及缓存里的图）
// 一起改写。这里用两个图层共享一张纹理，通过 A 的写作用域写入，验证 B 和
// 原始纹理保持原值。
// ---------------------------------------------------------------------------
TEST_CASE(
    "tTVPMainImageWriteScope severs a shared layer texture before writing",
    "[semantics][mainImage]") {
    constexpr tjs_int kSize = 8;
    constexpr tjs_uint32 kInitial = 0x11223344u;
    constexpr tjs_uint32 kWritten = 0xAABBCCDDu;

    VideoSubsystem video;
    BackendScope backend;
    if(!backend.Ensure(Backend::Hardware))
        SKIP(backend.Reason);
    if(!backend.Manager->IsGpuComposited())
        SKIP("hardware backend reports no GPU compositing on this platform");

    tTJSNI_BaseLayer layerA;
    tTJSNI_BaseLayer layerB;
    REQUIRE(layerA.MainImage != nullptr);
    REQUIRE(layerB.MainImage != nullptr);

    iTVPTexture2D *tex = backend.Manager->CreateTexture2D(
        nullptr, 0, kSize, kSize, TVPTextureFormat::RGBA);
    REQUIRE(tex != nullptr);
    auto *hybrid = dynamic_cast<krkr::sdl::gpu::HybridTexture *>(tex);
    if(hybrid == nullptr) {
        tex->Release();
        SKIP("no SDL_GPU device on this host: texture is not a HybridTexture");
    }
    // 填初值，并确保纹理有 CPU 镜像。
    for(tjs_int y = 0; y < kSize; ++y) {
        auto *row = static_cast<tjs_uint32 *>(
            tex->GetScanLineForWrite(static_cast<tjs_uint>(y)));
        for(tjs_int x = 0; x < kSize; ++x)
            row[x] = kInitial;
    }
    REQUIRE(hybrid->EnsureGpu());

    layerA.MainImage->AssignTexture(tex);
    layerB.MainImage->AssignTexture(tex);
    tex->Release(); // 两个图层各持一份引用，仍共享同一纹理
    REQUIRE(layerA.MainImage->GetTexture() == layerB.MainImage->GetTexture());

    {
        tTVPMainImageWriteScope scope(&layerA, tTVPRect(0, 0, 1, 1), false);
        REQUIRE(scope.Buffer != nullptr);
        auto *p = static_cast<tjs_uint32 *>(scope.Buffer);
        p[0] = kWritten;
    }

    CHECK(layerA.MainImage->GetTexture() != layerB.MainImage->GetTexture());
    const auto *a =
        static_cast<const tjs_uint32 *>(layerA.GetMainImagePixelBuffer());
    const auto *b =
        static_cast<const tjs_uint32 *>(layerB.GetMainImagePixelBuffer());
    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    CHECK(a[0] == kWritten);
    CHECK(a[1] == kInitial); // 独立时复制了原内容，而不是新建空白纹理
    CHECK(b[0] == kInitial);
}
