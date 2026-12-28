#include <catch2/catch_test_macros.hpp>
#include "PlayerInternal.h"
#include "PlayerRenderInternal.h"
#include "RenderItemCache.h"
#include "StableGroupCache.h"
#include "tjsObject.h"

using namespace motion::detail;

TEST_CASE("SLA target changes invalidate old writer ownership only once",
          "[motionplayer][render-cache]") {
    auto makeTarget = [] {
        struct Target final : TJS::tTJSDispatch {};
        auto *object = new Target();
        tTJSVariant target(object, object);
        object->Release();
        return target;
    };
    auto a = makeTarget();
    auto b = makeTarget();
    motion::SeparateLayerAdaptor adaptor(a);
    auto player = makePlayerRuntime();
    auto draw = [&] {
        const bool reused = adaptor.beginAccurateRenderPass(player);
        adaptor.endAccurateRenderPass();
        return reused;
    };
    CHECK_FALSE(draw());
    adaptor.setTargetLayer(a);
    CHECK(draw());
    adaptor.setTargetLayer(b);
    CHECK_FALSE(draw());
    CHECK(draw());
    adaptor.setTargetLayer(a);
    CHECK_FALSE(draw());
}

TEST_CASE("render scope restores the player after an exception",
          "[motionplayer][render-cache]") {
    bool active = false;
    try {
        DrawingScope scope(active);
        REQUIRE(active);
        throw 42;
    } catch(int) {
    }
    CHECK_FALSE(active);
}

TEST_CASE(
    "SLA command lifetime defers world mesh conversion and releases owners",
    "[motionplayer][render-cache]") {
    using motion::internal::render_detail::persistNativeRenderItemFieldLifetime;
    auto owner = makePlayerRuntime();
    RenderSlot item;
    item.nativeOwner = owner;
    item.nativeLifetimeOwner = owner.get();
    item.nativeLifetimeKey = 1;
    item.drawFlag = item.rawFlag21 = true;
    item.clipRect = { 3, 6, 14, 26 };
    item.corners[0] = 4;
    item.corners[1] = 8;
    item.projectedMesh =
        std::make_shared<const std::vector<float>>(std::vector<float>{ 4, 8 });
    persistNativeRenderItemFieldLifetime(item, false);
    auto &lifetime = owner->renderItemNativeFieldLifetimeByNode.at(1);
    CHECK(lifetime.deferredMesh == item.projectedMesh);
    CHECK(lifetime.localMeshPoints.empty());
    CHECK(lifetime.localCorners[0] == 0.5f);
    CHECK(lifetime.localCorners[1] == 1.5f);
    updateLocalGeometry(item, 0, 0, true);
    persistNativeRenderItemFieldLifetime(item);
    CHECK_FALSE(lifetime.deferredMesh);
    CHECK(lifetime.localMeshPoints == std::vector<float>{ 0.5f, 1.5f });
    owner.reset();
    CHECK(item.nativeOwner.expired());
    persistNativeRenderItemFieldLifetime(item);
}

TEST_CASE("retained render items tolerate cache reset during final release",
          "[motionplayer][render-cache]") {
    struct ReleaseHook final : TJS::tTJSDispatch {
        PlayerRuntime &pool;
        unsigned &count;
        ReleaseHook(PlayerRuntime &p, unsigned &n) : pool(p), count(n) {}
        ~ReleaseHook() override {
            ++count;
            pool.resetMotionCaches();
        }
    };
    auto root = makePlayerRuntime();
    unsigned count = 0;
    for(int i = 0; i < 2; ++i) {
        auto &entry = root->preparedRenderItems.emplace_back();
        auto *hook = new ReleaseHook(*root, count);
        entry.srcRef = tTJSVariant(hook);
        hook->Release();
    }
    retireRenderItems(*root);
    CHECK(count == 2);
    CHECK(root->retiredRenderItems.empty());
    CHECK(root->retiredByOrder.empty());
}

TEST_CASE("isolated transparent groups require consecutive adaptor writers",
          "[motionplayer][render-cache]") {
    motion::SeparateLayerAdaptor adaptor;
    auto first = makePlayerRuntime();
    auto second = makePlayerRuntime();
    const auto pass = [&](const auto &owner) {
        const bool reuse = adaptor.beginAccurateRenderPass(owner);
        adaptor.endAccurateRenderPass();
        return reuse;
    };
    CHECK_FALSE(pass(first));
    CHECK(pass(first));
    CHECK_FALSE(pass(second));
    CHECK_FALSE(pass(first));
    adaptor.clear();
    CHECK_FALSE(pass(first));
    std::weak_ptr<PlayerRuntime> weak = first;
    first.reset();
    CHECK(weak.expired());
}

