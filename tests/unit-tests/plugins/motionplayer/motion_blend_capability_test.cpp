//
// G8 前置（2026-12-12-motionplayer-render-manager-migration.md）：
// selectPrivateMotionGLLRenderMethodLike_0x6DD56C / selectD3DRenderMethod
// 改成「按能力查询选方法」的骨架后，同一输入必须仍然选到迁移前那个方法对象。
//
// 迁移前的形态（两份逐字重复）：
//   IsSoftware() ? GetRenderMethod(opacity,false,bm*) :
//                  GetRenderMethod("<Ps*Blend>_color[_AlphaTest]")
//
// 那 10 个 GPU 名字全仓库没有注册，两个后端今天又都如实报
// IsSoftware()==true，所以实际只跑软件分支。骨架把它写成
// render_detail::selectMotionBlendMethod：先问 IsSoftware()，非软件时才查
// color / alpha_threshold 参数（EnumParameterID >= 0）；参数缺失一律回退
// 软件分支。下面这些用例锁住路由矩阵、调用序列与方法对象身份。
//

#include <cstring>

#include <catch2/catch_test_macros.hpp>

#include "PlayerRenderInternal.h"
#include "RenderManager.h"

namespace {

    namespace render_detail = motion::internal::render_detail;

    // 只承载能力查询与参数写入的最小方法对象，不参与绘制。
    class FakeRenderMethod final : public iTVPRenderMethod {
    public:
        FakeRenderMethod(int colorId, int alphaThresholdId) :
            ColorId(colorId), AlphaThresholdId(alphaThresholdId) {}

        int EnumParameterID(const char *name) override {
            if(std::strcmp(name, "color") == 0) {
                ++ColorQueries;
                return ColorId;
            }
            if(std::strcmp(name, "alpha_threshold") == 0) {
                ++ThresholdQueries;
                return AlphaThresholdId;
            }
            return -1;
        }
        void SetParameterColor4B(int id, unsigned int clr) override {
            ++ColorSets;
            ColorIdSet = id;
            Color = clr;
        }
        void SetParameterOpa(int id, int value) override {
            ++OpaSets;
            OpaIdSet = id;
            Opa = value;
        }

        const int ColorId;
        const int AlphaThresholdId;
        int ColorQueries = 0;
        int ThresholdQueries = 0;
        int ColorSets = 0;
        int OpaSets = 0;
        int ColorIdSet = -2;
        int OpaIdSet = -2;
        unsigned int Color = 0;
        int Opa = -1;
    };

    class FakeSelector final : public render_detail::MotionBlendSelector {
    public:
        bool Software = true;
        FakeRenderMethod *Legacy = nullptr;
        FakeRenderMethod *Named = nullptr;
        int LegacyLookups = 0;
        int NamedLookups = 0;
        const char *RequestedName = nullptr;

        bool IsSoftware() override { return Software; }
        iTVPRenderMethod *LegacyMethod(tTVPBBBltMethod, int) override {
            ++LegacyLookups;
            return Legacy;
        }
        iTVPRenderMethod *MethodByName(const char *name) override {
            ++NamedLookups;
            RequestedName = name;
            return Named;
        }
        int EnumParameterID(iTVPRenderMethod *method,
                            const char *name) override {
            return method ? method->EnumParameterID(name) : -1;
        }
        void SetParameterColor4B(iTVPRenderMethod *method, int id,
                                 unsigned int color) override {
            if(method) {
                method->SetParameterColor4B(id, color);
            }
        }
        void SetParameterOpa(iTVPRenderMethod *method, int id,
                             int value) override {
            if(method) {
                method->SetParameterOpa(id, value);
            }
        }
    };

} // namespace

TEST_CASE("a software manager selects the legacy method and never probes the "
          "GPU name",
          "[motionplayer][capability]") {
    FakeRenderMethod legacyMethod(-1, -1);
    FakeRenderMethod gpuMethod(0, 1);
    FakeSelector selector;
    selector.Software = true;
    selector.Legacy = &legacyMethod;
    selector.Named = &gpuMethod;

    auto *selected = render_detail::selectMotionBlendMethod(
        selector, bmPsAdditive, "PsAddBlend_color_AlphaTest", 0xFF204080u, true,
        128);

    // 两个后端今天都是软件分支；骨架不得额外调用 GetRenderMethod(name)——
    // 那些名字未注册，会走 ReportUnsupportedOperation 打日志。
    CHECK(selected == &legacyMethod);
    CHECK(selector.LegacyLookups == 1);
    CHECK(selector.NamedLookups == 0);
    CHECK(legacyMethod.ColorSets == 0);
    CHECK(legacyMethod.OpaSets == 0);
}

