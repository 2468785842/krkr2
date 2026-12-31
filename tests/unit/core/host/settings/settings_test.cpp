#include "TVPPlatform.h"
#include "settings/Settings.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <stdexcept>

using namespace krkr::settings;

TEST_CASE("composed settings keep live defaults", "[settings]") {
    const Settings settings;
    // t5：渲染后端只有 GPU，RenderSettings 不再有 renderer 选择项。
    REQUIRE_FALSE(settings.render.showFps);
    REQUIRE(settings.render.superResolution == SuperResolutionMode::Off);
    REQUIRE(settings.render.srSharpness == 0.5f);
    REQUIRE(settings.render.frameInterpolation == FrameInterpolationMode::Off);
    REQUIRE(settings.render.fiTarget == 60);
    REQUIRE(settings.font.defaultFont.empty());
    REQUIRE_FALSE(settings.font.forceDefaultFont);
    REQUIRE(settings.locale.userLanguage.empty());
    REQUIRE(settings.performance.memoryUsage == MemoryUsage::Unlimited);
    REQUIRE(settings.run.frames == -1);
    REQUIRE_FALSE(settings.run.headless);
    REQUIRE_FALSE(settings.run.control);
    REQUIRE_FALSE(settings.run.virtualClock);
    REQUIRE_FALSE(settings.run.seed.has_value());
#if defined(TVP_PLATFORM_ANDROID)
    REQUIRE(settings.android.fpsLimit == 60);
    REQUIRE(settings.android.keepScreenAlive);
    REQUIRE_FALSE(settings.android.virtualMouse);
    REQUIRE(settings.android.cursorScale == 0.5f);
#endif
}

TEST_CASE("scoped active settings restore the previous value", "[settings]") {
    SetActiveSettings(nullptr);
    REQUIRE_FALSE(CurrentSettings());
    REQUIRE_THROWS_AS(RequireSettings(), std::logic_error);

    auto first = std::make_shared<const Settings>();
    {
        ScopedSettings scope(first);
        REQUIRE(CurrentSettings() == first);
        auto second = std::make_shared<const Settings>();
        {
            ScopedSettings nested(second);
            REQUIRE(CurrentSettings() == second);
        }
        REQUIRE(CurrentSettings() == first);
    }
    REQUIRE_FALSE(CurrentSettings());
}
