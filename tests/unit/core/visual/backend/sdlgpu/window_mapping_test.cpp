#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "event/FrameStep.h"
#include "sdl3/DesktopFramePacer.h"
#include "sdl3/FrameRates.h"
#include "sdl3/WindowMapping.h"
#include <string_view>

// 图层 1280x720、窗口逻辑 1280x692（macOS 上窗口被菜单栏挤掉 28pt，物理
// 2560x1384）时：scale = min(1280/1280, 692/720) = 0.9611，offY = 0，
// offX = (1280 - 1230.2)/2 ≈ 24.9。
using krkr::sdl::MapLayerToWindow;
using krkr::sdl::MapWindowToLayer;

TEST_CASE("Window point maps through the letterbox into layer coordinates") {
    constexpr float layerW = 1280.0f;
    constexpr float layerH = 720.0f;
    constexpr float windowW = 1280.0f;
    constexpr float windowH = 692.0f;

    SECTION("视觉中心映射到图层中心") {
        const auto point =
            MapWindowToLayer(windowW, windowH, layerW, layerH, 640.0f, 346.0f);
        REQUIRE(point.x == Catch::Approx(640.0f).margin(0.5f));
        REQUIRE(point.y == Catch::Approx(360.0f).margin(0.5f));
    }

    SECTION("左右留边：窗口左边缘落在图层外侧") {
        const auto left =
            MapWindowToLayer(windowW, windowH, layerW, layerH, 0.0f, 346.0f);
        REQUIRE(left.x == Catch::Approx(-25.9f).margin(1.0f));
        const auto right =
            MapWindowToLayer(windowW, windowH, layerW, layerH, 1280.0f, 346.0f);
        REQUIRE(right.x == Catch::Approx(1305.9f).margin(1.0f));
        // 图层左右沿对应的窗口横坐标对称。
        const auto atLeftEdge =
            MapLayerToWindow(windowW, windowH, layerW, layerH, 0.0f, 360.0f);
        const auto atRightEdge =
            MapLayerToWindow(windowW, windowH, layerW, layerH, 1280.0f, 360.0f);
        REQUIRE(atLeftEdge.x == Catch::Approx(24.9f).margin(1.0f));
        REQUIRE(atRightEdge.x == Catch::Approx(1255.1f).margin(1.0f));
    }

    SECTION("往返一致：图层 -> 窗口 -> 图层") {
        for(const float xy : { 0.0f, 320.0f, 640.0f, 960.0f, 1279.0f }) {
            const auto window = MapLayerToWindow(windowW, windowH, layerW,
                                                 layerH, xy, xy * 0.5f);
            const auto layer = MapWindowToLayer(windowW, windowH, layerW,
                                                layerH, window.x, window.y);
            REQUIRE(layer.x == Catch::Approx(xy).margin(0.01f));
            REQUIRE(layer.y == Catch::Approx(xy * 0.5f).margin(0.01f));
        }
    }

    SECTION("上下留边：窗口比图层更高时纵向居中") {
        // 逻辑 1600x900、图层 1280x720：scale = 1.25，offX = 0，offY = 0 以外
        // 的高窗口（1600x1000）offY = (1000 - 900)/2 = 50。
        const auto point =
            MapWindowToLayer(1600.0f, 1000.0f, layerW, layerH, 800.0f, 500.0f);
        REQUIRE(point.x == Catch::Approx(640.0f).margin(0.5f));
        REQUIRE(point.y == Catch::Approx(360.0f).margin(0.5f));
        const auto top =
            MapWindowToLayer(1600.0f, 1000.0f, layerW, layerH, 800.0f, 0.0f);
        REQUIRE(top.y == Catch::Approx(-40.0f).margin(1.0f));
    }

    SECTION("等比窗口（无留边）是恒等缩放") {
        const auto point =
            MapWindowToLayer(1280.0f, 720.0f, layerW, layerH, 640.0f, 360.0f);
        REQUIRE(point.x == Catch::Approx(640.0f).margin(0.001f));
        REQUIRE(point.y == Catch::Approx(360.0f).margin(0.001f));
        // 放大到 2x 逻辑尺寸时，映射仍然只是缩放，不做平移。
        const auto zoomed =
            MapWindowToLayer(2560.0f, 1440.0f, layerW, layerH, 1280.0f, 720.0f);
        REQUIRE(zoomed.x == Catch::Approx(640.0f).margin(0.001f));
        REQUIRE(zoomed.y == Catch::Approx(360.0f).margin(0.001f));
    }

    SECTION("退化尺寸不产生 NaN") {
        for(const auto size : { std::pair<float, float>{ 0.0f, 0.0f },
                                { 1280.0f, 0.0f },
                                { 0.0f, 692.0f } }) {
            const auto point = MapWindowToLayer(size.first, size.second, layerW,
                                                layerH, 10.0f, 10.0f);
            REQUIRE(point.x == 0.0f);
            REQUIRE(point.y == 0.0f);
        }
    }
}

