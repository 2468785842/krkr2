// PlayerMotionLoad.cpp — motion load, variable init, and node tree build
// Split out for maintainability.
//
#include "Krkr2Profile.h"
#include "EnvSwitch.h"
#include "PlayerInternal.h"

using namespace motion::internal;

namespace motion {
    // Aligned to libkrkr2.so Player_playImpl (0x6B21E8):
    // Called from sub_6BE0C0 at 0x6BE46C with flags = motionFlags | v12.
    // flags: PlayFlagForce(1)=force reload, PlayFlagStealth(16)=set stealth
    // fields only.
    void Player::onFindMotion(ttstr name, int flags) {
        KRKR2_ZONE("motion.find");
        if(auto *stats = krkr::frame_stats::current)
            ++stats->findMotionCalls;
        const size_t nodesBefore = _runtime ? _runtime->nodes.size() : 0;
        auto &trace = detail::MotionEvaluationTrace::instance();
        const std::uint64_t shapeBefore = trace.enabled() && _runtime
            ? detail::playerTreeShape(*_runtime)
            : 0;
        const auto motionRaw = detail::narrow(name);
        const auto traceEnd = [&](const char *detailText) {
            if(trace.enabled()) {
                trace.treeEvent(
                    "onFindMotion", _runtime ? _runtime->debugPlayerId : 0,
                    _runtime ? _runtime->debugParentPlayerId : 0,
                    detail::currentMotionPhase(), motionRaw, flags, nodesBefore,
                    _runtime ? _runtime->nodes.size() : 0, shapeBefore,
                    _runtime ? detail::playerTreeShape(*_runtime) : 0,
                    detail::narrow(_motionKey), detailText);
            }
        };
        // PlayFlagStealth (0x10): store as stealth motion, don't load
        // Binary: if ((flags & 0x10) && !player->project) { player->motionKey =
        // name; return; }
        if((flags & PlayFlagStealth) && _project.Type() == tvtVoid) {
            _stealthMotion = name;
            traceEnd("stealth");
            return;
        }

        // Player_playImpl (0x6B2284) only enters Player_loadMotion /
        // Player_initNonEmoteMotion when force/as-can is set or the requested
        // motion key differs from the stored key.
        if(_runtime && _runtime->activeMotion && _runtime->treeBuilt &&
           _loadedChara == _chara && _motionKey == name &&
           (flags & (PlayFlagForce | PlayFlagAsCan)) == 0) {
            traceEnd("unchanged");
            return;
        }

        std::optional<ReloadTimer> reload;
        if((flags & PlayFlagForce) && krkr::frame_stats::current)
            reload.emplace(*krkr::frame_stats::current);

        // Aligned to libkrkr2.so Player_playImpl (0x6B2284):
        // the requested motion/timeline label is part of the player state
        // throughout the load/init path (+976/+984 in the binary). Keep the
        // local request key so nested motion players do
        // not collapse back to the module's primary clip ordering.
        _motionKey = name;

        // Aligned to Player_loadMotion (0x6B0F10): the native path resolves
        // motion using the current chara first ("motion/<chara>/<motion>"),
        // then falls back to the raw motion string when needed.
        std::shared_ptr<detail::MotionSnapshot> snapshot, projectFallback;
        const auto charaRaw = detail::narrow(_chara);
        if(!_runtime || name.IsEmpty()) {
            snapshot.reset();
        } else {
            if(_project.Type() == tvtObject) {
                if(const auto projectSnapshot =
                       detail::lookupModuleSnapshot(_project)) {
                    if(projectSnapshot->clipIndexByLabel.find(motionRaw) !=
                       projectSnapshot->clipIndexByLabel.end()) {
                        auto local = projectSnapshot;
                        for(auto *p = this; p; p = p->parentPlayer()) {
                            const auto &active = p->_runtime->activeMotion;
                            if(active &&
                               active->primarySnapshot == projectSnapshot) {
                                local = active;
                                break;
                            }
                        }
                        // A different character can have a separate file
                        // with the same clip label. Prefer its qualified path
                        // unless this project actually owns that clip.
                        if(!_loadedChara.IsEmpty() && _loadedChara != _chara &&
                           std::none_of(local->clipList.begin(),
                                        local->clipList.end(),
                                        [&](const auto &clip) {
                                            return clip.label == motionRaw &&
                                                clip.owner == charaRaw;
                                        }))
                            projectFallback = local;
                        else
                            snapshot = local;
                    }
                }
            }
            if(!charaRaw.empty() && !snapshot &&
               motionRaw.find('/') == std::string::npos &&
               motionRaw.find('\\') == std::string::npos) {
                const auto fullPath =
                    ttstr{ "motion/" + charaRaw + "/" + motionRaw };
                snapshot =
                    resolveMotion(*_runtime, fullPath, &_resourceManagerNative);
                if(snapshot) {
                    cacheMotion(*_runtime, motionRaw, detail::narrow(fullPath),
                                snapshot);
                }
            }
            if(!snapshot)
                snapshot = projectFallback;
            if(!snapshot) {
                snapshot =
                    resolveMotion(*_runtime, name, &_resourceManagerNative);
            }
        }
        bool reloaded = false;
        if(snapshot) {
            auto *timer = reload ? &*reload : nullptr;
            if(timer)
                timer->elapsed(&krkr::frame_stats::Counters::reloadLookup);
            activateMotion(*_runtime, snapshot, &_resourceManagerNative, timer);
            // Activation starts all channels stopped. Remove stale labels
            // before selecting a clip or reporting a new playing set.
            if(!(flags & PlayFlagChain))
                _runtime->playingTimelineLabels.clear();
            _motionKey = name;
            _project = snapshot->moduleValue();
            syncVariableKeysFromActiveMotion();
            if(timer)
                timer->elapsed(&krkr::frame_stats::Counters::reloadKeys);
            initNonEmoteMotion(static_cast<std::uint32_t>(flags), timer);
            reloaded = true;
            if(auto *stats = krkr::frame_stats::current)
                ++stats->findMotionReloads;
        }

        // After loading, prime timelines and start playback.
        // Binary alignment:
        // - Player_playImpl (0x6B2284) stores the requested motion label
        // - Player_initNonEmoteMotion (0x6B365C) rebuilds state but does not
        //   auto-start every primary clip
        // - Player_playTimeline (0x672F70) starts the requested label only
        //   when it exists
        if(_runtime->activeMotion && _runtime->timelines.empty()) {
            detail::primeTimelineStates(_runtime->timelines,
                                        *_runtime->activeMotion);
        }

        // Retail play() starts no timeline (emoteplayerclass.cpp:584-671 ends
        // with resetControls -> currTimeline.clear()); the only entries are the
        // script playTimeline call and state restore. A motion label that is
        // not a timeline therefore leaves the playing set empty.
        if(_runtime->activeMotion && !_runtime->timelines.empty()) {
            if(!motionRaw.empty() &&
               _runtime->timelines.find(motionRaw) !=
                   _runtime->timelines.end()) {
                playTimeline(name, flags & ~PlayFlagStealth);
            }
        }

        // The removed bulk-start used to seed the duration from its timelines;
        // keep the clip length from the motion tables so playback length and
        // looping are unchanged.
        if(_cachedTotalFrames <= 0.0 && _runtime->activeMotion) {
            for(const auto &[timelineLabel, totalFrames] :
                _runtime->activeMotion->timelineTotalFrames) {
                (void)timelineLabel;
                _cachedTotalFrames = std::max(_cachedTotalFrames, totalFrames);
            }
        }

        // Handle pending stealth motion (0x6B226C..0x6B2280)
        if(!_stealthMotion.IsEmpty()) {
            _stealthChara = _chara;
            // stealthMotion is consumed — binary nulls it after use
            _stealthMotion = ttstr();
        }
        if(reloaded && reload)
            reload->elapsed(&krkr::frame_stats::Counters::reloadFinish);
        traceEnd(reloaded ? "reloaded" : "no-snapshot");
    }

