// extrans / extNagano 转场 provider 注册（krkrsdl3 @c774f5e 移植，见
// docs/reference/plugins.md）。
//
// 这两个插件不导出脚本类，唯一的可见行为是 NCB_PRE_REGIST_CALLBACK 把
// iTVPTransHandlerProvider 注册进引擎的转场表。引擎的脚本入口是
// ncbAutoRegister::LoadModule("extrans.dll")（与 Plugins.link 同一条路径），
// 之后 TVPFindTransHandlerProvider(name) 必须能按转场名查到 provider，
// 而且 GetName 必须回同一个名字——这就是 Layer.startTrans 的查找契约。
//
// 这里不启动完整应用：TVPGetRenderManager() 是惰性的，首次访问会回落到
// 软件渲染管理器，足够让默认 crossfade provider 完成注册。

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <vector>

#include "ncbind.hpp"
#include "TransIntf.h"
#include "TVPDialog.h"

namespace {

    struct ProviderRef {
        iTVPTransHandlerProvider *Pro = nullptr;

        ProviderRef() = default;
        ProviderRef(const ProviderRef &) = delete;
        ProviderRef &operator=(const ProviderRef &) = delete;
        ProviderRef(ProviderRef &&other) noexcept : Pro(other.Pro) {
            other.Pro = nullptr;
        }

        ~ProviderRef() {
            if(Pro)
                Pro->Release();
        }
    };

    ProviderRef Find(const ttstr &name) {
        ProviderRef ref;
        ref.Pro = TVPFindTransHandlerProvider(name);
        REQUIRE(ref.Pro != nullptr);
        return ref;
    }

    ttstr NameOf(iTVPTransHandlerProvider *pro) {
        const tjs_char *name = nullptr;
        REQUIRE(pro->GetName(&name) == TJS_S_OK);
        REQUIRE(name != nullptr);
        return ttstr(name);
    }

    // ncbAutoRegister::AllRegist() is NOT idempotent: every call appends the
    // static registrars to _internal_plugins[module].lists[line] again, so a
    // second call followed by LoadModule would run each PreRegist callback
    // twice and the providers would throw "already registered". The engine
    // calls it exactly once (TVPLoadInternalPlugins); mirror that here.
    void LoadOnce(const tjs_char *module) {
        static std::set<ttstr> loaded;
        if(loaded.count(ttstr(module)))
            return;
        loaded.insert(ttstr(module));
        REQUIRE(ncbAutoRegister::LoadModule(ttstr(module)));
    }

    void EnsureIndexed() {
        static bool indexed = false;
        if(indexed)
            return;
        ncbAutoRegister::AllRegist();
        indexed = true;
    }

} // namespace

TEST_CASE("extrans and extNagano providers are registered by module name",
          "[plugins][extrans][extNagano][trans]") {
    // Same sequence as the engine: TVPLoadInternalPlugins() indexes the
    // ncbind registrars once, then Plugins.link(<id>) runs the PreRegist
    // callback that calls TVPAddTransHandlerProvider for each transition.
    EnsureIndexed();
    LoadOnce(TJS_W("extrans.dll"));
    LoadOnce(TJS_W("extNagano.dll"));

    const std::vector<const tjs_char *> expected = {
        // extrans.dll
        TJS_W("wave"), TJS_W("mosaic"), TJS_W("turn"), TJS_W("rotatezoom"),
        TJS_W("rotatevanish"), TJS_W("rotateswap"), TJS_W("ripple"),
        // extNagano.dll
        TJS_W("3duniversal"), TJS_W("blurfade"), TJS_W("scanline"),
        TJS_W("zoomfade"), TJS_W("rgbfade"), TJS_W("spin"), TJS_W("flutter"),
        TJS_W("book"), TJS_W("imagewipe"), TJS_W("honeyturn"),
        TJS_W("morphing"), TJS_W("multiripple")
    };
    for(const tjs_char *name : expected) {
        INFO("name=" << ttstr(name).AsU8String());
        auto ref = Find(ttstr(name));
        CHECK(NameOf(ref.Pro) == ttstr(name));
    }
}
TEST_CASE("unknown transition names still fall back to crossfade",
          "[plugins][extrans][trans]") {
    // TVPFindTransHandlerProvider falls back to the built-in crossfade
    // provider; a ported plugin must not have stolen that slot.
    // 无头验证时不能阻塞在原生警告框，结束后恢复原有策略。
    struct DialogScope {
        bool previous = TVPModalDialogsSuppressed();
        ~DialogScope() { TVPSetModalDialogsSuppressed(previous); }
    } dialogScope;
    TVPSetModalDialogsSuppressed(true);
    auto ref = Find(TJS_W("no-such-transition"));
    CHECK(NameOf(ref.Pro) == ttstr(TJS_W("crossfade")));
}