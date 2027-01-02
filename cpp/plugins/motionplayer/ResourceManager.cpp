//

#include <vector>

#include "ResourceManager.h"
#include "tjsDictionary.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <cstring>

#include "RuntimeSupport.h"
#include "StorageIntf.h"
#include "UtilStreams.h"
#include "psbfile/PSBMediaRegistry.h"
#include "ScriptMgnIntf.h"

#include "log/TVPLog.h"

namespace {
    std::string lowercase(std::string value) {
        std::transform(value.begin(), value.end(), value.begin(),
                       [](unsigned char ch) {
                           return static_cast<char>(std::tolower(ch));
                       });
        return value;
    }

    ttstr trimMotionPath(ttstr path) {
        if(path.StartsWith(TJS_W("lzfs://./"))) {
            return path.SubString(9, path.GetLen() - 9);
        }
        return path;
    }

    std::vector<std::string> buildPathCacheKeys(const ttstr &path) {
        std::vector<std::string> keys;
        const auto pushUnique = [&keys](const std::string &key) {
            if(key.empty()) {
                return;
            }
            if(std::find(keys.begin(), keys.end(), key) == keys.end()) {
                keys.push_back(key);
            }
        };

        pushUnique(path.AsU8String());
        const ttstr trimmed = trimMotionPath(path);
        pushUnique(trimmed.AsU8String());
        const ttstr placed = TVPGetPlacedPath(trimmed);
        pushUnique(placed.AsU8String());
        return keys;
    }

    std::vector<std::string> collectModuleCacheKeys(
        const std::unordered_map<std::string, tTJSVariant> &loadedModules,
        iTJSDispatch2 *moduleObject) {
        std::vector<std::string> keys;
        if(!moduleObject) {
            return keys;
        }
        for(const auto &[key, module] : loadedModules) {
            if(module.Type() == tvtObject &&
               module.AsObjectNoAddRef() == moduleObject) {
                keys.push_back(key);
            }
        }
        return keys;
    }
} // namespace

struct motion::ResourceManager::PendingMotion {
    std::vector<std::uint8_t> bytes;
    std::shared_ptr<detail::MotionSnapshot> snapshot;
    PSB::ResourceEntries media;
    size_t cursor = 0;
    size_t pixelBytes = 0;

    // Paths may be remapped or overwritten between a hint and a real load.
    // Compare the input itself, including files inside an archive.
    bool matches(const ttstr &path) const {
        if(snapshot->file->getSeed() != getEmotePSBDecryptSeed())
            return false;
        std::unique_ptr<tTJSBinaryStream> stream(TVPCreateStream(path));
        if(!stream || stream->GetSize() != bytes.size())
            return false;
        std::array<std::uint8_t, 32768> buffer;
        for(size_t offset = 0; offset < bytes.size();) {
            const size_t n = std::min(buffer.size(), bytes.size() - offset);
            stream->ReadBuffer(buffer.data(), static_cast<tjs_uint>(n));
            if(std::memcmp(buffer.data(), bytes.data() + offset, n))
                return false;
            offset += n;
        }
        return true;
    }
};

std::vector<std::weak_ptr<motion::ResourceManager::State>> &
motion::ResourceManager::preloadOwners() {
    static thread_local std::vector<std::weak_ptr<State>> owners;
    owners.erase(
        std::remove_if(owners.begin(), owners.end(),
                       [](const auto &weak) { return weak.expired(); }),
        owners.end());
    return owners;
}

size_t motion::ResourceManager::State::remainingBytes() const {
    size_t used = 0;
    for(const auto &[key, item] : pending)
        used += item->bytes.size() + item->pixelBytes;
    return used < static_cast<size_t>(cacheSize) ? cacheSize - used : 0;
}

bool motion::ResourceManager::preload(ttstr path) const {
    if(!_state || path.IsEmpty())
        return false;
    const auto key = path.AsU8String();
    if(const auto it = _state->pending.find(key); it != _state->pending.end()) {
        if(it->second->snapshot->file->getSeed() == _decryptSeed)
            return true;
        _state->pending.erase(it);
    }
    // The byte budget covers the input and prepared pixel planes. Bound
    // the number of dictionary trees separately for highly compressed PSBs.
    if(_state->pending.size() >= 32)
        return false;
    try {
        std::unique_ptr<tTJSBinaryStream> stream(TVPCreateStream(path));
        if(!stream)
            return false;
        const auto size = stream->GetSize();
        if(!size || size > _state->remainingBytes())
            return false;
        auto item = std::make_shared<PendingMotion>();
        item->bytes.resize(static_cast<size_t>(size));
        stream->ReadBuffer(item->bytes.data(), static_cast<tjs_uint>(size));
        tTVPMemoryStream input(item->bytes.data(), static_cast<tjs_uint>(size));
        auto file = std::make_shared<PSB::PSBFile>();
        file->setSeed(_decryptSeed);
        if(!file->loadPSBStream(&input))
            return false;
        item->snapshot = detail::prepareMotionSnapshot(path, file);
        if(!item->snapshot)
            return false;
        item->media = PSB::prepareRootResources(item->snapshot->root);
        auto &owners = preloadOwners();
        if(std::none_of(owners.begin(), owners.end(), [&](const auto &weak) {
               return weak.lock() == _state;
           }))
            owners.push_back(_state);
        _state->pending.emplace(key, std::move(item));
        return true;
    } catch(...) {
        // Hints are optional. A normal load must still report its own error.
        return false;
    }
}

