#include "MotionCompute.h"
#include "MotionQueuedAnimators.h"
#include "EmoteTween.h"
#include "FrameDiagnostics.h"
#include "PhysicsControl.h"
#include "SdlGpu.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <tuple>

using namespace motion::detail;

namespace {
    Catch::Approx gpuApprox(double expected) {
        // Physics and tween evaluation run in float32 compute shaders; GPU
        // atan/pow precision differs by driver (lavapipe is about 2e-5
        // relative from CPU doubles, Metal pow about 1 ulp off).
        return Catch::Approx(expected).epsilon(1e-4);
    }
} // namespace

TEST_CASE("motion compute samples sparse transform channels",
          "[motionplayer][compute][tween]") {
    EmoteTween x, y, angle, idle;
    x.set(-8, 17, 2, 12, -0.5);
    y.set(4, 0, 2);
    angle.set(90, -30, 2, 12, 2);
    auto before = motionGpuDispatches();
    for(double tick : { 0., 7., 14., 25. }) {
        auto values = sampleTransforms({ &x, &y, &idle, &idle, &angle }, tick);
        CHECK(values[0] == Catch::Approx(x.value(tick)));
        CHECK(values[1] == 0.);
        CHECK(values[4] == Catch::Approx(angle.value(tick)));
    }
    if(std::getenv("KRKR2_REQUIRE_MOTION_GPU"))
        REQUIRE(motionGpuDispatches() > before);
}

TEST_CASE("motion compute preserves fixed steps and ordered physics writes",
          "[motionplayer][compute][physics]") {
    EmotePhysics p;
    BustRule b;
    b.gravity = 0;
    b.friction = 0.25;
    b.spring = 0.5;
    b.p = { 4, 0, 0 };
    ChainRule chain;
    chain.gravity = 0;
    chain.frictionX = 0;
    chain.bendRate = 0.25;
    chain.segments.resize(2);
    chain.segments[0].p = { 5, 0, 0 };
    chain.segments[0].length = 1;
    chain.segments[1].p = { 8, 0, 0 };
    chain.segments[1].length = 2;
    p.reset({ b }, { chain }, { chain });
    p.setAnchor("", {});
    auto before = motionGpuDispatches();
    std::vector<double> values;
    auto write = [&](const auto &, double v) { values.push_back(v); };
    p.update(0.5, write);
    CHECK(motionGpuDispatches() == before);
    CHECK(values.at(0) == gpuApprox(p.response(4)));
    values.clear();
    p.update(0.5, write);
    REQUIRE(values.size() == 8);
    CHECK(values[0] == gpuApprox(p.response(2.5)));
    for(size_t start : { 2u, 5u }) {
        CHECK(values[start] == gpuApprox(p.response(4)));
        CHECK(values[start + 1] == gpuApprox(p.response(6)));
        CHECK(values[start + 2] == gpuApprox(p.response(-1)));
    }
    if(std::getenv("KRKR2_REQUIRE_MOTION_GPU"))
        REQUIRE(motionGpuDispatches() == before + 1);
}

TEST_CASE("motion compute preserves subframe progress after a long clock",
          "[motionplayer][compute][tween]") {
    constexpr double start = 16777216.0;
    EmoteTween x, scale, idle;
    x.set(-3, 9, start, 2);
    scale.set(1, 5, start, 2, 1);
    const TransformChannels channels{ &x, &idle, &scale, &idle, &idle };
    const auto before = motionGpuTransfers();
    const auto result = sampleTransforms(channels, start + 1.0);
    CHECK(result[0] == gpuApprox(3.0));
    CHECK(result[2] == gpuApprox(2.0));
    const auto after = motionGpuTransfers();
    CHECK(after.deviceChecks == before.deviceChecks + 1);
    if(std::getenv("KRKR2_REQUIRE_MOTION_GPU")) {
        CHECK(after.tweenReads == before.tweenReads + 1);
        CHECK(after.fenceWaits == before.fenceWaits + 1);
    }
    const auto quarter = sampleTransforms(channels, start + 0.5);
    CHECK(quarter[0] == Catch::Approx(0).margin(1e-5));
    CHECK(quarter[2] == gpuApprox(1.25));
}

TEST_CASE("queued motion retains float delta before easing",
          "[motionplayer][compute][tween]") {
    auto before = motionGpuDispatches();
    CHECK(sampleQueuedValue(4, 20, 0.5f, 2) == gpuApprox(8));
    CHECK(sampleQueuedValue(4, 20, 0.25f, 0.5f) == gpuApprox(12));
    CHECK(sampleQueuedValue(1e8f, 1, 0.5f, 1) == gpuApprox(50000000.f));
    if(std::getenv("KRKR2_REQUIRE_MOTION_GPU"))
        REQUIRE(motionGpuDispatches() == before + 3);
}