TEST_CASE("an unregistered GPU name keeps returning nullptr",
          "[motionplayer][capability]") {
    FakeRenderMethod legacyMethod(-1, -1);
    FakeSelector selector;
    selector.Software = false;
    selector.Legacy = &legacyMethod;
    selector.Named = nullptr;

    auto *selected = render_detail::selectMotionBlendMethod(
        selector, bmAlpha, "AlphaBlend_color", 0xFF204080u, false, 255);

    // 迁移前非软件后端查不到方法名就返回 nullptr（这一笔不画），保持。
    CHECK(selected == nullptr);
    CHECK(selector.NamedLookups == 1);
    CHECK(selector.LegacyLookups == 0);
}

TEST_CASE("a method without the color parameter falls back to the legacy "
          "branch",
          "[motionplayer][capability]") {
    FakeRenderMethod legacyMethod(-1, -1);
    FakeRenderMethod gpuMethod(-1, -1);
    FakeSelector selector;
    selector.Software = false;
    selector.Legacy = &legacyMethod;
    selector.Named = &gpuMethod;

    auto *selected = render_detail::selectMotionBlendMethod(
        selector, bmAlpha, "AlphaBlend_color", 0xFF204080u, false, 255);

    CHECK(selected == &legacyMethod);
    CHECK(selector.LegacyLookups == 1);
    CHECK(selector.NamedLookups == 1);
    CHECK(gpuMethod.ColorQueries == 1);
    CHECK(gpuMethod.ColorSets == 0);
}

TEST_CASE("alpha test without the alpha_threshold parameter falls back to the "
          "legacy branch",
          "[motionplayer][capability]") {
    FakeRenderMethod legacyMethod(-1, -1);
    FakeRenderMethod gpuMethod(0, -1);
    FakeSelector selector;
    selector.Software = false;
    selector.Legacy = &legacyMethod;
    selector.Named = &gpuMethod;

    auto *selected = render_detail::selectMotionBlendMethod(
        selector, bmAlpha, "AlphaBlend_color_AlphaTest", 0xFF204080u, true,
        255);

    CHECK(selected == &legacyMethod);
    CHECK(selector.LegacyLookups == 1);
    CHECK(gpuMethod.ThresholdQueries == 1);
    CHECK(gpuMethod.ColorSets == 0);
    CHECK(gpuMethod.OpaSets == 0);
}

TEST_CASE("a method carrying both parameters is returned as-is with the packed "
          "color and the 64 threshold",
          "[motionplayer][capability]") {
    FakeRenderMethod legacyMethod(-1, -1);
    FakeRenderMethod gpuMethod(0, 1);
    FakeSelector selector;
    selector.Software = false;
    selector.Legacy = &legacyMethod;
    selector.Named = &gpuMethod;

    auto *selected = render_detail::selectMotionBlendMethod(
        selector, bmAlpha, "AlphaBlend_color_AlphaTest", 0x7F204080u, true, 96);

    CHECK(selected == &gpuMethod);
    CHECK(selector.LegacyLookups == 0);
    CHECK(selector.RequestedName != nullptr);
    CHECK(std::strcmp(selector.RequestedName, "AlphaBlend_color_AlphaTest") ==
          0);
    CHECK(gpuMethod.ColorIdSet == 0);
    CHECK(gpuMethod.Color == 0x7F204080u);
    CHECK(gpuMethod.OpaIdSet == 1);
    CHECK(gpuMethod.Opa == 64);
}

TEST_CASE("without alpha test the alpha_threshold parameter is not queried",
          "[motionplayer][capability]") {
    FakeRenderMethod gpuMethod(0, 1);
    FakeSelector selector;
    selector.Software = false;
    selector.Named = &gpuMethod;

    auto *selected = render_detail::selectMotionBlendMethod(
        selector, bmAlpha, "AlphaBlend_color", 0xFF102030u, false, 200);

    CHECK(selected == &gpuMethod);
    CHECK(gpuMethod.ColorQueries == 1);
    CHECK(gpuMethod.ThresholdQueries == 0);
    CHECK(gpuMethod.OpaSets == 0);
    CHECK(gpuMethod.Color == 0xFF102030u);
}

TEST_CASE("the real software manager selects the same method object as the "
          "pre-migration branch",
          "[motionplayer][capability]") {
    auto *manager = TVPGetSoftwareRenderManager();
    REQUIRE(manager != nullptr);
    if(!manager->RenderMethodCache) {
        manager->Initialize();
    }

    // 迁移前的软件分支原样：GetRenderMethod(opacity, false, bm*)。
    auto *expected = manager->GetRenderMethod(128, false, bmPsScreen);
    REQUIRE(expected != nullptr);

    auto *selected = render_detail::selectMotionBlendMethod(
        manager, bmPsScreen, "PsScreenBlend_color", 0xFF204080u, false, 128);

    CHECK(selected == expected);
    CHECK(manager->IsSoftware());
    // 软件方法没有 color 参数，骨架也不会去写它。
    CHECK(expected->EnumParameterID("color") == -1);
}