    // Aligned to libkrkr2.so Player_initVariables (0x6CD750). Called
    // synchronously from the play path after Player_buildNodeTree (0x6B51F0)
    // and before the (flags & Chain) playback-state gate. Reads the PSB
    // "variable" array (from Player+528 == activeMotion->root) and appends
    // one VariableLabelEntry per dict entry:
    //   name  <- entry["scope"] split by "::" first, then ":" (right half),
    //            or empty
    //   label <- entry["label"]
    //   flag68/flag124 <- 1 (binary default; semantics not yet reversed)
    void Player::initVariables() {
        if(!_runtime) {
            return;
        }
        // This is the only writer of the private, ordered label table. Its
        // strings come solely from the immutable PSB root. Live variables,
        // selectors and bindings are still initialized by the caller.
        if(_runtime->reloadNodeDefaults && _runtime->activeMotion &&
           _runtime->activeMotion->root &&
           _runtime->reloadVariableRoot.lock() == _runtime->activeMotion->root)
            return;
        _runtime->reloadVariableRoot.reset();
        _runtime->variableLabelEntries.clear();
        if(!_runtime->activeMotion || !_runtime->activeMotion->root) {
            return;
        }

        const auto &root = _runtime->activeMotion->root;
        const auto variableList =
            std::dynamic_pointer_cast<PSB::PSBList>((*root)["variable"]);
        if(!variableList) {
            if(_runtime->reloadNodeDefaults)
                _runtime->reloadVariableRoot = root;
            return;
        }

        _runtime->variableLabelEntries.reserve(variableList->size());
        for(const auto &item : *variableList) {
            const auto entryDic =
                std::dynamic_pointer_cast<PSB::PSBDictionary>(item);
            if(!entryDic) {
                continue;
            }

            detail::VariableLabelEntry entry;

            if(const auto scopeVal = (*entryDic)["scope"]) {
                if(const auto scopeStr =
                       std::dynamic_pointer_cast<PSB::PSBString>(scopeVal)) {
                    const auto &scope = scopeStr->value;
                    auto sep = scope.find("::");
                    size_t sepLen = 2;
                    if(sep == std::string::npos) {
                        sep = scope.find(':');
                        sepLen = 1;
                    }
                    if(sep != std::string::npos) {
                        entry.name = detail::widen(scope.substr(sep + sepLen));
                    }
                }
            }
            if(const auto labelVal = (*entryDic)["label"]) {
                if(const auto labelStr =
                       std::dynamic_pointer_cast<PSB::PSBString>(labelVal)) {
                    entry.label = detail::widen(labelStr->value);
                }
            }

            _runtime->variableLabelEntries.push_back(std::move(entry));
        }
        if(_runtime->reloadNodeDefaults)
            _runtime->reloadVariableRoot = root;
    }

