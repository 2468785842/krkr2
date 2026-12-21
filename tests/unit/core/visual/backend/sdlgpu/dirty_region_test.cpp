#include <catch2/catch_test_macros.hpp>

// 双驻留纹理的脏矩形（t3：传输收敛）。
//
// 这里锁的是 HybridTexture 的记账语义，不是像素公式（像素公式在
// sdlgpu_test.cpp / f1_coverage_test.cpp）：
//
//   * 只有脏矩形被上传 / 回读，搬运量与矩形面积相等（不是整层）；
//   * 脏矩形之外的内容不受影响（上传只写那块、回读只读那块）；
//   * 软件回退落笔的括号（BeginCpuWrite / EndCpuWrite）只把**写矩形**标脏，
//     没落笔就什么也不标；纯覆写落笔的读矩形不外扩（t11：外扩的那圈既没物化
//     也没被写过，标脏会把上一帧残留当新内容上传）；
//   * 括号外拿基址写整层的老路径退回整层语义（插件直写的安全网）；
//   * 同步完成 / 纹理销毁后待同步状态清空。
//
// 全程用 KRKR2_GPU_STATS 的传输统计（SnapshotTransferStats）当 oracle：它是
// 对外诊断口径，改这里等于同时验证 [gpu-stats] 的数。

#include <SDL3/SDL.h>

#include <cstring>
#include <string>
#include <vector>

#include "CpuTexture2D.h"
#include "SdlGpu.h"
#include "cpu_texture.h"
#include "SdlGpuRenderManager.h"
#include "tjs2/tjsString.h"
#include "golden.h"

namespace {
    struct VideoSubsystem {
        bool ok = false;
        VideoSubsystem() { ok = SDL_InitSubSystem(SDL_INIT_VIDEO); }
        ~VideoSubsystem() {
            if(ok)
                SDL_QuitSubSystem(SDL_INIT_VIDEO);
        }
    };

    // 最小软件纹理：只实现双驻留层用到的 CPU 接口。
    class LocalTexture final : public iTVPTexture2D {
    public:
        LocalTexture(int w, int h, uint8_t fill) :
            iTVPTexture2D(w, h),
            Data(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, fill),
            Pitch(w * 4) {}

        TVPTextureFormat::e GetFormat() const override {
            return TVPTextureFormat::RGBA;
        }
        const void *GetScanLineForRead(tjs_uint l) override {
            return Data.data() +
                static_cast<size_t>(l) * static_cast<size_t>(Pitch);
        }
        void *GetScanLineForWrite(tjs_uint l) override {
            return Data.data() +
                static_cast<size_t>(l) * static_cast<size_t>(Pitch);
        }
        tjs_int GetPitch() const override { return Pitch; }
        void Update(const void *, TVPTextureFormat::e, int,
                    const tTVPRect &) override {}
        uint32_t GetPoint(int x, int y) override {
            uint32_t value = 0;
            std::memcpy(&value,
                        Data.data() +
                            static_cast<size_t>(y) *
                                static_cast<size_t>(Pitch) +
                            static_cast<size_t>(x) * 4u,
                        4);
            return value;
        }
        void SetPoint(int, int, uint32_t) override {}
        bool IsStatic() override { return false; }
        bool IsOpaque() override { return false; }
        krkr::render::TextureFrame GetPresentationFrame() override {
            return krkr::render::RGBAFrame{ static_cast<unsigned>(Width),
                                            static_cast<unsigned>(Height),
                                            Data.data(), Pitch };
        }
        // 单测直接改软件镜像（不经 HybridTexture 的记账）时会用到。
        uint8_t *Row(int y) {
            return Data.data() +
                static_cast<size_t>(y) * static_cast<size_t>(Pitch);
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

    bool SameRect(const tTVPRect &a, int left, int top, int right, int bottom) {
        return a.left == left && a.top == top && a.right == right &&
            a.bottom == bottom;
    }

    // 把一行里的一个像素改成指定 RGBA。
    void PutPixel(uint8_t *row, int x, uint8_t r, uint8_t g, uint8_t b,
                  uint8_t a) {
        uint8_t *p = row + static_cast<size_t>(x) * 4u;
        p[0] = r;
        p[1] = g;
        p[2] = b;
        p[3] = a;
    }

    uint32_t PixelAt(const void *row, int x) {
        uint32_t value = 0;
        std::memcpy(
            &value,
            static_cast<const uint8_t *>(row) + static_cast<size_t>(x) * 4u, 4);
        return value;
    }
} // namespace

namespace {
    // 真实管理器夹具：这条用例要穿 `SoftwareFallbackScope`（t11 的根因就在
    // 那一层），只用 HybridTexture 的公开 API 测不到。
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

    // 用固定图案铺一张双驻留纹理（走 Update：像素版重载对软件纹理是引用调用
    // 方缓冲，传临时 vector 会悬垂）。
    iTVPTexture2D *MakePatternTarget(iTVPRenderManager *mgr, int w, int h,
                                     uint8_t seed) {
        iTVPTexture2D *tex = mgr->CreateTexture2D(
            nullptr, 0, static_cast<unsigned>(w), static_cast<unsigned>(h),
            TVPTextureFormat::RGBA, 0);
        REQUIRE(tex != nullptr);
        std::vector<uint8_t> px(static_cast<size_t>(w) *
                                static_cast<size_t>(h) * 4u);
        for(size_t i = 0; i < px.size(); i += 4) {
            px[i + 0] = static_cast<uint8_t>(seed + (i / 4) % 251);
            px[i + 1] = static_cast<uint8_t>(seed ^ 0x5A);
            px[i + 2] = static_cast<uint8_t>(seed + 7);
            px[i + 3] = 0xFF;
        }
        tex->Update(px.data(), TVPTextureFormat::RGBA, w * 4,
                    tTVPRect(0, 0, w, h));
        return tex;
    }

