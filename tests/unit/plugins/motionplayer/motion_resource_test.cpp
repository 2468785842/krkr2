#include <catch2/catch_test_macros.hpp>

#include "Player.h"
#include "D3DEmoteModule.h"
#include "ResourceManager.h"
#include "RuntimeSupport.h"
#include "SourceCache.h"

using namespace motion;
using namespace motion::detail;

TEST_CASE("module lifetime follows dictionaries and active players",
          "[motionplayer][resource]") {
    auto module = makeDictionary({});
    auto original = std::make_shared<MotionSnapshot>();
    original->variableLabels = { "model" };
    std::weak_ptr<MotionSnapshot> data = original;
    registerModuleSnapshot(module, original);
    original.reset();
    ResourceManager other;
    other.clearCache();
    auto handle = lookupModuleSnapshot(module);
    REQUIRE(handle);
    CHECK(handle.get() == data.lock().get());
    CHECK(handle->moduleValue().AsObjectNoAddRef() ==
          module.AsObjectNoAddRef());
    Player player;
    player.loadFromSnapshot(handle);
    module.Clear();
    handle.reset();
    REQUIRE_FALSE(data.expired());
    CHECK(lookupModuleSnapshot(player.activeSnapshot()->moduleValue()) ==
          player.activeSnapshot());
    player.unloadAll();
    CHECK(data.expired());
}

TEST_CASE("replacing a module releases unreferenced parsed data",
          "[motionplayer][resource]") {
    tTJSVariant script;
    std::weak_ptr<MotionSnapshot> previous;
    for(int i = 0; i < 7; ++i) {
        auto parsed = std::make_shared<MotionSnapshot>();
        auto module = makeDictionary({});
        registerModuleSnapshot(module, parsed);
        script = module;
        CHECK(previous.expired());
        previous = parsed;
    }
    CHECK_FALSE(previous.expired());
    script.Clear();
    CHECK(previous.expired());
}

TEST_CASE("manager clear preserves tree ids and recycles named ids",
          "[motionplayer][resource]") {
    ResourceManager manager;
    ResourceManager shared = manager;
    const auto tree = manager.requireLayerId();
    const auto named = manager.requireLayerIdForName(TJS_W("pupil"));
    shared.unloadAll();
    CHECK(manager.requireLayerId() == named);
    CHECK(manager.requireLayerId() != tree);
    manager.releaseLayerId(tree);
    CHECK(shared.requireLayerId() == tree);
}

TEST_CASE("attachments and same-name sources are local to the active player",
          "[motionplayer][resource]") {
    auto base = std::make_shared<MotionSnapshot>();
    base->path = "base";
    base->resourceAliases = { "main" };
    auto extra = std::make_shared<MotionSnapshot>();
    extra->resourceAliases = { "extra" };
    extra->sourceCandidates = { "sprite" };
    // The test host does not link the script class that constructs the
    // internal adapter. Bind the same native cache for its lifetime.
    SourceCache standalone;
    Player left;
    Player right;
    left.loadFromSnapshot(base);
    right.loadFromSnapshot(base);
    auto *runtime = const_cast<PlayerRuntime *>(left.runtime());
    if(!runtime->sourceCacheNative) {
        runtime->sourceCacheNative = &standalone;
        standalone.bindRuntime(runtime, nullptr);
    }
    auto *cache = runtime->sourceCacheNative;
    const ttstr key(TJS_W("sprite"));
    cache->loadSourceByName(key, tTJSVariant(3));
    REQUIRE(cache->size() == 1);
    const auto revision = cache->revision();
    left.addEmoteFile(extra);
    REQUIRE(left.activeSnapshot()->attachedSnapshots.size() == 1);
    CHECK(left.activeSnapshot()->resourceAliases.size() == 2);
    CHECK(cache->size() == 0);
    CHECK(cache->revision() > revision);
    left.addEmoteFile(extra);
    left.addEmoteFile(base);
    CHECK(left.activeSnapshot()->attachedSnapshots.size() == 1);
    CHECK(right.activeSnapshot() == base);
    CHECK(base->resourceAliases.size() == 1);
    CHECK(base->sourceCandidates.empty());
    CHECK(base->attachedSnapshots.empty());
    right.loadFromSnapshot(base);
    CHECK(left.activeSnapshot()->attachedSnapshots.size() == 1);
    cache->loadSourceByName(key, tTJSVariant(7));
    auto replacement = std::make_shared<MotionSnapshot>();
    replacement->path = base->path;
    left.loadFromSnapshot(replacement);
    CHECK(cache->size() == 0);
    CHECK(cache->loadSourceByName(key, tTJSVariant(9)).AsInteger() == 9);
    left.unload(TJS_W("base"));
    CHECK_FALSE(left.hasActiveMotion());
    CHECK(cache->size() == 0);
}

TEST_CASE("explicit motion texture limits apply to new allocations",
          "[motionplayer][resource]") {
    D3DEmoteModule::setMaxTextureSize(640, 480);
    CHECK(D3DEmoteModule::acceptsTextureSize(640, 480));
    CHECK_FALSE(D3DEmoteModule::acceptsTextureSize(641, 480));
    CHECK_FALSE(D3DEmoteModule::acceptsTextureSize(640, 481));
    D3DEmoteModule::setMaxTextureSize(0, 0);
    CHECK(D3DEmoteModule::acceptsTextureSize(1920, 1080));
    CHECK_FALSE(D3DEmoteModule::acceptsTextureSize(0, 480));
    CHECK_FALSE(D3DEmoteModule::acceptsTextureSize(1 << 30, 4));
}

TEST_CASE(
    "motion quad rejects degenerate shapes and uses player hit boundaries",
    "[motionplayer][resource]") {
    CHECK_FALSE(Quad{}.contains(0, 0));
    Quad quad{ 3, { 0, 0, 4, 0, 5, 4, 1, 4 } };
    CHECK(quad.contains(2, 2));
    CHECK(quad.contains(4, 0));
    CHECK_FALSE(quad.contains(0, 4));
}
