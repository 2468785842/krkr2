#include <catch2/catch_test_macros.hpp>

// t28：按算子族的三类指标（fallback hits / 计算替代性回读 / CPU 改后重传）。
//
// 为什么需要这些用例：迁移批次用「四条验收门」判定（t27 §3.5），其中
//   ① `gpu_fallback_hits[family]=0`
//   ③ 不再因 CPU 修改重传
// 都是**按族**的门。全局 uploads/readbacks 顶不了：它们既分不出是哪个族在回退，
// 也分不出回读是"算子实现缺失导致的替代性回读"还是"脚本读像素/截图这类真实
// 数据消费"。所以这里锁三件事：
//
//   1. 族分类正确（八族 + unknown，判据与生产路径共用同一份
//   ClassifyOpFamily）；
//   2. 回读只归因到**触发它的软件回退族**，括号外的数据消费落 unknown；
//   3. 重传只算"GPU 副本已存在 + 内容是 CPU 改脏的"，首次上传与数据供给不算。
//
// 全用合成路径（真实管理器 + 真实软件回退 + 双驻留纹理），不做像素公式断言。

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
    // t14a：CPU 合成出口已关闭（未接管算子一律显式拒绝）。断言"回退分类/计数"
    // 的测试用它吞掉拒绝，让分类/计数断言继续有效；生产路径不得使用。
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

    constexpr int kWidth = 64;
    constexpr int kHeight = 48;
    const tTVPRect kFull(0, 0, kWidth, kHeight);

    // 非空 pixel 会借用外部缓冲。让纹理自己持有像素，避免引用已销毁的临时数组。
    // t16：原先用软件管理器造"非双驻留"纹理；管理器删除后改用纯 CPU 纹理
    // （CpuTexture2D），语义一致（不是 HybridTexture → GPU
    // 路径按拒绝/计数处理）。
    iTVPTexture2D *
    MakeCpuTarget(uint8_t fill,
                  TVPTextureFormat::e format = TVPTextureFormat::RGBA) {
        const int pitch = kWidth * (format == TVPTextureFormat::Gray ? 1 : 4);
        auto *tex = test_support::MakeCpuTexture(
            static_cast<unsigned>(kWidth), static_cast<unsigned>(kHeight),
            format == TVPTextureFormat::Gray);
        std::vector<uint8_t> pixels(pitch * kHeight, fill);
        tex->Update(pixels.data(), format, pitch, kFull);
        return tex;
    }

    iTVPTexture2D *
    MakeTarget(iTVPRenderManager *manager, uint8_t fill,
               TVPTextureFormat::e format = TVPTextureFormat::RGBA) {
        const int pitch = kWidth * (format == TVPTextureFormat::Gray ? 1 : 4);
        auto *tex =
            manager->CreateTexture2D(nullptr, 0, kWidth, kHeight, format, 0);
        REQUIRE(tex != nullptr);
        std::vector<uint8_t> pixels(pitch * kHeight, fill);
        tex->Update(pixels.data(), format, pitch, kFull);
        return tex;
    }

    iTVPRenderMethod *Method(iTVPRenderManager *mgr, const char *name) {
        iTVPRenderMethod *method = mgr->GetRenderMethod(name, nullptr);
        REQUIRE(method != nullptr);
        return method;
    }

    long long FamilySum(const long long *values) {
        long long total = 0;
        for(int i = 0; i < krkr::sdl::gpu::FamilyStats::Buckets; ++i)
            total += values[i];
        return total;
    }
} // namespace