    void Player::resetNodeTreeForBuild() {
        if(!_runtime) {
            return;
        }
        const size_t nodesBefore = _runtime->nodes.size();
        auto &trace = detail::MotionEvaluationTrace::instance();
        const std::uint64_t shapeBefore =
            trace.enabled() ? detail::playerTreeShape(*_runtime) : 0;
        detail::ensureRootNode(*_runtime);
        for(size_t i = 1; i < _runtime->nodes.size(); ++i) {
            auto &node = _runtime->nodes[i];
            _resourceManagerNative.releaseLayerId(node.layerId1);
            _resourceManagerNative.releaseLayerId(node.layerId2);
        }
        detail::resetNodeTreeKeepRoot(*_runtime);
        if(auto *stats = krkr::frame_stats::current)
            ++stats->treeResets;
        if(trace.enabled()) {
            trace.treeEvent("resetNodeTreeKeepRoot", _runtime->debugPlayerId,
                            _runtime->debugParentPlayerId,
                            detail::currentMotionPhase(),
                            detail::currentMotionSlot(), 0, nodesBefore,
                            _runtime->nodes.size(), shapeBefore,
                            detail::playerTreeShape(*_runtime), "",
                            "resetNodeTreeForBuild");
        }
    }

    void Player::inheritChildPlayerState(detail::MotionNode &node) {
        if(auto *child = node.getChildPlayer()) {
            child->_resourceManagerNative = _resourceManagerNative;
            child->_tjsRandomGenerator = _tjsRandomGenerator;
            child->_project = _project.Type() == tvtObject
                ? _project
                : (_runtime && _runtime->activeMotion
                       ? _runtime->activeMotion->moduleValue()
                       : tTJSVariant{});
            if(child->_runtime) {
                detail::ensureRootNode(*child->_runtime);
                auto &root = child->_runtime->nodes.front();
                root.coordinateMode = node.coordinateMode;
                for(int i = 0; i < 4; ++i) {
                    root.transformOrder[i] = node.transformOrder[i];
                }
                root.delta.dirty = true;
            }
        }
    }