    std::vector<uint8_t> ReadAllPixels(iTVPTexture2D *tex, int w, int h) {
        std::vector<uint8_t> out(
            static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 0);
        for(int y = 0; y < h; ++y)
            std::memcpy(out.data() +
                            static_cast<size_t>(y) * static_cast<size_t>(w) *
                                4u,
                        tex->GetScanLineForRead(static_cast<tjs_uint>(y)),
                        static_cast<size_t>(w) * 4u);
        return out;
    }
} // namespace

TEST_CASE(
    "a refused CPU composition leaves the target untouched and is counted") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 32;
    constexpr int h = 24;
    const tTVPRect writeRect(4, 4, 28, 20);

    iTVPTexture2D *subject = MakePatternTarget(f.Hardware, w, h, 0x20);
    auto *hybrid = dynamic_cast<krkr::sdl::gpu::HybridTexture *>(subject);
    REQUIRE(hybrid != nullptr);
    REQUIRE(hybrid->EnsureGpu());

    // t14a：CPU 合成出口不再落笔——源用软件管理器纹理（非 HybridTexture）
    // 触发 notHybrid 拒绝，整笔必须抛错，目标、脏矩形与传输计数都不变。
    std::vector<uint8_t> srcPx(static_cast<size_t>(w) * h * 4u, 0x44);
    iTVPTexture2D *softSrc = test_support::MakeCpuTextureStatic(
        srcPx.data(), w * 4, static_cast<unsigned>(w), static_cast<unsigned>(h),
        false);
    REQUIRE(softSrc != nullptr);

    iTVPRenderMethod *copy = f.Hardware->GetRenderMethod("Copy", nullptr);
    REQUIRE(copy != nullptr);
    tRenderTexRectArray::Element elem(softSrc, writeRect);
    const TransferStats base = SnapshotTransferStats();
    const long long beforeCompose = SoftwareCompositionCount();
    const std::vector<uint8_t> before = ReadAllPixels(subject, w, h);

    CHECK_THROWS_AS(f.Hardware->OperateRect(copy, subject, subject, writeRect,
                                            tRenderTexRectArray(&elem, 1)),
                    std::runtime_error);
    softSrc->Release();

    // 拒绝的这笔计入统计，并保留 method/kind/rect 供归因。
    CHECK(SoftwareCompositionCount() == beforeCompose + 1);
    const SoftwareCompositionRecord record = LastSoftwareComposition();
    CHECK(record.Valid());
    CHECK(record.method == "Copy");
    CHECK(record.kind == "notHybrid");
    // 不落笔：脏矩形与传输计数不变，像素不变。
    CHECK(hybrid->PendingUploads().empty());
    const TransferStats after = SnapshotTransferStats();
    CHECK(after.uploads == base.uploads);
    CHECK(after.uploadBytes == base.uploadBytes);
    REQUIRE(hybrid->SyncToSoftware());
    CHECK(ReadAllPixels(subject, w, h) == before);

    subject->Release();
}

TEST_CASE("hybrid texture uploads only the dirty rectangle") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 16;
    constexpr int h = 8;
    LocalTexture software(w, h, 0x11);
    HybridTexture tex(f.Device, &software);

    // 首轮整张上传：还没有 GPU 副本，只能是整层。
    REQUIRE(tex.EnsureGpu());
    REQUIRE(tex.PendingUploads().empty());
    REQUIRE(tex.GpuCurrent());

    // 括号里只写一块 4x2（第 3..5 列、第 2..3 行）。
    const tTVPRect dirty(3, 2, 7, 4);
    tex.BeginCpuWrite(dirty);
    for(int y = dirty.top; y < dirty.bottom; ++y) {
        auto *row = static_cast<uint8_t *>(tex.GetScanLineForWrite(y));
        REQUIRE(row != nullptr);
        for(int x = dirty.left; x < dirty.right; ++x)
            PutPixel(row, x, 0xAA, 0xBB, 0xCC, 0xFF);
    }
    tex.EndCpuWrite();

    // 记账：只有那一块待上传，不是整层。
    const auto pending = tex.PendingUploads();
    REQUIRE(pending.size() == 1);
    CHECK(
        SameRect(pending[0], dirty.left, dirty.top, dirty.right, dirty.bottom));
    CHECK_FALSE(tex.GpuCurrent());

    const TransferStats base = SnapshotTransferStats();
    REQUIRE(tex.EnsureGpu());
    const TransferStats after = SnapshotTransferStats();
    CHECK(after.uploads == base.uploads + 1);
    CHECK(after.rectUploads == base.rectUploads + 1);
    // 字节数就是矩形面积：4x2x4 = 32，不是整层 16x8x4 = 512。
    CHECK(after.uploadBytes == base.uploadBytes + 4 * 2 * 4);
    CHECK(tex.PendingUploads().empty());
    CHECK(tex.GpuCurrent());