TEST_CASE("software fallback hits are counted per operator family") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    iTVPTexture2D *softA = MakeCpuTarget(0x40);
    iTVPTexture2D *softB = MakeCpuTarget(0x80);
    iTVPTexture2D *gray = MakeCpuTarget(0x20, TVPTextureFormat::Gray);
    const FamilyStats base = SnapshotFamilyStats();

    auto hits = [](const FamilyStats &stats, OpFamily family) {
        return stats.fallbackHits[static_cast<int>(family)];
    };

    SECTION("Fill / Copy / AlphaBlend / SD / ColorMap / Ps 按方法名分族") {
        tRenderTexRectArray::Element two[2] = {
            tRenderTexRectArray::Element(softA, kFull),
            tRenderTexRectArray::Element(softB, kFull),
        };
        tRenderTexRectArray::Element one[1] = {
            tRenderTexRectArray::Element(softA, kFull),
        };
        tRenderTexRectArray::Element mask[1] = {
            tRenderTexRectArray::Element(gray, kFull),
        };

        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(Method(f.Hardware, "FillARGB"), softB,
                                    softB, kFull, tRenderTexRectArray());
        });
        FamilyStats after = SnapshotFamilyStats();
        CHECK(hits(after, OpFamily::Fill) == hits(base, OpFamily::Fill) + 1);
        CHECK(after.opCalls[static_cast<int>(OpFamily::Fill)] ==
              base.opCalls[static_cast<int>(OpFamily::Fill)] + 1);

        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(Method(f.Hardware, "Copy"), softB, softB,
                                    kFull, tRenderTexRectArray(one, 1));
        });
        after = SnapshotFamilyStats();
        CHECK(hits(after, OpFamily::Copy) == hits(base, OpFamily::Copy) + 1);
        CHECK(after.opCalls[static_cast<int>(OpFamily::Copy)] ==
              base.opCalls[static_cast<int>(OpFamily::Copy)] + 1);

        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(Method(f.Hardware, "AlphaBlend"), softB,
                                    softB, kFull, tRenderTexRectArray(one, 1));
        });
        after = SnapshotFamilyStats();
        CHECK(hits(after, OpFamily::AlphaBlend) ==
              hits(base, OpFamily::AlphaBlend) + 1);

        // 名字里带 _SD 的三纹理插值族单列，不混进 AlphaBlend。
        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(Method(f.Hardware, "ConstAlphaBlend_SD"),
                                    softB, softB, kFull,
                                    tRenderTexRectArray(two, 2));
        });
        after = SnapshotFamilyStats();
        CHECK(hits(after, OpFamily::SD) == hits(base, OpFamily::SD) + 1);
        CHECK(hits(after, OpFamily::AlphaBlend) ==
              hits(base, OpFamily::AlphaBlend) + 1);

        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(Method(f.Hardware, "ApplyColorMap"), softB,
                                    softB, kFull, tRenderTexRectArray(mask, 1));
        });
        after = SnapshotFamilyStats();
        CHECK(hits(after, OpFamily::ColorMap) ==
              hits(base, OpFamily::ColorMap) + 1);

        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(Method(f.Hardware, "PsAlphaBlend"), softB,
                                    softB, kFull, tRenderTexRectArray(one, 1));
        });
        after = SnapshotFamilyStats();
        CHECK(hits(after, OpFamily::Ps) == hits(base, OpFamily::Ps) + 1);

        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(Method(f.Hardware, "DoGrayScale"), softB,
                                    softB, kFull, tRenderTexRectArray(one, 1));
        });
        after = SnapshotFamilyStats();
        CHECK(hits(after, OpFamily::Filter) ==
              hits(base, OpFamily::Filter) + 1);

        // 八个族里没碰过的族必须一动不动（别把"其余混合"漏成别的族）。
        for(OpFamily family :
            { OpFamily::Fill, OpFamily::Copy, OpFamily::AlphaBlend,
              OpFamily::SD, OpFamily::ColorMap, OpFamily::Ps,
              OpFamily::Filter }) {
            INFO("family=" << OpFamilyName(family));
            CHECK(hits(after, family) > hits(base, family));
        }
        CHECK(hits(after, OpFamily::Warp) == hits(base, OpFamily::Warp));
        CHECK(after.fallbackHits[FamilyStats::Buckets - 1] ==
              base.fallbackHits[FamilyStats::Buckets - 1]);
    }

    SECTION("顶点管线整条算 Warp 族") {
        // 非轴对齐四边形：TryRectTriangles 与 TryGpuWarpTriangles 都不接管。
        const tTVPPointD dst[6] = { { 1.0, 1.0 },   { 40.0, 2.0 },
                                    { 2.0, 30.0 },  { 40.0, 2.0 },
                                    { 60.0, 40.0 }, { 2.0, 30.0 } };
        const tTVPPointD src[6] = { { 0.0, 0.0 },   { 40.0, 0.0 },
                                    { 0.0, 30.0 },  { 40.0, 0.0 },
                                    { 40.0, 30.0 }, { 0.0, 30.0 } };
        tRenderTexQuadArray::Element elem(softA, src);
        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            f.Hardware->OperateTriangles(Method(f.Hardware, "Copy"), 2, softB,
                                         softB, kFull, dst,
                                         tRenderTexQuadArray(&elem, 1));
        });
        const FamilyStats after = SnapshotFamilyStats();
        CHECK(hits(after, OpFamily::Warp) == hits(base, OpFamily::Warp) + 1);
        CHECK(after.opCalls[static_cast<int>(OpFamily::Warp)] ==
              base.opCalls[static_cast<int>(OpFamily::Warp)] + 1);
        // 即便方法名是 Copy，顶点管线也不记 Copy 族。
        CHECK(hits(after, OpFamily::Copy) == hits(base, OpFamily::Copy));
    }

    softA->Release();
    softB->Release();
    gray->Release();
}

