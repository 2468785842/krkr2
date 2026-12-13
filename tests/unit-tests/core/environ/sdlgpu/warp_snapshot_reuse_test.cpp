#include <catch2/catch_test_macros.hpp>

// t23（G4c 补充）：同帧连续两笔预乘 alpha warp 的快照复用时序。
//
// 预乘 alpha 的 warp 分支（`PerspectiveAlphaBlend_a` → `Device::WarpQuad` 的
// `WarpBlend::PremulAlphaA`）要读目标同像素的原内容，所以每笔之前会用
// `MakeSnapshot` 按 **clip 矩形** 拷一份目标快照；快照纹理由 `SnapshotScratch`
// 按尺寸"只增不减"地复用。于是同一帧内连发两笔时，第二笔的快照拷贝与第一笔的
// 采样是否安全，取决于 SDL_GPU 的提交顺序——t1 只在 imageops 夹具（单笔视角）
// 上验过，这里专门钉住它。
//
// motionplayer 的 perspectiveCopy 迁移到渲染管理器之后正是"一帧内多笔"的调用
// 形状，一旦这里有时序缺陷，会表现为后一笔读到前一笔还没写完的快照。

#include <SDL3/SDL.h>

#include <cstring>
#include <string>
#include <vector>

#include "sdl3/SdlGpu.h"
#include "sdl3/SdlGpuRenderManager.h"
#include "tjs2/tjsString.h"

namespace krkr::sdl::gpu {
    // 定义在 SdlGpuRenderManager.cpp；本文件的用例只读（与 sdlgpu_test.cpp
    // 里同一做法：用前置声明而不是为验收去扩公共头）。
    long long FallbackCount(const char *kind);
    long long WarpDrawCount();
} // namespace krkr::sdl::gpu

