#include "FirstFrameGate.h"
#include <catch2/catch_test_macros.hpp>

using krkr::sdl::FirstFrameGate;
using krkr::sdl::ReportFirstFrame;

TEST_CASE("Android secondary window can dismiss the startup overlay first") {
    FirstFrameGate surface, main, auxiliary;
    // 主窗口隐藏，副窗口先完成一次前台呈现。
    const auto first = ReportFirstFrame(auxiliary, &surface, false, true, true);
    REQUIRE_FALSE(first.mainWindow);
    REQUIRE(first.androidSurface);
    // 第五秒切回主窗口，保留独立的主窗口首帧事件。
    const auto switched = ReportFirstFrame(main, &surface, true, true, true);
    REQUIRE(switched.mainWindow);
    REQUIRE_FALSE(switched.androidSurface);
    const auto repeated = ReportFirstFrame(main, &surface, true, true, true);
    REQUIRE_FALSE(repeated.mainWindow);
    REQUIRE_FALSE(repeated.androidSurface);
}

TEST_CASE("Android first frame ignores a non-front or invalid window") {
    FirstFrameGate surface, auxiliary;
    REQUIRE_FALSE(ReportFirstFrame(auxiliary, &surface, false, true, false)
                      .androidSurface);
    REQUIRE_FALSE(ReportFirstFrame(auxiliary, &surface, false, false, true)
                      .androidSurface);
    REQUIRE(ReportFirstFrame(auxiliary, &surface, false, true, true)
                .androidSurface);
    REQUIRE_FALSE(ReportFirstFrame(auxiliary, &surface, false, true, true)
                      .androidSurface);
}

TEST_CASE("Android first frame notifications belong to the game session") {
    FirstFrameGate firstSession, firstMain;
    const auto first =
        ReportFirstFrame(firstMain, &firstSession, true, true, true);
    REQUIRE(first.mainWindow);
    REQUIRE(first.androidSurface);
    REQUIRE_FALSE(ReportFirstFrame(firstMain, &firstSession, true, true, true)
                      .androidSurface);

    FirstFrameGate nextSession, nextMain;
    const auto next =
        ReportFirstFrame(nextMain, &nextSession, true, true, true);
    REQUIRE(next.mainWindow);
    REQUIRE(next.androidSurface);
}

TEST_CASE("Desktop first frame keeps the main window event without Android "
          "notification") {
    FirstFrameGate main, auxiliary;
    const auto secondary =
        ReportFirstFrame(auxiliary, nullptr, false, true, true);
    REQUIRE_FALSE(secondary.mainWindow);
    REQUIRE_FALSE(secondary.androidSurface);
    const auto primary = ReportFirstFrame(main, nullptr, true, true, true);
    REQUIRE(primary.mainWindow);
    REQUIRE_FALSE(primary.androidSurface);
    REQUIRE_FALSE(ReportFirstFrame(main, nullptr, true, true, true).mainWindow);
}