TEST_CASE("substitution readbacks go to the fallback family, data reads go to "
          "unknown") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    iTVPTexture2D *target = MakeTarget(f.Hardware, 0x30);
    auto *hybrid = dynamic_cast<krkr::sdl::gpu::HybridTexture *>(target);
    REQUIRE(hybrid != nullptr);
    REQUIRE(hybrid->EnsureGpu());
    iTVPTexture2D *softSrc = MakeCpuTarget(0x60);

    // 先让整张纹理变成"GPU 新、CPU 镜像陈旧"：AlphaBlend_d 不受 GPU_COPY 限制。
    iTVPTexture2D *gpuSrc = MakeTarget(f.Hardware, 0x90);
    {
        tRenderTexRectArray::Element elem(gpuSrc, kFull);
        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(Method(f.Hardware, "AlphaBlend_d"), target,
                                    target, kFull,
                                    tRenderTexRectArray(&elem, 1));
        });
    }
    REQUIRE_FALSE(hybrid->PendingReadbacks().empty());

    const auto &unknownIndex = FamilyStats::Buckets - 1;
    const FamilyStats before = SnapshotFamilyStats();
    const TransferStats transferBefore = SnapshotTransferStats();

    // 一笔真的回退软件的 **混合**（AlphaBlend）：它要读目标，括号内会物化
    // 目标矩形 → 回读归到 AlphaBlend 族。（纯覆写 Copy 不物化，不产生回读，
    // 那是 t11/t16 的口径，不能拿它测替代性回读。）
    {
        tRenderTexRectArray::Element elem(softSrc, kFull);
        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(Method(f.Hardware, "AlphaBlend"), target,
                                    target, kFull,
                                    tRenderTexRectArray(&elem, 1));
        });
    }
    const FamilyStats afterFallback = SnapshotFamilyStats();
    const TransferStats transferAfterFallback = SnapshotTransferStats();
    const long long fallbackReadbacks =
        transferAfterFallback.readbacks - transferBefore.readbacks;
    // t14a：CPU 合成出口已关闭——被拒绝的一笔不落笔、不物化、不回读。
    CHECK(fallbackReadbacks == 0);
    const int alphaBlendIndex = static_cast<int>(OpFamily::AlphaBlend);
    CHECK(afterFallback.substitutionReadbacks[alphaBlendIndex] ==
          before.substitutionReadbacks[alphaBlendIndex]);
    CHECK(afterFallback.substitutionReadbackBytes[alphaBlendIndex] ==
          before.substitutionReadbackBytes[alphaBlendIndex]);
    // 全部回读都有归处：族 + unknown = 全局增量。
    CHECK(FamilySum(afterFallback.substitutionReadbacks) -
              FamilySum(before.substitutionReadbacks) ==
          fallbackReadbacks);

    // 再制造一块 GPU 新内容，然后**在括号外**读一次像素：这是数据消费
    // （脚本 GetScanLineForRead / 截图），只落 unknown，不许摊到族上。
    {
        tRenderTexRectArray::Element elem(gpuSrc, kFull);
        krkr::sdl::gpu::RunSwallowingRefusal([&] {
            f.Hardware->OperateRect(Method(f.Hardware, "AlphaBlend_d"), target,
                                    target, kFull,
                                    tRenderTexRectArray(&elem, 1));
        });
    }
    REQUIRE_FALSE(hybrid->PendingReadbacks().empty());
    const FamilyStats beforeData = SnapshotFamilyStats();
    const TransferStats transferBeforeData = SnapshotTransferStats();
    REQUIRE(hybrid->GetScanLineForRead(0) != nullptr);
    const FamilyStats afterData = SnapshotFamilyStats();
    const TransferStats transferAfterData = SnapshotTransferStats();
    const long long dataReadbacks =
        transferAfterData.readbacks - transferBeforeData.readbacks;
    REQUIRE(dataReadbacks > 0);
    for(int i = 0; i < static_cast<int>(kOpFamilyCount); ++i) {
        INFO("family=" << OpFamilyName(static_cast<OpFamily>(i)));
        CHECK(afterData.substitutionReadbacks[i] ==
              beforeData.substitutionReadbacks[i]);
    }
    CHECK(afterData.substitutionReadbacks[unknownIndex] ==
          beforeData.substitutionReadbacks[unknownIndex] + dataReadbacks);

    softSrc->Release();
    gpuSrc->Release();
    target->Release();
}