tjs_int motion::ResourceManager::preloadTextures(ttstr path,
                                                 tjs_int count) const {
    if(!_state || count <= 0)
        return 0;
    const auto it = _state->pending.find(path.AsU8String());
    if(it == _state->pending.end())
        return 0;
    const auto item = it->second;
    auto &snapshot = *item->snapshot;
    if(snapshot.file->getSeed() != _decryptSeed)
        return 0;
    auto remaining = _state->remainingBytes();
    tjs_int visited = 0;
    while(item->cursor < snapshot.sourceCandidates.size() && visited < count &&
          remaining) {
        const auto &key = snapshot.sourceCandidates[item->cursor++];
        if(key.rfind("src/", 0) != 0)
            continue;
        ++visited;
        try {
            const auto bytes =
                detail::prepareEmbeddedIcon(snapshot, key, remaining);
            item->pixelBytes += bytes;
            remaining -= bytes;
        } catch(...) {
            // Keep the on-demand path for unavailable or unsupported images.
        }
    }
    return visited;
}

tTJSVariant motion::ResourceManager::takePreload(const ttstr &path,
                                                 const std::string &key) {
    std::shared_ptr<PendingMotion> item;
    for(const auto &weak : preloadOwners()) {
        auto owner = weak.lock();
        if(!owner)
            continue;
        auto entry = owner->pending.extract(key);
        if(!entry.empty()) {
            item = std::move(entry.mapped());
            break;
        }
    }
    if(!item)
        return {};
    try {
        if(!item->matches(path))
            return {};
    } catch(...) {
        return {};
    }
    // Publish once, in the same order as load(). Never share a script-
    // mutable dictionary between two calls to load, even on the same path.
    PSB::registerPreparedResources({ path, TVPExtractStorageName(path) },
                                   item->media);
    if(auto *stats = krkr::frame_stats::current)
        ++stats->preparedMotions;
    return item->snapshot->moduleValue();
}

motion::ResourceManager::ResourceManager() : _state(std::make_shared<State>()) {
#ifdef _WIN64
    // One seed per isolated editor process. Never put it in a script,
    // command line, settings file or diagnostic output.
    static const bool initialized = [] {
        const auto *text = std::getenv("KRKR2_EDITOR_PSB_SEED");
        if(text && *text) {
            unsigned int value = 0;
            const auto *end = text + std::strlen(text);
            const auto parsed = std::from_chars(text, end, value);
            if(parsed.ec == std::errc{} && parsed.ptr == end)
                _decryptSeed = static_cast<tjs_int>(value);
            _putenv_s("KRKR2_EDITOR_PSB_SEED", "");
        }
        return true;
    }();
    (void)initialized;
#endif
}

motion::ResourceManager::ResourceManager(iTJSDispatch2 *kag,
                                         tjs_int cacheSize) :
    ResourceManager() {
    if(cacheSize > 0) {
        _state->cacheSize = cacheSize;
    }
    G_PluginLog.info("ResourceManager: kag={} cacheSize={}",
                     static_cast<void *>(kag), _state->cacheSize);

    // Pre-define ShortCutInitialPadKeyMap on the KAG window if not already set.
    // The encrypted keybinder.tjs accesses .ShortCutInitialPadKeyMap on the
    // window object. If undefined, it crashes with "Invalid object context".
    if(kag) {
        const tjs_char *padKeys[] = { TJS_W("ShortCutInitialPadKeyMap"),
                                      TJS_W("ShortCutInitialGamePadKeyMap"),
                                      TJS_W("_proceedingKeyList"), nullptr };
        for(int i = 0; padKeys[i]; ++i) {
            tTJSVariant existing;
            if(TJS_FAILED(
                   kag->PropGet(0, padKeys[i], nullptr, &existing, kag)) ||
               existing.Type() == tvtVoid) {
                iTJSDispatch2 *dict = TJSCreateDictionaryObject();
                if(dict) {
                    tTJSVariant v(dict, dict);
                    kag->PropSet(TJS_MEMBERENSURE, padKeys[i], nullptr, &v,
                                 kag);
                    dict->Release();
                }
            }
        }
    }
}