    // Aligned to libkrkr2.so Player_buildNodeTree (0x6B51F0). The binary calls
    // this unconditionally from Player_initNonEmoteMotion (0x6B365C) after
    // Player_loadMotion succeeds — there is no lazy gate. The caller is
    // responsible for having loaded the motion first; we keep a minimal null
    // check so calls on a Player without a loaded motion become a no-op
    // instead of crashing, but we do NOT call ensureMotionLoaded here.
    void Player::buildNodeTree(bool forceReload) {
        if(!_runtime || !_runtime->activeMotion) {
            return;
        }

        // init[Non]EmoteMotion has already released the old tree. No TJS
        // callback runs during PSB parameter decoding.
        if(_runtime->treeBuilt || _runtime->nodes.size() > 1)
            resetNodeTreeForBuild();

        std::string clipLabel;
        const auto *clip = _runtime->activeClip != nullptr
            ? _runtime->activeClip
            : selectActiveClip();
        if(clip != nullptr) {
            clipLabel = clip->label;
        }

        static const bool reuseDefaults =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_RELOAD_CACHE", true);
        auto &cache = _runtime->reloadNodeDefaults;
        if(!forceReload || !reuseDefaults)
            cache.reset();
        else if(!cache)
            cache.emplace();

        detail::buildNodeTree(*_runtime, *_runtime->activeMotion, clipLabel,
                              &_resourceManagerNative, this, _completionType);
        _loadedChara = _chara;
        if(cache)
            cache->resize(_runtime->nodes.size() - 1);

        if(!_runtime->nodes.empty()) {
            auto &root = _runtime->nodes[0];
            // Aligned to libkrkr2.so Player_setRootFlipX/X/Y
            // (0x6CD028/0x6CD048/0x6CD068): these setters write the delta block
            // at node+1584..+1660, not the local post-interpolation mirror.
            root.delta.flipX = _rootFlipX;
            if(_hasPendingRootPos) {
                root.delta.posX = _pendingRootX;
                root.delta.posY = _pendingRootY;
            }
            if(_emoteScaleState.value > 0.0) {
                root.delta.scaleX = _emoteScaleState.value;
                root.delta.scaleY = _emoteScaleState.value;
            }
            if(_emoteRotState.value != 0.0) {
                // Script radians -> root delta degrees: the mesh transform
                // consumes degrees (PlayerUpdateLayersInternal.h:289-303),
                // while _emoteRotState keeps the value the script passed
                // (krkrsdl3@78ed499 emoteplayerclass.cpp:1055-1061 converts
                // at the API boundary for the same reason).
                root.delta.angle =
                    _emoteRotState.value * 180.0 / 3.14159265358979323846;
            }
            root.delta.dirty = true;
        }
    }

} // namespace motion
