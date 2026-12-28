//
#pragma once
#include <memory>
#include <set>
#include <unordered_map>
#include <vector>
#include "tjs.h"

namespace motion {

    class ResourceManager {
    public:
        ResourceManager();

        explicit ResourceManager(iTJSDispatch2 *kag, tjs_int cacheSize);

        tTJSVariant load(ttstr path) const;
        tTJSVariant loadSource(ttstr path) const;
        bool preload(ttstr path) const;
        tjs_int preloadTextures(ttstr path, tjs_int count) const;
        void unload(ttstr path) const;
        void clearCache() const;
        // Original plugin name for a full cache release.
        void unloadAll() const { clearCache(); }
        tTJSVariant getLastLoadedModule() const;
        tTJSVariant findLoaded(ttstr path) const;
        // 参考 sdl3/ GetPlayerByName（不编译）: placed/raw/lzf 路径
        tTJSVariant findLoadedModule(ttstr path) const;
        tTJSVariant findSource(ttstr path) const;
        [[nodiscard]] std::size_t uniqueCachedModuleCount() const;
        struct CachedModuleEntry {
            std::string key;
            tTJSVariant module;
        };
        [[nodiscard]] std::vector<CachedModuleEntry>
        uniqueCachedModules() const;
        tjs_int requireLayerId();
        tjs_int requireLayerIdForName(ttstr name);
        void releaseLayerId(tjs_int id);
        [[nodiscard]] static tjs_int getEmotePSBDecryptSeed();

        // --- members the retail ResourceManager registers and this class did
        // not The retail class has 14 members; these four were absent here.
        // `bufLayer` is a property there (typeof on the class raises "system
        // error" like the other instance properties), while findMotion /
        // isExistMotion / random are methods.
        //   random()          -> a double, i.e. the same [0,1) generator the
        //                        Player facade exposes.
        //   isExistMotion(name) / findMotion(name) -> cache probes over the
        //   same
        //                        loaded-module table loadSource fills.
        tTJSVariant getBufLayer() const;
        bool isExistMotion(ttstr name) const;
        tTJSVariant findMotion(ttstr name) const;
        double random() const;

        static tjs_error setEmotePSBDecryptSeed(tTJSVariant *r, tjs_int count,
                                                tTJSVariant **p,
                                                iTJSDispatch2 *obj);

        static tjs_error setEmotePSBDecryptFunc(tTJSVariant *r, tjs_int n,
                                                tTJSVariant **p,
                                                iTJSDispatch2 *obj);

    private:
        struct PendingMotion;
        struct State {
            std::unordered_map<std::string, std::shared_ptr<PendingMotion>>
                pending;
            size_t remainingBytes() const;
            std::unordered_map<std::string, tTJSVariant> loadedModules;
            tTJSVariant lastLoadedModule;
            std::unordered_map<std::string, tjs_int> layerIdsByName;
            std::unordered_map<tjs_int, std::string> layerNamesById;
            // 释放的图层 ID 优先按最小号复用：节点树重建时同名节点的
            // layerId 保持稳定，独立层适配器与复制缓存可继续复用原 Layer。
            std::set<tjs_int> freeLayerIds;
            tjs_int nextLayerId = 1;
            tjs_int cacheSize = 20 * 1024 * 1024;
        };

        std::shared_ptr<State> _state;
        // Separate layer managers may consume a hint from the scene manager.
        // Only that manager owns pending dictionaries and GPU textures.
        static std::vector<std::weak_ptr<State>> &preloadOwners();
        static tTJSVariant takePreload(const ttstr &path,
                                       const std::string &key);
        inline static int _decryptSeed = 0;
        inline static tTJSVariantClosure _decryptFunc{};
    };
} // namespace motion