tjs_int motion::ResourceManager::getEmotePSBDecryptSeed() {
    return _decryptSeed;
}

tjs_error motion::ResourceManager::setEmotePSBDecryptSeed(tTJSVariant *,
                                                          tjs_int count,
                                                          tTJSVariant **p,
                                                          iTJSDispatch2 *) {
    if(count != 1) {
        return TJS_E_BADPARAMCOUNT;
    }
    if((*p)->Type() != tvtInteger) {
        return TJS_E_INVALIDPARAM;
    }
    _decryptSeed = static_cast<tjs_int>(*p[0]);
    return TJS_S_OK;
}

tjs_error motion::ResourceManager::setEmotePSBDecryptFunc(tTJSVariant *,
                                                          tjs_int count,
                                                          tTJSVariant **p,
                                                          iTJSDispatch2 *) {
    if(count != 1) {
        return TJS_E_BADPARAMCOUNT;
    }
    if(!p[0]) {
        return TJS_E_INVALIDPARAM;
    }
    _decryptFunc = p[0]->AsObjectClosure();
    G_PluginLog.info("setEmotePSBDecryptFunc: {}",
                     _decryptFunc.Object ? "closure stored" : "cleared");
    return TJS_S_OK;
}

tTJSVariant motion::ResourceManager::load(ttstr path) const {
    const auto rawPath = path.AsU8String();
    const auto loweredPath = lowercase(rawPath);
    if(loweredPath.find(".mtn") != std::string::npos) {
        G_PluginLog.debug("ResourceManager::load motion: {}", rawPath);
    } else if(loweredPath.find(".psb") != std::string::npos) {
        G_PluginLog.debug("ResourceManager::load emote/psb: {}", rawPath);
    }

    auto loaded = takePreload(path, rawPath);
    if(loaded.Type() == tvtVoid)
        loaded = detail::loadPSBVariant(path, _decryptSeed);
    if(loaded.Type() != tvtObject || !_state) {
        if(loaded.Type() == tvtVoid) {
            G_PluginLog.warn("ResourceManager::load({}) failed", rawPath);
        }
        return loaded;
    }

    // Refresh aliases not present in this spelling too. Retain displaced
    // modules until the table is coherent in case destruction calls script.
    const auto keys = buildPathCacheKeys(path);
    std::unordered_map<iTJSDispatch2 *, tTJSVariant> replaced;
    for(const auto &key : keys) {
        const auto it = _state->loadedModules.find(key);
        if(it != _state->loadedModules.end())
            replaced.emplace(it->second.AsObjectNoAddRef(), it->second);
    }
    if(!replaced.empty()) {
        for(auto &[key, value] : _state->loadedModules) {
            if(replaced.count(value.AsObjectNoAddRef()))
                value = loaded;
        }
    }
    for(const auto &key : keys)
        _state->loadedModules[key] = loaded;
    _state->lastLoadedModule = loaded;
    return loaded;
}

tTJSVariant motion::ResourceManager::loadSource(ttstr path) const {
    return load(path);
}

void motion::ResourceManager::unload(ttstr path) const {
    G_PluginLog.debug("ResourceManager::unload({})", path.AsU8String());
    if(!_state) {
        return;
    }

    _state->pending.erase(path.AsU8String());
    for(const auto &key : buildPathCacheKeys(path)) {
        const auto it = _state->loadedModules.find(key);
        if(it == _state->loadedModules.end())
            continue;
        const auto module = it->second;
        auto *object = module.AsObjectNoAddRef();
        for(const auto &alias :
            collectModuleCacheKeys(_state->loadedModules, object))
            _state->loadedModules.erase(alias);
        if(_state->lastLoadedModule.Type() == tvtObject &&
           _state->lastLoadedModule.AsObjectNoAddRef() == object)
            _state->lastLoadedModule.Clear();
        break;
    }
}

void motion::ResourceManager::clearCache() const {
    G_PluginLog.debug("ResourceManager::clearCache()");
    if(!_state) {
        return;
    }

    decltype(_state->loadedModules) released;
    released.swap(_state->loadedModules);
    _state->pending.clear();
    _state->lastLoadedModule.Clear();
    // Live trees own the unnamed IDs, even when the module cache is empty.
    for(const auto &[id, name] : _state->layerNamesById)
        _state->freeLayerIds.insert(id);
    _state->layerIdsByName.clear();
    _state->layerNamesById.clear();
}

tTJSVariant motion::ResourceManager::getLastLoadedModule() const {
    return _state ? _state->lastLoadedModule : tTJSVariant{};
}

tTJSVariant motion::ResourceManager::findLoaded(ttstr path) const {
    return findLoadedModule(path);
}