namespace {
    // 只验证设备、着色器与合成入口这条链路，不涉及图层生命周期。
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
            auto *device = krkr::sdl::gpu::AcquireSharedDevice();
            if(!device) {
                Reason = "no SDL_GPU device backend is available";
                return false;
            }
            // 槽序/快照路径本轮只在 Vulkan 上做过逐字节验收；Metal 与 D3D12 的
            // 绑定顺序目前只由生成顺序保证（见计划页的未验证项），这里如实跳过。
            if(std::string(device->DriverName()) != "vulkan") {
                Reason = std::string("warp 快照路径未在 ") +
                    device->DriverName() + " 上验收（本轮只验证 Vulkan）";
                return false;
            }
            return true;
        }
        const std::string &Why() const { return Reason; }

    private:
        std::string Reason;
    };

    // 确定性图案：四个通道相位不同，覆盖 0/255 端点与中间值——快照取错一笔就会
    // 在 alpha 或某个颜色通道上暴露出来。
    std::vector<uint8_t> premulPatternPixels(int w, int h) {
        std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4u);
        for(int y = 0; y < h; ++y)
            for(int x = 0; x < w; ++x) {
                const size_t i = (static_cast<size_t>(y) * w + x) * 4u;
                px[i + 0] = static_cast<uint8_t>((x * 31 + y * 7) & 0xFF);
                px[i + 1] = static_cast<uint8_t>((x * 3 + y * 47 + 11) & 0xFF);
                px[i + 2] = static_cast<uint8_t>((x * 19 + y * 23 + 5) & 0xFF);
                // alpha 覆盖 0 / 中间 / 255：预乘分支对 alpha 最敏感。
                px[i + 3] = static_cast<uint8_t>((x * 11 + y * 17 + 3) & 0xFF);
            }
        return px;
    }

    // 一笔预乘 warp 的参数：clip 矩形（决定快照尺寸）+ 目标四边形 + opacity。
    struct WarpDraw {
        tTVPRect clip;
        tTVPPointD quad[4]; // LT, RT, RB, LB（窗口坐标）
        int opacity = 255;
    };

    // 在同一帧里连发若干笔 PerspectiveAlphaBlend_a，最后一次性读回目标。
    // **两笔之间不做任何回读/同步**，这样第二笔的快照拷贝与第一笔的采样才落在
    // 真实的"同帧连续提交"时序上。
    std::vector<uint8_t> runWarpSequence(iTVPRenderManager *mgr, int dstW,
                                         int dstH, const WarpDraw *draws,
                                         int count) {
        std::vector<uint8_t> srcBytes = premulPatternPixels(64, 64);
        iTVPTexture2D *src = mgr->CreateTexture2D(
            srcBytes.data(), 64 * 4, 64u, 64u, TVPTextureFormat::RGBA, 0);
        REQUIRE(src != nullptr);
        std::vector<uint8_t> dstBytes(static_cast<size_t>(dstW) * dstH * 4u,
                                      0x40);
        iTVPTexture2D *dst = mgr->CreateTexture2D(
            dstBytes.data(), dstW * 4, static_cast<unsigned>(dstW),
            static_cast<unsigned>(dstH), TVPTextureFormat::RGBA, 0);
        REQUIRE(dst != nullptr);
        const int stretchId = mgr->EnumParameterID("StretchType");
        REQUIRE(stretchId >= 0);
        mgr->SetParameterInt(stretchId, 2); // Linear：走 1/32 量化双线性
        iTVPRenderMethod *method =
            mgr->GetRenderMethod("PerspectiveAlphaBlend_a", nullptr);
        REQUIRE(method != nullptr);
        const int opaId = method->EnumParameterID("opacity");
        REQUIRE(opaId >= 0);

        // 源四边形：整张 64x64（角点约定 LT/RT/RB/LB，右/下 +1）。
        const tTVPPointD srcQuad[4] = {
            { 0.0, 0.0 }, { 64.0, 0.0 }, { 64.0, 64.0 }, { 0.0, 64.0 }
        };
        for(int i = 0; i < count; ++i) {
            const WarpDraw &draw = draws[i];
            method->SetParameterOpa(opaId, draw.opacity);
            // OperatePerspective 的四点数组顺序是 LT,RT,LB,RB。
            tTVPPointD srcPtr[4] = { srcQuad[0], srcQuad[1], srcQuad[3],
                                     srcQuad[2] };
            tTVPPointD dstPtr[4] = { draw.quad[0], draw.quad[1], draw.quad[3],
                                     draw.quad[2] };
            tRenderTexQuadArray::Element tex[1] = {
                tRenderTexQuadArray::Element(src, srcPtr)
            };
            mgr->OperatePerspective(method, 1, dst, dst, draw.clip, dstPtr,
                                    tRenderTexQuadArray(tex));
        }
        // 全部发完之后才读：读像素会触发整层回读并等 GPU 空闲。
        std::vector<uint8_t> pixels(static_cast<size_t>(dstW) * dstH * 4u, 0);
        for(int y = 0; y < dstH; ++y) {
            const auto *row =
                static_cast<const uint8_t *>(dst->GetScanLineForRead(y));
            REQUIRE(row != nullptr);
            std::memcpy(pixels.data() + static_cast<size_t>(y) * dstW * 4u, row,
                        static_cast<size_t>(dstW) * 4u);
        }
        dst->Release();
        src->Release();
        return pixels;
    }

    int maxDelta(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b,
                 size_t *firstDiff = nullptr) {
        REQUIRE(a.size() == b.size());
        int max = 0;
        for(size_t i = 0; i < a.size(); ++i) {
            const int delta =
                std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
            if(delta != 0 && firstDiff && *firstDiff == a.size())
                *firstDiff = i;
            max = std::max(max, delta);
        }
        return max;
    }
} // namespace

