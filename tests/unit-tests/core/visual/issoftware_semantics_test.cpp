// G7 夹具：IsSoftware() 三合一语义拆分后的三个查询（+ 像素缓冲可达性）。
//
// 背景：.agents/notes/proposed/architecture/2026-12-09-issoftware-forwarding.md
// 的 「2026-12-12 全量复核」。以前一个 `IsSoftware()` 同时回答三件事，hardware
// 后端 因为要报"CPU
// 镜像是权威"而不得不报"我是软件"，于是「后端是不是软件光栅器」 「能不能 GPU
// 合成」「插件能不能直接拿像素缓冲」全被这个 true 带偏。G7 把它们拆成：
//
//   IsSoftwareBackend()        后端是不是软件光栅器（默认按注册名判断）
//   IsGpuComposited()          这一笔能不能交给 GPU 算（默认 false，后端自报）
//   IsSoftware()               CPU 读是否同步且权威（语义写死，值不变）
//   CanAccessLayerPixels()     CPU 像素缓冲能不能直接拿去做批量写（默认 true）
//
// 本文件只钉**查询本身**的契约（默认值 + 注册名判据 + 软件管理器实例），不构造
// hardware 管理器（那要 SDL 设备；`sdlgpu_tests` 已经断言 hardware 的
// `IsSoftware()==true` / `IsGpuComposited()==true`）。

#include <catch2/catch_test_macros.hpp>

#include "RenderManager.h"

namespace {
    // 只实现纯虚接口的空后端；名字可控，用来验证"按注册名判断"的默认行为。
    // 注意不调用 Initialize()，所以不需要方法表。
    class FakeBackend final : public iTVPRenderManager {
        const char *Name;

    public:
        explicit FakeBackend(const char *name) : Name(name) {}
        const char *GetName() override { return Name; }
        krkr::render::TextureStorage GetTextureStorage() const override {
            return krkr::render::TextureStorage::Normal;
        }
        bool GetRenderStat(unsigned int &, uint64_t &) override {
            return false;
        }
        iTVPTexture2D *CreateTexture2D(const void *, int, unsigned int,
                                       unsigned int, TVPTextureFormat::e,
                                       int) override {
            return nullptr;
        }
        iTVPTexture2D *CreateTexture2D(tTVPBitmap *) override {
            return nullptr;
        }
        iTVPTexture2D *CreateTexture2D(TJS::tTJSBinaryStream *) override {
            return nullptr;
        }
        iTVPTexture2D *CreateTexture2D(unsigned int, unsigned int,
                                       iTVPTexture2D *) override {
            return nullptr;
        }
        void OperateRect(iTVPRenderMethod *, iTVPTexture2D *, iTVPTexture2D *,
                         const tTVPRect &,
                         const tRenderTexRectArray &) override {}
        void OperateTriangles(iTVPRenderMethod *, int, iTVPTexture2D *,
                              iTVPTexture2D *, const tTVPRect &,
                              const tTVPPointD *,
                              const tRenderTexQuadArray &) override {}
        void OperatePerspective(iTVPRenderMethod *, int, iTVPTexture2D *,
                                iTVPTexture2D *, const tTVPRect &,
                                const tTVPPointD *,
                                const tRenderTexQuadArray &) override {}
    };
} // namespace

// ---------------------------------------------------------------------------
// 默认值：新后端什么都不覆写时，四个查询必须各自回答自己的问题。
// ---------------------------------------------------------------------------
TEST_CASE("render manager query defaults are independent",
          "[glyph][IsSoftware]") {
    FakeBackend unknown("SomeFutureBackend");
    // 不是软件光栅器（不认识的名字一律算"非软件"，见头文件里的脆点说明）
    CHECK_FALSE(unknown.IsSoftwareBackend());
    // 能不能 GPU 合成必须自报；默认 false，不能从 IsSoftware() 反推
    CHECK_FALSE(unknown.IsGpuComposited());
    // 基类默认 IsSoftware()==false：没有 CPU 权威像素的后端才该落到这里
    CHECK_FALSE(unknown.IsSoftware());
    // 默认允许插件拿 CPU 像素缓冲（hardware 的镜像按需物化，也仍然是可写的）
    CHECK(unknown.CanAccessLayerPixels());
}