    // 脏区域外的 GPU 内容没被写坏：把 GPU 内容整张回读，两块颜色分别对上。
    tex.MarkGpuModified();
    REQUIRE(tex.SyncToSoftware());
    const auto *row0 = static_cast<const uint8_t *>(tex.GetScanLineForRead(0));
    const auto *row2 = static_cast<const uint8_t *>(tex.GetScanLineForRead(2));
    const auto *row3 = static_cast<const uint8_t *>(tex.GetScanLineForRead(3));
    REQUIRE(row0 != nullptr);
    REQUIRE(row2 != nullptr);
    REQUIRE(row3 != nullptr);
    CHECK(PixelAt(row2, 3) == 0xFFCCBBAAu); // 矩形内（新值）
    CHECK(PixelAt(row3, 6) == 0xFFCCBBAAu);
    CHECK(PixelAt(row2, 2) == 0x11111111u); // 矩形左侧（旧值）
    CHECK(PixelAt(row2, 7) == 0x11111111u); // 矩形右侧（旧值）
    CHECK(PixelAt(row0, 3) == 0x11111111u); // 矩形上方（旧值）
    CHECK(PixelAt(row3 + 4 * w, 3) == 0x11111111u); // 矩形下方
}

TEST_CASE("hybrid texture reads back only the requested rectangle") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 16;
    constexpr int h = 8;
    LocalTexture software(w, h, 0x22);
    HybridTexture tex(f.Device, &software);
    REQUIRE(tex.EnsureGpu());

    // GPU 侧只填一块 5x3，并按这块矩形标脏（管理器的绘制路径就是这样）。
    const tTVPRect drawn(4, 1, 9, 4);
    REQUIRE(f.Device.FillRect(*tex.Gpu(), drawn.left, drawn.top,
                              drawn.get_width(), drawn.get_height(),
                              0xFF3366CCu, true, 0));
    tex.MarkGpuModifiedRect(drawn);
    const auto pending = tex.PendingReadbacks();
    REQUIRE(pending.size() == 1);
    CHECK(
        SameRect(pending[0], drawn.left, drawn.top, drawn.right, drawn.bottom));
    CHECK(tex.PendingUploads().empty());

    // 只物化这块矩形：一次回读、字节等于矩形面积。
    const TransferStats base = SnapshotTransferStats();
    // 相邻但不相交的读取不应提交下载，更不能等待 fence。
    tex.EnsureCpuRect(tTVPRect(9, 1, 13, 4));
    CHECK(SnapshotTransferStats().readbacks == base.readbacks);
    CHECK(SnapshotTransferStats().fenceWaits == base.fenceWaits);
    tex.EnsureCpuRect(drawn);
    const TransferStats after = SnapshotTransferStats();
    CHECK(after.readbacks == base.readbacks + 1);
    CHECK(after.rectReadbacks == base.rectReadbacks + 1);
    CHECK(after.readbackBytes == base.readbackBytes + 5 * 3 * 4);
    CHECK(after.fenceWaits == base.fenceWaits + 1);
    CHECK(tex.PendingReadbacks().empty());

    // 矩形内是新值、矩形外还是软件镜像里的旧值（回读没有整层盖过去）。
    // FillRect 把入参按 RGBA8 顺序解开（SdlGpu.cpp 的 packed[]），所以读回来
    // 的 32 位值与入参相同。
    const auto *row1 = static_cast<const uint8_t *>(tex.GetScanLineForRead(1));
    REQUIRE(row1 != nullptr);
    CHECK(PixelAt(row1, 4) == 0xFF3366CCu);
    CHECK(PixelAt(row1, 8) == 0xFF3366CCu);
    CHECK(PixelAt(row1, 3) == 0x22222222u);
    CHECK(PixelAt(row1, 9) == 0x22222222u);

    // 待回读区域已经清空，再读整层不会产生新的回读。
    const TransferStats beforeFull = SnapshotTransferStats();
    REQUIRE(tex.SyncToSoftware());
    const TransferStats afterFull = SnapshotTransferStats();
    CHECK(afterFull.readbacks == beforeFull.readbacks);
}

TEST_CASE("the fallback bracket only dirties what the draw actually touched") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 12;
    constexpr int h = 6;
    LocalTexture software(w, h, 0x33);
    HybridTexture tex(f.Device, &software);
    REQUIRE(tex.EnsureGpu());

    SECTION("没有落笔就不标脏") {
        tex.BeginCpuWrite(tTVPRect(0, 0, w, h));
        tex.EndCpuWrite();
        CHECK(tex.PendingUploads().empty());
        CHECK(tex.PendingReadbacks().empty());
        CHECK(tex.GpuCurrent());
    }

    SECTION("落笔落在给定矩形内：只标这块") {
        const tTVPRect rc(2, 1, 8, 3);
        tex.BeginCpuWrite(rc);
        auto *row = static_cast<uint8_t *>(tex.GetScanLineForWrite(1));
        REQUIRE(row != nullptr);
        PutPixel(row, 5, 1, 2, 3, 4);
        tex.EndCpuWrite();

        const auto pending = tex.PendingUploads();
        REQUIRE(pending.size() == 1);
        CHECK(SameRect(pending[0], rc.left, rc.top, rc.right, rc.bottom));

        const TransferStats base = SnapshotTransferStats();
        REQUIRE(tex.EnsureGpu());
        const TransferStats after = SnapshotTransferStats();
        CHECK(after.uploads == base.uploads + 1);
        CHECK(after.uploadBytes == base.uploadBytes + 6 * 2 * 4);
    }

    SECTION("落笔越过给定矩形：退回整层标脏（安全网）") {
        // 括号只声明了第 0 行，软件却取了第 4 行的写指针：矩形边界不可信，
        // 宁可多传也不能少传。
        tex.BeginCpuWrite(tTVPRect(0, 0, 4, 1));
        REQUIRE(tex.GetScanLineForWrite(4) != nullptr);
        tex.EndCpuWrite();

        const auto pending = tex.PendingUploads();
        REQUIRE(pending.size() == 1);
        CHECK(SameRect(pending[0], 0, 0, w, h));
    }
}

