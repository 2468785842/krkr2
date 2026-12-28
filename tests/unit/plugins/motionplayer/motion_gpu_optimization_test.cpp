#include "MotionCompute.h"
#include "MotionGridLod.h"
#include "PhysicsControl.h"
#include "SdlGpu.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <limits>

using namespace motion::detail;

TEST_CASE("motion compute reuses completed samples with fresh destinations",
          "[motionplayer][compute][tween]") {
    float a{}, b{}, c{}, d{};
    QueuedSample jobs[] = { { 10, 30, .5f, 1, &a }, { -2, 14, .5f, 2, &b } };
    const auto calls = motionGpuDispatches();
    sampleQueuedBatch(jobs, 2);
    REQUIRE(a == Catch::Approx(20));
    REQUIRE(b == Catch::Approx(2));
    const auto reused = motionGpuTransfers().tweenBatchReuses;
    jobs[0].destination = &c;
    jobs[1].destination = &d;
    sampleQueuedBatch(jobs, 2);
    CHECK(c == a);
    CHECK(d == b);
    const bool gpu = motionGpuDispatches() > calls;
    if(std::getenv("KRKR2_REQUIRE_MOTION_GPU"))
        REQUIRE(gpu);
    if(gpu) {
        CHECK(motionGpuDispatches() == calls + 1);
        CHECK(motionGpuTransfers().tweenBatchReuses == reused + 1);
    }
    jobs[1].progress = .25f;
    sampleQueuedBatch(jobs, 2);
    CHECK(d == Catch::Approx(-1));
    CHECK(b == Catch::Approx(2));
    if(gpu) {
        CHECK(motionGpuDispatches() == calls + 2);
        krkr::sdl::gpu::ResetSharedDevice();
        sampleQueuedBatch(jobs, 2);
        CHECK(motionGpuDispatches() == calls + 3);
    }
}

TEST_CASE("motion compute reuses zero-step channels but advances live bodies",
          "[motionplayer][compute][physics]") {
    EmotePhysics p;
    BustRule rule;
    rule.p = { 2, 0 };
    rule.pv = { 1, 0 };
    rule.varLr = "x";
    rule.friction = rule.spring = rule.gravity = 0;
    p.reset({ rule }, {}, {});
    p.setAnchor("", {});
    const auto sample = [&](double frames) {
        std::vector<double> values;
        p.update(
            frames,
            [&](const auto &label, double v) {
                CHECK(label == "x");
                values.push_back(v);
            },
            true);
        REQUIRE(values.size() == 1);
        return values.front();
    };
    const auto start = motionGpuDispatches();
    const double first = sample(1);
    const bool gpu = motionGpuDispatches() > start;
    if(std::getenv("KRKR2_REQUIRE_MOTION_GPU"))
        REQUIRE(gpu);
    const auto before = motionGpuTransfers();
    CHECK(sample(.25) == first);
    CHECK(sample(0) == first);
    if(gpu) {
        CHECK(motionGpuDispatches() == start + 1);
        CHECK(motionGpuTransfers().channelReads == before.channelReads);
        CHECK(motionGpuTransfers().channelReuses == before.channelReuses + 2);
    }
    const auto second = sample(.75);
    CHECK(second != first);
    const auto uploaded = motionGpuTransfers().inputUploads;
    CHECK(sample(1) != second);
    if(gpu)
        CHECK(motionGpuTransfers().inputUploads == uploaded);
    p.setAnchor("", { 2, 0 });
    CHECK(sample(0) == Catch::Approx(first));
    p.bustScale = 2;
    CHECK(sample(0) == Catch::Approx(p.response(6)).epsilon(1e-4));
    p.stopWind();
    const auto calls = motionGpuDispatches();
    CHECK(sample(0) == Catch::Approx(p.response(6)).epsilon(1e-4));
    if(gpu)
        CHECK(motionGpuDispatches() == calls + 1);
}

TEST_CASE("motion grid LOD uses triangle error and preserves folded meshes",
          "[motionplayer][mesh][lod]") {
    using krkr::mesh::motionGridStride;
    std::vector<tTVPPointD> points;
    for(int y = 0; y < 9; ++y)
        for(int x = 0; x < 9; ++x)
            points.push_back({ 4.0 * x + y, 4.0 * y });
    CHECK(motionGridStride(points.data(), 9, 9) == 4);
    CHECK(motionGridStride(points.data(), 9, 7) == 2);
    CHECK(motionGridStride(points.data(), 9, 8) == 1);
    points[2].y += .35;
    CHECK(motionGridStride(points.data(), 9, 9) == 2);
    points[7 * 9 + 8].x += .26;
    CHECK(motionGridStride(points.data(), 9, 9) == 1);
    points[7 * 9 + 8].x = std::numeric_limits<double>::quiet_NaN();
    CHECK(motionGridStride(points.data(), 9, 9) == 1);
    for(int i = 0; i < 81; ++i)
        points[i] = { -.1 * (i % 9), .1 * (i / 9) };
    CHECK(motionGridStride(points.data(), 9, 9) == 4);
    points[1].x = .01;
    CHECK(motionGridStride(points.data(), 9, 9) == 1);
}