TEST_CASE("motion controller batches preserve ordered writes and substeps",
          "[motionplayer][compute][tween]") {
    auto run = [](bool batch) {
        std::array<VariableAnimatorBucket, 6> buckets;
        const char *labels[] = { "v", "4", "5", "6", "8", "7" };
        for(size_t i = 0; i < buckets.size(); ++i) {
            auto &q = buckets[i][labels[i]].queue;
            q.push_back({ -3.f, .25f, 1.f });
            q.push_back({ 20.f + i, 4.f, .5f + .25f * i });
        }
        std::vector<std::tuple<std::string, float, bool>> writes;
        const auto before = motionGpuTransfers();
        stepQueuedBuckets(
            buckets[0],
            { &buckets[1], &buckets[2], &buckets[3], &buckets[4], &buckets[5] },
            2., batch,
            [&](const auto &label, float value, bool dirty) {
                writes.emplace_back(label, value, dirty);
            },
            [&] { writes.emplace_back("|", 0.f, false); });
        const auto after = motionGpuTransfers();
        if(std::getenv("KRKR2_REQUIRE_MOTION_GPU")) {
            const auto expected = batch ? 2u : 11u;
            CHECK(after.tweenReads - before.tweenReads == expected);
            CHECK(after.fenceWaits - before.fenceWaits == expected);
        }
        std::string order;
        for(const auto &write : writes)
            order += std::get<0>(write);
        CHECK(order == "v45687|45687|");
        return writes;
    };
    const auto serial = run(false);
    CHECK(run(true) == serial);
}

TEST_CASE("motion controller endpoints need no GPU submission",
          "[motionplayer][compute][tween]") {
    std::array<VariableAnimatorBucket, 6> buckets;
    buckets[0]["v"].queue.push_back({ 9.f, .5f, 2.f });
    buckets[1]["v"].queue.push_back({ 4.f, 1.f, 1.f });
    buckets[5]["idle"].currentValue = -1;
    std::vector<std::pair<float, bool>> writes;
    const auto before = motionGpuDispatches();
    stepQueuedBuckets(
        buckets[0],
        { &buckets[1], &buckets[2], &buckets[3], &buckets[4], &buckets[5] }, 1.,
        true,
        [&](const auto &, float value, bool dirty) {
            writes.emplace_back(value, dirty);
        },
        [] {});
    const std::vector<std::pair<float, bool>> expected{ { 9.f, true },
                                                        { 4.f, false },
                                                        { -1.f, false } };
    CHECK(writes == expected);
    CHECK(buckets[0].empty());
    CHECK(buckets[1].size() == 1);
    CHECK(motionGpuDispatches() == before);
}

TEST_CASE("motion compute keeps unobserved physics on device until queried",
          "[motionplayer][compute][physics]") {
    EmotePhysics p;
    BustRule b;
    b.p = { 3, 0, 0 };
    b.gravity = 0;
    b.spring = 0;
    b.friction = 0;
    b.pv = { 1, 0, 0 };
    p.reset({ b }, {}, {});
    p.setAnchor("", {});
    auto before = motionGpuTransfers();
    const auto calls = motionGpuDispatches();
    size_t writes = 0;
    for(int i = 0; i < 8; ++i)
        p.update(3, [&](const auto &, double) { ++writes; }, true);
    auto after = motionGpuTransfers();
    CHECK(writes == 0);
    if(std::getenv("KRKR2_REQUIRE_MOTION_GPU")) {
        CHECK(motionGpuDispatches() == calls + 8);
        CHECK(after.stateUploads == before.stateUploads + 1);
        CHECK(after.stateReads == before.stateReads);
        CHECK(after.channelReads == before.channelReads);
    }
    auto sample = [](EmotePhysics &body, double frames) {
        std::vector<double> out;
        body.update(frames, [&](const auto &, double v) { out.push_back(v); });
        return out.at(0);
    };
    CHECK(sample(p, 0) == gpuApprox(p.response(27)));
    if(std::getenv("KRKR2_REQUIRE_MOTION_GPU")) {
        CHECK(motionGpuTransfers().channelReads == after.channelReads + 1);
        CHECK(motionGpuTransfers().stateReads == after.stateReads);
    }
    auto fork = p;
    CHECK(sample(fork, 2) == gpuApprox(p.response(29)));
    CHECK(sample(p, 1) == gpuApprox(p.response(28)));
    std::string snapshot;
    p.appendDebugState(snapshot);
    CHECK(snapshot.find("\"p\":[28,0,0]") != std::string::npos);
    p.reset({ b }, {}, {});
    p.setAnchor("", {});
    CHECK(sample(p, 1) == gpuApprox(p.response(4)));
}