TEST_CASE("an overwriting fallback draw does not read the target back") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 16;
    constexpr int h = 8;
    LocalTexture software(w, h, 0x77);
    HybridTexture tex(f.Device, &software);
    REQUIRE(tex.EnsureGpu());

    // GPU 刚画过一块（软件侧还没物化）：这就是"目标那块即将被整块覆写"的态。
    const tTVPRect drawn(2, 2, 10, 6);
    REQUIRE(f.Device.FillRect(*tex.Gpu(), drawn.left, drawn.top,
                              drawn.get_width(), drawn.get_height(),
                              0xFF00FF00u, true, 0));
    tex.MarkGpuModifiedRect(drawn);
    REQUIRE_FALSE(tex.PendingReadbacks().empty());

    const TransferStats base = SnapshotTransferStats();
    tex.BeginCpuWrite(drawn, /*materialize=*/false);
    for(int y = drawn.top; y < drawn.bottom; ++y) {
        auto *row = static_cast<uint8_t *>(tex.GetScanLineForWrite(y));
        REQUIRE(row != nullptr);
        for(int x = drawn.left; x < drawn.right; ++x)
            PutPixel(row, x, 9, 9, 9, 255);
    }
    tex.EndCpuWrite();
    // 纯覆写：目标旧内容被整块盖掉，不该为它付一次回读。
    const TransferStats afterBegin = SnapshotTransferStats();
    CHECK(afterBegin.readbacks == base.readbacks);

    // 落笔之后仍然是"只标这块脏"，上传量等于矩形面积。
    const auto pending = tex.PendingUploads();
    REQUIRE(pending.size() == 1);
    CHECK(
        SameRect(pending[0], drawn.left, drawn.top, drawn.right, drawn.bottom));
    REQUIRE(tex.EnsureGpu());
    const TransferStats afterUpload = SnapshotTransferStats();
    CHECK(afterUpload.uploads == afterBegin.uploads + 1);
    CHECK(afterUpload.uploadBytes ==
          afterBegin.uploadBytes +
              static_cast<long long>(drawn.get_width()) * drawn.get_height() *
                  4);
}

TEST_CASE("scanline writes outside a bracket keep the whole-layer contract") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 10;
    constexpr int h = 5;
    LocalTexture software(w, h, 0x44);
    HybridTexture tex(f.Device, &software);
    REQUIRE(tex.EnsureGpu());

    // LayerIntf / 插件直写的样子：拿第 0 行的基址，按 pitch 写整层。纹理收不到
    // 矩形，只能按整层标脏——这条老路径不能因为脏矩形改造而少传。
    auto *base = static_cast<uint8_t *>(tex.GetScanLineForWrite(0));
    REQUIRE(base != nullptr);
    tex.NotifyCpuDirectWrite();
    const auto pending = tex.PendingUploads();
    REQUIRE(pending.size() == 1);
    CHECK(SameRect(pending[0], 0, 0, w, h));

    const TransferStats stats = SnapshotTransferStats();
    REQUIRE(tex.EnsureGpu());
    const TransferStats after = SnapshotTransferStats();
    CHECK(after.uploads == stats.uploads + 1);
    CHECK(after.uploadBytes ==
          stats.uploadBytes + static_cast<long long>(w) * h * 4);
}

TEST_CASE(
    "a hybrid texture starts and ends each sync with no pending regions") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 8;
    constexpr int h = 8;
    LocalTexture software(w, h, 0x55);

    {
        HybridTexture tex(f.Device, &software);
        // 新纹理：两个方向都没有待同步矩形。
        CHECK(tex.PendingUploads().empty());
        CHECK(tex.PendingReadbacks().empty());
        REQUIRE(tex.EnsureGpu());
        REQUIRE(
            f.Device.FillRect(*tex.Gpu(), 1, 1, 4, 4, 0xFF00FF00u, true, 0));
        tex.MarkGpuModifiedRect(tTVPRect(1, 1, 5, 5));
        tex.NotifyCpuDirectWrite();
        tex.MarkCpuModifiedRect(tTVPRect(1, 1, 5, 5));
        CHECK_FALSE(tex.PendingUploads().empty());
        // 析构时待同步状态一并丢弃：这里只要不崩、不泄漏即可，重点是上面的
        // "新纹理从空开始"。
    }

    // 同步完成后两个方向都清空：这就是"卸载/Reset 时清空"的可观察形态。
    LocalTexture other(w, h, 0x66);
    HybridTexture tex(f.Device, &other);
    REQUIRE(tex.EnsureGpu());
    REQUIRE(f.Device.FillRect(*tex.Gpu(), 2, 2, 3, 3, 0xFF123456u, true, 0));
    tex.MarkGpuModified();
    REQUIRE(tex.SyncToSoftware());
    CHECK(tex.PendingReadbacks().empty());
    CHECK(tex.PendingUploads().empty());

    // 反方向：CPU 改过、上传过之后也没有残留。
    tex.BeginCpuWrite(tTVPRect(0, 0, 2, 2));
    REQUIRE(tex.GetScanLineForWrite(0) != nullptr);
    tex.EndCpuWrite();
    CHECK_FALSE(tex.PendingUploads().empty());
    REQUIRE(tex.EnsureGpu());
    CHECK(tex.PendingUploads().empty());
}