TEST_CASE("Retina physical pixels do not affect input mapping") {
    constexpr float layerW = 1280.0f;
    constexpr float layerH = 720.0f;
    // 逻辑尺寸是 SDL 事件坐标的空间：同一逻辑窗口下，物理像素翻倍不改变结果。
    constexpr float windowW = 1280.0f;
    constexpr float windowH = 692.0f;

    const auto logical =
        MapWindowToLayer(windowW, windowH, layerW, layerH, 640.0f, 346.0f);
    REQUIRE(logical.x == Catch::Approx(640.0f).margin(0.5f));
    REQUIRE(logical.y == Catch::Approx(360.0f).margin(0.5f));

    // 回归用例：把物理像素（2560x1384）当窗口尺寸喂进去，就是旧实现的
    // 错误结果——scale=1.922、offX=49.8，点中心被映射到 layer (307,180)，
    // 即左上方向约一半的位置。断言钉住 bug 的数值特征，防止有人再把
    // SDL_GetWindowSizeInPixels 接回输入映射。
    const auto wrong =
        MapWindowToLayer(2560.0f, 1384.0f, layerW, layerH, 640.0f, 346.0f);
    REQUIRE(wrong.x == Catch::Approx(307.0f).margin(1.0f));
    REQUIRE(wrong.y == Catch::Approx(180.0f).margin(1.0f));
    REQUIRE(wrong.x < logical.x / 2.0f);
}

TEST_CASE("Window rates separate engine updates from presentation", "[fps]") {
    krkr::sdl::FrameRates rates{ 100 };
    // 静止画面也能推进引擎。采样窗口未满时保留计数。
    rates.RecordUpdate(1500000);
    REQUIRE_FALSE(rates.Sample(500000099));
    rates.RecordUpdate(2000000);
    REQUIRE(rates.Sample(500000100));
    REQUIRE(std::string_view(rates.text) == "FPS:0 UPS:4 1.8ms");

    // 仅重绘窗口不会新增引擎更新。跨过采样间隔时使用实际经过时间。
    rates.presented = 3;
    REQUIRE(rates.Sample(1500000100));
    REQUIRE(std::string_view(rates.text) == "FPS:3 UPS:0 0.0ms");
    rates.presented = 3;
    REQUIRE_FALSE(rates.Sample(2500000100));
    REQUIRE(rates.Sample(3000000100));
    REQUIRE(std::string_view(rates.text) == "FPS:0 UPS:0 0.0ms");
}

TEST_CASE("Desktop pacing observes animation requests for one update only",
          "[fps]") {
    using krkr::event::AnimationFrameHint;
    AnimationFrameHint current;
    REQUIRE_FALSE(current.Requested());
    AnimationFrameHint::Request();
    AnimationFrameHint::Request();
    REQUIRE(current.Requested());
    AnimationFrameHint next;
    REQUIRE_FALSE(next.Requested());
}

TEST_CASE("Desktop pacing requires consecutive foreground layer frames",
          "[fps]") {
    krkr::sdl::DesktopFramePacer pacer;
    REQUIRE(pacer.WaitMs(7, 0) == 16);
    pacer.Record(7, 0);
    REQUIRE(pacer.WaitMs(7, 75'000'000) == 16);
    pacer.Record(7, 91'000'000);
    REQUIRE(pacer.WaitMs(7, 166'000'000) == 0);
    REQUIRE(pacer.WaitMs(0, 166'000'000) == 16);
    REQUIRE(pacer.WaitMs(8, 166'000'000) == 16);

    // 换焦点或某轮没有提交新图层时，不沿用之前的连续刷新。
    pacer.Record(8, 166'000'000);
    REQUIRE(pacer.WaitMs(8, 220'000'000) == 16);
    pacer.Record(8, 236'000'000);
    REQUIRE(pacer.WaitMs(8, 262'000'000) == 0);
    pacer.Record(0, 262'000'000);
    pacer.Record(8, 280'000'000);
    REQUIRE(pacer.WaitMs(8, 310'000'000) == 16);
}

TEST_CASE("Desktop pacing deducts frame work without catching up", "[fps]") {
    krkr::sdl::DesktopFramePacer pacer;
    constexpr std::uint64_t start = 5'000'000'000;
    pacer.Record(1, start - 20'000'000);
    pacer.Record(1, start);
    REQUIRE(pacer.WaitMs(1, start - 1) == 16);
    REQUIRE(pacer.WaitMs(1, start) == 16);
    REQUIRE(pacer.WaitMs(1, start + 5'000'000) == 12);
    REQUIRE(pacer.WaitMs(1, start + 16'000'000) == 1);
    REQUIRE(pacer.WaitMs(1, start + 16'666'667) == 0);
    REQUIRE(pacer.WaitMs(1, start + 750'000'000) == 0);

    // 长帧之后只轮询一次，下一帧按自身的工作时间重新等待。
    pacer.Record(1, start + 750'000'000);
    REQUIRE(pacer.WaitMs(1, start + 752'000'000) == 15);
    // 事件提前唤醒时也从最新一次更新起算。
    pacer.Record(1, start + 754'000'000);
    REQUIRE(pacer.WaitMs(1, start + 755'000'000) == 16);
}