tTJSVariant motion::ResourceManager::findLoadedModule(ttstr path) const {
    if(!_state || path.IsEmpty()) {
        return {};
    }

    const auto tryKey = [this](const std::string &key) -> tTJSVariant {
        if(key.empty()) {
            return {};
        }
        const auto it = _state->loadedModules.find(key);
        return it != _state->loadedModules.end() ? it->second : tTJSVariant{};
    };

    for(const auto &key : buildPathCacheKeys(path)) {
        if(auto loaded = tryKey(key); loaded.Type() == tvtObject) {
            return loaded;
        }
    }

    for(const auto &candidate : detail::buildMotionLookupCandidates(path)) {
        for(const auto &key : buildPathCacheKeys(candidate)) {
            if(auto loaded = tryKey(key); loaded.Type() == tvtObject) {
                return loaded;
            }
        }
    }

    G_PluginLog.debug("ResourceManager::findLoadedModule({}): cache miss",
                      path.AsU8String());
    return {};
}

tTJSVariant motion::ResourceManager::findSource(ttstr path) const {
    return findLoadedModule(path);
}

// --- members the retail ResourceManager registers and this class did not -----

tTJSVariant motion::ResourceManager::getBufLayer() const {
    // The retail bufLayer is the decode buffer layer the cache fills while
    // loading. This class keeps the loaded modules but no buffer layer object,
    // so report the last loaded module instead of inventing a Layer.
    return getLastLoadedModule();
}

bool motion::ResourceManager::isExistMotion(ttstr name) const {
    // Cache probe over the same table loadSource fills; the retail returns a
    // bool for exactly this question.
    return findLoadedModule(name).Type() == tvtObject;
}

tTJSVariant motion::ResourceManager::findMotion(ttstr name) const {
    return findLoadedModule(name);
}

double motion::ResourceManager::random() const {
    // Same [0,1) generator the Player facade exposes (player+992
    // Math.RandomGenerator). Created through TJS so the sequence matches a
    // script-side Math.RandomGenerator rather than a private PRNG.
    static tTJSVariant generator;
    if(generator.Type() != tvtObject) {
        tTJSVariant created;
        try {
            TVPExecuteExpression(TJS_W("new Math.RandomGenerator()"), &created);
        } catch(...) {
            return 0.0;
        }
        if(created.Type() != tvtObject) {
            return 0.0;
        }
        generator = created;
    }
    iTJSDispatch2 *obj = generator.AsObjectNoAddRef();
    if(!obj) {
        return 0.0;
    }
    tTJSVariant out;
    static tjs_uint32 hint = 0;
    if(TJS_FAILED(
           obj->FuncCall(0, TJS_W("random"), &hint, &out, 0, nullptr, obj))) {
        return 0.0;
    }
    return static_cast<double>(out);
}

std::size_t motion::ResourceManager::uniqueCachedModuleCount() const {
    return uniqueCachedModules().size();
}

std::vector<motion::ResourceManager::CachedModuleEntry>
motion::ResourceManager::uniqueCachedModules() const {
    std::vector<CachedModuleEntry> result;
    if(!_state) {
        return result;
    }

    std::unordered_set<iTJSDispatch2 *> seen;
    for(const auto &[key, module] : _state->loadedModules) {
        if(module.Type() != tvtObject) {
            continue;
        }
        iTJSDispatch2 *obj = module.AsObjectNoAddRef();
        if(!obj || !seen.insert(obj).second) {
            continue;
        }
        result.push_back({ key, module });
    }
    return result;
}

tjs_int motion::ResourceManager::requireLayerId() {
    if(!_state) {
        return 0;
    }

    if(!_state->freeLayerIds.empty()) {
        const auto it = _state->freeLayerIds.begin();
        const tjs_int id = *it;
        _state->freeLayerIds.erase(it);
        return id;
    }
    return _state->nextLayerId++;
}

tjs_int motion::ResourceManager::requireLayerIdForName(ttstr name) {
    if(!_state) {
        return 0;
    }
    const auto key = name.AsU8String();
    if(const auto it = _state->layerIdsByName.find(key);
       it != _state->layerIdsByName.end()) {
        return it->second;
    }

    const auto id = requireLayerId();
    _state->layerIdsByName[key] = id;
    _state->layerNamesById[id] = key;
    return id;
}

void motion::ResourceManager::releaseLayerId(tjs_int id) {
    // IDs are issued consecutively. A second release cannot insert twice.
    if(!_state || id <= 0 || id >= _state->nextLayerId ||
       !_state->freeLayerIds.insert(id).second) {
        return;
    }
    if(const auto it = _state->layerNamesById.find(id);
       it != _state->layerNamesById.end()) {
        _state->layerIdsByName.erase(it->second);
        _state->layerNamesById.erase(it);
    }
}