TEST_CASE("separate dirty rectangles share one fence and preserve the gap") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    LocalTexture software(16, 8, 0x22);
    HybridTexture tex(f.Device, &software);
    REQUIRE(tex.EnsureGpu());
    for(const auto &rc : { tTVPRect(1, 1, 4, 3), tTVPRect(12, 4, 14, 7) }) {
        REQUIRE(f.Device.FillRect(
            *tex.Gpu(), rc.left, rc.top, rc.get_width(), rc.get_height(),
            rc.left == 1 ? 0xFF102030u : 0xFF405060u, true, 0));
        tex.MarkGpuModifiedRect(rc);
    }
    const auto before = SnapshotTransferStats();
    REQUIRE(tex.SyncToSoftware());
    const auto after = SnapshotTransferStats();
    CHECK(after.rectReadbacks == before.rectReadbacks + 2);
    CHECK(after.readbackBytes == before.readbackBytes + 48);
    CHECK(after.fenceWaits == before.fenceWaits + 1);
    CHECK(tex.GetPoint(1, 1) == 0xFF102030u);
    CHECK(tex.GetPoint(12, 6) == 0xFF405060u);
    CHECK(tex.GetPoint(8, 4) == 0x22222222u);
}

TEST_CASE("full GPU clear replaces pending data without uploading it") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    LocalTexture software(16, 8, 0x22);
    HybridTexture tex(f.Device, &software);
    const auto before = SnapshotTransferStats();
    REQUIRE(tex.FillWhole(0x4C113355u));
    tex.MarkCpuModifiedRect(tTVPRect(1, 1, 2, 2));
    REQUIRE(tex.FillWhole(0xAABBCCDDu));
    CHECK(tex.PendingUploads().empty());
    CHECK(tex.PendingReadbacks().size() == 1);
    CHECK(SnapshotTransferStats().uploads == before.uploads);
    CHECK(SnapshotTransferStats().readbacks == before.readbacks);
    CHECK(tex.GetPoint(1, 1) == 0xAABBCCDDu);
    CHECK(tex.GetPoint(15, 7) == 0xAABBCCDDu);
}

TEST_CASE("clear point reads avoid fences until CPU or GPU content changes") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    auto *software = new CpuTexture2D(16, 8, TVPTextureFormat::RGBA);
    HybridTexture tex(f.Device, software);
    software->Release();
    tex.SetGpuAuthority(true);
    REQUIRE(tex.FillWhole(0x80402010u));
    REQUIRE(tex.CpuMirrorDropped());
    const auto start = SnapshotTransferStats();
    CHECK(tex.GetPoint(15, 7) == 0x80402010u);
    CHECK(tex.CpuMirrorDropped());
    CHECK(SnapshotTransferStats().fenceWaits == start.fenceWaits);

    const auto *restored =
        static_cast<const uint8_t *>(tex.GetScanLineForRead(7));
    REQUIRE(restored);
    CHECK(PixelAt(restored, 15) == 0x80402010u);
    CHECK(tex.PendingReadbacks().empty());
    CHECK(SnapshotTransferStats().readbacks == start.readbacks);
    REQUIRE(tex.FillWhole(0x80402010u));
    tex.SetPoint(1, 2, 0xFFEEDDCCu);
    CHECK(tex.GetPoint(1, 2) == 0xFFEEDDCCu);
    CHECK(tex.GetPoint(2, 2) == 0x80402010u);

    REQUIRE(tex.FillWhole(0));
    REQUIRE(f.Device.FillRect(*tex.Gpu(), 3, 4, 1, 1, 0x12345678u));
    tex.MarkGpuModifiedRect(tTVPRect(3, 4, 4, 5));
    const auto drawn = SnapshotTransferStats();
    CHECK(tex.GetPoint(3, 4) == 0x12345678u);
    CHECK(SnapshotTransferStats().readbackBytes == drawn.readbackBytes + 4);

    REQUIRE(tex.FillWhole(0));
    const auto cleared = SnapshotTransferStats();
    auto *row = static_cast<uint8_t *>(tex.GetScanLineForWrite(2));
    REQUIRE(row != nullptr);
    CHECK(PixelAt(row, 3) == 0);
    PutPixel(row, 3, 1, 2, 3, 4);
    CHECK(tex.GetPoint(3, 2) == 0x04030201u);
    CHECK(tex.GetPoint(3, 4) == 0);
    CHECK(SnapshotTransferStats().fenceWaits == cleared.fenceWaits);
}

TEST_CASE(
    "atlas pages keep CPU pixels across uploads and invalidate clear values") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    for(auto format : { TVPTextureFormat::Gray, TVPTextureFormat::RGBA }) {
        auto *page = f.Hardware->CreateTexture2D(
            nullptr, 0, 16, 8, format, RENDER_CREATE_TEXTURE_FLAG_KEEP_CPU);
        REQUIRE(page != nullptr);
        auto *tex = dynamic_cast<HybridTexture *>(page);
        REQUIRE(tex != nullptr);
        const int bpp = format == TVPTextureFormat::Gray ? 1 : 4;
        std::vector<uint8_t> initial(16 * 8 * bpp, 0x33);
        tex->Update(initial.data(), format, 16 * bpp, tTVPRect(0, 0, 16, 8));
        REQUIRE(tex->EnsureGpu());
        CHECK_FALSE(tex->CpuMirrorDropped());
        const auto before = SnapshotTransferStats();
        const uint32_t pixel = 0xAB123456u;
        tex->Update(&pixel, format, 4, tTVPRect(1, 1, 2, 2));
        FlushPendingUploads();
        CHECK(tex->GetPoint(0, 0) ==
              (format == TVPTextureFormat::Gray ? 0x33u : 0x33333333u));
        REQUIRE(tex->FillWhole(0x12345678u));
        CHECK(tex->GetPoint(2, 1) ==
              (format == TVPTextureFormat::Gray ? 0x78u : 0x12345678u));
        const auto *row =
            static_cast<const uint8_t *>(tex->GetScanLineForRead(1));
        REQUIRE(row);
        CHECK((bpp == 1 ? row[2] : PixelAt(row, 2)) ==
              (bpp == 1 ? 0x78u : 0x12345678u));
        CHECK(SnapshotTransferStats().readbacks == before.readbacks);
        REQUIRE(tex->FillWhole(0));
        tex->Update(&pixel, format, 4, tTVPRect(3, 2, 4, 3));
        FlushPendingUploads();
        REQUIRE(tex->EnsureGpu());
        CHECK_FALSE(tex->CpuMirrorDropped());
        CHECK(tex->GetPoint(3, 2) ==
              (format == TVPTextureFormat::Gray ? 0x56u : pixel));
        CHECK(tex->GetPoint(0, 0) == 0);
        CHECK(SnapshotTransferStats().fenceWaits == before.fenceWaits);
        page->Release();
    }
}