// ---------------------------------------------------------------------------
// IsSoftwareBackend()：按注册名判断，hardware 不需要在 sdl3/ 覆写。
// ---------------------------------------------------------------------------
TEST_CASE("IsSoftwareBackend keys on the registered name",
          "[glyph][IsSoftware]") {
    FakeBackend software_upper("Software"); // 软件管理器的 GetName()
    FakeBackend software_lower("software"); // 注册名
    FakeBackend hardware("hardware");
    FakeBackend odd("vulkan-direct");

    CHECK(software_upper.IsSoftwareBackend());
    CHECK(software_lower.IsSoftwareBackend()); // 大小写不敏感
    CHECK_FALSE(hardware.IsSoftwareBackend());
    // 脆点：将来出现"纯 CPU 但不是 software"的后端时，它必须自己覆写这个查询，
    // 否则会被当成非软件光栅器（今天的生产消费者只有封装修辞与诊断日志，没有
    // 行为分支，所以这里只是把语义钉住）。
    CHECK_FALSE(odd.IsSoftwareBackend());

    FakeBackend unnamed(nullptr);
    CHECK_FALSE(unnamed.IsSoftwareBackend());
}

// ---------------------------------------------------------------------------
// 软件管理器实例：三项必须互相一致（它就是软件光栅器、不自己 GPU 合成、
// CPU 读权威、插件能拿缓冲）。
// ---------------------------------------------------------------------------
TEST_CASE("the software backend answers all four queries consistently",
          "[glyph][IsSoftware]") {
    iTVPRenderManager *software = TVPGetSoftwareRenderManager();
    REQUIRE(software != nullptr);
    CHECK(software->IsSoftwareBackend()); // 是软件光栅器
    CHECK(software->IsGpuComposited() == false); // 不自己 GPU 合成
    CHECK(software->IsSoftware()); // CPU 读同步且权威
    CHECK(software->CanAccessLayerPixels()); // 插件直写扫描线可用

    // 旧封装保持原义（缓存全局管理器的 IsSoftware()），G7 没有翻它。
    CHECK(TVPIsSoftwareRenderManager() == TVPGetRenderManager()->IsSoftware());
}

// ---------------------------------------------------------------------------
// S3
// 的判据级证据：插件侧那条"拿不到缓冲就静默不画"的守卫，在**两个后端**上都必须
// 走"拿得到"这一支。
//
// hardware 后端的真实实例要 SDL 设备（`sdlgpu_tests`
// 覆盖），这里用同名假后端证明
// **判据与后端身份解耦**：名字叫 hardware 也不会把 CanAccessLayerPixels() 判成
// false ——layerExBase_GL::reset() 用的是这个查询，不是 IsSoftwareBackend()。
// ---------------------------------------------------------------------------
TEST_CASE("layer pixel access stays available regardless of backend identity",
          "[glyph][IsSoftware]") {
    FakeBackend as_software("Software");
    FakeBackend as_hardware("hardware");
    // 这正是 LayerExRaster.cpp:54 / LayerExDraw.cpp:1964-1973 的守卫条件：
    // 只有拿不到缓冲才会提前 return（静默不画）。两个后端都给 true。
    CHECK(as_software.CanAccessLayerPixels());
    CHECK(as_hardware.CanAccessLayerPixels());
    // 反过来，如果错误地改用 IsSoftwareBackend()，hardware 就会掉进"不画"分支：
    CHECK_FALSE(as_hardware.IsSoftwareBackend());
    CHECK(as_software.IsSoftwareBackend());
}
