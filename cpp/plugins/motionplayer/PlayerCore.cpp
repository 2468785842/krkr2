// PlayerCore.cpp — Constructor, setMotion, serialize, core properties
// Split from Player.cpp for maintainability.
//
#include "FrameDiagnostics.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <stdexcept>

#include "PlayerInternal.h"
#include "MotionGpuSurface.h"
#include "SourceCache.h"
#include "ncbind.hpp"

using namespace motion::internal;

namespace {
    std::string lowerAscii(std::string value) {
        for(char &ch : value) {
            ch =
                static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        return value;
    }

    std::uint32_t swapPackedRb(std::uint32_t packedColor) {
        return (packedColor & 0xFF00FF00u) | ((packedColor >> 16) & 0xFFu) |
            ((packedColor & 0xFFu) << 16);
    }
} // namespace

namespace motion {

    std::unordered_map<std::string, Player::VariableAnimatorState> *
    Player::controllerAnimatorBucket(int type) {
        switch(type) {
            case 4:
                return &_type4ControllerAnimators;
            case 5:
                return &_type5ControllerAnimators;
            case 6:
                return &_type6ControllerAnimators;
            case 7:
                return &_type7ControllerAnimators;
            case 8:
                return &_type8ControllerAnimators;
            default:
                return nullptr;
        }
    }

    const std::unordered_map<std::string, Player::VariableAnimatorState> *
    Player::controllerAnimatorBucket(int type) const {
        switch(type) {
            case 4:
                return &_type4ControllerAnimators;
            case 5:
                return &_type5ControllerAnimators;
            case 6:
                return &_type6ControllerAnimators;
            case 7:
                return &_type7ControllerAnimators;
            case 8:
                return &_type8ControllerAnimators;
            default:
                return nullptr;
        }
    }

    Player::VariableAnimatorState *
    Player::findControllerAnimatorState(const std::string &label) {
        const auto findInBucket =
            [&label](auto &bucket) -> VariableAnimatorState * {
            if(const auto it = bucket.find(label); it != bucket.end()) {
                return &it->second;
            }
            return nullptr;
        };

        if(auto *state = findInBucket(_type4ControllerAnimators)) {
            return state;
        }
        if(auto *state = findInBucket(_type5ControllerAnimators)) {
            return state;
        }
        if(auto *state = findInBucket(_type6ControllerAnimators)) {
            return state;
        }
        if(auto *state = findInBucket(_type8ControllerAnimators)) {
            return state;
        }
        return findInBucket(_type7ControllerAnimators);
    }

    const Player::VariableAnimatorState *
    Player::findControllerAnimatorState(const std::string &label) const {
        const auto findInBucket =
            [&label](const auto &bucket) -> const VariableAnimatorState * {
            if(const auto it = bucket.find(label); it != bucket.end()) {
                return &it->second;
            }
            return nullptr;
        };

        if(const auto *state = findInBucket(_type4ControllerAnimators)) {
            return state;
        }
        if(const auto *state = findInBucket(_type5ControllerAnimators)) {
            return state;
        }
        if(const auto *state = findInBucket(_type6ControllerAnimators)) {
            return state;
        }
        if(const auto *state = findInBucket(_type8ControllerAnimators)) {
            return state;
        }
        return findInBucket(_type7ControllerAnimators);
    }

    void Player::eraseControllerAnimatorState(const std::string &label) {
        _type4ControllerAnimators.erase(label);
        _type5ControllerAnimators.erase(label);
        _type6ControllerAnimators.erase(label);
        _type7ControllerAnimators.erase(label);
        _type8ControllerAnimators.erase(label);
    }

    void Player::clearControllerAnimatorState() {
        _type4ControllerAnimators.clear();
        _type5ControllerAnimators.clear();
        _type6ControllerAnimators.clear();
        _type7ControllerAnimators.clear();
        _type8ControllerAnimators.clear();
    }

    void Player::setSelectorEnabled(bool v) {
        if(_selectorEnabled == v) {
            return;
        }
        _selectorEnabled = v;
        syncSelectorControls();
    }

    tjs_int Player::getColorWeight() const {
        return static_cast<tjs_int>(swapPackedRb(_colorWeightPacked));
    }

    void Player::setColorWeight(tjs_int v) {
        _colorWeightPacked = swapPackedRb(static_cast<std::uint32_t>(v));
    }

    tjs_int Player::getMaskMode() const { return _maskMode; }

    void Player::setMaskMode(tjs_int v) { _maskMode = v; }

    void Player::setIndependentLayerInherit(bool v) {
        if(_independentLayerInherit == v) {
            return;
        }

        _independentLayerInherit = v;
        noteEvaluationInput(detail::EvaluationInputKind::Transform);
        if(!_runtime) {
            return;
        }

        // libkrkr2.so 0x6CC9D4 compares player+1097 and marks node+1584 dirty.
        for(auto &node : _runtime->nodes) {
            node.accumulated.dirty = true;
        }
    }

    Player::Player(ResourceManager rm, Player *parentPlayer) :
        _runtime(detail::makePlayerRuntime()),
        _resourceManagerNative(std::move(rm)) {
        setParentPlayer(parentPlayer);
        _runtime->debugPlayerId = detail::nextPlayerDebugId();
        if(auto *stats = krkr::frame_stats::current) {
            ++stats->players;
            if(parentPlayer)
                ++stats->children;
        }
        using ResourceManagerAdaptor = ncbInstanceAdaptor<ResourceManager>;
        if(auto *dispatch = ResourceManagerAdaptor::CreateAdaptor(
               new ResourceManager(_resourceManagerNative))) {
            _resourceManager = tTJSVariant(dispatch, dispatch);
            dispatch->Release();
        }
        // Aligned to libkrkr2.so SourceCache constructor/owner lifetime
        // (0x6A78F4): Player stores a TJS SourceCache object and calls through
        // that dispatch for source resolution rather than owning a map
        // directly.
        using SourceCacheAdaptor = ncbInstanceAdaptor<SourceCache>;
        auto *sourceCache = new SourceCache();
        sourceCache->bindRuntime(_runtime.get(), &_resourceManagerNative);
        if(auto *dispatch = SourceCacheAdaptor::CreateAdaptor(sourceCache)) {
            _runtime->sourceCacheNative = sourceCache;
            _runtime->sourceCacheObject = tTJSVariant(dispatch, dispatch);
            dispatch->Release();
        } else {
            delete sourceCache;
        }
        // Aligned to sub_6A88CC (0x6A8988): create TJS Math.RandomGenerator
        // and store at player+992. Child Players inherit via sub_6CED30.
        try {
            TVPExecuteExpression(TJS_W("new Math.RandomGenerator()"),
                                 &_tjsRandomGenerator);
        } catch(...) {
            G_PluginLog.warn("Player: failed to create Math.RandomGenerator");
        }
    }

    void Player::setParentPlayer(Player *parent) {
        for(auto *p = parent; p; p = p->parentPlayer())
            if(p == this)
                return;
        _parentPlayer = parent;
        _parentRuntime = parent ? parent->_runtime : nullptr;
        _parentGeneration =
            parent ? parent->_runtime->evaluationGeneration.resource : 0;
        _runtime->debugParentPlayerId =
            parent ? parent->_runtime->debugPlayerId : 0;
    }

    Player::~Player() {
        if(_runtime && _runtime->sourceCacheNative)
            _runtime->sourceCacheNative->bindRuntime(nullptr, nullptr);
        if(_runtime) {
            ++_runtime->evaluationGeneration.resource;
            for(size_t i = 1; i < _runtime->nodes.size(); ++i) {
                const auto &node = _runtime->nodes[i];
                _resourceManagerNative.releaseLayerId(node.layerId1);
                _resourceManagerNative.releaseLayerId(node.layerId2);
            }
        }
        if(auto *agg = detail::motionDebugAggregate()) {
            agg->flush("player-release",
                       _runtime && _runtime->activeMotion
                           ? _runtime->activeMotion->path
                           : "");
        }
    }

    bool Player::getPlaying() const {
        // krkrsdl3 EmotePlayer::playing 是主 clip 的播放状态；timeline 的
        // 聚合状态是独立的 allplaying（见 getAllplaying）。
        if(_runtime && detail::isEmoteLikeMotion(*_runtime)) {
            return _clipPlaying;
        }
        // Player_getPlaying @ 0x6D9794: return byte player+1099.
        return _allplaying;
    }

    bool Player::isAnimationActive() const {
        static const bool traceAnim =
            std::getenv("KRKR2_MOTION_TRACE_ANIM") != nullptr;
        const auto logState = [&](const char *why) {
            if(!traceAnim) {
                return;
            }
            static int animTick = 0;
            if((animTick++ % 60) != 0) {
                return;
            }
            std::string playing;
            if(_runtime) {
                for(const auto &label : _runtime->playingTimelineLabels) {
                    if(!playing.empty())
                        playing += ",";
                    playing += label;
                }
            }
            G_PluginLog.warn("ANIM why={} allplaying={} tweens={} playing=[{}]",
                             why, _allplaying ? 1 : 0,
                             hasActiveTransformTweens() ? 1 : 0, playing);
        };
        if(_clipPlaying || hasActiveTransformTweens()) {
            logState(_clipPlaying ? "clip" : "tweens");
            return true;
        }
        // controlsAnimating(): variable/controller tweens and unfinished
        // blends.
        const auto anyActive = [](const auto &bucket) {
            for(const auto &[name, anim] : bucket) {
                (void)name;
                if(anim.active) {
                    return true;
                }
            }
            return false;
        };
        if(anyActive(_variableAnimators) ||
           anyActive(_type4ControllerAnimators) ||
           anyActive(_type5ControllerAnimators) ||
           anyActive(_type6ControllerAnimators) ||
           anyActive(_type7ControllerAnimators) ||
           anyActive(_type8ControllerAnimators)) {
            return true;
        }
        if(!_allplaying || !_runtime) {
            logState("!allplaying");
            return false;
        }
        const auto *motion = _runtime->activeMotion.get();
        for(const auto &label : _runtime->playingTimelineLabels) {
            const auto it = _runtime->timelines.find(label);
            if(it == _runtime->timelines.end()) {
                continue;
            }
            const auto &state = it->second;
            if(state.blendAnimator.active ||
               !state.blendAnimator.queue.empty() ||
               (state.controlBlend.armed &&
                !state.controlBlend.done(_frameTickCount))) {
                return true;
            }
            if(!state.playing) {
                continue;
            }
            if(state.flags & 2) {
                continue;
            }
            if(motion && detail::isEmoteLikeMotion(*_runtime)) {
                const auto binding = motion->timelineControlByLabel.find(label);
                if(binding != motion->timelineControlByLabel.end() &&
                   binding->second.lastTime < 0.0) {
                    continue;
                }
            }
            logState("main");
            return true;
        }
        logState("diffonly");
        return false;
    }

    bool Player::getAllplaying() const {
        // Player_getAllplaying @ 0x6CCE34: child Motion players can keep the
        // aggregate playing state true after the owner-level flag is clear.
        std::vector<const Player *> pendingPlayers;
        pendingPlayers.push_back(this);
        while(!pendingPlayers.empty()) {
            const Player *player = pendingPlayers.back();
            pendingPlayers.pop_back();
            krkr::frame_stats::MotionCallGuard statsGuard(
                krkr::frame_stats::MotionCallKind::GetAllplaying, player);
            if(!player) {
                continue;
            }
            if(player->_allplaying) {
                return true;
            }
            if(!player->_runtime) {
                continue;
            }
            for(auto it = player->_runtime->nodes.rbegin();
                it != player->_runtime->nodes.rend(); ++it) {
                const auto &node = *it;
                if(auto *child = node.getChildPlayer()) {
                    pendingPlayers.push_back(child);
                }
            }
        }
        return false;
    }