TEST_CASE("deferred frame freezes the submitted pixels before layer reuse") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    LocalTexture software(16, 8, 0x22);
    HybridTexture tex(f.Device, &software);
    std::unique_ptr<Texture> frame;
    CHECK_FALSE(tex.SnapshotFrame(frame));
    REQUIRE(tex.FillWhole(0xFF123456u));
    const auto before = SnapshotTransferStats();
    REQUIRE(tex.SnapshotFrame(frame));
    REQUIRE(tex.FillWhole(0xFFABCDEFu));
    CHECK(SnapshotTransferStats().fenceWaits == before.fenceWaits);
    REQUIRE(frame->DownloadFrame());
    CHECK(frame->GetPoint(15, 7) == 0xFF123456u);
    CHECK(SnapshotTransferStats().readbacks == before.readbacks + 1);
    REQUIRE(tex.SnapshotFrame(frame));
    REQUIRE(frame->DownloadFrame());
    CHECK(frame->GetPoint(0, 0) == 0xFFABCDEFu);
    tex.MarkCpuModifiedRect(tTVPRect(1, 1, 2, 2));
    CHECK_FALSE(tex.SnapshotFrame(frame));
}

// 无头宿主（HeadlessWindow::UpdateDrawBuffer / Frame）依赖的合并语义：两次提交
// 之间没有观察时只冻结像素、不下载；观察点只付一次回读，拿到的是**最后一次
// 提交**的内容。旧实现每次提交都当场物化，可见结果同样是"最后一次提交"，所以
// 延迟化不改变 (serial, hash) 对（serial 仍按提交计数，见 HeadlessHost.cpp 里
// Frame() 的契约注释）。
TEST_CASE("unobserved deferred frames coalesce into one download") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    LocalTexture software(16, 8, 0x22);
    HybridTexture tex(f.Device, &software);
    std::unique_ptr<Texture> frame;

    // 两次提交、中间不观察。
    REQUIRE(tex.FillWhole(0xFF102030u));
    const auto before = SnapshotTransferStats();
    REQUIRE(tex.SnapshotFrame(frame));
    auto *first = frame.get();
    REQUIRE(tex.FillWhole(0xFF405060u));
    REQUIRE(tex.SnapshotFrame(frame));
    // 同尺寸复用同一张快照纹理：延迟路径不按帧分配 GPU 资源。
    CHECK(frame.get() == first);
    // 提交本身不付回读/栅栏等待——省下的正是这些。
    CHECK(SnapshotTransferStats().fenceWaits == before.fenceWaits);
    CHECK(SnapshotTransferStats().readbacks == before.readbacks);

    // 观察点只下载一次，内容是最后一次提交（与旧实现的可见结果一致）。
    REQUIRE(frame->DownloadFrame());
    CHECK(frame->GetPoint(0, 0) == 0xFF405060u);
    CHECK(SnapshotTransferStats().readbacks == before.readbacks + 1);
    CHECK(SnapshotTransferStats().fenceWaits == before.fenceWaits + 1);

    // 下载之后再提交并被观察：跟到最新一帧（快照可重复使用）。
    REQUIRE(tex.FillWhole(0xFF778899u));
    REQUIRE(tex.SnapshotFrame(frame));
    REQUIRE(frame->DownloadFrame());
    CHECK(frame->GetPoint(15, 7) == 0xFF778899u);
    CHECK(SnapshotTransferStats().readbacks == before.readbacks + 2);
}

TEST_CASE(
    "direct layer transfers respect padded rows without a second mirror") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    for(bool gray : { false, true }) {
        INFO("gray=" << gray);
        constexpr int w = 7, h = 5;
        const int bpp = gray ? 1 : 4;
        const int pitch = w * bpp + 9;
        std::vector<uint8_t> data(h * pitch, 0xcd);
        auto *software =
            test_support::MakeCpuTextureStatic(data.data(), pitch, w, h, gray);
        REQUIRE(software);
        HybridTexture tex(f.Device, software);
        software->Release();
        for(int y = 0; y < h; ++y)
            std::memset(data.data() + y * pitch, 10 + y, w * bpp);
        REQUIRE(tex.EnsureGpu());
        CHECK_FALSE(tex.Gpu()->HasCpuMirror());
        const tTVPRect rect(2, 1, 5, 4);
        for(int y = rect.top; y < rect.bottom; ++y)
            std::memset(data.data() + y * pitch + rect.left * bpp, 60 + y,
                        rect.get_width() * bpp);
        tex.MarkCpuModifiedRect(rect);
        REQUIRE(tex.EnsureGpu());
        CHECK_FALSE(tex.Gpu()->HasCpuMirror());
        const auto expected = data;
        for(int y = 0; y < h; ++y)
            std::memset(data.data() + y * pitch, 0, w * bpp);
        tex.MarkGpuModified();
        REQUIRE(tex.SyncToSoftware());
        CHECK(data == expected);
        CHECK_FALSE(tex.Gpu()->HasCpuMirror());
    }
}