TEST_CASE("motion physics joins changed inputs only when observed",
          "[motionplayer][compute][physics]") {
    auto run = [](bool deferred) {
        EmotePhysics p;
        ChainRule rule;
        rule.segments.resize(2);
        rule.segments[0].length = rule.segments[1].length = 1;
        p.reset({}, { rule }, {});
        p.startWind(-8, 8, 1, 2, 4);
        const auto before = motionGpuTransfers();
        for(double x : { 1., -2. }) {
            p.setAnchor("", { x, 0 });
            p.hairForce = { x, -x };
            p.update(1, [](const auto &, double) {}, deferred);
        }
        std::string snapshot;
        p.appendDebugState(snapshot);
        if(std::getenv("KRKR2_REQUIRE_MOTION_GPU")) {
            const auto after = motionGpuTransfers();
            CHECK(after.inputUploads == before.inputUploads + 2);
            CHECK(after.stateReads == before.stateReads + 1);
            CHECK(after.fenceWaits == before.fenceWaits + (deferred ? 1 : 3));
        }
        return snapshot;
    };
    const auto sync = run(false);
    CHECK(run(true) == sync);

    EmotePhysics discarded;
    discarded.reset({ BustRule{} }, {}, {});
    discarded.setAnchor("", {});
    discarded.update(1, [](const auto &, double) {}, true);
    const auto waits = motionGpuTransfers().fenceWaits;
    discarded.reset({}, {}, {});
    CHECK(motionGpuTransfers().fenceWaits == waits);
}

TEST_CASE("motion compute late anchors and wind match split steps",
          "[motionplayer][compute][physics]") {
    ChainRule c;
    c.baseLayer = "late";
    c.segments.resize(3);
    for(auto &s : c.segments) {
        s.length = 2;
        s.p = { 1, 2, 3 };
    }
    c.varLr = "x";
    EmotePhysics a, b;
    for(auto *p : { &a, &b }) {
        p->reset({}, { c }, {});
        p->startWind(-40, 40, 5, 2, 7);
        p->update(4, [](const auto &, double) { FAIL("unavailable anchor"); });
        p->setAnchor("late", { 3, 2, 0 });
    }
    double x = 0, y = 0;
    a.update(15, [&](const auto &, double v) { x = v; }, true);
    for(int i = 0; i < 15; ++i)
        b.update(1, [&](const auto &, double v) { y = v; }, true);
    CHECK(x == Catch::Approx(y));
    std::string left, right;
    a.appendDebugState(left);
    b.appendDebugState(right);
    CHECK(left == right);
    a.stopWind();
    left.clear();
    a.appendDebugState(left);
    CHECK(left.find("\"gusts\":[]") != std::string::npos);
}

TEST_CASE("motion compute reports submits waits and readbacks per frame",
          "[motionplayer][compute][diagnostics]") {
    using namespace krkr::frame_stats;
    Counters first, next;
    struct RestoreCounters {
        Counters *previous = current;
        ~RestoreCounters() { current = previous; }
    } restore;
    EmotePhysics p;
    p.reset({ BustRule{} }, {}, {});
    p.setAnchor("", {});
    const auto before = motionGpuDispatches();
    current = &first;
    p.update(1, [](const auto &, double) { FAIL("unnamed output"); }, true);
    CHECK(first.motionReadbackBytes == 0);
    if(std::getenv("KRKR2_REQUIRE_MOTION_GPU"))
        REQUIRE(motionGpuDispatches() > before);
    if(motionGpuDispatches() == before)
        SKIP("GPU physics unavailable");
    // 初始状态、输入和物理推进同次提交，没有通道消费者就不用等。
    CHECK(first.motionGpuSubmit.calls == 1);
    CHECK(first.motionGpuWait.calls == 0);

    current = &next;
    p.update(0, [](const auto &, double) {});
    CHECK(next.motionGpuSubmit.calls == 1);
    CHECK(next.motionGpuWait.calls == 1);
    CHECK(next.motionChannelReads == 1);
    // 弹簧只发布水平和竖直两个通道。
    CHECK(next.motionReadbackBytes == 2 * sizeof(float));
    std::string snapshot;
    p.appendDebugState(snapshot);
    CHECK(next.motionStateReads == 1);
    // 一条规则和一个质点各 20 个 float，风场 386 个 float。
    CHECK(next.motionReadbackBytes == (2 + 2 * 20 + 386) * sizeof(float));

    // 第二次插值复用结果，不再提交、等待或读回。
    for(int i = 0; i < 2; ++i)
        CHECK(sampleQueuedValue(13, 25, .5f, 1) == gpuApprox(19));
    CHECK(next.motionTweenReads == 1);
    CHECK(next.motionReadbackBytes == (2 + 2 * 20 + 386 + 1) * sizeof(float));
    CHECK(next.motionGpuSubmit.calls == 3);
    CHECK(next.motionGpuWait.calls == 3);
}

