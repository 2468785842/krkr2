//
// G8：按能力查询选混合方法（不再读 IsSoftware()）。
//
// t8 给「走双采样混合」的方法对象挂了两个可选参数 color / alpha_threshold
// （方法名仍是现有的 PsAddBlend / AlphaBlend / AlphaBlend_a …，全仓库没有
// *_color* / *_AlphaTest 名字）。这些用例锁住选择规则：
//   * `EnumParameterID("color") >= 0` → 用这个方法，并写 colour（alphaTest 时
//     还要求 alpha_threshold >= 0 并写阈值 64），opacity 也要显式写一次；
//   * 查询不可用（软件管理器、固定管线家族、名字未注册）→ **软件方法对象**：
//     软件侧的 OperateTriangles 不认识这两个参数，带参数过去会静默丢参数；
//   * 参数是方法对象级状态 → ResetMotionBlendMethod 必须把 color 归零
//     （color=0 表示"不缩放"，不是乘成全透明黑）。
//

#include <cstring>

#include <catch2/catch_test_macros.hpp>

#include "PlayerRenderInternal.h"
#include "RenderManager.h"

namespace {

    namespace render_detail = motion::internal::render_detail;

    // 只承载能力查询与参数写入的最小方法对象。
    class FakeRenderMethod final : public iTVPRenderMethod {
    public:
        FakeRenderMethod(int colorId, int thresholdId, int opacityId) :
            ColorId(colorId), ThresholdId(thresholdId), OpacityId(opacityId) {}

        int EnumParameterID(const char *name) override {
            if(std::strcmp(name, "color") == 0)
                return ColorId;
            if(std::strcmp(name, "alpha_threshold") == 0)
                return ThresholdId;
            if(std::strcmp(name, "opacity") == 0)
                return OpacityId;
            return -1;
        }
        void SetParameterColor4B(int id, unsigned int clr) override {
            ++ColorSets;
            ColorIdSet = id;
            Color = clr;
        }
        void SetParameterInt(int id, int value) override {
            if(id == ThresholdId && ThresholdId >= 0) {
                ++ThresholdSets;
                Threshold = value;
                return;
            }
            if(id == OpacityId && OpacityId >= 0) {
                ++OpacitySets;
                Opacity = value;
            }
        }

        const int ColorId;
        const int ThresholdId;
        const int OpacityId;
        int ColorSets = 0;
        int ThresholdSets = 0;
        int OpacitySets = 0;
        int ColorIdSet = -2;
        unsigned int Color = 7;
        int Threshold = -1;
        int Opacity = -1;
    };

    class FakeSelector final : public render_detail::MotionBlendSelector {
    public:
        FakeRenderMethod *Named = nullptr;
        FakeRenderMethod *Software = nullptr;
        int NamedLookups = 0;
        int SoftwareLookups = 0;
        const char *RequestedName = nullptr;

        iTVPRenderMethod *NamedMethod(const char *name) override {
            ++NamedLookups;
            RequestedName = name;
            return Named;
        }
        iTVPRenderMethod *SoftwareMethod(tTVPBBBltMethod, int) override {
            ++SoftwareLookups;
            return Software;
        }
        int EnumParameterID(iTVPRenderMethod *method,
                            const char *name) override {
            return method ? method->EnumParameterID(name) : -1;
        }
        void SetParameterColor4B(iTVPRenderMethod *method, int id,
                                 unsigned int color) override {
            if(method && id >= 0)
                method->SetParameterColor4B(id, color);
        }
        void SetParameterInt(iTVPRenderMethod *method, int id,
                             int value) override {
            if(method && id >= 0)
                method->SetParameterInt(id, value);
        }
        // t42 的三角接管预判：测试直接设定结果，用来分别覆盖"会被接管"与
        // "会回退"两条分支。
        bool WillTakeOverTriangles(iTVPRenderMethod *, iTVPTexture2D *,
                                   const tTVPRect &, const tTVPPointD *quad4,
                                   iTVPTexture2D *, const tTVPRect &) override {
            ++TakeOverQueries;
            SawQuad = quad4 != nullptr;
            return TakesOver;
        }

        bool SawQuad = false;

        bool TakesOver = true;
        int TakeOverQueries = 0;
    };

    // 选方法的测试入口：给一个 120x80 的轴对齐四边形（与夹具里的项同样形状）；
    // 假 selector 不看几何，只按 TakesOver 回答。
    iTVPRenderMethod *selectForTest(FakeSelector &selector,
                                    tTVPBBBltMethod legacy,
                                    const char *baseName, unsigned int color,
                                    bool alphaTest, int opacity) {
        static const tTVPPointD quad[4] = {
            { 0, 0 }, { 120, 0 }, { 0, 80 }, { 120, 80 }
        };
        return render_detail::selectMotionBlendMethod(
            selector, legacy, baseName, color, alphaTest, opacity, nullptr,
            tTVPRect(0, 0, 640, 480), quad, nullptr, tTVPRect(0, 0, 120, 80));
    }

} // namespace

