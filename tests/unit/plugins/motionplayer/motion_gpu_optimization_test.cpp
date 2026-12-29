#include "MotionCompute.h"
#include "MotionGpuGeometry.h"
#include "MotionGridLod.h"
#include "PhysicsControl.h"
#include "SdlGpu.h"
#include "LayerBitmapIntf.h"
#include "LayerIntf.h"
#include "Player.h"
#include "RuntimeSupport.h"
#include "SourceCache.h"
#include "ncbind.hpp"
#include "tjsError.h"
#include "tjsObject.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <array>
#include <cstdlib>
#include <limits>

using namespace motion::detail;

TEST_CASE("prepared render materials preserve name order and conversion errors",
          "[motionplayer][render-cache]") {
    motion::SourceCache cache;
    const auto load = [&](const std::string &name, int blend, uint32_t color,
                          int value) {
        return cache.loadPreparedRenderSource(name, tTJSVariant(value), blend,
                                              { color, 0, 0, 0 }, nullptr,
                                              nullptr);
    };
    const std::string key = u8"表情";
    CHECK(load(key, 1, 0, 7).AsInteger() == 7);
    CHECK(load(key, 2, 0, 8).AsInteger() == 8);
    CHECK(load(key, 1, 1, 9).AsInteger() == 9);
    CHECK(load(key, 1, 0, 10).AsInteger() == 10);
    CHECK(cache.size() == 3);
    CHECK(cache.findPreparedSource(key).AsInteger() == 10);
    CHECK(load(key + std::string("\0tail", 5), 1, 0, 11).AsInteger() == 11);
    CHECK(cache.size() == 3);
    CHECK_THROWS_AS(load("bad\xc0\x80", 1, 0, 0), TJS::eTJSVariantError);
    CHECK_THROWS_AS(cache.loadPreparedRenderTexture("bad\xc0\x80", {}, 1, {}),
                    TJS::eTJSVariantError);
    cache.eraseSource(TJS_W("表情"));
    CHECK(cache.size() == 0);
}

TEST_CASE("nested render lists retain stable order and independent child state",
          "[motionplayer][render-cache]") {
    if(std::getenv("KRKR2_MOTION_DISABLE_CHILD_MERGE"))
        SKIP("child render lists disabled");
    motion::SourceCache parentSources, childSources;
    const auto setup = [](motion::Player &p, motion::SourceCache &sources,
                          int count) {
        p.loadFromSnapshot(std::make_shared<MotionSnapshot>());
        auto *runtime = const_cast<PlayerRuntime *>(p.runtime());
        if(!runtime->sourceCacheNative)
            runtime->sourceCacheNative = &sources;
        runtime->nodes.clear();
        runtime->nodes.resize(count);
        for(int i = 0; i < count; ++i) {
            auto &node = runtime->nodes[i];
            node.index = i;
            node.accumulated.active = true;
            node.visibleAncestorIndex = -1;
        }
        return runtime;
    };
    const auto icon = [](PlayerRuntime &runtime, int index, const char *key,
                         int depth) {
        auto &node = runtime.nodes[index];
        node.nodeType = 0;
        node.hasSource = true;
        node.interpolatedCache.src = key;
        node.accumulated.posZ = depth;
        runtime.sourceCacheNative->loadSourceByName(ttstr(key),
                                                    tTJSVariant(depth));
    };
    motion::Player parent;
    auto &root = *setup(parent, parentSources, 4);
    icon(root, 0, "front", 1);
    icon(root, 2, "middle", 1);
    auto *object = new tTJSCustomObject();
    root.nodes[1].nodeType = root.nodes[3].nodeType = 3;
    root.nodes[1].childPlayerVar = tTJSVariant(object, object);
    root.nodes[3].childPlayerVar = root.nodes[1].childPlayerVar;
    object->Release();
    REQUIRE(ncbInstanceAdaptor<motion::Player>::SetAdaptorWithNativeInstance(
        object, new motion::Player()));
    auto *child = root.nodes[1].getChildPlayer();
    REQUIRE(child);
    auto &nested = *setup(*child, childSources, 3);
    icon(nested, 0, "eye", 2);
    icon(nested, 1, "hair", 0);
    icon(nested, 2, "face", 1);
    const auto keys = [](const PlayerRuntime &runtime) {
        std::vector<std::string> result;
        for(const auto &item : runtime.preparedRenderItems)
            result.push_back(item.sourceKey);
        return result;
    };
    for(int pass = 0; pass < 2; ++pass) {
        parent.draw();
        CHECK(keys(root) ==
              std::vector<std::string>{ "hair", "hair", "front", "face",
                                        "middle", "face", "eye", "eye" });
        CHECK(nested.preparedRenderItems.empty());
        child->draw();
        CHECK(keys(nested) ==
              std::vector<std::string>{ "hair", "face", "eye" });
    }
    nested.nodes[1].interpolatedCache.src = "bad\xc0\x80";
    CHECK_THROWS_AS(parent.draw(), TJS::eTJSVariantError);
    CHECK(keys(root) == std::vector<std::string>{ "front" });
    CHECK(keys(nested) == std::vector<std::string>{ "eye" });
    nested.nodes[1].interpolatedCache.src = "hair";
    root.nodes[2].interpolatedCache.src = "bad\xc0\x80";
    CHECK_THROWS_AS(parent.draw(), TJS::eTJSVariantError);
    CHECK(keys(root) ==
          std::vector<std::string>{ "front", "hair", "face", "eye" });
    CHECK(nested.preparedRenderItems.empty());
    root.nodes[2].interpolatedCache.src = "middle";
    parent.draw();
    CHECK(root.preparedRenderItems.size() == 8);
}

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