    // Aligned to libkrkr2.so Player_getRootX (0x6D98A8) / Player_setRootX
    // (0x6CD028):
    //   sub_6CD028: if (root.delta.posX != v) { root.delta.posX = v;
    //   root.delta.dirty = 1; } — writes node+1592 (delta.posX) and sets
    //   node+1584 (delta.dirty).
    double Player::getX() const {
        if(_runtime && !_runtime->nodes.empty())
            return _runtime->nodes[0].delta.posX;
        return _hasPendingRootPos ? _pendingRootX : 0.0;
    }
    void Player::setX(double v) {
        const bool changed = _pendingRootX != v || !_hasPendingRootPos ||
            (_runtime && !_runtime->nodes.empty() &&
             _runtime->nodes[0].delta.posX != v);
        _pendingRootX = v;
        _hasPendingRootPos = true;
        if(_runtime && !_runtime->nodes.empty()) {
            auto &root = _runtime->nodes[0];
            if(root.delta.posX != v) {
                root.delta.posX = v;
                root.delta.dirty = true;
            }
        }
        if(changed) {
            noteEvaluationInput(detail::EvaluationInputKind::Transform);
        }
    }
    // Aligned to libkrkr2.so Player_getRootY (0x6D98B4) / Player_setRootY
    // (0x6CD048): same shape as setRootX but at node+1600 (delta.posY).
    double Player::getY() const {
        if(_runtime && !_runtime->nodes.empty())
            return _runtime->nodes[0].delta.posY;
        return _hasPendingRootPos ? _pendingRootY : 0.0;
    }
    void Player::setY(double v) {
        const bool changed = _pendingRootY != v || !_hasPendingRootPos ||
            (_runtime && !_runtime->nodes.empty() &&
             _runtime->nodes[0].delta.posY != v);
        _pendingRootY = v;
        _hasPendingRootPos = true;
        if(_runtime && !_runtime->nodes.empty()) {
            auto &root = _runtime->nodes[0];
            if(root.delta.posY != v) {
                root.delta.posY = v;
                root.delta.dirty = true;
            }
        }
        if(changed) {
            noteEvaluationInput(detail::EvaluationInputKind::Transform);
        }
    }

    // Aligned to libkrkr2.so EmoteObject_init (sub_67DBAC):
    // Sets activeMotion directly from a pre-loaded snapshot, bypassing file
    // I/O. Used by EmotePlayer.setModule() to bridge loaded PSB data into the
    // Player pipeline.
    void
    Player::loadFromSnapshot(std::shared_ptr<detail::MotionSnapshot> snapshot) {
        resetRenderResources();
        _runtime->resetMotionCaches();
        _runtime->timelines.clear();
        _runtime->playingTimelineLabels.clear();
        _runtime->drawAffineMatrix = { 1.0, 0.0, 0.0, 1.0, 0.0, 0.0 };
        setVariableKeys({});
        _variableValues.clear();
        _variableAnimators.clear();
        clearControllerAnimatorState();
        // A new motion starts from its own authored transform; a tween left
        // over from the previous one would keep overwriting the root delta.
        resetTransformTweens();
        _evalResultValues.clear();
        _evalResultList.clear();
        _evalResultListIndex.clear();
        _mirrorPositiveCache.clear();
        _mirrorNegativeCache.clear();

        activateMotion(*_runtime, snapshot, &_resourceManagerNative);
        if(snapshot) {
            _project = snapshot->moduleValue();
            syncVariableKeysFromActiveMotion();
        } else {
            _project.Clear();
            _motionKey.Clear();
        }
    }

    void
    Player::addEmoteFile(std::shared_ptr<detail::MotionSnapshot> snapshot) {
        if(!_runtime || !_runtime->activeMotion || !snapshot) {
            return;
        }
        auto &active = _runtime->activeMotion;
        if(snapshot->primarySnapshot)
            snapshot = snapshot->primarySnapshot;
        if(snapshot == active || snapshot == active->primarySnapshot ||
           std::find(active->attachedSnapshots.begin(),
                     active->attachedSnapshots.end(),
                     snapshot) != active->attachedSnapshots.end())
            return;

        // A module's parsed tables are shared by players and by later loads.
        // Only a player with attachments needs its own resource view.
        if(!active->primarySnapshot || !active.unique()) {
            auto local = std::make_shared<detail::MotionSnapshot>(*active);
            if(!local->primarySnapshot)
                local->primarySnapshot = active;
            for(size_t i = 0; i < active->clipList.size(); ++i) {
                if(_runtime->activeClip == &active->clipList[i]) {
                    _runtime->activeClip = &local->clipList[i];
                    break;
                }
            }
            active = std::move(local);
        }
        auto &attached = active->attachedSnapshots;
        attached.push_back(std::move(snapshot));
        detail::mergeAttachedSnapshotResources(*active, *attached.back());
        resetRenderResources();
        _runtime->invalidateSources();
        G_PluginLog.debug(
            "Player::addEmoteFile({}): attached to primary path={} (count={})",
            attached.back()->path, _runtime->activeMotion->path,
            attached.size());
    }

    void Player::bindMotionModuleKey(ttstr storageKey) {
        // 参考 sdl3/emoteplayerclass.cpp（不编译）: set_motionKey()
        //   _currentfile = _resourceManager->GetPlayerByName(motionKey);
        // Does NOT start playback — that is play()'s job.
        const auto loaded = _resourceManagerNative.findLoadedModule(storageKey);
        if(loaded.Type() != tvtObject) {
            G_PluginLog.warn(
                "Player::bindMotionModuleKey({}): module not in "
                "ResourceManager cache; call ResourceManager.load() first",
                storageKey.AsU8String());
            return;
        }

        _project = loaded;
        if(const auto snapshot = detail::lookupModuleSnapshot(loaded)) {
            loadFromSnapshot(snapshot);
            G_PluginLog.debug(
                "Player::bindMotionModuleKey({}): bound snapshot path={}",
                storageKey.AsU8String(), snapshot->path);
            return;
        }

        // Fallback: resolve via file path (decompiled libkrkr2.so path).
        if(const auto snapshot =
               resolveMotion(*_runtime, storageKey, &_resourceManagerNative)) {
            activateMotion(*_runtime, snapshot, &_resourceManagerNative);
            syncVariableKeysFromActiveMotion();
            G_PluginLog.debug(
                "Player::bindMotionModuleKey({}): resolved snapshot path={}",
                storageKey.AsU8String(), snapshot->path);
            return;
        }

        G_PluginLog.error(
            "Player::bindMotionModuleKey({}): loaded object has no motion "
            "snapshot",
            storageKey.AsU8String());
        throw std::runtime_error(
            "motionplayer: motionKey module has no parseable motion snapshot");
    }

    double Player::getActiveMotionWidth() const {
        return _runtime->activeMotion ? _runtime->activeMotion->width : 0.0;
    }

    double Player::getActiveMotionHeight() const {
        return _runtime->activeMotion ? _runtime->activeMotion->height : 0.0;
    }

    void Player::setMotion(ttstr v) {
        if(_motionKey == v && _loadedChara == _chara && _runtime->treeBuilt) {
            return;
        }
        _motionKey = v;
        resetNodeTreeForBuild();
        resetRenderResources();
        _runtime->resetMotionCaches();
        _runtime->activeClip = nullptr;
        _runtime->activeMotion.reset();
        _runtime->invalidateSources();
        _runtime->timelines.clear();
        _runtime->playingTimelineLabels.clear();
        _runtime->drawAffineMatrix = { 1.0, 0.0, 0.0, 1.0, 0.0, 0.0 };
        setVariableKeys({});
        _variableValues.clear();
        _variableAnimators.clear();
        clearControllerAnimatorState();
        _evalResultValues.clear();
        _evalResultList.clear();
        _evalResultListIndex.clear();
        _mirrorPositiveCache.clear();
        _mirrorNegativeCache.clear();
        if(ensureMotionLoaded()) {
            initNonEmoteMotion(0);
        }
    }

    // Aligned to libkrkr2.so 0x681CAC → 0x6B0F10:
    // motion setter calls objthis.onFindMotion({chara, motion}) to let
    // TJS participate in path resolution before loading the PSB.
    tjs_error Player::setMotionCompat(tTJSVariant *result, tjs_int numparams,
                                      tTJSVariant **param,
                                      iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self)
            return TJS_E_INVALIDOBJECT;

        ttstr motionValue;
        if(numparams > 0 && param[0] && param[0]->Type() != tvtVoid) {
            motionValue = *param[0];
        }

        if(self->_motionKey == motionValue &&
           self->_loadedChara == self->_chara && self->_runtime->treeBuilt) {
            return TJS_S_OK;
        }

        // Build dict {chara, motion} and call objthis.onFindMotion(dict)
        // Aligned to libkrkr2.so Player_loadMotion_guess (0x6B0F10)
        tTJSVariant dictVar =
            detail::makeDictionary({ { "chara", tTJSVariant(self->_chara) },
                                     { "motion", tTJSVariant(motionValue) } });
        tTJSVariant onFindResult;
        tTJSVariant *args[] = { &dictVar };
        tjs_error hr = objthis->FuncCall(0, TJS_W("onFindMotion"), nullptr,
                                         &onFindResult, 1, args, objthis);

        // Read back (possibly modified) chara and motion from result
        if(TJS_SUCCEEDED(hr) && onFindResult.Type() == tvtObject) {
            iTJSDispatch2 *resObj = onFindResult.AsObjectNoAddRef();
            if(resObj) {
                tTJSVariant charaVal, motionVal;
                if(TJS_SUCCEEDED(resObj->PropGet(TJS_MEMBERMUSTEXIST,
                                                 TJS_W("chara"), nullptr,
                                                 &charaVal, resObj)) &&
                   charaVal.Type() != tvtVoid) {
                    self->_chara = ttstr(charaVal);
                }
                if(TJS_SUCCEEDED(resObj->PropGet(TJS_MEMBERMUSTEXIST,
                                                 TJS_W("motion"), nullptr,
                                                 &motionVal, resObj)) &&
                   motionVal.Type() != tvtVoid) {
                    motionValue = ttstr(motionVal);
                }
            }
        }

        // Reset state and load
        self->_motionKey = motionValue;
        self->resetNodeTreeForBuild();
        self->resetRenderResources();
        self->_runtime->resetMotionCaches();
        self->_runtime->activeClip = nullptr;
        self->_runtime->activeMotion.reset();
        self->_runtime->invalidateSources();
        self->_runtime->timelines.clear();
        self->_runtime->playingTimelineLabels.clear();
        self->_runtime->drawAffineMatrix = { 1.0, 0.0, 0.0, 1.0, 0.0, 0.0 };
        self->setVariableKeys({});
        self->_variableValues.clear();
        if(self->ensureMotionLoaded()) {
            self->initNonEmoteMotion(0);
        }

        return TJS_S_OK;
    }