TEST_CASE("retained render items survive sorting and drop stale bindings",
          "[motionplayer][render-cache]") {
    auto root = makePlayerRuntime();
    auto child = makePlayerRuntime();
    for(int i : { 1, 0 }) {
        auto &entry = root->preparedRenderItems.emplace_back();
        entry.nativeLifetimeOwner = child.get();
        entry.preparationOrder = i;
        entry.nodeIndex = i;
        entry.sourceKey = "eye";
        entry.layerId = 7;
        entry.rawFlag21 = true;
        entry.meshPoints.reserve(120);
        entry.childItems.push_back(&entry);
        entry.previous.valid = true;
    }
    retireRenderItems(*root);
    CHECK(root->preparedRenderItems.empty());
    auto first = acquireRenderItem(*root, *child, 0, 7, 0, "eye");
    CHECK(first.previous.valid == retainRenderItems());
    if(retainRenderItems())
        CHECK(first.meshPoints.capacity() >= 120);
    CHECK_FALSE(first.rawFlag21);
    CHECK(first.childItems.empty());
    SECTION("source changed") {
        CHECK_FALSE(
            acquireRenderItem(*root, *child, 1, 7, 0, "other").previous.valid);
    }
    SECTION("owner changed") {
        CHECK_FALSE(
            acquireRenderItem(*root, *root, 1, 7, 0, "eye").previous.valid);
    }
    SECTION("layer recycled") {
        CHECK_FALSE(
            acquireRenderItem(*root, *child, 1, 8, 0, "eye").previous.valid);
    }
    SECTION("item deleted") {
        retireRenderItems(*root);
        CHECK(root->retiredRenderItems.empty());
    }
}

TEST_CASE("partial local vertex changes preserve full command geometry",
          "[motionplayer][render-cache]") {
    RenderSlot item;
    item.meshPoints = { 0, 0, 10, 0, 0, 10, 10, 10 };
    item.clipRect = { -3, 1, 17, 12 };
    item.corners = { 1, 2, 3, 4, 5, 6, 7, 8 };
    updateLocalGeometry(item, 0, 3, true);
    for(unsigned i = 0; i < 6; ++i) {
        if(i == 1)
            item.meshPoints[5] = -3;
        if(i == 2)
            item.clipRect[1] = -5;
        if(i == 3)
            item.corners[0] = 20;
        if(i == 4)
            item.meshPoints.resize(6);
        auto full = item;
        updateLocalGeometry(full, i / 3, i / 5, false);
        updateLocalGeometry(item, i / 3, i / 5, true);
        CHECK(item.localMeshPoints == full.localMeshPoints);
        CHECK(item.localCorners == full.localCorners);
    }
}

TEST_CASE("isolated transparent groups track input order generation and budget",
          "[motionplayer][render-cache]") {
    StableGroupCache<int, int> groups(32);
    groups.begin(1, 2);
    CHECK_FALSE(groups.admit(2, 2, { 1, 5 }));
    CHECK_FALSE(groups.admit(2, 2, { 5, 1 }));
    CHECK(groups.admit(2, 2, { 1, 5 }));
    CHECK(groups.sizeBytes() == 0);
    for(int i = 0; i < 16; ++i)
        CHECK_FALSE(groups.admit(2, 2, { i }));
    CHECK_FALSE(groups.admit(2, 2, { 5, 1 }));
    auto put = [&](int id) {
        return groups.insert(2, 2, { id, 5 }, std::make_shared<int>(id));
    };
    put(1);
    put(2);
    CHECK_FALSE(groups.find(2, 2, { 5, 1 }));
    CHECK_FALSE(groups.find(2, 2, { 1, 6 }));
    CHECK_FALSE(groups.find(1, 4, { 1, 5 }));
    auto active = groups.find(2, 2, { 1, 5 });
    REQUIRE(active);
    CHECK(put(3) == 1);
    CHECK_FALSE(groups.find(2, 2, { 2, 5 }));
    CHECK(groups.find(2, 2, { 1, 5 }) == active);
    CHECK(groups.sizeBytes() == 32);
    CHECK_FALSE(groups.fits(2147483647, 2147483647));
    groups.begin(1, 3);
    CHECK_FALSE(groups.admit(2, 2, { 5, 1 }));
    CHECK(groups.sizeBytes() == 0);
    put(1);
    groups.begin(2, 3);
    CHECK_FALSE(groups.find(2, 2, { 1, 5 }));
    CHECK(*active == 1);
}