namespace {
    extern "C" void TVPInitTVPGL();
    krkr::sdl::gpu::Device &geometryDevice() {
        auto *device = krkr::sdl::gpu::AcquireSharedDevice();
        if(!device) {
            if(std::getenv("KRKR2_REQUIRE_MOTION_GPU"))
                FAIL("Motion GPU device required");
            SKIP("SDL_GPU unavailable");
        }
        static const auto initialized = (TVPInitTVPGL(), true);
        (void)initialized;
        return *device;
    }

    // 图层默认画布为 32x32。在整个画布上比较，覆盖裁剪区外及透明边缘。
    void pattern(iTVPBaseBitmap &bitmap, uint32_t seed) {
        std::array<uint32_t, 32 * 32> pixels;
        for(size_t i = 0; i < pixels.size(); ++i)
            pixels[i] = seed + static_cast<uint32_t>(i) * 0x82234157u;
        bitmap.GetTexture()->Update(pixels.data(), TVPTextureFormat::RGBA,
                                    32 * 4, tTVPRect(0, 0, 32, 32));
    }

    void checkGeometry(const iTVPBaseBitmap &actual,
                       const iTVPBaseBitmap &expected) {
        using krkr::sdl::gpu::HybridTexture;
        for(auto *bitmap : { &actual, &expected }) {
            auto *texture = dynamic_cast<HybridTexture *>(bitmap->GetTexture());
            REQUIRE(texture);
            REQUIRE(texture->SyncToSoftware());
        }
        REQUIRE(actual.GetWidth() == expected.GetWidth());
        REQUIRE(actual.GetHeight() == expected.GetHeight());
        for(unsigned y = 0; y < actual.GetHeight(); ++y) {
            CAPTURE(y);
            const auto *a =
                static_cast<const uint32_t *>(actual.GetScanLine(y));
            const auto *b =
                static_cast<const uint32_t *>(expected.GetScanLine(y));
            for(unsigned x = 0; x < actual.GetWidth(); ++x) {
                CAPTURE(x);
                REQUIRE(a[x] == b[x]);
            }
        }
    }
} // namespace

TEST_CASE("motion GPU quads match clipped affine and rectangle dispatch",
          "[motionplayer][gpu][geometry]") {
    const bool storage = geometryDevice().SupportsStorageTargets();
    using namespace motion::gpu;
    tTVPBaseTexture source(32, 32), dst(32, 32), reference(32, 32);
    pattern(source, 0xe0023577u);
    const tTVPRect clip(3, 4, 29, 26), src(5, 6, 20, 19);
    const Quad shapes[] = {
        { { { 5.25, 6.75 },
            { 21.25, 9.25 },
            { 2.25, 20.75 },
            { 18.25, 23.25 } } },
        { { { 1.5, 2.5 }, { 28.5, 2.5 }, { 1.5, 29.5 }, { 28.5, 29.5 } } }
    };
    for(const auto &p : shapes)
        for(const bool linear : { false, true })
            for(const bool blend : { false, true }) {
                const bool rect = p[0].y == p[1].y;
                if(!storage && (rect || blend))
                    continue;
                CAPTURE(rect, linear, blend);
                pattern(dst, 0x45aa0371u);
                pattern(reference, 0x45aa0371u);
                const int opacity = blend ? 137 : 255;
                REQUIRE(reference.AffineBlt(clip, &source, src, p.data(),
                                            blend ? bmAlphaOnAlpha : bmCopy,
                                            opacity, nullptr, false,
                                            linear ? stFastLinear : stNearest));
                REQUIRE(DrawQuad(
                    dst.GetTexture(), source.GetTexture(), clip, p, src,
                    blend ? SurfaceOp::AlphaOnAlpha : SurfaceOp::Copy, opacity,
                    linear));
                checkGeometry(dst, reference);
            }
}