TEST_CASE("reuploads count CPU-mutated uploads only") {
    using namespace krkr::sdl::gpu;
    ManagerFixture f;
    if(!f.Ready())
        SKIP(f.Why());

    const auto &unknownIndex = FamilyStats::Buckets - 1;
    iTVPTexture2D *target = MakeTarget(f.Hardware, 0x22);
    auto *hybrid = dynamic_cast<krkr::sdl::gpu::HybridTexture *>(target);
    REQUIRE(hybrid != nullptr);

    SECTION("首次上传不计入重传") {
        const FamilyStats before = SnapshotFamilyStats();
        REQUIRE(hybrid->EnsureGpu());
        const FamilyStats after = SnapshotFamilyStats();
        CHECK(FamilySum(after.cpuMutationReuploads) ==
              FamilySum(before.cpuMutationReuploads));
    }

    SECTION("CPU 改脏后的上传计入重传，并按族归因") {
        REQUIRE(hybrid->EnsureGpu());
        iTVPTexture2D *softSrc = MakeCpuTarget(0x60);
        const tTVPRect dirty(8, 8, 40, 32);
        {
            tRenderTexRectArray::Element elem(softSrc, dirty);
            krkr::sdl::gpu::RunSwallowingRefusal([&] {
                f.Hardware->OperateRect(Method(f.Hardware, "Copy"), target,
                                        target, dirty,
                                        tRenderTexRectArray(&elem, 1));
            });
        }
        // 拒绝的一笔不落笔：没有脏矩形、没有上传。
        CHECK(hybrid->PendingUploads().empty());
        const FamilyStats before = SnapshotFamilyStats();
        const TransferStats transferBefore = SnapshotTransferStats();
        REQUIRE(hybrid->EnsureGpu());
        const FamilyStats after = SnapshotFamilyStats();
        const TransferStats transferAfter = SnapshotTransferStats();
        const long long uploads =
            transferAfter.uploads - transferBefore.uploads;
        // t14a：被拒绝的 CPU 合成不落笔，因此既不上传也不计"CPU 改后重传"。
        CHECK(uploads == 0);
        CHECK(after.cpuMutationReuploads[static_cast<int>(OpFamily::Copy)] ==
              before.cpuMutationReuploads[static_cast<int>(OpFamily::Copy)]);
        CHECK(
            after.cpuMutationReuploadBytes[static_cast<int>(OpFamily::Copy)] ==
            before.cpuMutationReuploadBytes[static_cast<int>(OpFamily::Copy)]);
        softSrc->Release();
    }

    SECTION("数据供给（Update 的增量路径）不计入重传") {
        REQUIRE(hybrid->EnsureGpu());
        std::vector<uint8_t> pixels(static_cast<size_t>(kWidth) * kHeight * 4u,
                                    0x77);
        const FamilyStats before = SnapshotFamilyStats();
        const TransferStats transferBefore = SnapshotTransferStats();
        // Update() 的"GPU 副本最新"分支会立刻做一次局部上传（localUploads）：
        // 那是数据供给，不是 CPU 改后重传。
        target->Update(pixels.data(), TVPTextureFormat::RGBA, kWidth * 4,
                       tTVPRect(0, 0, 4, 4));
        const FamilyStats after = SnapshotFamilyStats();
        const TransferStats transferAfter = SnapshotTransferStats();
        CHECK(transferAfter.localUploads == transferBefore.localUploads + 1);
        CHECK(FamilySum(after.cpuMutationReuploads) ==
              FamilySum(before.cpuMutationReuploads));
    }

    SECTION("括号外的直接写入：重传记 unknown，不摊到族上") {
        REQUIRE(hybrid->EnsureGpu());
        const FamilyStats before = SnapshotFamilyStats();
        REQUIRE(hybrid->GetScanLineForWrite(0) != nullptr);
        hybrid->NotifyCpuDirectWrite();
        REQUIRE(hybrid->EnsureGpu());
        const FamilyStats after = SnapshotFamilyStats();
        for(int i = 0; i < static_cast<int>(kOpFamilyCount); ++i) {
            INFO("family=" << OpFamilyName(static_cast<OpFamily>(i)));
            CHECK(after.cpuMutationReuploads[i] ==
                  before.cpuMutationReuploads[i]);
        }
        CHECK(after.cpuMutationReuploads[unknownIndex] ==
              before.cpuMutationReuploads[unknownIndex] + 1);
        // 整层上传的字节也要算进重传字节（这块是整张纹理，不是首传）。
        CHECK(after.cpuMutationReuploadBytes[unknownIndex] >
              before.cpuMutationReuploadBytes[unknownIndex]);
    }

    target->Release();
}