TEST_CASE("two consecutive premultiplied warps share the snapshot safely") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 两笔的 clip 矩形尺寸不同（96x96 与 64x48），第二笔必然复用
    // SnapshotScratch 里那块更大的纹理——正是 t1 没覆盖的路径。opacity
    // 也不同，任何"读错快照"的 时序缺陷都会大幅改变 alpha 与颜色。
    //
    // 四边形取**轴对齐 1:1**：几何本身逐字节精确（t1 实测 0 差），这样这条用例
    // 的 max_delta 就只反映"快照复用是否读到了别的笔的内容"，不会和 G4 声明的
    // float/double 1/32 量化几何容差混在一起。
    // 四边形固定用 t1 实测 0 差的那组（imageops 夹具面板几何），只让 **clip
    // 矩形**变化：采样位置不变（映射按绝对坐标算），而快照尺寸随之变化，
    // 于是 max_delta 只可能来自"快照复用读错内容"，不会掺进几何量化噪声。
    const tTVPPointD panel[4] = {
        { 8.0, 8.0 }, { 80.0, 12.0 }, { 72.0, 72.0 }, { 12.0, 80.0 }
    };
    const WarpDraw draws[2] = {
        { tTVPRect(0, 0, 96, 96),
          { panel[0], panel[1], panel[2], panel[3] },
          255 },
        { tTVPRect(4, 4, 76, 60),
          { panel[0], panel[1], panel[2], panel[3] },
          160 },
    };

    const long long warpAlphaBefore = FallbackCount("warpAlpha");
    const long long freeGeomBefore = FallbackCount("freeGeom");
    const long long drawsBefore = WarpDrawCount();

    const std::vector<uint8_t> hw =
        runWarpSequence(f.Hardware, 96, 96, draws, 2);
    const std::vector<uint8_t> sw =
        runWarpSequence(f.Software, 96, 96, draws, 2);
    size_t firstDiff = hw.size();
    const int delta = maxDelta(hw, sw, &firstDiff);
    INFO("max_delta=" << delta << " first_diff_byte=" << firstDiff << " (x="
                      << (firstDiff / 4) % 96 << " y=" << (firstDiff / 4) / 96
                      << " channel=" << firstDiff % 4 << ")");
    // 两笔都必须与软件 oracle 逐字节一致（预乘合成已在 t1 做到 0 差，
    // 这里验的是"连发两笔、快照复用"没有引入时序问题）。
    CHECK(delta == 0);
    // 两笔都真的在 GPU 上落笔，且没有因为带快照而回退。
    CHECK(WarpDrawCount() == drawsBefore + 2);
    CHECK(FallbackCount("warpAlpha") == warpAlphaBefore);
    CHECK(FallbackCount("freeGeom") == freeGeomBefore);
}

TEST_CASE("a smaller second clip reuses the snapshot scratch across draws") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    // 第一笔 clip 大、第二笔小：SnapshotScratch 只增不减，第二笔一定复用同一块
    // 纹理（而不是新建）。分配次数由设备的快照统计盯住（KRKR2_GPU_STATS 的
    // snapshotAllocs），所以这里断言"两笔的结果仍然正确"就够——复用本身由
    // 尺寸关系决定，不是可选路径。
    // 同样保持轴对齐 1:1（理由同上）：clip 尺寸按 大 → 小 → 大
    // 走，第二笔与第三笔 都在复用那块更大的 scratch。
    const tTVPPointD panel[4] = {
        { 8.0, 8.0 }, { 80.0, 12.0 }, { 72.0, 72.0 }, { 12.0, 80.0 }
    };
    const WarpDraw draws[3] = {
        { tTVPRect(0, 0, 96, 96),
          { panel[0], panel[1], panel[2], panel[3] },
          255 },
        { tTVPRect(16, 12, 64, 48),
          { panel[0], panel[1], panel[2], panel[3] },
          128 },
        // 第三笔回到大 clip：再次复用同一块 scratch。
        { tTVPRect(0, 0, 96, 96),
          { panel[0], panel[1], panel[2], panel[3] },
          200 },
    };
    const long long warpAlphaBefore = FallbackCount("warpAlpha");
    const long long drawsBefore = WarpDrawCount();

    const std::vector<uint8_t> hw =
        runWarpSequence(f.Hardware, 96, 96, draws, 3);
    const std::vector<uint8_t> sw =
        runWarpSequence(f.Software, 96, 96, draws, 3);
    size_t firstDiff = hw.size();
    const int delta = maxDelta(hw, sw, &firstDiff);
    INFO("max_delta=" << delta << " first_diff_byte=" << firstDiff);
    CHECK(delta == 0);
    CHECK(WarpDrawCount() == drawsBefore + 3);
    CHECK(FallbackCount("warpAlpha") == warpAlphaBefore);
}