TEST_CASE("motion GPU mesh beyond uniform capacity matches Layer mesh copy",
          "[motionplayer][gpu][geometry][mesh]") {
    geometryDevice();
    constexpr int cols = 37, rows = 31;
    std::vector<tTVPPointD> points;
    for(int y = 0; y < rows; ++y)
        for(int x = 0; x < cols; ++x)
            points.push_back(
                { 0.75 * x + .0625 * (y % 4), 0.875 * y + .125 * (x % 3) });
    tTVPBaseTexture source(32, 32);
    pattern(source, 0x430ab377u);
    const tTVPRect src(2, 3, 28, 26);
    // 此处没有 TJS owner 触发 Invalidate，测试自行释放默认位图。
    struct GeometryLayer final : tTJSNI_BaseLayer {
        ~GeometryLayer() override { DeallocateImage(); }
    } layer, reference;
    layer.SetClip(3, 2, 25, 24);
    reference.SetClip(3, 2, 25, 24);
    for(const bool linear : { false, true }) {
        CAPTURE(linear);
        pattern(*layer.MainImage, 0x145ab072u);
        pattern(*reference.MainImage, 0x145ab072u);
        layer.SetImageModified(false);
        reference.MeshCopy(points.data(), cols, rows, &source, src,
                           linear ? stFastLinear : stNearest, false);
        REQUIRE(motion::gpu::MeshCopy(layer, source, points, cols, rows, src,
                                      linear, false));
        CHECK(layer.GetImageModified());
        checkGeometry(*layer.MainImage, *reference.MainImage);
    }
}

TEST_CASE("motion GPU dense folded grid keeps independent-layer pixels",
          "[motionplayer][gpu][geometry][mesh]") {
    geometryDevice();
    // 折叠网格放大了顶点阶段与计算阶段的插值边界差异。
    // 这类输入走同局部坐标的计算管线，保留逐字节对照。
    constexpr int sw = 29, sh = 17, w = 43, h = 31;
    for(auto [cols, rows] : { std::pair{ 16, 32 }, { 32, 16 }, { 32, 32 } }) {
        CAPTURE(cols, rows);
        std::vector<tTVPPointD> points;
        for(int y = 0; y < rows; ++y)
            for(int x = 0; x < cols; ++x)
                points.push_back(
                    { 2.125 + (w - 4.) * x / (cols - 1) + 0.5 * (y % 3),
                      -0.5 + (h - 1.) * y / (rows - 1) + 0.25 * (x % 3) });
        std::swap(points[cols + 1], points[cols + 2]);
        tTVPBaseTexture source(sw, sh);
        std::array<uint32_t, sw * sh> pixels;
        for(size_t i = 0; i < pixels.size(); ++i)
            pixels[i] = static_cast<uint32_t>(i * 0x87256513u);
        const tTVPRect src(0, 0, sw, sh), full(0, 0, w, h);
        source.GetTexture()->Update(pixels.data(), TVPTextureFormat::RGBA,
                                    sw * 4, src);
        struct GeometryLayer final : tTJSNI_BaseLayer {
            ~GeometryLayer() override { DeallocateImage(); }
        } layer, reference;
        for(auto *target : { &layer, &reference }) {
            target->SetImageSize(w, h);
            target->SetClip(0, 0, w, h);
        }
        for(bool linear : { false, true }) {
            CAPTURE(linear);
            layer.MainImage->Fill(full, 0x1468248c);
            reference.MainImage->Fill(full, 0x1468248c);
            reference.MeshCopy(points.data(), cols, rows, &source, src,
                               linear ? stFastLinear : stNearest, false);
            REQUIRE(motion::gpu::MeshCopy(layer, source, points, cols, rows,
                                          src, linear, false));
            checkGeometry(*layer.MainImage, *reference.MainImage);
        }
    }
}