TEST_CASE("motion compute batches independent queued samples",
          "[motionplayer][compute][tween]") {
    float x = 0, y = 0, z = 0;
    const QueuedSample batch[] = { { 4, 20, .5f, 2, &x },
                                   { 4, 20, .25f, .5f, &y },
                                   { 12, -8, .5f, 1, &z } };
    auto before = motionGpuDispatches();
    sampleQueuedBatch(batch, 3);
    CHECK(x == gpuApprox(8));
    CHECK(y == gpuApprox(12));
    CHECK(z == gpuApprox(2));
    if(std::getenv("KRKR2_REQUIRE_MOTION_GPU"))
        CHECK(motionGpuDispatches() == before + 1);
}

TEST_CASE("motion compute rotates external forces before integration",
          "[motionplayer][compute][physics]") {
    EmotePhysics p;
    BustRule b;
    b.gravity = 2;
    b.friction = 0;
    p.reset({ b }, {}, {});
    p.rotation = 1.5707963267948966;
    p.bustForce = { 3, 0, 4 };
    p.setAnchor("", {});
    std::vector<double> values;
    p.update(1, [&](const auto &, double v) { values.push_back(v); });
    REQUIRE(values.size() == 2);
    CHECK(values[0] == gpuApprox(p.response(2)));
    CHECK(values[1] == gpuApprox(p.response(-3)));
}

TEST_CASE("motion compute recreates device resources after shared reset",
          "[motionplayer][compute]") {
    EmotePhysics resident;
    BustRule rule;
    rule.p = { 3, 0, 0 };
    rule.gravity = 0;
    rule.spring = 0;
    rule.friction = 0;
    rule.pv = { 1, 0, 0 };
    resident.reset({ rule }, {}, {});
    resident.setAnchor("", {});
    resident.update(3, [](const auto &, double) {}, true);
    float first = 0;
    const QueuedSample beforeReset{ 4, 20, .5f, 2, &first };
    sampleQueuedBatch(&beforeReset, 1);
    CHECK(first == gpuApprox(8));
    const auto dispatchesBefore = motionGpuDispatches();
    const auto before = motionGpuTransfers();
    auto fork = resident;
    krkr::sdl::gpu::ResetSharedDevice();
    std::string snapshot;
    fork.appendDebugState(snapshot);
    CHECK(snapshot.find("\"p\":[6,0,0]") != std::string::npos);
    float second = 0;
    const QueuedSample afterReset{ 4, 20, .25f, .5f, &second };
    sampleQueuedBatch(&afterReset, 1);
    CHECK(second == gpuApprox(12));
    resident.update(3, [](const auto &, double) {}, true);
    if(std::getenv("KRKR2_REQUIRE_MOTION_GPU")) {
        REQUIRE(motionGpuDispatches() == dispatchesBefore + 2);
        REQUIRE(krkr::sdl::gpu::SharedDeviceCreateCount() >= 2);
        CHECK(motionGpuTransfers().stateReads == before.stateReads + 1);
        CHECK(motionGpuTransfers().resetSnapshots == before.resetSnapshots + 1);
    }
    const auto sample = [](EmotePhysics &body, int frames) {
        std::vector<double> values;
        body.update(frames,
                    [&](const auto &, double v) { values.push_back(v); });
        REQUIRE(values.size() == 2);
        return values.front();
    };
    CHECK(sample(resident, 0) == gpuApprox(resident.response(9)));
    CHECK(sample(fork, 2) == gpuApprox(fork.response(8)));
    CHECK(sample(resident, 1) == gpuApprox(resident.response(10)));
    EmotePhysics fresh;
    fresh.reset({ rule }, {}, {});
    fresh.setAnchor("", {});
    std::vector<double> values;
    fresh.update(3, [&](const auto &, double v) { values.push_back(v); });
    REQUIRE(values.size() == 2);
    CHECK(values[0] == gpuApprox(fresh.response(6)));
}