// P6/t3：资源供给上传（解码输出/插件位图）不再逐块提交，同帧多块共享一个
// transfer buffer、一次提交。计数是 [gpu-stats] 的对外口径，改这里等于同时
// 验证诊断数字。
TEST_CASE("supply uploads share one transfer buffer per flush") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());
    LocalTexture softwareA(16, 8, 0x22);
    LocalTexture softwareB(16, 8, 0x33);
    HybridTexture a(f.Device, &softwareA);
    HybridTexture b(f.Device, &softwareB);
    REQUIRE(a.EnsureGpu());
    REQUIRE(b.EnsureGpu());

    std::vector<uint8_t> pixels(4u * 4u * 4u, 0x5Au);
    const auto before = SnapshotTransferStats();
    a.Update(pixels.data(), TVPTextureFormat::RGBA, 4 * 4,
             tTVPRect(0, 0, 4, 4));
    b.Update(pixels.data(), TVPTextureFormat::RGBA, 4 * 4,
             tTVPRect(2, 2, 6, 6));
    // 已经入批、还没提交：批量计数不动，但确实有待提交的批。
    CHECK(UploadBatchPending());
    CHECK(SnapshotTransferStats().supplyUploadBatches ==
          before.supplyUploadBatches);

    FlushPendingUploads();
    const auto after = SnapshotTransferStats();
    CHECK_FALSE(UploadBatchPending());
    // 两块共享一次 transfer buffer + 一次提交。
    CHECK(after.supplyUploadBatches == before.supplyUploadBatches + 1);
    CHECK(after.supplyUploadItems == before.supplyUploadItems + 2);
    CHECK(after.supplyUploadMaxItems >= 2);
    CHECK_FALSE(a.Gpu()->HasCpuMirror());
    CHECK_FALSE(b.Gpu()->HasCpuMirror());

    // 像素真的上去了：把 GPU 副本拷到独立纹理再回读（与绘制消费者的视角）。
    Texture probe(f.Device, 16, 8, nullptr, 16 * 4, false);
    REQUIRE(f.Device.CopyOverlap(probe, *a.Gpu()));
    REQUIRE(probe.DownloadFrame());
    CHECK(probe.GetPoint(0, 0) == 0x5A5A5A5Au);
}

// t23/F5：批量供给上传失败时不能把陈旧 GPU 内容当最新。失败会清掉 Texture 的
// GpuValid（GpuUploadValid()==false）；GpuCurrent()/EnsureGpu() 的早退必须要求
// 其有效，下一次 EnsureGpu 走整层重传，像素恢复正确。
TEST_CASE("a failed supply upload batch is retried by the next EnsureGpu") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    auto *software = new CpuTexture2D(16, 8, TVPTextureFormat::RGBA);
    for(int y = 0; y < 8; ++y)
        std::memset(software->GetScanLineForWrite(static_cast<tjs_uint>(y)),
                    0x22, 16 * 4);
    HybridTexture tex(f.Device, software);
    software->Release();
    REQUIRE(tex.EnsureGpu());
    REQUIRE(tex.GpuCurrent());

    // 走批量供给上传：入批但尚未提交。
    std::vector<uint8_t> patch(4u * 4u * 4u, 0x5Au);
    tex.Update(patch.data(), TVPTextureFormat::RGBA, 4 * 4,
               tTVPRect(0, 0, 4, 4));
    REQUIRE(UploadBatchPending());

    // 注入提交失败：Flush 走 FailBatchedUpload，GpuValid 被清掉。
    SetTestFailNextSupplyUpload(true);
    FlushPendingUploads();
    SetTestFailNextSupplyUpload(false);

    CHECK_FALSE(tex.Gpu()->GpuUploadValid());
    CHECK_FALSE(tex.GpuCurrent());

    // 下一次 EnsureGpu 不得早退：整层重传（uploads 增加）。
    const auto before = SnapshotTransferStats();
    REQUIRE(tex.EnsureGpu());
    const auto after = SnapshotTransferStats();
    CHECK(after.uploads > before.uploads);
    CHECK(tex.Gpu()->GpuUploadValid());
    CHECK(tex.GpuCurrent());

    // GPU 内容确实是更新后的像素：拷到独立纹理再回读核对（改过的与没改的）。
    Texture probe(f.Device, 16, 8, nullptr, 16 * 4, false);
    REQUIRE(f.Device.CopyOverlap(probe, *tex.Gpu()));
    REQUIRE(probe.DownloadFrame());
    CHECK(probe.GetPoint(1, 1) == 0x5A5A5A5Au);
    CHECK(probe.GetPoint(8, 6) == 0x22222222u);
}

// t23/F4：同帧回读批 API 已删除（t14 后无调用方打开它，readbackBatches 恒为
// 0）； 回读走 SyncRects 的逐块/同纹理多矩形路径，见上面的供给批用例与
// SyncToSoftware 相关回归。