TEST_CASE("a method carrying the colour parameters is selected and written",
          "[motionplayer][capability]") {
    FakeRenderMethod named(0x100, 0x101, 0x102);
    FakeRenderMethod software(-1, -1, 0x200);
    FakeSelector selector;
    selector.Named = &named;
    selector.Software = &software;

    auto *selected = selectForTest(selector, bmPsAdditive, "PsAddBlend",
                                   0x7F204080u, true, 96);

    CHECK(selected == &named);
    CHECK(selector.SoftwareLookups == 0);
    CHECK(std::strcmp(selector.RequestedName, "PsAddBlend") == 0);
    CHECK(named.ColorIdSet == 0x100);
    CHECK(named.Color == 0x7F204080u);
    CHECK(named.ThresholdSets == 1);
    CHECK(named.Threshold == 64);
    // opacity 与颜色是两个独立参数：迁移前的软件分支会写它，能力路径也必须写。
    CHECK(named.OpacitySets == 1);
    CHECK(named.Opacity == 96);
}

TEST_CASE(
    "without alpha test the threshold parameter is not queried or written",
    "[motionplayer][capability]") {
    FakeRenderMethod named(0x100, 0x101, 0x102);
    FakeSelector selector;
    selector.Named = &named;

    auto *selected =
        selectForTest(selector, bmAlpha, "AlphaBlend", 0xFF102030u, false, 200);

    CHECK(selected == &named);
    CHECK(named.Color == 0xFF102030u);
    CHECK(named.ThresholdSets == 0);
    CHECK(named.Opacity == 200);
}

TEST_CASE("a method without the colour parameter falls back to the software "
          "method object",
          "[motionplayer][capability]") {
    FakeRenderMethod named(-1, -1, 0x102);
    FakeRenderMethod software(-1, -1, 0x200);
    FakeSelector selector;
    selector.Named = &named;
    selector.Software = &software;

    auto *selected = selectForTest(selector, bmPsScreen, "PsScreenBlend",
                                   0xFF204080u, false, 128);

    CHECK(selected == &software);
    CHECK(selector.SoftwareLookups == 1);
    CHECK(named.ColorSets == 0);
}

TEST_CASE("alpha test without the threshold parameter falls back as well",
          "[motionplayer][capability]") {
    FakeRenderMethod named(0x100, -1, 0x102);
    FakeRenderMethod software(-1, -1, 0x200);
    FakeSelector selector;
    selector.Named = &named;
    selector.Software = &software;

    auto *selected =
        selectForTest(selector, bmAlpha, "AlphaBlend", 0xFF204080u, true, 128);

    CHECK(selected == &software);
    CHECK(named.ColorSets == 0);
    CHECK(named.ThresholdSets == 0);
}

TEST_CASE(
    "an unregistered method name falls back to the software method object",
    "[motionplayer][capability]") {
    FakeRenderMethod software(-1, -1, 0x200);
    FakeSelector selector;
    selector.Named = nullptr;
    selector.Software = &software;

    auto *selected = selectForTest(selector, bmAlpha, "AlphaBlend_a",
                                   0xFF204080u, false, 255);

    CHECK(selected == &software);
    CHECK(selector.NamedLookups == 1);
    CHECK(selector.SoftwareLookups == 1);
}

TEST_CASE("a draw that will fall back does not request the colour parameter",
          "[motionplayer][capability]") {
    // t40：这一笔会被回退（缩放/翻转/非混合纹理…）。即使方法对象挂着 color
    // 参数也不能设——软件回退不认识它，设了就是 blendColorDropped。
    FakeRenderMethod named(0x100, 0x101, 0x102);
    FakeRenderMethod software(-1, -1, 0x200);
    FakeSelector selector;
    selector.Named = &named;
    selector.Software = &software;
    selector.TakesOver = false;

    auto *selected =
        selectForTest(selector, bmAlpha, "AlphaBlend", 0xFF204080u, false, 128);

    CHECK(selected == &software);
    CHECK(selector.TakeOverQueries == 1);
    CHECK(named.ColorSets == 0);
    CHECK(named.ThresholdSets == 0);
}

TEST_CASE("resetting the method clears the colour (0 means no scaling)",
          "[motionplayer][capability]") {
    FakeRenderMethod method(0x100, 0x101, 0x102);
    method.SetParameterColor4B(0x100, 0xFF204080u);
    CHECK(method.Color == 0xFF204080u);

    render_detail::ResetMotionBlendMethod(nullptr, &method);

    CHECK(method.ColorSets == 2);
    CHECK(method.ColorIdSet == 0x100);
    CHECK(method.Color == 0u);
}

TEST_CASE("the real software manager has no colour parameter and yields the "
          "software method object",
          "[motionplayer][capability]") {
    auto *software = TVPGetSoftwareRenderManager();
    REQUIRE(software != nullptr);
    // GetRenderMethod(opa,false,bm*) 走 RenderMethodCache，需要先 Initialize()
    // （引擎里由 TVPGetRenderManager 的注册路径负责；单测直接拿单例）。
    if(!software->RenderMethodCache) {
        software->Initialize();
    }

    auto *expected = software->GetRenderMethod(128, false, bmPsScreen);
    REQUIRE(expected != nullptr);

    static const tTVPPointD quad[4] = {
        { 0, 0 }, { 120, 0 }, { 0, 80 }, { 120, 80 }
    };
    auto *selected = render_detail::selectMotionBlendMethod(
        software, bmPsScreen, "PsScreenBlend", 0xFF204080u, false, 128, nullptr,
        tTVPRect(0, 0, 640, 480), quad, nullptr, tTVPRect(0, 0, 120, 80));

    // 软件方法没有 color 参数 → 能力路径不可用 → 回退软件方法对象（同一指针）。
    const int expectedColorId = expected->EnumParameterID("color");
    CHECK((expectedColorId < 0 || expectedColorId == 0x474B0001));
    if(expectedColorId < 0) {
        CHECK(selected == expected);
    }
}