    tjs_error Player::getMotionCompat(tTJSVariant *result, tjs_int,
                                      tTJSVariant **, iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self)
            return TJS_E_INVALIDOBJECT;
        // Player_getMotion_ncb @ 0x6D9544 returns native player+976.
        // _motionKey is the local mirror of that getter-visible slot.
        if(result)
            *result = tTJSVariant(self->_motionKey);
        return TJS_S_OK;
    }

    bool Player::ensureMotionLoaded() {
        if(_runtime->activeMotion) {
            return true;
        }

        const auto motionKey = detail::narrow(_motionKey);
        const bool motionKeyLooksLikeStorage =
            motionKey.find('/') != std::string::npos ||
            motionKey.find('\\') != std::string::npos ||
            motionKey.find('.') != std::string::npos;

        if(_project.Type() == tvtObject) {
            if(const auto snapshot = detail::lookupModuleSnapshot(_project)) {
                activateMotion(*_runtime, snapshot, &_resourceManagerNative);
                syncVariableKeysFromActiveMotion();
                return true;
            }
        }

        if(motionKeyLooksLikeStorage) {
            if(const auto snapshot = resolveMotion(*_runtime, _motionKey,
                                                   &_resourceManagerNative)) {
                activateMotion(*_runtime, snapshot, &_resourceManagerNative);
                syncVariableKeysFromActiveMotion();
                return true;
            }
        }

        if(const auto loaded = _resourceManagerNative.getLastLoadedModule();
           loaded.Type() == tvtObject) {
            if(const auto snapshot = detail::lookupModuleSnapshot(loaded)) {
                activateMotion(*_runtime, snapshot, &_resourceManagerNative);
                syncVariableKeysFromActiveMotion();
                return true;
            }
        }

        if(_motionKey.IsEmpty()) {
            return false;
        }

        if(const auto snapshot =
               resolveMotion(*_runtime, _motionKey, &_resourceManagerNative)) {
            activateMotion(*_runtime, snapshot, &_resourceManagerNative);
            syncVariableKeysFromActiveMotion();
            return true;
        }

        return false;
    }

    void Player::initNonEmoteMotion(std::uint32_t playFlags,
                                    ReloadTimer *timer) {
        using krkr::frame_stats::Counters;
        if(!_runtime || !_runtime->activeMotion) {
            return;
        }
        // e-mote3 PSB 常为 type=0（motion）但含 variableList；与 type=1
        // 走同一初始化路径。
        if(_runtime->isEmoteMode ||
           !_runtime->activeMotion->variableLabels.empty()) {
            initEmoteMotion(playFlags, timer);
            return;
        }

        const auto *clip = selectActiveClip();
        _runtime->activeClip = clip;

        resetNodeTreeForBuild();
        _runtime->parameterEntries.clear();
        _runtime->parameterEntryById.clear();
        _runtime->defaultParameterEntry = {};
        _runtime->defaultParameterEntry.rangeScale = 1.0;
        _runtime->defaultParameterEntry.mode = 0;
        _runtime->defaultParameterEntryPtr = nullptr;
        _runtime->defaultParameterEntryIndex = -1;

        if(clip != nullptr) {
            _loopTime = clip->loopTime;
            _cachedTotalFrames = clip->totalFrames;
        }

        if(timer)
            timer->elapsed(&Counters::reloadSetup);
        const auto motionObject = clip ? clip->motionObject : nullptr;
        if(motionObject) {
            const auto parameterizeValue = (*motionObject)["parameterize"];
            if(auto parameterizeObject =
                   std::dynamic_pointer_cast<const PSB::PSBDictionary>(
                       parameterizeValue)) {
                appendParameterEntry(parameterizeObject);
                finalizeParameterTable();
                if(!_runtime->parameterEntries.empty()) {
                    _runtime->defaultParameterEntryIndex = 0;
                    _runtime->defaultParameterEntryPtr =
                        &_runtime->parameterEntries.front();
                }
            } else {
                parseParameterList((*motionObject)["parameter"]);
                if(auto numeric = std::dynamic_pointer_cast<PSB::PSBNumber>(
                       parameterizeValue)) {
                    int index = 0;
                    switch(numeric->numberType) {
                        case PSB::PSBNumberType::Float:
                            index =
                                static_cast<int>(numeric->getValue<float>());
                            break;
                        case PSB::PSBNumberType::Double:
                            index =
                                static_cast<int>(numeric->getValue<double>());
                            break;
                        case PSB::PSBNumberType::Int:
                            index = numeric->getValue<int>();
                            break;
                        case PSB::PSBNumberType::Long:
                        default:
                            index = static_cast<int>(
                                numeric->getValue<tjs_int64>());
                            break;
                    }
                    if(index < 0 ||
                       static_cast<size_t>(index) >=
                           _runtime->parameterEntries.size()) {
                        throw std::out_of_range("parameter id out of range.");
                    }
                    _runtime->defaultParameterEntryIndex = index;
                    _runtime->defaultParameterEntryPtr =
                        &_runtime->parameterEntries[static_cast<size_t>(index)];
                }
            }
        }

        if(timer)
            timer->elapsed(&Counters::reloadParams);
        buildNodeTree((playFlags & PlayFlagForce) != 0);
        if(timer)
            timer->elapsed(&Counters::reloadTree);
        initVariables();
        seedEmoteVariableDefaults();
        if(timer)
            timer->elapsed(&Counters::reloadVars);
        syncParameterEntriesFromVariables();
        if(timer)
            timer->elapsed(&Counters::reloadSync);
        logEmoteInitDiagnosticsOnce();

        if((playFlags & PlayFlagChain) == 0) {
            _frameLoopTime = 0.0;
            _clampedEvalTime = std::min(_cachedTotalFrames, 0.0);
            _queuing = true;
            _allplaying = true;
        }
        _allplaying = true;
    }

    void Player::initEmoteMotion(std::uint32_t playFlags, ReloadTimer *timer) {
        using krkr::frame_stats::Counters;
        if(!_runtime || !_runtime->activeMotion) {
            return;
        }

        const auto *clip = selectActiveClip();
        const bool clipChanged = _runtime->activeClip != clip;
        _runtime->activeClip = clip;

        resetNodeTreeForBuild();

        const bool motionChanged = !_runtime->activeMotion ||
            _runtime->cachedParameterMotionPath != _runtime->activeMotion->path;
        if(motionChanged || clipChanged) {
            _runtime->defaultParameterEntry = {};
            _runtime->defaultParameterEntryPtr = nullptr;
            _runtime->defaultParameterEntryIndex = -1;
            _runtime->parameterEntries.clear();
            _runtime->parameterEntryById.clear();
            _runtime->cachedParameterMotionPath = _runtime->activeMotion
                ? _runtime->activeMotion->path
                : std::string{};
            _runtime->emoteDiagLogged = false;
            _runtime->emoteFirstEvalDiagLogged = false;
        }

        if(clip != nullptr) {
            _loopTime = clip->loopTime;
            _cachedTotalFrames = clip->totalFrames;
        } else if(_runtime->activeMotion) {
            _cachedTotalFrames = 0.0;
            for(const auto &[label, binding] :
                _runtime->activeMotion->timelineControlByLabel) {
                _cachedTotalFrames =
                    std::max(_cachedTotalFrames, binding.lastTime);
                if(binding.loopEnd >= binding.loopBegin) {
                    _cachedTotalFrames =
                        std::max(_cachedTotalFrames, binding.loopEnd);
                }
                (void)label;
            }
        }

        if(timer)
            timer->elapsed(&Counters::reloadSetup);
        if(_runtime->parameterEntries.empty()) {
            loadMotionParameterTable();
        }

        if(timer)
            timer->elapsed(&Counters::reloadParams);
        buildNodeTree((playFlags & PlayFlagForce) != 0);
        // 参考 sdl3 emotemotion 构造（emotefile.cpp:1896-1916）：只有 clip 级
        // `parameterize` 存在时，才把它传播给本 clip 内所有未标注节点；
        // 没有 clip 级 `parameterize` 的 clip 里，未标注节点保持
        // parameterizeIndex = -1，按时间轴取帧（emotefile.cpp:1276-1280）。
        //
        // 之前这里无条件使用 defaultParameterEntryIndex，而
        // loadMotionParameterTable 在该情形下擅自把索引设成 0，
        // 于是 layout/stencil/type=3 容器全被绑到参数表首项（head_UD），
        // 容器帧时间跟随头部位移参数，2 帧占位节点被插值到终止帧的变换上，
        // face_mouth/face_eyebrow 等五官容器因此在后续帧漂出层框被裁剪。
        const int defaultIndex = clipLevelParameterizeIndex(clip).value_or(-1);
        if(defaultIndex >= 0) {
            for(size_t i = 1; i < _runtime->nodes.size(); ++i) {
                auto &node = _runtime->nodes[i];
                if(node.parameterizeIndex >= 0) {
                    continue;
                }
                node.parameterizeIndex = defaultIndex;
                node.parameterEntryMissing =
                    static_cast<size_t>(defaultIndex) >=
                    _runtime->parameterEntries.size();
                if(node.parameterEntryMissing)
                    node.parameterEntry = nullptr;
                if(static_cast<size_t>(defaultIndex) <
                   _runtime->parameterEntries.size()) {
                    node.parameterEntry =
                        &_runtime->parameterEntries[static_cast<size_t>(
                            defaultIndex)];
                }
            }
        }
        if(timer)
            timer->elapsed(&Counters::reloadTree);
        initVariables();
        seedEmoteVariableDefaults();
        if(timer)
            timer->elapsed(&Counters::reloadVars);
        syncParameterEntriesFromVariables();
        if(timer)
            timer->elapsed(&Counters::reloadSync);
        logEmoteInitDiagnosticsOnce();

        if((playFlags & PlayFlagChain) == 0) {
            _frameLoopTime = 0.0;
            _clampedEvalTime = 0.0;
            _queuing = true;
        }
        _speed = true;
        _allplaying = true;

        if(_runtime->nodes.size() <= 1) {
            G_PluginLog.warn("Player::initEmoteMotion: node tree empty for "
                             "{} — check clip.layer[] index resolution (C-1)",
                             _runtime->activeMotion->path);
        }
    }

    std::optional<int>
    Player::clipLevelParameterizeIndex(const detail::MotionClip *clip) const {
        if(clip == nullptr || !clip->motionObject) {
            return std::nullopt;
        }
        const auto value = (*clip->motionObject)["parameterize"];
        if(auto numeric = std::dynamic_pointer_cast<PSB::PSBNumber>(value)) {
            switch(numeric->numberType) {
                case PSB::PSBNumberType::Float:
                    return static_cast<int>(numeric->getValue<float>());
                case PSB::PSBNumberType::Double:
                    return static_cast<int>(numeric->getValue<double>());
                case PSB::PSBNumberType::Int:
                    return numeric->getValue<int>();
                case PSB::PSBNumberType::Long:
                default:
                    return static_cast<int>(numeric->getValue<tjs_int64>());
            }
        }
        // 字典形态的 `parameterize` 表示“整张表由本对象自带”，等价于索引 0。
        if(std::dynamic_pointer_cast<PSB::PSBDictionary>(value)) {
            return 0;
        }
        return std::nullopt;
    }

    void Player::loadMotionParameterTable() {
        if(!_runtime || !_runtime->activeMotion) {
            return;
        }

        const auto loadFromObject =
            [this](
                const std::shared_ptr<const PSB::PSBDictionary> &obj) -> bool {
            if(!obj) {
                return false;
            }
            const auto parameterizeValue = (*obj)["parameterize"];
            if(auto parameterizeObject =
                   std::dynamic_pointer_cast<const PSB::PSBDictionary>(
                       parameterizeValue)) {
                appendParameterEntry(parameterizeObject);
                finalizeParameterTable();
                if(!_runtime->parameterEntries.empty()) {
                    _runtime->defaultParameterEntryIndex = 0;
                    _runtime->defaultParameterEntryPtr =
                        &_runtime->parameterEntries.front();
                }
                return true;
            }

            parseParameterList((*obj)["parameter"]);
            if(_runtime->parameterEntries.empty()) {
                return false;
            }
            if(auto numeric = std::dynamic_pointer_cast<PSB::PSBNumber>(
                   parameterizeValue)) {
                int index = 0;
                switch(numeric->numberType) {
                    case PSB::PSBNumberType::Float:
                        index = static_cast<int>(numeric->getValue<float>());
                        break;
                    case PSB::PSBNumberType::Double:
                        index = static_cast<int>(numeric->getValue<double>());
                        break;
                    case PSB::PSBNumberType::Int:
                        index = numeric->getValue<int>();
                        break;
                    case PSB::PSBNumberType::Long:
                    default:
                        index =
                            static_cast<int>(numeric->getValue<tjs_int64>());
                        break;
                }
                if(index >= 0 &&
                   static_cast<size_t>(index) <
                       _runtime->parameterEntries.size()) {
                    _runtime->defaultParameterEntryIndex = index;
                    _runtime->defaultParameterEntryPtr =
                        &_runtime->parameterEntries[static_cast<size_t>(index)];
                }
            }
            // 参考 sdl3 emotemotion 构造（emotefile.cpp:1896-1916）：
            // 没有 clip 级 `parameterize` 时不得给默认项补 0。sdl3 只在
            // `_rootData["parameterize"]` 存在时才把它传播给未标注节点，
            // 否则这些节点用时间轴取帧（emotefile.cpp:1276-1280）。
            // 补 0 会把 layout/stencil/type=3 容器绑到参数表首项
            // （head_UD 之类），帧时间跟着头部位移参数走，五官容器因此在
            // 后续帧漂出层框被裁剪。
            return true;
        };

        auto &motion = *_runtime->activeMotion;

        // A node's `parameterize` index addresses the parameter list of the
        // motion clip it belongs to, so the table has to come from the clip
        // that is actually playing. Borrowing another clip's table (previous
        // code preferred 頭部変形基礎/全体構造, then the largest `parameter`
        // array) can only mismatch those indices: 頭部変形基礎 has 15 entries
        // while 全体構造 has 9, and a face_parts clip has 1–3.
        //
        // 参考 sdl3 emotemotion (emotefile.cpp:1879-1892)：每个 clip 只解析
        // 自己的 `_rootData["parameter"]`，没有任何跨 clip 兜底。
        const detail::MotionClip *clip = selectActiveClip();
        bool loaded = false;
        if(clip && clip->motionObject) {
            loaded = loadFromObject(clip->motionObject);
        }
        if(!loaded && motion.root) {
            loadFromObject(motion.root);
        }

        if(_runtime->parameterEntries.empty() && motion.root) {
            const auto content =
                std::dynamic_pointer_cast<const PSB::PSBDictionary>(
                    (*motion.root)["content"]);
            loadFromObject(content);
        }
    }

    void Player::seedEmoteVariableDefaults() {
        if(!_runtime || !_runtime->activeMotion) {
            return;
        }
        // 参考 sdl3 emotemetadata::_varList 初始化为 0（不编译）。
        for(const auto &label : _runtime->activeMotion->variableLabels) {
            if(_variableValues.find(label) == _variableValues.end()) {
                _variableValues[label] = 0.0;
            }
        }
        for(const auto &[label, frames] :
            _runtime->activeMotion->variableFrames) {
            if(frames.empty() ||
               _variableValues.find(label) != _variableValues.end()) {
                continue;
            }
            _variableValues[label] = frames.front().value;
        }
    }

    void Player::logEmoteInitDiagnosticsOnce() {
        if(!_runtime || !_runtime->activeMotion) {
            return;
        }
        const bool emoteLike = _runtime->isEmoteMode ||
            !_runtime->parameterEntries.empty() ||
            !_runtime->activeMotion->variableLabels.empty();
        if(!emoteLike) {
            return;
        }
        const auto *clip = _runtime->activeClip;
        if(clip && clip->label != "全体構造" && clip->label != "頭部変形基礎" &&
           _runtime->nodes.size() < 40) {
            return;
        }
        if(_runtime->emoteDiagLogged &&
           _runtime->emoteDiagMotionPath == _runtime->activeMotion->path) {
            return;
        }
        _runtime->emoteDiagLogged = true;
        _runtime->emoteDiagMotionPath = _runtime->activeMotion->path;
        int paramNodeCount = 0;
        int sourcedCount = 0;
        int stencilZeroCount = 0;
        int paramNodeEmptySrc = 0;
        int paramNodeOutOfRange = 0;
        std::string paramNodeSample;
        for(size_t i = 1; i < _runtime->nodes.size(); ++i) {
            const auto &node = _runtime->nodes[i];
            if(node.hasSource) {
                ++sourcedCount;
            }
            if(node.hasSource && node.stencilType == 0) {
                ++stencilZeroCount;
            }
            if(node.parameterizeIndex < 0) {
                continue;
            }
            ++paramNodeCount;
            if(node.hasSource && node.interpolatedCache.src.empty()) {
                ++paramNodeEmptySrc;
            }
            const bool outOfRange = node.parameterEntryMissing ||
                (node.parameterizeIndex >= 0 &&
                 static_cast<size_t>(node.parameterizeIndex) >=
                     _runtime->parameterEntries.size());
            if(outOfRange) {
                ++paramNodeOutOfRange;
            }
            if(paramNodeSample.size() < 240) {
                if(!paramNodeSample.empty()) {
                    paramNodeSample += ", ";
                }
                double tick = 0.0;
                if(node.parameterEntry) {
                    tick = node.parameterEntry->value;
                }
                paramNodeSample += fmt::format(
                    "{}[p{} tick={:.2f} src={}{} stencil={}]",
                    node.layerName.empty() ? "<none>" : node.layerName,
                    node.parameterizeIndex, tick, node.hasSource ? "y" : "n",
                    outOfRange ? " oor" : "", node.stencilType);
            }
        }

        std::string paramTableSample;
        for(size_t i = 0; i < _runtime->parameterEntries.size() &&
            paramTableSample.size() < 240;
            ++i) {
            const auto &entry = _runtime->parameterEntries[i];
            if(!paramTableSample.empty()) {
                paramTableSample += ", ";
            }
            paramTableSample += fmt::format("{}={:.2f}", entry.id, entry.value);
        }

        // Which storage form did the clip use for its parameter table? The
        // loader only accepts a PSBList for `parameter`, so an unexpected form
        // silently leaves most parameterized nodes without an entry.
        const auto psbKindOf =
            [](const std::shared_ptr<const PSB::IPSBValue> &value)
            -> const char * {
            if(!value) {
                return "null";
            }
            if(std::dynamic_pointer_cast<const PSB::PSBList>(value)) {
                return "list";
            }
            if(std::dynamic_pointer_cast<const PSB::PSBDictionary>(value)) {
                return "dict";
            }
            if(std::dynamic_pointer_cast<const PSB::PSBNumber>(value)) {
                return "number";
            }
            return "other";
        };
        std::string paramKind = "-";
        std::string parameterizeKind = "-";
        size_t paramListCount = 0;
        size_t paramListItemDicts = 0;
        if(clip && clip->motionObject) {
            paramKind = psbKindOf((*clip->motionObject)["parameter"]);
            parameterizeKind = psbKindOf((*clip->motionObject)["parameterize"]);
            if(const auto paramList =
                   std::dynamic_pointer_cast<const PSB::PSBList>(
                       (*clip->motionObject)["parameter"])) {
                paramListCount = paramList->size();
                for(const auto &item : *paramList) {
                    if(std::dynamic_pointer_cast<const PSB::PSBDictionary>(
                           item)) {
                        ++paramListItemDicts;
                    }
                }
            }
        }

        G_PluginLog.warn(
            "emote init diag: emoteMode={} path={} clip={} nodes={} "
            "layerList={} "
            "params={} paramNodes={} sourced={} stencil0={} "
            "paramOOR={} emptySrc={} paramKind={} parameterizeKind={} "
            "paramListCount={} paramListDicts={} "
            "paramTable=[{}] paramNodesSample=[{}]",
            _runtime->isEmoteMode ? 1 : 0, _runtime->activeMotion->path,
            clip ? clip->label : std::string("<none>"), _runtime->nodes.size(),
            _runtime->activeMotion->layerList.size(),
            _runtime->parameterEntries.size(), paramNodeCount, sourcedCount,
            stencilZeroCount, paramNodeOutOfRange, paramNodeEmptySrc, paramKind,
            parameterizeKind, paramListCount, paramListItemDicts,
            paramTableSample, paramNodeSample);
        if(_runtime->parameterEntries.empty()) {
            G_PluginLog.warn(
                "emote init diag: parameter table empty for {} — check "
                "clip/root parameter[] (对照 sdl3 emotemotion::parameter)",
                _runtime->activeMotion->path);
        }
    }

    void Player::logEmoteFirstEvalDiagnosticsOnce() {
        if(!_runtime || !_runtime->activeMotion) {
            return;
        }
        const bool emoteLike = _runtime->isEmoteMode ||
            !_runtime->parameterEntries.empty() ||
            !_runtime->activeMotion->variableLabels.empty();
        if(!emoteLike) {
            return;
        }
        const auto *clip = _runtime->activeClip;
        if(clip && clip->label != "頭部変形基礎" &&
           _runtime->nodes.size() < 80) {
            return;
        }
        if(_runtime->emoteFirstEvalDiagLogged &&
           _runtime->emoteDiagMotionPath == _runtime->activeMotion->path) {
            return;
        }
        _runtime->emoteFirstEvalDiagLogged = true;
        _runtime->emoteDiagMotionPath = _runtime->activeMotion->path;

        int inactiveActive = 0;
        int paramNodeCount = 0;
        int emptySrcCount = 0;
        int hiddenCount = 0;
        std::string sample;
        std::string faceSample;
        for(size_t i = 1; i < _runtime->nodes.size(); ++i) {
            const auto &node = _runtime->nodes[i];
            const auto &name = node.layerName;
            const bool facePart = name.find("mouth") != std::string::npos ||
                name.find("Mouth") != std::string::npos ||
                name.find("nose") != std::string::npos ||
                name.find("Nose") != std::string::npos ||
                name.find("eye") != std::string::npos ||
                name.find("Eye") != std::string::npos ||
                name.find("口") != std::string::npos ||
                name.find("鼻") != std::string::npos ||
                name.find("目") != std::string::npos;
            if(node.parameterizeIndex < 0) {
                if(facePart && faceSample.size() < 200) {
                    if(!faceSample.empty()) {
                        faceSample += ", ";
                    }
                    faceSample += fmt::format("{}[p=-1 src={} draw={}]",
                                              name.empty() ? "<none>" : name,
                                              node.interpolatedCache.src.empty()
                                                  ? "n"
                                                  : node.interpolatedCache.src,
                                              node.drawFlag ? "y" : "n");
                }
                continue;
            }
            ++paramNodeCount;
            if(node.hasSource && node.interpolatedCache.src.empty()) {
                ++emptySrcCount;
            }
            if(!node.drawFlag) {
                ++hiddenCount;
            }
            if(!node.accumulated.active) {
                ++inactiveActive;
            }
            if(facePart && faceSample.size() < 320) {
                if(!faceSample.empty()) {
                    faceSample += ", ";
                }
                std::string paramId;
                double tick = 0.0;
                if(node.parameterEntry) {
                    paramId = node.parameterEntry->id;
                    tick = node.parameterEntry->value;
                }
                faceSample += fmt::format(
                    "{}[p{} id={} tick={:.2f} src={} draw={}]",
                    name.empty() ? "<none>" : name, node.parameterizeIndex,
                    paramId.empty() ? "?" : paramId, tick,
                    node.interpolatedCache.src.empty()
                        ? "n"
                        : node.interpolatedCache.src,
                    node.drawFlag ? "y" : "n");
            }
            if(sample.size() < 320) {
                if(!sample.empty()) {
                    sample += ", ";
                }
                std::string paramId;
                double tick = 0.0;
                if(node.parameterEntry) {
                    paramId = node.parameterEntry->id;
                    tick = node.parameterEntry->value;
                }
                sample += fmt::format(
                    "{}[p{} id={} tick={:.2f} src={} draw={} stencil={}]",
                    node.layerName.empty() ? "<none>" : node.layerName,
                    node.parameterizeIndex, paramId.empty() ? "?" : paramId,
                    tick,
                    node.interpolatedCache.src.empty()
                        ? "n"
                        : node.interpolatedCache.src,
                    node.drawFlag ? "y" : "n", node.stencilType);
            }
        }

        G_PluginLog.warn(
            "emote first eval: emoteMode={} path={} clip={} paramNodes={} "
            "emptySrc={} hidden={} inactiveActive={} face=[{}] sample=[{}]",
            _runtime->isEmoteMode ? 1 : 0, _runtime->activeMotion->path,
            clip ? clip->label : std::string("<none>"), paramNodeCount,
            emptySrcCount, hiddenCount, inactiveActive, faceSample, sample);
        if(emptySrcCount > 0 || hiddenCount > 0) {
            G_PluginLog.warn(
                "emote first eval: {} param nodes missing src, {} hidden, {} "
                "inactive accumulated.active (口/眼: delta.visibleOverride / "
                "parent.visible / stencilType)",
                emptySrcCount, hiddenCount, inactiveActive);
        }
    }

    void Player::syncVariableKeysFromActiveMotion() {
        if(!_runtime->activeMotion) {
            setVariableKeys(detail::makeArray({}));
            return;
        }

        // Child clips may reload every tick without ever exposing their keys.
        // Snapshot the labels now, but build a fresh mutable TJS array only
        // when read. unload(name) can detach the motion before that first read.
        _pendingVariableLabels = _runtime->activeMotion->variableLabels;
        _variableKeys.Clear();
        syncSelectorControls();
    }

    void Player::syncSelectorControls() {
        const auto *activeMotion = _runtime->activeMotion.get();
        if(!activeMotion) {
            return;
        }

        const auto removeRuntimeState = [this](const std::string &label) {
            if(label.empty()) {
                return;
            }
            _variableAnimators.erase(label);
            eraseControllerAnimatorState(label);
            _variableValues.erase(label);
            _evalResultValues.erase(label);
            removeEvalResultSlotLike_Reset(label);
        };

        for(const auto &[selectorLabel, binding] :
            activeMotion->selectorControls) {
            removeRuntimeState(selectorLabel);
            for(const auto &option : binding.options) {
                removeRuntimeState(option.label);
            }

            if(!_selectorEnabled) {
                continue;
            }

            // Aligned to libkrkr2.so sub_670D1C:
            // selector-enabled path resets each selector controller and
            // immediately applies sub_6680B0(..., index=0, transition=0,
            // ease=0).
            setVariable(detail::widen(selectorLabel), 0.0, 0.0, 0.0);
        }

        _emoteDirty = true;
    }

    const detail::TimelineState *Player::primaryTimelineState() const {
        if(!_runtime->activeMotion) {
            return nullptr;
        }

        const auto &primaryLabels =
            !_runtime->activeMotion->mainTimelineLabels.empty()
            ? _runtime->activeMotion->mainTimelineLabels
            : _runtime->activeMotion->diffTimelineLabels;
        for(const auto &label : primaryLabels) {
            if(const auto it = _runtime->timelines.find(label);
               it != _runtime->timelines.end()) {
                return &it->second;
            }
        }

        if(!_motionKey.IsEmpty()) {
            if(const auto it =
                   _runtime->timelines.find(detail::narrow(_motionKey));
               it != _runtime->timelines.end()) {
                return &it->second;
            }
        }

        return !_runtime->timelines.empty()
            ? &(_runtime->timelines.begin()->second)
            : nullptr;
    }

    void Player::resetControllerState() {
        // Aligned to libkrkr2.so sub_66EB8C:
        // the binary performs a broad controller/reset sweep after wrapper-side
        // setMirror(). Keep the local reset focused on runtime controller
        // state, eval sinks, and root-node dirty propagation.
        _variableAnimators.clear();
        clearControllerAnimatorState();
        _evalResultValues.clear();
        _evalResultList.clear();
        _evalResultListIndex.clear();
        _mirrorPositiveCache.clear();
        _mirrorNegativeCache.clear();

        if(_runtime && !_runtime->nodes.empty()) {
            auto &root = _runtime->nodes.front();
            // Aligned to libkrkr2.so Player_setRootFlipX (0x6CD068):
            // writes node+1587 (delta.flipX), sets node+1584 (delta.dirty).
            root.delta.flipX = _rootFlipX;
            root.delta.dirty = true;
            root.interpolatedCache.flipX = _rootFlipX;
        }

        if(_selectorEnabled) {
            syncSelectorControls();
        }
        _emoteDirty = true;
    }

    const detail::MotionClip *Player::selectActiveClip() const {
        if(!_runtime->activeMotion) {
            return nullptr;
        }

        const auto &motion = *_runtime->activeMotion;
        const auto selectByLabel =
            [this,
             &motion](const std::string &label) -> const detail::MotionClip * {
            if(label.empty()) {
                return nullptr;
            }
            const auto it = motion.clipIndexByLabel.find(label);
            if(it == motion.clipIndexByLabel.end())
                return nullptr;
            const int idx = it->second;
            if(idx < 0 || idx >= static_cast<int>(motion.clipList.size()))
                return nullptr;
            const auto &clip = motion.clipList[idx];
            if(!_chara.IsEmpty() && !clip.owner.empty()) {
                const auto owner = detail::narrow(_chara);
                if(clip.owner != owner)
                    for(const auto &candidate : motion.clipList)
                        if(candidate.label == label && candidate.owner == owner)
                            return &candidate;
            }
            return &clip;
        };

        // Aligned to libkrkr2.so Player_playImpl (0x6B2284):
        // the requested motion/timeline label is stored on the player before
        // the non-emote init path rebuilds content/node state. In the local
        // architecture, this is the closest equivalent to the binary's
        // selected content object, so prefer _motionKey before falling back to
        // the playing-timeline list or primary label ordering.
        if(!_motionKey.IsEmpty()) {
            if(const auto *clip = selectByLabel(detail::narrow(_motionKey))) {
                return clip;
            }
        }

        for(const auto &label : _runtime->playingTimelineLabels) {
            if(const auto *clip = selectByLabel(label)) {
                return clip;
            }
        }

        const auto &primaryLabels = !motion.mainTimelineLabels.empty()
            ? motion.mainTimelineLabels
            : motion.diffTimelineLabels;
        for(const auto &label : primaryLabels) {
            if(const auto *clip = selectByLabel(label)) {
                return clip;
            }
        }

        // Fallback — aligned to libkrkr2.so Player_initNonEmoteMotion reading
        // priority[0].content at 0x6B38FC when no explicit selection exists.
        if(motion.clipList.size() == 1) {
            return &motion.clipList.front();
        }
        if(!motion.clipList.empty()) {
            return &motion.clipList.front();
        }

        return nullptr;
    }

    const std::vector<std::string> &Player::activeSourceCandidates() const {
        static const std::vector<std::string> empty;
        if(!_runtime->activeMotion) {
            return empty;
        }

        if(const auto *clip = selectActiveClip();
           clip && !clip->sourceCandidates.empty()) {
            return clip->sourceCandidates;
        }

        return _runtime->activeMotion->sourceCandidates;
    }

    tTJSVariant Player::getVariableKeys() {
        ensureMotionLoaded();
        if(_pendingVariableLabels) {
            setVariableKeys(detail::makeArray(
                detail::stringsToVariants(*_pendingVariableLabels)));
        }
        if(_variableKeys.Type() == tvtVoid) {
            return detail::makeArray({});
        }
        return _variableKeys;
    }

    void Player::setProgressCompat(double v) {
        ensureMotionLoaded();
        const auto progress = std::clamp(v, 0.0, 1.0);
        _runtime->playingTimelineLabels.clear();
        for(auto &[_, state] : _runtime->timelines) {
            if(state.totalFrames > 0.0) {
                state.currentTime = state.totalFrames * progress;
            } else {
                state.currentTime = progress;
            }
            if(progress >= 1.0 && !state.loop) {
                state.playing = false;
            }
            state.controlInitialized = false;
            state.controlLastAppliedTime = state.currentTime;
            state.controlFrameCursor.clear();
            state.controlTrackValues.clear();
            state.controlTrackAnimators.clear();
            if(state.playing) {
                _runtime->playingTimelineLabels.push_back(state.label);
            }
        }
        _allplaying = !_runtime->playingTimelineLabels.empty();
    }

    double Player::getProgressCompat() const {
        bool sawTimeline = false;
        bool anyPlaying = false;
        double progress = 0.0;

        for(const auto &[_, state] : _runtime->timelines) {
            sawTimeline = true;
            anyPlaying = anyPlaying || state.playing;
            if(state.totalFrames > 0.0) {
                progress =
                    std::max(progress,
                             std::clamp(state.currentTime / state.totalFrames,
                                        0.0, 1.0));
            } else if(!state.playing) {
                progress = std::max(progress, 1.0);
            }
        }

        if(!sawTimeline) {
            return _allplaying ? 0.0 : 1.0;
        }
        if(!anyPlaying) {
            return 1.0;
        }
        return progress;
    }

    // --- Core methods ---
    // Aligned to libkrkr2.so sub_6BA7B8 at 0x6BA7B8:
    // 1. sub_A0F5E0(v9, a1+992) — read TJS dispatch from player+992
    // 2. FuncCall(obj, 0, L"random", ...) — call "random" method
    // 3. Convert result variant to double (case 2→real, case 4→int→double, case
    // 5→raw)
    //
    // player+992 is initialized once via "new Math.RandomGenerator()"
    // (sub_6A88CC at 0x6A8988). Child Players inherit the same object from
    // parent (sub_6CED30 at 0x6CED30: a1+992 = a2).
    double Player::random(const char *site) {
        double value = 0.0;
        if(_tjsRandomGenerator.Type() == tvtObject) {
            iTJSDispatch2 *obj = _tjsRandomGenerator.AsObjectNoAddRef();
            if(obj) {
                tTJSVariant result;
                static tjs_uint32 hint = 0;
                tjs_error hr = obj->FuncCall(0, TJS_W("random"), &hint, &result,
                                             0, nullptr, obj);
                if(TJS_SUCCEEDED(hr))
                    value = static_cast<double>(result);
            }
        }
        ++_debugRandomDraws;
        _debugRandomLast = value;
        std::uint64_t bits = 0;
        static_assert(sizeof(bits) == sizeof(value), "double must be 64-bit");
        std::memcpy(&bits, &value, sizeof(bits));
        _debugRandomHash ^= bits;
        _debugRandomHash *= 1099511628211ull;
        if(auto &trace = detail::MotionEvaluationTrace::instance();
           trace.enabled() && trace.randomEnabled()) {
            trace.randomDraw(_runtime ? _runtime->debugPlayerId : 0, site,
                             _debugRandomDraws, value);
        }
        return value;
    }

    namespace {
        // Script-side physics rules. Mirrors the reference initPhysics object
        // branch (emoteplayerclass.cpp:676-724, 1041-1085): the argument is the
        // metadata dictionary the script got back from ResourceManager.load(),
        // and every rule array is read through plain property access.

        tTJSVariant ruleMember(const tTJSVariant &object, const char *name) {
            tTJSVariant value;
            if(!getObjectProperty(object, detail::widen(name).c_str(), value)) {
                return {};
            }
            return value;
        }

        void ruleNumber(const tTJSVariant &object, const char *name,
                        double &target) {
            const auto value = ruleMember(object, name);
            if(value.Type() != tvtVoid) {
                const double number = value.AsReal();
                if(std::isfinite(number)) {
                    target = number;
                }
            }
        }

        void ruleString(const tTJSVariant &object, const char *name,
                        std::string &target) {
            const auto value = ruleMember(object, name);
            if(value.Type() == tvtVoid) {
                return;
            }
            target = detail::narrow(ttstr(value));
            // The PSB names carry a terminator; the file branch already hands
            // us clean strings, so strip it here too or anchor matching fails.
            const auto nul = target.find('\0');
            if(nul != std::string::npos) {
                target.resize(nul);
            }
        }

        void ruleBool(const tTJSVariant &object, const char *name,
                      bool &target) {
            const auto value = ruleMember(object, name);
            if(value.Type() != tvtVoid) {
                target = static_cast<tjs_int>(value) != 0;
            }
        }

        void ruleVector(const tTJSVariant &object,
                        detail::PhysicsVec3 &target) {
            ruleNumber(object, "x", target.x);
            ruleNumber(object, "y", target.y);
            ruleNumber(object, "z", target.z);
        }

        double ruleItemNumber(const tTJSVariant &array, int index,
                              double fallback) {
            if(array.Type() != tvtObject || !array.AsObjectNoAddRef()) {
                return fallback;
            }
            iTJSDispatch2 *dispatch = array.AsObjectNoAddRef();
            tTJSVariant item;
            if(TJS_FAILED(dispatch->PropGetByNum(0, index, &item, dispatch)) ||
               item.Type() == tvtVoid) {
                return fallback;
            }
            const double number = item.AsReal();
            return std::isfinite(number) ? number : fallback;
        }

        tTJSVariant ruleItem(const tTJSVariant &array, int index) {
            if(array.Type() != tvtObject || !array.AsObjectNoAddRef()) {
                return {};
            }
            iTJSDispatch2 *dispatch = array.AsObjectNoAddRef();
            tTJSVariant item;
            dispatch->PropGetByNum(0, index, &item, dispatch);
            return item;
        }

        int ruleCount(const tTJSVariant &array) {
            const auto value = ruleMember(array, "count");
            if(value.Type() == tvtVoid) {
                return 0;
            }
            return std::clamp(static_cast<int>(value.AsInteger()), 0, 1024);
        }

        void commonRule(const tTJSVariant &value, detail::BustRule &rule) {
            ruleBool(value, "enabled", rule.enabled);
            ruleString(value, "baseLayer", rule.baseLayer);
            ruleString(value, "label", rule.label);
            ruleString(value, "var_lr", rule.varLr);
            ruleString(value, "var_ud", rule.varUd);
            ruleNumber(value, "gravity", rule.gravity);
        }

        void commonRule(const tTJSVariant &value, detail::ChainRule &rule) {
            ruleBool(value, "enabled", rule.enabled);
            ruleString(value, "baseLayer", rule.baseLayer);
            ruleString(value, "label", rule.label);
            ruleString(value, "var_lr", rule.varLr);
            ruleString(value, "var_ud", rule.varUd);
            ruleNumber(value, "gravity", rule.gravity);
        }

        bool readPhysicsRulesFromObject(const tTJSVariant &metadata,
                                        std::vector<detail::BustRule> &busts,
                                        std::vector<detail::ChainRule> &hair,
                                        std::vector<detail::ChainRule> &parts) {
            if(metadata.Type() != tvtObject || !metadata.AsObjectNoAddRef()) {
                return false;
            }

            bool sawAnyArray = false;
            const auto bustList = ruleMember(metadata, "bustControl");
            if(bustList.Type() == tvtObject) {
                sawAnyArray = true;
                const int count = ruleCount(bustList);
                for(int i = 0; i < count; ++i) {
                    const auto value = ruleItem(bustList, i);
                    if(value.Type() != tvtObject) {
                        continue;
                    }
                    detail::BustRule rule;
                    commonRule(value, rule);
                    ruleNumber(value, "spring", rule.spring);
                    ruleNumber(value, "friction", rule.friction);
                    ruleNumber(value, "scale_x", rule.scaleX);
                    ruleNumber(value, "scale_y", rule.scaleY);
                    const auto param = ruleMember(value, "param");
                    ruleVector(ruleMember(param, "op"), rule.op);
                    ruleVector(ruleMember(param, "p"), rule.p);
                    ruleVector(ruleMember(param, "pv"), rule.pv);
                    ruleNumber(param, "ofs", rule.offset);
                    busts.push_back(std::move(rule));
                }
            }

            const auto readChains = [&](const char *listKey,
                                        std::vector<detail::ChainRule> &out) {
                const auto list = ruleMember(metadata, listKey);
                if(list.Type() != tvtObject) {
                    return;
                }
                sawAnyArray = true;
                const int count = ruleCount(list);
                for(int i = 0; i < count; ++i) {
                    const auto value = ruleItem(list, i);
                    if(value.Type() != tvtObject) {
                        continue;
                    }
                    detail::ChainRule rule;
                    commonRule(value, rule);
                    ruleString(value, "var_lrm", rule.varLrm);
                    ruleNumber(value, "b_rate", rule.bendRate);
                    ruleNumber(value, "bend_spd", rule.bendSpeed);
                    ruleNumber(value, "bend_vol", rule.bendVolume);
                    ruleNumber(value, "friction_x", rule.frictionX);
                    ruleNumber(value, "friction_y", rule.frictionY);
                    ruleNumber(value, "ud_eft", rule.udEffect);
                    ruleNumber(value, "v_bound", rule.velocityBound);
                    const auto param = ruleMember(value, "param");
                    ruleVector(ruleMember(param, "op"), rule.op);
                    ruleNumber(param, "ofs", rule.offset);
                    ruleNumber(param, "bendR", rule.bendR);
                    ruleNumber(param, "bendS", rule.bendS);

                    // The per-segment arrays are parallel; the reference stops
                    // at the shortest one (emoteplayerclass.cpp:1075-1085).
                    const auto lengths = ruleMember(value, "length");
                    const auto scaleX = ruleMember(value, "scale_x");
                    const auto scaleY = ruleMember(value, "scale_y");
                    const auto bp = ruleMember(param, "bp");
                    const auto p = ruleMember(param, "p");
                    const auto pv = ruleMember(param, "pv");
                    const int segmentCount =
                        std::min({ ruleCount(lengths), ruleCount(scaleX),
                                   ruleCount(scaleY), ruleCount(bp),
                                   ruleCount(p), ruleCount(pv) });
                    for(int j = 0; j < segmentCount; ++j) {
                        detail::ChainSegment segment;
                        segment.length = ruleItemNumber(lengths, j, 0.0);
                        segment.scaleX = ruleItemNumber(scaleX, j, 1.0);
                        segment.scaleY = ruleItemNumber(scaleY, j, 1.0);
                        ruleVector(ruleItem(bp, j), segment.bp);
                        ruleVector(ruleItem(p, j), segment.p);
                        ruleVector(ruleItem(pv, j), segment.pv);
                        rule.segments.push_back(std::move(segment));
                    }
                    out.push_back(std::move(rule));
                }
            };
            readChains("hairControl", hair);
            readChains("partsControl", parts);
            return sawAnyArray;
        }
    } // namespace

    // Aligned to libkrkr2.so sub_6709AC at 0x6709AC:
    // initPhysics(min, max, amp, freq1, freq2) creates a Spring physics object
    // at player+1128 (1564 bytes, sub_670AFC). Stores params at
    // player+1136..1152. The Spring physics system drives emote hair/bust/parts
    // oscillation.
    void Player::initPhysics(tTJSVariant metadata) {
        // Reference (emoteplayerclass.cpp:1041-1085): a non-object argument
        // rebuilds the integrators from the motion file; an object carries
        // script-supplied rules and is read field by field.
        ensureMotionLoaded();
        const auto *activeMotion =
            _runtime ? _runtime->activeMotion.get() : nullptr;

        if(metadata.Type() == tvtObject && metadata.AsObjectNoAddRef()) {
            std::vector<detail::BustRule> busts;
            std::vector<detail::ChainRule> hair, parts;
            if(readPhysicsRulesFromObject(metadata, busts, hair, parts) &&
               (!busts.empty() || !hair.empty() || !parts.empty())) {
                _physics.reset(busts, hair, parts);
                if(_runtime)
                    ++_runtime->evaluationGeneration.physicsRules;
                noteEvaluationInput(detail::EvaluationInputKind::Physics);
                // Keep the script rules from being replaced by the motion's
                // own on the next updateSwingPhysics().
                _physicsMotion = nullptr;
                _physicsRulesFromScript = true;
                _bustOuterForce = {};
                _hairOuterForce = {};
                _partsOuterForce = {};
                _physics.stopWind();
                _emoteDirty = true;
                G_PluginLog.debug(
                    "Player::initPhysics: script rules bust={} hair={} "
                    "parts={}",
                    busts.size(), hair.size(), parts.size());
                return;
            }
            // An object without usable rule arrays falls through to the file
            // rules rather than silently disabling the sway.
        }

        if(!activeMotion) {
            return;
        }
        _physics.reset(activeMotion->bustRules, activeMotion->hairRules,
                       activeMotion->partsRules);
        if(_runtime)
            ++_runtime->evaluationGeneration.physicsRules;
        noteEvaluationInput(detail::EvaluationInputKind::Physics);
        _physicsMotion = activeMotion;
        _physicsRulesFromScript = false;
        _bustOuterForce = {};
        _hairOuterForce = {};
        _partsOuterForce = {};
        _physics.stopWind();
        _emoteDirty = true;
    }
    tTJSVariant Player::serialize() {
        ensureMotionLoaded();

        const bool saveControls = detail::isEmoteLikeMotion(*_runtime);
        std::vector<std::pair<std::string, tTJSVariant>> variables;
        std::unordered_set<std::string> seenVariables;
        if(_runtime->activeMotion) {
            for(const auto &label : _runtime->activeMotion->variableLabels) {
                seenVariables.insert(label);
                if(saveControls) {
                    const auto base = _variableValues.find(label);
                    variables.emplace_back(
                        label,
                        base != _variableValues.end() ? base->second : 0.0);
                } else {
                    variables.emplace_back(label,
                                           getVariable(detail::widen(label)));
                }
            }
        }
        for(const auto &[label, value] : _variableValues) {
            if(seenVariables.insert(label).second) {
                variables.emplace_back(label, value);
            }
        }

        std::vector<std::pair<std::string, tTJSVariant>> fields{
            { "chara", _chara },
            { "motion", _motionKey },
            { "tickcount", getTickCount() },
            { "speed", _speed },
            { "outline", tTJSVariant(_outline) },
            { "variables", detail::makeDictionary(variables) },
            { "timelines",
              detail::makeArray(
                  timelineInfoVariants(*_runtime, saveControls)) },
        };
        if(saveControls && !_variableAnimators.empty()) {
            std::vector<std::pair<std::string, tTJSVariant>> animators;
            for(const auto &[label, state] : _variableAnimators) {
                animators.emplace_back(label,
                                       detail::makeDictionary({
                                           { "current", state.currentValue },
                                           { "from", state.startValue },
                                           { "to", state.targetValue },
                                           { "duration", state.duration },
                                           { "progress", state.progress },
                                           { "weight", state.weight },
                                       }));
            }
            fields.emplace_back("variableAnimators",
                                detail::makeDictionary(animators));
        }
        return detail::makeDictionary(fields);
    }

    void Player::unserialize(tTJSVariant data) {
        if(data.Type() != tvtObject || data.AsObjectNoAddRef() == nullptr) {
            return;
        }

        tTJSVariant value;
        if(getObjectProperty(data, TJS_W("chara"), value) &&
           value.Type() != tvtVoid) {
            _chara = value;
        }

        if(getObjectProperty(data, TJS_W("motion"), value) &&
           value.Type() != tvtVoid) {
            _motionKey = value;
            ensureMotionLoaded();
        }

        if(getObjectProperty(data, TJS_W("tickcount"), value) &&
           value.Type() != tvtVoid) {
            setTickCount(value.AsReal());
        }

        if(getObjectProperty(data, TJS_W("speed"), value) &&
           value.Type() != tvtVoid) {
            _speed = value.AsReal();
        }

        if(getObjectProperty(data, TJS_W("outline"), value) &&
           value.Type() != tvtVoid) {
            _outline = ttstr(value);
        }

        if(getObjectProperty(data, TJS_W("variables"), value) &&
           value.Type() == tvtObject && value.AsObjectNoAddRef() != nullptr) {
            DictionaryEnumerator callback;
            tTJSVariantClosure closure(&callback, nullptr);
            value.AsObjectNoAddRef()->EnumMembers(TJS_IGNOREPROP, &closure,
                                                  value.AsObjectNoAddRef());
            for(const auto &[label, stored] : callback.entries) {
                if(stored.Type() != tvtVoid) {
                    setVariable(label, stored.AsReal());
                }
            }
        }

        const bool restoreControls = detail::isEmoteLikeMotion(*_runtime);
        if(restoreControls) {
            _variableAnimators.clear();
            if(getObjectProperty(data, TJS_W("variableAnimators"), value) &&
               value.Type() == tvtObject && value.AsObjectNoAddRef()) {
                DictionaryEnumerator callback;
                tTJSVariantClosure closure(&callback, nullptr);
                auto *dictionary = value.AsObjectNoAddRef();
                dictionary->EnumMembers(TJS_IGNOREPROP, &closure, dictionary);
                for(const auto &[label, stored] : callback.entries) {
                    const auto number = [&](const tjs_char *name,
                                            float fallback) {
                        tTJSVariant field;
                        return getObjectProperty(stored, name, field)
                            ? static_cast<float>(field.AsReal())
                            : fallback;
                    };
                    VariableAnimatorState state;
                    state.duration = number(TJS_W("duration"), 0.0f);
                    state.progress = number(TJS_W("progress"), 1.0f);
                    if(!std::isfinite(state.duration) ||
                       state.duration <= 0.0f ||
                       !std::isfinite(state.progress) ||
                       state.progress < 0.0f || state.progress >= 1.0f) {
                        continue;
                    }
                    state.currentValue = number(TJS_W("current"), 0.0f);
                    state.startValue =
                        number(TJS_W("from"), state.currentValue);
                    state.targetValue = number(TJS_W("to"), state.currentValue);
                    state.weight = number(TJS_W("weight"), 1.0f);
                    state.active = true;
                    _variableAnimators.emplace(detail::narrow(label),
                                               std::move(state));
                }
            }
        }

        if(getObjectProperty(data, TJS_W("timelines"), value) &&
           value.Type() == tvtObject && value.AsObjectNoAddRef() != nullptr) {
            ensureMotionLoaded();
            if(_runtime->activeMotion && _runtime->timelines.empty()) {
                detail::primeTimelineStates(_runtime->timelines,
                                            *_runtime->activeMotion);
            }
            stopTimeline(ttstr());
            const auto count = getObjectCount(value);
            for(tjs_int index = 0; index < count; ++index) {
                tTJSVariant item;
                if(!getArrayItem(value, index, item) ||
                   item.Type() != tvtObject ||
                   item.AsObjectNoAddRef() == nullptr) {
                    continue;
                }

                tTJSVariant labelValue;
                if(!getObjectProperty(item, TJS_W("label"), labelValue) ||
                   labelValue.Type() == tvtVoid) {
                    continue;
                }

                const auto key = detail::narrow(labelValue);
                auto it = _runtime->timelines.find(key);
                if(it == _runtime->timelines.end()) {
                    continue;
                }

                if(it->second.playing) {
                    continue;
                }
                it->second.playing = true;
                _runtime->playingTimelineLabels.push_back(key);
                it->second.controlInitialized = false;
                it->second.controlLastAppliedTime = it->second.currentTime;
                it->second.controlFrameCursor.clear();
                it->second.controlTrackValues.clear();
                it->second.controlTrackAnimators.clear();

                tTJSVariant flagsValue;
                getObjectProperty(item, TJS_W("flags"), flagsValue);
                it->second.flags = timelineChannelFlags(
                    key,
                    flagsValue.Type() == tvtVoid ? 0 : flagsValue.AsInteger());

                tTJSVariant currentTimeValue;
                if(getObjectProperty(item, TJS_W("currentTime"),
                                     currentTimeValue) &&
                   currentTimeValue.Type() != tvtVoid) {
                    it->second.currentTime = currentTimeValue.AsReal();
                }

                tTJSVariant blendRatioValue;
                if(getObjectProperty(item, TJS_W("blendRatio"),
                                     blendRatioValue) &&
                   blendRatioValue.Type() != tvtVoid) {
                    it->second.blendRatio = blendRatioValue.AsReal();
                }
                if(restoreControls) {
                    auto &state = it->second;
                    tTJSVariant initial;
                    if(getObjectProperty(item, TJS_W("initialVariables"),
                                         initial) &&
                       initial.Type() == tvtObject &&
                       initial.AsObjectNoAddRef() != nullptr) {
                        DictionaryEnumerator callback;
                        tTJSVariantClosure closure(&callback, nullptr);
                        auto *dictionary = initial.AsObjectNoAddRef();
                        dictionary->EnumMembers(TJS_IGNOREPROP, &closure,
                                                dictionary);
                        for(const auto &[label, stored] : callback.entries) {
                            state.controlInitialValues.emplace(
                                detail::narrow(label), stored.AsReal());
                        }
                    } else if(!(state.flags & 2)) {
                        // Older saves contain the base pose and the local time.
                        if(const auto binding =
                               _runtime->activeMotion->timelineControlByLabel
                                   .find(key);
                           binding !=
                           _runtime->activeMotion->timelineControlByLabel
                               .end()) {
                            for(const auto &track : binding->second.tracks) {
                                if(const auto base =
                                       _variableValues.find(track.label);
                                   base != _variableValues.end()) {
                                    state.controlInitialValues.emplace(
                                        track.label, base->second);
                                }
                            }
                        }
                    }

                    tTJSVariant blend;
                    if(getObjectProperty(item, TJS_W("blend"), blend) &&
                       blend.Type() == tvtObject && blend.AsObjectNoAddRef()) {
                        const auto read = [&](const tjs_char *name) {
                            tTJSVariant number;
                            return getObjectProperty(blend, name, number)
                                ? number.AsReal()
                                : 0.0;
                        };
                        state.controlBlend.set(
                            read(TJS_W("from")), read(TJS_W("to")),
                            read(TJS_W("start")), read(TJS_W("duration")),
                            read(TJS_W("easing")));
                        state.blendAutoStop = read(TJS_W("autoStop")) != 0.0;
                    }
                }
            }
        }

        // Retail unserializeControls restores only the serialized entries and
        // clears the set first; an empty restore list starts nothing.

        _allplaying = !_runtime->playingTimelineLabels.empty();
    }

    // Aligned to libkrkr2.so D3DEmotePlayer_setCoord (0x5301EC):
    // store the coord animator payload on Player and keep root x/y in sync.
    void Player::setEmoteCoord(double x, double y, double transition,
                               double ease) {
        const bool changed = _emoteCoordState.x != x ||
            _emoteCoordState.y != y ||
            _emoteCoordState.transition != transition ||
            _emoteCoordState.ease != ease;
        _emoteCoordState.x = x;
        _emoteCoordState.y = y;
        _emoteCoordState.transition = transition;
        _emoteCoordState.ease = ease;
        // Reference: coordX/coordY.set(curr, target, tick, time, easing), and
        // only a zero duration snaps immediately
        // (emoteplayerclass.cpp:1041-1046).
        const double tick = _frameTickCount;
        _coordTweenX.set(getX(), x, tick, transition, ease);
        _coordTweenY.set(getY(), y, tick, transition, ease);
        if(transition <= 0.0) {
            setX(x);
            setY(y);
        }
        if(changed) {
            noteEvaluationInput(detail::EvaluationInputKind::Transform);
            _emoteDirty = true;
        }
    }

    // Aligned to libkrkr2.so D3DEmotePlayer_setScale (0x530260):
    // the wrapper multiplies baseScale * userScale, then forwards the final
    // scalar plus transition/ease to the inner Player scale animator.
    void Player::setEmoteScale(double scale, double transition, double ease) {
        const bool changed = _emoteScaleState.value != scale ||
            _emoteScaleState.transition != transition ||
            _emoteScaleState.ease != ease;
        _emoteScaleState.value = scale;
        _emoteScaleState.transition = transition;
        _emoteScaleState.ease = ease;
        // Reference keeps scale and scaleY as separate tweens fed the same
        // target (emoteplayerclass.cpp:1048-1054).
        const double current = (_runtime && !_runtime->nodes.empty())
            ? _runtime->nodes[0].delta.scaleX
            : 1.0;
        const double tick = _frameTickCount;
        _scaleTweenX.set(current, scale, tick, transition, ease);
        _scaleTweenY.set(current, scale, tick, transition, ease);
        // 对齐 setX/setY：脚本 setScale 须写入根节点 delta，否则立绘保持 PSB
        // 1:1 尺寸（在 Layer 上显得过大/过近）。
        if(transition <= 0.0 && _runtime && !_runtime->nodes.empty()) {
            auto &root = _runtime->nodes[0];
            if(root.delta.scaleX != scale || root.delta.scaleY != scale) {
                root.delta.scaleX = scale;
                root.delta.scaleY = scale;
                root.delta.dirty = true;
            }
        }
        if(changed) {
            noteEvaluationInput(detail::EvaluationInputKind::Transform);
            _emoteDirty = true;
        }
    }

    // Aligned to libkrkr2.so D3DEmotePlayer_setRot (0x5302E4):
    // read player+1161, set player+1162=1, then forward rot/transition/ease
    // to the Player rot animator sink.
    //
    // The script API takes radians (system/MotionAffineSourceLayer.tjs:899
    // passes `deg * Math.PI * 2 / 360`) while the mesh transform consumes
    // degrees, so the conversion happens once here, exactly like the reference
    // converts at its own boundary (krkrsdl3@78ed499
    // plugins/emoteplayer/emoteplayerclass.cpp:1055-1061:
    // `rotate = glm::degrees(rotate)`). `_rotateAngle` keeps the radian value
    // because physics (`rotation = radians(currAngle)`, same file:868) and
    // getAngleRad() read it; only the root delta/tween are degrees.
    void Player::setRotate(double rot, double transition, double ease) {
        const bool changed = _emoteRotState.value != rot ||
            _emoteRotState.transition != transition ||
            _emoteRotState.ease != ease;
        _rotateAngle = rot;
        const double rotDegrees = rot * 180.0 / 3.14159265358979323846;
        _emoteRotState.value = rot;
        _emoteRotState.transition = transition;
        _emoteRotState.ease = ease;
        const double current = (_runtime && !_runtime->nodes.empty())
            ? _runtime->nodes[0].delta.angle
            : 0.0;
        _rotTween.set(current, rotDegrees, _frameTickCount, transition, ease);
        if(transition <= 0.0 && _runtime && !_runtime->nodes.empty()) {
            auto &root = _runtime->nodes[0];
            if(root.delta.angle != rotDegrees) {
                root.delta.angle = rotDegrees;
                root.delta.dirty = true;
            }
        }
        if(changed) {
            noteEvaluationInput(detail::EvaluationInputKind::Transform);
            noteEvaluationInput(detail::EvaluationInputKind::Physics);
            _emoteDirty = true;
        }
    }

    tjs_error Player::setOuterForceCompat(tTJSVariant *, tjs_int numparams,
                                          tTJSVariant **param,
                                          iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(numparams < 3 || !param[0] || !param[1] || !param[2]) {
            return TJS_E_BADPARAMCOUNT;
        }
        const double transition =
            (numparams >= 4 && param[3]) ? param[3]->AsReal() : 0.0;
        const double ease =
            (numparams >= 5 && param[4]) ? param[4]->AsReal() : 0.0;
        self->setOuterForce(ttstr(*param[0]), param[1]->AsReal(),
                            param[2]->AsReal(), transition, ease);
        return TJS_S_OK;
    }

    tjs_error Player::startWindCompat(tTJSVariant *, tjs_int numparams,
                                      tTJSVariant **param,
                                      iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(numparams < 5) {
            return TJS_E_BADPARAMCOUNT;
        }
        self->startWind(param[0]->AsReal(), param[1]->AsReal(),
                        param[2]->AsReal(), param[3]->AsReal(),
                        param[4]->AsReal());
        return TJS_S_OK;
    }

    tjs_error Player::stopWindCompat(tTJSVariant *, tjs_int, tTJSVariant **,
                                     iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        self->stopWind();
        return TJS_S_OK;
    }

    tjs_error Player::containsCompat(tTJSVariant *result, tjs_int numparams,
                                     tTJSVariant **param,
                                     iTJSDispatch2 *objthis) {
        return hitTestCompat(result, numparams, param, objthis);
    }

    tjs_error Player::clearCompat(tTJSVariant *, tjs_int numparams,
                                  tTJSVariant **param, iTJSDispatch2 *) {
        if(numparams < 1 || !param[0]) {
            return TJS_E_BADPARAMCOUNT;
        }
        iTJSDispatch2 *layerObject = param[0]->AsObjectNoAddRef();
        if(!layerObject) {
            return TJS_S_OK;
        }
        const tjs_uint32 neutralColor = (numparams >= 2 && param[1])
            ? static_cast<tjs_uint32>(param[1]->AsInteger())
            : 0;
        clearLayerObject(layerObject, neutralColor);
        return TJS_S_OK;
    }

    void Player::clearLayerObject(iTJSDispatch2 *layerObject,
                                  tjs_uint32 neutralColor) {
        if(!layerObject) {
            return;
        }
        tTJSNI_BaseLayer *layer = nullptr;
        if(TJS_FAILED(layerObject->NativeInstanceSupport(
               TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
               reinterpret_cast<iTJSNativeInstance **>(&layer))) ||
           !layer) {
            return;
        }
        layer->SetNeutralColor(neutralColor);
        tTVPRect rect;
        rect.left = 0;
        rect.top = 0;
        rect.right = static_cast<tjs_int>(layer->GetWidth());
        rect.bottom = static_cast<tjs_int>(layer->GetHeight());
        if(!gpu::ClearLayer(*layer, rect, neutralColor))
            layer->FillRect(rect, neutralColor);
    }

    tjs_error Player::passCompat(tTJSVariant *, tjs_int, tTJSVariant **,
                                 iTJSDispatch2 *) {
        return TJS_S_OK;
    }

    tjs_error Player::assignCompat(tTJSVariant *, tjs_int, tTJSVariant **,
                                   iTJSDispatch2 *) {
        return TJS_S_OK;
    }

    // Aligned to libkrkr2.so D3DEmotePlayer_setColor (0x530314):
    // unpack AARRGGBB into four float byte values and forward them to the
    // Player color animator sink together with transition/ease.
    void Player::setEmoteColor(tjs_uint32 color, double transition,
                               double ease) {
        _emoteColorState.packed = color;
        _emoteColorState.rgbaBytes[0] =
            static_cast<float>(static_cast<std::uint8_t>(color));
        _emoteColorState.rgbaBytes[1] =
            static_cast<float>(static_cast<std::uint8_t>(color >> 8));
        _emoteColorState.rgbaBytes[2] =
            static_cast<float>(static_cast<std::uint8_t>(color >> 16));
        _emoteColorState.rgbaBytes[3] =
            static_cast<float>(static_cast<std::uint8_t>(color >> 24));
        _emoteColorState.transition = transition;
        _emoteColorState.ease = ease;
        _emoteDirty = true;
    }

    // Script glue for the MTN facade: the reference registers setCoord /
    // setScale / setColor on both classes and dispatches the optional
    // transition arguments explicitly (emoteplayer.cpp:20-47, 151-164).
    tjs_error Player::setCoordCompat(tTJSVariant *, tjs_int numparams,
                                     tTJSVariant **param,
                                     iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(numparams < 2 || !param[0] || !param[1]) {
            return TJS_E_BADPARAMCOUNT;
        }
        const double transition =
            (numparams >= 3 && param[2]) ? param[2]->AsReal() : 0.0;
        const double ease =
            (numparams >= 4 && param[3]) ? param[3]->AsReal() : 0.0;
        self->setEmoteCoord(param[0]->AsReal(), param[1]->AsReal(), transition,
                            ease);
        return TJS_S_OK;
    }

    tjs_error Player::setScaleCompat(tTJSVariant *, tjs_int numparams,
                                     tTJSVariant **param,
                                     iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(numparams < 1 || !param[0]) {
            return TJS_E_BADPARAMCOUNT;
        }
        const double transition =
            (numparams >= 2 && param[1]) ? param[1]->AsReal() : 0.0;
        const double ease =
            (numparams >= 3 && param[2]) ? param[2]->AsReal() : 0.0;
        self->setEmoteScale(param[0]->AsReal(), transition, ease);
        return TJS_S_OK;
    }

    tjs_error Player::setColorCompat(tTJSVariant *, tjs_int numparams,
                                     tTJSVariant **param,
                                     iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(numparams < 1 || !param[0]) {
            return TJS_E_BADPARAMCOUNT;
        }
        const double transition =
            (numparams >= 2 && param[1]) ? param[1]->AsReal() : 0.0;
        const double ease =
            (numparams >= 3 && param[2]) ? param[2]->AsReal() : 0.0;
        self->setEmoteColor(static_cast<tjs_uint32>(param[0]->AsInteger()),
                            transition, ease);
        return TJS_S_OK;
    }

    void Player::setMirror(bool mirror) {
        // Aligned to libkrkr2.so Player_setRootFlipX (0x6CD068):
        // update the synthetic root node's flipX flag and mark it dirty.
        if(_rootFlipX == mirror && _mirrorEvalEnabled == mirror) {
            return;
        }

        _rootFlipX = mirror;
        _mirrorEvalEnabled = mirror;
        resetControllerState();
    }

    void Player::setEmoteMeshDivisionRatio(double v) {
        if(_emoteMeshDivisionRatio != v) {
            noteEvaluationInput(detail::EvaluationInputKind::Geometry);
        }
        _emoteMeshDivisionRatio = v;
        _emoteMeshDivisionRatioDup = v;
    }

    // Aligned to libkrkr2.so:
    // sub_681F20: player+1184 = a2
    void Player::setHairScale(double s) {
        if(_hairScale != s) {
            noteEvaluationInput(detail::EvaluationInputKind::Physics);
        }
        _hairScale = s;
    }
    // sub_681F28: player+1192 = a2
    void Player::setPartsScale(double s) {
        if(_partsScale != s) {
            noteEvaluationInput(detail::EvaluationInputKind::Physics);
        }
        _partsScale = s;
    }
    // sub_681F30: player+1200 = a2
    void Player::setBustScale(double s) {
        if(_bustScale != s) {
            noteEvaluationInput(detail::EvaluationInputKind::Physics);
        }
        _bustScale = s;
    }

    // Aligned to D3DEmotePlayer_startWind (0x530680) -> Player_startWind
    // (0x6709AC): normalize amplitude, optionally destroy/rebuild wind
    // simulator state, then store min/max/amplitude/freq and reset the active
    // counter.
    void Player::startWind(double minAngle, double maxAngle, double amplitude,
                           double freqX, double freqY) {
        const double absAmplitude = std::abs(amplitude);
        const double normalizedMin = amplitude >= 0.0 ? minAngle : maxAngle;
        const double normalizedMax = amplitude >= 0.0 ? maxAngle : minAngle;

        if(absAmplitude == 0.0 || normalizedMin == normalizedMax ||
           (freqX == 0.0 && freqY == 0.0)) {
            stopWind();
            return;
        }

        const bool rebuild = !_windState.active ||
            _windState.minAngle != normalizedMin ||
            _windState.maxAngle != normalizedMax;
        if(rebuild) {
            _windState = {};
            _windState.active = true;
        }

        _windState.active = true;
        _windState.minAngle = normalizedMin;
        _windState.maxAngle = normalizedMax;
        _windState.amplitude = absAmplitude;
        _windState.freqX = freqX;
        _windState.freqY = freqY;
        const double direction =
            _windState.prevPhase > _windState.phase ? -1.0 : 1.0;
        const double ratio =
            _emoteMeshDivisionRatio != 0.0 ? _emoteMeshDivisionRatio : 1.0;
        _windState.scaledAmplitude = direction * (absAmplitude / ratio);
        _windState.counter = 0;
        // The reference forwards the same five arguments straight into the
        // physics engine (emoteplayerclass.cpp startWind).
        _physics.startWind(normalizedMin, normalizedMax, absAmplitude, freqX,
                           freqY);
        noteEvaluationInput(detail::EvaluationInputKind::Physics);
        _emoteDirty = true;
    }

    // Aligned to sub_681A38: delete wind simulator and clear player+1128.
    void Player::stopWind() {
        _windState = {};
        _physics.stopWind();
        noteEvaluationInput(detail::EvaluationInputKind::Physics);
        _emoteDirty = true;
    }

    // Aligned to D3DEmotePlayer_setOuterForce (0x530A8C) ->
    // Player_setOuterForce (0x672D58): case-insensitive label dispatch for
    // "bust", "h", and "parts", carrying transition/ease through the sink.
    void Player::setOuterForce(ttstr label, double x, double y,
                               double transition, double ease) {
        const auto key = lowerAscii(detail::narrow(label));
        OuterForceState *target = nullptr;
        if(key == "bust") {
            target = &_bustOuterForce;
        } else if(key == "h") {
            target = &_hairOuterForce;
        } else if(key == "parts") {
            target = &_partsOuterForce;
        } else {
            return;
        }

        target->active = true;
        target->x = x;
        target->y = y;
        target->transition = transition;
        target->ease = ease;
        noteEvaluationInput(detail::EvaluationInputKind::Physics);
        _emoteDirty = true;
    }

    tTJSVariant Player::getOuterForce(ttstr label) {
        const auto key = lowerAscii(detail::narrow(label));
        const OuterForceState *target = nullptr;
        if(key == "bust") {
            target = &_bustOuterForce;
        } else if(key == "h") {
            target = &_hairOuterForce;
        } else if(key == "parts") {
            target = &_partsOuterForce;
        } else {
            return tTJSVariant();
        }

        return detail::makeDictionary({
            { "x", target->x },
            { "y", target->y },
        });
    }

    // Aligned to libkrkr2.so sub_681EF8 at 0x681EF8:
    // Stores translate (x,y) to runtime+144/148 (cameraOffsetX/Y).
    // The full 6-param matrix version is handled by
    // setDrawAffineTranslateMatrixCompat.
    void Player::setDrawAffineTranslateMatrix(tTJSVariant) {
        // Single-param variant: compat handler does the real work via
        // NCB_METHOD_RAW
    }

    tTJSVariant Player::getCameraOffset() { return _cameraPosition; }

    void Player::setCameraOffset(tTJSVariant offset) {
        const float previousX = _cameraOffsetX;
        const float previousY = _cameraOffsetY;
        _cameraPosition = offset;
        // Aligned to libkrkr2.so sub_6D9A38: setCameraOffset(x, y)
        // Stores as float at Player+144/148. NCB passes a Point with x,y.
        if(offset.Type() == tvtObject) {
            auto *obj = offset.AsObjectNoAddRef();
            if(obj) {
                tTJSVariant xv, yv;
                if(obj->PropGet(0, TJS_W("x"), nullptr, &xv, obj) == TJS_S_OK)
                    _cameraOffsetX = static_cast<float>(xv.AsReal());
                if(obj->PropGet(0, TJS_W("y"), nullptr, &yv, obj) == TJS_S_OK)
                    _cameraOffsetY = static_cast<float>(yv.AsReal());
            }
        }
        if(previousX != _cameraOffsetX || previousY != _cameraOffsetY) {
            noteEvaluationInput(detail::EvaluationInputKind::Geometry);
        }
    }

    void Player::modifyRoot(tTJSVariant data) { _project = data; }

    void Player::debugPrint() {
        G_PluginLog.info("motionKey={}, motions={}, sources={}, timelines={}",
                         _motionKey.AsU8String(), _runtime->motionsByKey.size(),
                         _runtime->sourceCacheNative
                             ? _runtime->sourceCacheNative->size()
                             : 0,
                         _runtime->timelines.size());
    }

} // namespace motion