// Phase 0：传输来源归因。供给上传/显式读回必须能按来源分开计数；内层默认
// 标注（onlyIfUnset）不得覆盖外层显式标注（图集/文字/呈现）。
TEST_CASE("transfer sources attribute uploads and readbacks separately") {
    using namespace krkr::sdl::gpu;
    using krkr::render::TransferSource;
    using krkr::render::TransferSourceScope;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    auto *software = new CpuTexture2D(8, 8, TVPTextureFormat::RGBA);
    HybridTexture tex(f.Device, software);
    software->Release();
    REQUIRE(tex.EnsureGpu());

    std::vector<uint8_t> patch(2u * 2u * 4u, 0x33);
    {
        TransferSourceScope scope(TransferSource::GlyphAtlas);
        const auto before = SnapshotTransferStats();
        tex.Update(patch.data(), TVPTextureFormat::RGBA, 2 * 4,
                   tTVPRect(0, 0, 2, 2));
        FlushPendingUploads();
        const auto after = SnapshotTransferStats();
        CHECK(
            after.uploadSources[static_cast<int>(TransferSource::GlyphAtlas)] ==
            before.uploadSources[static_cast<int>(TransferSource::GlyphAtlas)] +
                1);
        CHECK(after.uploadSourceBytes[static_cast<int>(
                  TransferSource::GlyphAtlas)] >
              before.uploadSourceBytes[static_cast<int>(
                  TransferSource::GlyphAtlas)]);
        // 内层 Update 的默认 DataSupply 标注不得盖掉外层 GlyphAtlas。
        CHECK(
            after.uploadSources[static_cast<int>(TransferSource::DataSupply)] ==
            before.uploadSources[static_cast<int>(TransferSource::DataSupply)]);
    }

    // GPU 写入后 CPU 读取：归到显式像素访问。
    tex.MarkGpuModified();
    const auto beforeRead = SnapshotTransferStats();
    REQUIRE(tex.GetScanLineForRead(0) != nullptr);
    const auto afterRead = SnapshotTransferStats();
    CHECK(afterRead.readbackSources[static_cast<int>(
              TransferSource::CpuPixelAccess)] ==
          beforeRead.readbackSources[static_cast<int>(
              TransferSource::CpuPixelAccess)] +
              1);

    // 整帧读取走 FrameCapture，与显式逐像素访问分开。
    tex.MarkGpuModified();
    const auto beforeFrame = SnapshotTransferStats();
    (void)tex.GetSoftwarePresentationFrame();
    const auto afterFrame = SnapshotTransferStats();
    CHECK(
        afterFrame
            .readbackSources[static_cast<int>(TransferSource::FrameCapture)] ==
        beforeFrame.readbackSources[static_cast<int>(
            TransferSource::FrameCapture)] +
            1);
}

// Phase 4：插件 staging 基址括号——整层基址指针 + 只按矩形标脏/物化，避免
// 插件写整层前先付一次整层回读。
TEST_CASE(
    "staging base write and read rect only touch the requested rectangle") {
    using namespace krkr::sdl::gpu;
    GpuFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    constexpr int w = 16;
    constexpr int h = 8;
    LocalTexture software(w, h, 0x11);
    HybridTexture tex(f.Device, &software);
    REQUIRE(tex.EnsureGpu());

    // GPU 刚整层写过，CPU 镜像尚未物化（插件即将纯覆写一块）。
    const tTVPRect dest(3, 2, 7, 4);
    REQUIRE(f.Device.FillRect(*tex.Gpu(), 0, 0, w, h, 0xFF00FF00u, true, 0));
    tex.MarkGpuModifiedRect(tTVPRect(0, 0, w, h));
    const TransferStats base = SnapshotTransferStats();

    void *basePtr = tex.BeginCpuWriteBase(dest, false);
    REQUIRE(basePtr != nullptr);
    for(int y = dest.top; y < dest.bottom; ++y) {
        auto *row = static_cast<uint8_t *>(basePtr) +
            static_cast<size_t>(y) * static_cast<size_t>(tex.GetPitch());
        for(int x = dest.left; x < dest.right; ++x)
            PutPixel(row, x, 0xAA, 0xBB, 0xCC, 0xFF);
    }
    tex.EndCpuWriteBase();

    const TransferStats afterWrite = SnapshotTransferStats();
    CHECK(afterWrite.readbacks == base.readbacks); // 纯覆写不读旧内容
    const auto pending = tex.PendingUploads();
    REQUIRE(pending.size() == 1);
    CHECK(SameRect(pending[0], dest.left, dest.top, dest.right, dest.bottom));
    REQUIRE(tex.EnsureGpu());
    const TransferStats afterUpload = SnapshotTransferStats();
    CHECK(afterUpload.uploads == afterWrite.uploads + 1);
    CHECK(afterUpload.uploadBytes ==
          afterWrite.uploadBytes +
              static_cast<long long>(dest.get_width()) * dest.get_height() * 4);

    // 读取矩形 staging：只物化请求的矩形，返回整层基址但不触发整层回读。
    REQUIRE(f.Device.FillRect(*tex.Gpu(), 0, 0, w, h, 0xFF112233u, true, 0));
    tex.MarkGpuModifiedRect(tTVPRect(0, 0, w, h));
    const tTVPRect readRect(2, 1, 6, 5);
    const TransferStats beforeRead = SnapshotTransferStats();
    tex.MaterializeCpuReadRect(readRect);
    const void *readBase = tex.CpuReadBase();
    REQUIRE(readBase != nullptr);
    const TransferStats afterRead = SnapshotTransferStats();
    CHECK(afterRead.readbacks == beforeRead.readbacks + 1);
    CHECK(afterRead.readbackBytes ==
          beforeRead.readbackBytes +
              static_cast<long long>(readRect.get_width()) *
                  readRect.get_height() * 4);
    // 请求矩形内是 GPU 新值，矩形外保留旧 CPU 值（未回读）。
    const auto *row = static_cast<const uint8_t *>(readBase) +
        static_cast<size_t>(readRect.top) * static_cast<size_t>(tex.GetPitch());
    CHECK(PixelAt(row, readRect.left) == 0xFF112233u);
}