TEST_CASE(
    "motion physics packs only observed channels and restores full output",
    "[motionplayer][physics][compute]") {
    EmotePhysics p;
    BustRule b;
    b.p = { 0.5, 2, 0 };
    b.gravity = 0;
    b.spring = 0;
    b.varUd = "y";
    ChainRule c;
    c.varLrm = "first";
    c.varUd = "vertical";
    c.segments.resize(2);
    c.segments.front().p = { 1, 3 };
    c.segments.back().p = { 2, 5 };
    c.segments.front().length = c.segments.back().length = 4;
    p.reset({ b }, { c }, {});
    p.setAnchor("", {});
    struct Work final : PhysicsChannelPreparation {
        int calls = 0;
        void prepare() noexcept override { ++calls; }
    } work;
    using namespace krkr::frame_stats;
    Counters stats{};
    struct Restore {
        Counters *saved = current;
        ~Restore() { current = saved; }
    } restore;
    current = &stats;
    std::vector<std::pair<std::string, double>> named;
    p.update(
        1,
        [&](const auto &label, double value) {
            named.emplace_back(label, value);
        },
        true, &work);
    REQUIRE(named.size() == 3);
    CHECK(named[0].first == "y");
    CHECK(named[1].first == "first");
    CHECK(named[2].first == "vertical");
    if(std::getenv("KRKR2_REQUIRE_MOTION_GPU"))
        REQUIRE(stats.motionChannelReads == 1);
    if(stats.motionChannelReads) {
        CHECK(work.calls == 1);
        CHECK(stats.motionReadbackBytes == 3 * sizeof(float));
    }
    std::vector<double> all;
    p.update(0, [&](const auto &, double value) { all.push_back(value); });
    REQUIRE(all.size() == 5);
    CHECK(all[0] == gpuApprox(p.response(.5)));
    CHECK(all[1] == named[0].second);
    CHECK(all[2] == named[1].second);
    CHECK(all[3] == gpuApprox(p.response(2)));
    CHECK(all[4] == named[2].second);
    if(stats.motionChannelReads) {
        CHECK(stats.motionChannelReads == 2);
        CHECK(stats.motionReadbackBytes == 8 * sizeof(float));
    }
}

TEST_CASE(
    "motion physics stationary channels retain exact velocities on resume",
    "[motionplayer][physics][compute]") {
    for(bool damping : { false, true }) {
        CAPTURE(damping);
        BustRule b;
        b.p = { 16, 0, 0 };
        b.pv = { damping ? 1e-7 : 0.0, 0, 0 };
        b.gravity = 0;
        b.spring = 0;
        b.friction = .125;
        b.varLr = "x";
        EmotePhysics fast, ref;
        for(auto *body : { &fast, &ref }) {
            body->reset({ b }, {}, {});
            body->setAnchor("", {});
        }
        auto sample = [](EmotePhysics &body, bool named, int steps) {
            double value = 0;
            body.update(
                steps,
                [&](const auto &label, double v) {
                    if(label == "x")
                        value = v;
                },
                named);
            return value;
        };
        const auto begin = motionGpuDispatches();
        for(int round = 0; round < 3; ++round)
            REQUIRE(sample(fast, true, 1) == sample(ref, false, 1));
        const bool hardware = motionGpuDispatches() != begin;
        if(std::getenv("KRKR2_REQUIRE_MOTION_GPU"))
            REQUIRE(hardware);
        auto before = motionGpuTransfers();
        const auto calls = motionGpuDispatches();
        std::vector<double> values;
        for(int steps : { 1, 3, 2, 1, 1 })
            values.push_back(sample(fast, true, steps));
        if(hardware) {
            CHECK(motionGpuTransfers().channelReads == before.channelReads);
            CHECK(motionGpuTransfers().channelReuses ==
                  before.channelReuses + 5);
            CHECK(motionGpuDispatches() == calls + (damping ? 5 : 0));
        }
        size_t pos = 0;
        for(int steps : { 1, 3, 2, 1, 1 })
            CHECK(values[pos++] == sample(ref, false, steps));
        auto sameState = [&] {
            std::string l, r;
            fast.appendDebugState(l);
            ref.appendDebugState(r);
            CHECK(l == r);
        };
        sameState();
        for(auto *body : { &fast, &ref }) {
            body->setAnchor("", { 2.0, 0.0 });
            body->bustForce = { 1.0, 0.0 };
        }
        CHECK(sample(fast, true, 1) == sample(ref, false, 1));
        sameState();
    }
}
