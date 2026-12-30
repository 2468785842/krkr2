// PlayerUpdateLayers.cpp — updateLayers dispatcher and native phase order
// Split from Player.cpp for maintainability.
//
#include "PlayerInternal.h"
#include "CharacterProjection.h"
#include "CharacterEvaluation.h"
#include "EnvSwitch.h"

#include <algorithm>
#include <cstdio>

using namespace motion::internal;

namespace motion {
    // --- updateLayers: 3-phase pipeline ---
    // Aligned to libkrkr2.so Player_updateLayers (0x6BB33C).
    // Operates on persistent MotionNode deque instead of re-walking PSB tree.
    void Player::evaluateEmoteLayersPreSubNode(double currentTime) {
        const bool anchorClosurePass = _runtime &&
            _runtime->activeEvaluationPass ==
                detail::EvaluationPass::PhysicsAnchor &&
            _runtime->anchorClosureActive &&
            _runtime->activeAnchorRules != nullptr;
        updateLayersPhase1_PreLoop(currentTime);
        auto &trace = detail::MotionEvaluationTrace::instance();
        if(trace.enabled() && _runtime && _runtime->resultSerial &&
           _runtime->activeEvaluationPass == detail::EvaluationPass::Final &&
           isEvaluationLeafCandidate()) {
            trace.rawEvent(
                "after_sync",
                fmt::format("\"player\":{},\"serial\":{},\"local\":\"{:016x}\","
                            "\"matches_last_fingerprint\":{}",
                            _runtime->debugPlayerId, _runtime->resultSerial,
                            computeEvaluationStateFingerprint(true),
                            computeEvaluationStateFingerprint() ==
                                _runtime->resultStateFingerprint));
        }
        updateLayersPhase2_MainLoop(currentTime);
        // e-mote 须与全量 Phase3 一致地计算顶点/形状，否则 prepare 的
        // corners/paintBox 无效，child merge（Phase 2）在画面上无变化。
        updateLayersPhase3_CameraConstraint();
        updateLayersPhase3_VertexComputation();
        if(anchorClosurePass) {
            // Anchor-only prepass: camera constraint and the closure nodes'
            // fallback vertex data are all that anchor sampling can observe.
            // Visibility, AABB, shape geometry and mesh output belong to the
            // final pass of this tick.
            updateLayersPhase3_CameraNode();
            return;
        }
        updateLayersPhase3_Visibility();
        updateLayersPhase3_CameraNode();
        updateLayersPhase3_ShapeAABB();
        updateLayersPhase3_ShapeGeometry();
    }

    void Player::evaluateEmoteLayersPostSubNode(double currentTime,
                                                 detail::VisualUpdate visual) {
        auto &nodes = _runtime->nodes;
        updateEmoteSurfaceGeometry(visual);
        logEmoteFirstEvalDiagnosticsOnce();
        // KRKR2_MOTION_DEBUG_RECT: dump the whole node tree once per motion
        // instead of ten nodes every twenty frames. The per-frame variant was
        // unreadable and dominated the log.
        if(auto *agg = detail::motionDebugAggregate()) {
            const auto motionPath =
                _runtime->activeMotion ? _runtime->activeMotion->path : "";
            if(_runtime->debugNodesMotionPath != motionPath) {
                _runtime->debugNodesMotionPath = motionPath;
                const bool verbose =
                    std::getenv("KRKR2_MOTION_DUMP_PARAMS") != nullptr;
                G_PluginLog.warn(
                    "motion debug nodes: path={} nodes={} verbose={} "
                    "zFactor={:.6f}",
                    motionPath, static_cast<int>(nodes.size()), verbose ? 1 : 0,
                    _zFactor);
                for(size_t ni = 0; ni < nodes.size(); ++ni) {
                    const auto &n = nodes[ni];
                    const auto &src = n.interpolatedCache.src;
                    if(!verbose && src.empty() && n.layerName.empty()) {
                        continue;
                    }
                    const auto &slot = n.activeSlot();
                    G_PluginLog.warn(
                        "motion debug node[{}] label={} type={} paramIdx={} "
                        "tick={} src={} parent={} pos=({:.2f},{:.2f},{:.2f}) "
                        "m=[{:.3f},{:.3f},{:.3f},{:.3f}] "
                        "clip={}x{} origin=({:.2f},{:.2f}) "
                        "slot=({:.2f},{:.2f},{},{}) active={} "
                        "vtx=[{:.2f},{:.2f},{:.2f},{:.2f},{:.2f},{:.2f},"
                        "{:.2f},{:.2f}]",
                        ni, n.layerName, n.nodeType, n.parameterizeIndex,
                        n.parameterEntry ? n.parameterEntry->value : -1.0,
                        src.substr(0, 40), n.parentIndex, n.accumulated.posX,
                        n.accumulated.posY, n.accumulated.posZ,
                        n.accumulated.m11, n.accumulated.m12, n.accumulated.m21,
                        n.accumulated.m22, n.clipW, n.clipH, n.originX,
                        n.originY, slot.ox, slot.oy, slot.width, slot.height,
                        n.accumulated.active ? 1 : 0, n.vertices[0],
                        n.vertices[1], n.vertices[2], n.vertices[3],
                        n.vertices[4], n.vertices[5], n.vertices[6],
                        n.vertices[7]);
                }
                agg->note("nodesDumped", motionPath);
            }
        }

        // KRKR2_MOTION_TRACE_NODES=label1,label2: log the driven pose of the
        // named nodes every 30 layer updates. Diagnostic for the variable →
        // parameter → frame chain; off by default (no getenv when unset after
        // the one-time parse).
        static const std::vector<std::string> traceNodeLabels = [] {
            std::vector<std::string> out;
            const char *raw = std::getenv("KRKR2_MOTION_TRACE_NODES");
            if(raw == nullptr) {
                return out;
            }
            std::string list(raw);
            size_t start = 0;
            while(start <= list.size()) {
                const size_t comma = list.find(',', start);
                const std::string item =
                    list.substr(start,
                                comma == std::string::npos ? std::string::npos
                                                           : comma - start);
                if(!item.empty()) {
                    out.push_back(item);
                }
                if(comma == std::string::npos) {
                    break;
                }
                start = comma + 1;
            }
            return out;
        }();
        if(!traceNodeLabels.empty()) {
            static int traceTick = 0;
            ++traceTick;
            if(traceTick % 30 == 0) {
                for(const auto &n : nodes) {
                    if(n.layerName.empty()) {
                        continue;
                    }
                    if(std::find(traceNodeLabels.begin(), traceNodeLabels.end(),
                                 n.layerName) == traceNodeLabels.end()) {
                        continue;
                    }
                    const double angleDeg =
                        std::atan2(n.accumulated.m21, n.accumulated.m11) *
                        57.29577951308232;
                    G_PluginLog.warn(
                        "nodetrace t={:.2f} idx={} label={} tick={:.3f} "
                        "angleDeg={:.3f} pos=({:.2f},{:.2f}) "
                        "m=[{:.5f},{:.5f},{:.5f},{:.5f}]",
                        _clampedEvalTime, n.index, n.layerName,
                        n.parameterEntry ? n.parameterEntry->value : -1.0,
                        angleDeg, n.accumulated.posX, n.accumulated.posY,
                        n.accumulated.m11, n.accumulated.m12, n.accumulated.m21,
                        n.accumulated.m22);
                }
            }
        }

        // KRKR2_MOTION_TRACE_TLST=1: timeline channel state and the parameter
        // table by id, every 30 layer updates. Diagnostic for "which timeline
        // moves which parameter": the playing set with each state's
        // flags/blendRatio/currentTime, every non-default state, and the
        // parameter entries keyed by their PSB id. Off by default — the env is
        // read once and an unset run only pays one predictable branch.
        static const bool traceTimelineState =
            std::getenv("KRKR2_MOTION_TRACE_TLST") != nullptr;
        if(traceTimelineState) {
            static int tlStateTick = 0;
            if(++tlStateTick % 30 == 0) {
                // A stable per-player id: several players share one motion
                // path, so the log consumer needs to pair the lines of a
                // single call. Formatting a pointer is diagnostic-only.
                const std::string playerId = fmt::format(
                    "{}", static_cast<const void *>(_runtime.get()));
                std::string playing;
                for(const auto &label : _runtime->playingTimelineLabels) {
                    const auto it = _runtime->timelines.find(label);
                    if(it == _runtime->timelines.end()) {
                        continue;
                    }
                    if(!playing.empty()) {
                        playing += ' ';
                    }
                    char buf[128];
                    std::snprintf(
                        buf, sizeof(buf), "%s|f=%d|b=%.3f|ct=%.2f|tf=%.1f",
                        label.c_str(), it->second.flags, it->second.blendRatio,
                        it->second.currentTime, it->second.totalFrames);
                    playing += buf;
                }
                G_PluginLog.warn(
                    "tlstate pp={} t={:.2f} motion={} allplaying={} "
                    "playing=[{}]",
                    playerId, currentTime,
                    _runtime->activeMotion ? _runtime->activeMotion->path
                                           : std::string("<none>"),
                    _allplaying ? 1 : 0, playing);
                std::string nonDefault;
                for(const auto &[label, state] : _runtime->timelines) {
                    if(state.playing || state.flags != 0 ||
                       state.blendRatio != 1.0) {
                        if(!nonDefault.empty()) {
                            nonDefault += ' ';
                        }
                        char buf[128];
                        std::snprintf(
                            buf, sizeof(buf), "%s|f=%d|p=%d|b=%.3f|cv=%.3f",
                            label.c_str(), state.flags, state.playing ? 1 : 0,
                            state.blendRatio, state.blendAnimator.currentValue);
                        nonDefault += buf;
                    }
                }
                G_PluginLog.warn("tlall pp={} t={:.2f} [{}]", playerId,
                                 currentTime, nonDefault);
                std::string params;
                for(size_t pi = 0; pi < _runtime->parameterEntries.size();
                    ++pi) {
                    const auto &entry = _runtime->parameterEntries[pi];
                    if(!params.empty()) {
                        params += ' ';
                    }
                    char buf[128];
                    std::snprintf(buf, sizeof(buf), "%zu:%s=%.3f", pi,
                                  entry.id.c_str(), entry.value);
                    params += buf;
                }
                G_PluginLog.warn("tlparam pp={} t={:.2f} [{}]", playerId,
                                 currentTime, params);
                // Same call, same player: the pose of the nodes named in
                // KRKR2_MOTION_TRACE_NODES, so a consumer never has to guess
                // which player a separate nodetrace line belongs to.
                if(!traceNodeLabels.empty()) {
                    std::string pose;
                    for(const auto &n : nodes) {
                        if(n.layerName.empty()) {
                            continue;
                        }
                        if(std::find(traceNodeLabels.begin(),
                                     traceNodeLabels.end(),
                                     n.layerName) == traceNodeLabels.end()) {
                            continue;
                        }
                        if(!pose.empty()) {
                            pose += ' ';
                        }
                        char buf[160];
                        std::snprintf(
                            buf, sizeof(buf), "%s|idx=%d|tick=%.3f|deg=%.3f",
                            n.layerName.c_str(), n.index,
                            n.parameterEntry ? n.parameterEntry->value : -1.0,
                            std::atan2(n.accumulated.m21, n.accumulated.m11) *
                                57.29577951308232);
                        pose += buf;
                    }
                    G_PluginLog.warn("tlpose pp={} t={:.2f} motion={} [{}]",
                                     playerId, currentTime,
                                     _runtime->activeMotion
                                         ? _runtime->activeMotion->path
                                         : std::string("<none>"),
                                     pose);
                }
            }
        }

        // KRKR2_MOTION_TRACE_FIRST=<n>: dump the root transform, the draw
        // affine and every node's angle for the first n layer updates of each
        // player. Diagnostic for "the script's setRotate/setScale/setCoord did
        // not reach the drawn root"; read-only, off by default.
        static const int traceFirstFrames = [] {
            const char *raw = std::getenv("KRKR2_MOTION_TRACE_FIRST");
            return raw != nullptr && *raw != '\0' ? std::atoi(raw) : 0;
        }();
        if(traceFirstFrames > 0) {
            static int firstTick = 0;
            if(++firstTick <= traceFirstFrames) {
                const auto &root = nodes[0];
                const auto &dam = _runtime->drawAffineMatrix;
                std::string nodeSummary;
                for(const auto &n : nodes) {
                    if(!nodeSummary.empty()) {
                        nodeSummary += ' ';
                    }
                    char nbuf[96];
                    std::snprintf(
                        nbuf, sizeof(nbuf), "%d:p%d:t%d:deg=%.3f:loc=%.3f:v%d",
                        n.index, n.parentIndex, n.nodeType,
                        std::atan2(n.accumulated.m21, n.accumulated.m11) *
                            57.29577951308232,
                        n.delta.angle, n.accumulated.visible ? 1 : 0);
                    nodeSummary += nbuf;
                }
                std::string params;
                for(const auto &entry : _runtime->parameterEntries) {
                    if(!params.empty()) {
                        params += ' ';
                    }
                    char pbuf[72];
                    std::snprintf(pbuf, sizeof(pbuf), "%s=%.3f",
                                  entry.id.c_str(), entry.value);
                    params += pbuf;
                }
                G_PluginLog.warn(
                    "first pp={} n={} motion={} rotRad={:.6f} "
                    "rootDeltaDeg={:.4f} rootAccDeg={:.4f} "
                    "rootM=[{:.5f},{:.5f},{:.5f},{:.5f}] "
                    "rootPos=({:.2f},{:.2f}) dam=[{:.5f},{:.5f},{:.5f},{:.5f},"
                    "{:.2f},{:.2f}] params=[{}] nodes=[{}]",
                    fmt::format("{}",
                                static_cast<const void *>(_runtime.get())),
                    firstTick,
                    _runtime->activeMotion ? _runtime->activeMotion->path
                                           : std::string("<none>"),
                    _rotateAngle, root.delta.angle, root.accumulated.angle,
                    root.accumulated.m11, root.accumulated.m12,
                    root.accumulated.m21, root.accumulated.m22,
                    root.accumulated.posX, root.accumulated.posY, dam[0],
                    dam[1], dam[2], dam[3], dam[4], dam[5], params,
                    nodeSummary);
            }
        }

        _noUpdateYet = false;
        _queuing = false;
        for(size_t ci = 1; ci < nodes.size(); ++ci) {
            nodes[ci].flags &= ~0x01;
            nodes[ci].accumulated.dirty = false;
        }
    }

    void Player::updateLayersPreSubNode(double currentTime) {
        updateLayersPhase1_PreLoop(currentTime);
        updateLayersPhase2_MainLoop(currentTime);

        // === PHASE 3: Post-loop processing ===
        // Call order matches libkrkr2.so Player_updateLayers
        // (0x6BBC60..0x6BBCA8): sub_6BC000 → sub_6BC4F0 → sub_6BD8DC →
        // sub_6BDA28 → sub_6BDCC0 → sub_6BDE94 → sub_6BE0C0 → sub_6BEDD0 →
        // sub_6BF0DC → sub_6C0528
        updateLayersPhase3_CameraConstraint();
        updateLayersPhase3_VertexComputation();
        updateLayersPhase3_Visibility();
        updateLayersPhase3_CameraNode();
        updateLayersPhase3_ShapeAABB();
        updateLayersPhase3_ShapeGeometry();
    }

    void Player::updateLayersPostSubNode(double currentTime) {
        auto &nodes = _runtime->nodes;
        updateLayersPhase3_AnchorNode();
        logEmoteFirstEvalDiagnosticsOnce();

        // === Post-loop cleanup ===
        // Aligned to 0x6BBCB4..0x6BBE1C: clear per-node flags and timeline
        // state.

        // Clear player+608 first-frame flag (0x6BBDF8: STRB WZR, [X19,#0x260]).
        _noUpdateYet = false;

        // Clear player+480 queuing flag (0x6BBDFC: STRB WZR, [X19,#0x1E0]).
        _queuing = false;

        // Clear node+44 (flags byte) and node+1504 (accumulated dirty) for
        // all non-root nodes (0x6BBCFC..0x6BBD40).
        for(size_t ci = 1; ci < nodes.size(); ++ci) {
            nodes[ci].flags &= ~0x01; // node+44
            nodes[ci].accumulated.dirty = false; // node+1504
        }
    }

    void Player::computeAnchorClosure(const detail::EmotePhysics &rules,
                                      std::vector<std::uint8_t> &mask) const {
        if(!_runtime) {
            mask.clear();
            return;
        }
        const auto &nodes = _runtime->nodes;
        mask.assign(nodes.size(), 0);
        if(nodes.empty()) {
            return;
        }
        auto markAncestors = [&nodes, &mask](int index) {
            while(index > 0 && static_cast<size_t>(index) < nodes.size() &&
                  !mask[static_cast<size_t>(index)]) {
                mask[static_cast<size_t>(index)] = 1;
                index = nodes[static_cast<size_t>(index)].parentIndex;
            }
        };
        _runtime->ensurePhysicsAnchorCache(rules);
        auto &cache = _runtime->physicsAnchorCache;
        if(!cache.closureReady) {
            cache.closureNodes.clear();
            cache.cameraNodes.clear();
            for(size_t i = 1; i < nodes.size(); ++i) {
                if(rules.needsAnchor(nodes[i].layerName)) {
                    cache.closureNodes.push_back(static_cast<int>(i));
                }
                if(nodes[i].nodeType == 9) {
                    cache.cameraNodes.push_back(static_cast<int>(i));
                }
            }
            cache.closureReady = true;
        }
        for(int index : cache.closureNodes) {
            markAncestors(index);
        }
        // Camera activation and child ownership can change without a rebuild.
        for(int index : cache.cameraNodes) {
            if(nodes[static_cast<size_t>(index)].accumulated.active) {
                markAncestors(index);
            }
        }
        for(int index : _runtime->motionSubNodeIndices) {
            if(index <= 0 || static_cast<size_t>(index) >= nodes.size() ||
               mask[static_cast<size_t>(index)]) {
                continue;
            }
            if(auto *child = nodes[static_cast<size_t>(index)].getChildPlayer();
               child && child->hasPhysicsAnchor(rules)) {
                markAncestors(index);
            }
        }
        mask[0] = 1;
    }

    namespace {
        struct LayerTaskFrame {
            Player *player = nullptr;
            bool evaluateEmoteLayers = false;
            bool delegatedToEvaluate = false;
            detail::VisualUpdate visual = detail::VisualUpdate::Exact;
            int stage = 0;
            double currentTime = 0.0;
            detail::EvaluationPass pass = detail::EvaluationPass::Final;
            const detail::EmotePhysics *anchorRules = nullptr;
            int planEntry = -1;
            bool planUsable = false;
            detail::EvaluationInputVersions entryVersions;
            std::uint64_t entryEpoch = 0;
            bool entryVersionsCaptured = false;
            bool previousEvaluation = false;
            detail::EvaluationPass previousPass = detail::EvaluationPass::Final;
            const detail::EmotePhysics *previousRules = nullptr;
            std::unique_ptr<krkr::frame_stats::MotionCallGuard> guard;
            std::unique_ptr<detail::MotionPhaseGuard> phaseGuard;
            detail::MotionSubNodeStepState subNode;
            detail::ParticleSystemStepState particle;
        };

        void noteEvaluationResult(detail::PlayerRuntime &runtime,
                                  detail::EvaluationResultKind kind) {
            if(runtime.evaluationResultKind == kind) {
                return;
            }
            runtime.evaluationResultKind = kind;
            if(auto *stats = krkr::frame_stats::current) {
                if(kind == detail::EvaluationResultKind::Final) {
                    ++stats->resultFinal;
                } else if(kind == detail::EvaluationResultKind::AnchorOnly) {
                    ++stats->resultAnchorOnly;
                } else {
                    ++stats->resultInvalid;
                }
            }
        }
    } // namespace

    bool Player::runLayerTaskScheduler(
        bool startEvaluateEmoteLayers, detail::EvaluationPass startPass,
        const detail::EmotePhysics *startAnchorRules,
        std::shared_ptr<const detail::MotionEvaluationPlan> planned,
        detail::VisualUpdate visual) {
        if(_runtime && _runtime->evaluationInProgress)
            return false;
        static const bool parallelSamples =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_PARALLEL_EVAL", true) &&
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_PARALLEL_CHARACTERS",
                                        true) &&
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_NODE_CACHE", true) &&
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_SELECTION_CACHE", true) &&
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_TIMELINE_CACHE", true);
        const bool collectSamples = parallelSamples && _runtime &&
            krkr::frame_stats::engineFrame && !parentPlayer() &&
            krkr::imageops::GetThreadCount() > 1;
        if(collectSamples)
            detail::CharacterSamples::beginFrame();
        if(!planned && _runtime) {
            planned = ensureMotionEvaluationPlan();
        }
        std::vector<LayerTaskFrame> stack;
        // 每级子动画有一个 update 和一个 evaluate 帧，典型浅树只分配一次。
        stack.reserve(8);
        const char *skipEnv = std::getenv("KRKR2_MOTION_SKIP_EVAL");
        const bool skipFinalLayerEval = skipEnv == nullptr || *skipEnv == 0 ||
            (std::string(skipEnv) != "0" && std::string(skipEnv) != "false" &&
             std::string(skipEnv) != "off");
        const auto saveFingerprint = [this,
                                      skipFinalLayerEval](Player *player) {
            auto &runtime = *player->_runtime;
            auto &trace = detail::MotionEvaluationTrace::instance();
            // 子动画常在下一次求值前被父节点刷新，上一份指纹从未被查询。
            // 首次仍保存。若上次 Final 已失效，本次只发布结果，不授权跳过。
            // 下次若 Final 仍有效，先完整求值一次，再恢复指纹缓存。
            const bool childInvalidated = player != this &&
                runtime.resultSerial > 1 &&
                runtime.evaluationResultKind !=
                    detail::EvaluationResultKind::Final;
            runtime.resultFingerprintValid =
                ((skipFinalLayerEval && !childInvalidated) ||
                 trace.enabled()) &&
                player->isEvaluationLeafCandidate();
            if(!runtime.resultFingerprintValid)
                return;
            if(auto *stats = krkr::frame_stats::current)
                ++stats->fingerprintSaves;
            runtime.resultStateFingerprint =
                player->computeEvaluationStateFingerprint();
            // A child can already be inside updateLayers when probing reuse.
            // Record the save explicitly, independent of evaluationInProgress.
            if(trace.enabled()) {
                trace.rawEvent(
                    "fingerprint",
                    fmt::format(
                        "\"player\":{},\"serial\":{},\"local\":\"{:016x}\"",
                        runtime.debugPlayerId, runtime.resultSerial,
                        player->computeEvaluationStateFingerprint(true)));
            }
        };
        const auto finish = [](LayerTaskFrame &frame, bool failed) {
            if(!frame.player || !frame.player->_runtime)
                return;
            auto &rt = *frame.player->_runtime;
            if(failed) {
                frame.player->_visualCadence.invalidate();
                const auto restoreChild = [](auto &step) {
                    if(step.pendingChild)
                        step.pendingChild->_physicsAnchorPass =
                            step.savedChildAnchorPass;
                };
                restoreChild(frame.subNode);
                restoreChild(frame.particle);
                rt.resultFingerprintValid = false;
                noteEvaluationResult(rt, detail::EvaluationResultKind::Invalid);
            }
            rt.evaluationInProgress = frame.previousEvaluation;
            rt.activeEvaluationPass = frame.previousPass;
            rt.activeAnchorRules = frame.previousRules;
            rt.anchorClosureActive = false;
        };
        struct Unwind {
            std::vector<LayerTaskFrame> &frames;
            const decltype(finish) &cleanup;
            ~Unwind() {
                while(!frames.empty()) {
                    cleanup(frames.back(), true);
                    frames.pop_back();
                }
            }
        } unwind{ stack, finish };
        const auto pushFrame = [&](Player *player, bool evaluate, int planEntry,
                                   detail::EvaluationPass framePass,
                                   const detail::EmotePhysics *frameAnchorRules,
                                   detail::VisualUpdate update) {
            if(skipFinalLayerEval && evaluate &&
               framePass == detail::EvaluationPass::Final && player) {
                if(auto *stats = krkr::frame_stats::current) {
                    ++stats->skipCandidates;
                }
                if(player->canSkipFinalLayerEvaluation()) {
                    if(auto *stats = krkr::frame_stats::current) {
                        ++stats->skipLayerHits;
                    }
                    return;
                }
            }
            auto &frame = stack.emplace_back();
            frame.player = player;
            frame.visual = update;
            if(evaluate && player != this &&
               update != detail::VisualUpdate::Exact)
                frame.visual = player->_visualCadence.inherit(
                    update, player->needsImmediateVisualUpdate());
            frame.evaluateEmoteLayers = evaluate;
            frame.pass = framePass;
            frame.anchorRules = frameAnchorRules;
            if(player && player->_runtime) {
                frame.previousEvaluation =
                    player->_runtime->evaluationInProgress;
                frame.previousPass = player->_runtime->activeEvaluationPass;
                frame.previousRules = player->_runtime->activeAnchorRules;
                frame.entryVersions = player->_runtime->inputVersions;
                frame.entryEpoch = player->_runtime->resultEpoch;
                frame.entryVersionsCaptured = true;
                player->_runtime->evaluationInProgress = true;
            }
            if(krkr::frame_stats::current)
                frame.guard = std::make_unique<
                    krkr::frame_stats::MotionCallGuard>(
                    evaluate
                        ? krkr::frame_stats::MotionCallKind::EvaluateEmoteLayers
                        : krkr::frame_stats::MotionCallKind::UpdateLayers,
                    player);
            if(evaluate) {
                if(collectSamples &&
                   framePass == detail::EvaluationPass::Final &&
                   player->_runtime)
                    detail::CharacterSamples::remember(_runtime,
                                                       player->_runtime);
                if(auto *stats = krkr::frame_stats::current) {
                    stats->motion.currentPass = framePass;
                    krkr::frame_stats::NoteEvaluationPass(framePass);
                }
                if(player->_runtime) {
                    // A prepass overwrites shared node/timeline state. Revoke
                    // any prior Final result immediately on entry, before any
                    // phase can run or be aborted.
                    if(framePass != detail::EvaluationPass::Final) {
                        noteEvaluationResult(
                            *player->_runtime,
                            detail::EvaluationResultKind::AnchorOnly);
                    }
                }
            } else {
                frame.phaseGuard =
                    std::make_unique<detail::MotionPhaseGuard>("updateLayers");
            }
            if(player->_runtime) {
                player->_runtime->activeEvaluationPass = framePass;
                player->_runtime->activeAnchorRules = frameAnchorRules;
                player->_runtime->anchorClosureActive = false;
                player->_runtime->anchorClosureMask.clear();
            }
            if(planned && player->_runtime && planEntry >= 0 &&
               static_cast<size_t>(planEntry) < planned->entries.size()) {
                const auto &entry =
                    planned->entries[static_cast<size_t>(planEntry)];
                if(entry.treeShape == player->_runtime->evaluationTreeShape()) {
                    frame.planEntry = planEntry;
                    frame.planUsable = true;
                }
            }
            frame.subNode.plan = planned.get();
            frame.subNode.planEntry = frame.planUsable ? frame.planEntry : -1;
            frame.subNode.planUsable = frame.planUsable;
            frame.subNode.planCursor = 0;
            frame.subNode.pendingChildEntry = -1;
            frame.subNode.pass = framePass;
            frame.subNode.anchorRules = frameAnchorRules;
            frame.particle.plan = planned.get();
            frame.particle.planEntry = frame.planUsable ? frame.planEntry : -1;
            frame.particle.planUsable = frame.planUsable;
            frame.particle.planCursor = 0;
            frame.particle.pass = framePass;
            frame.particle.anchorRules = frameAnchorRules;
            const bool hasNodes =
                player->_runtime && !player->_runtime->nodes.empty();
            if(!hasNodes) {
                frame.stage = 99;
            } else if(!evaluate &&
                      detail::isEmoteLikeMotion(*player->_runtime)) {
                // updateLayers() for an emote-like player is exactly the
                // EvaluateEmoteLayers guard/phase wrapped around
                // evaluateEmoteLayers(). Keep both guards active while the
                // evaluate task runs.
                frame.delegatedToEvaluate = true;
                frame.stage = 100;
            } else {
                // The outer updateLayers task immediately delegates to this
                // evaluator for E-mote. Resolve its live anchor children once.
                if(framePass == detail::EvaluationPass::PhysicsAnchor &&
                   frameAnchorRules && player->_runtime) {
                    player->computeAnchorClosure(
                        *frameAnchorRules, player->_runtime->anchorClosureMask);
                    player->_runtime->anchorClosureActive = true;
                }
                frame.currentTime = player->_clampedEvalTime;
                if(evaluate) {
                    player->evaluateEmoteLayersPreSubNode(frame.currentTime);
                } else {
                    player->updateLayersPreSubNode(frame.currentTime);
                }
                frame.stage = 1;
            }
        };

        pushFrame(this, startEvaluateEmoteLayers, 0, startPass,
                  startAnchorRules, visual);
        while(!stack.empty()) {
            const size_t index = stack.size() - 1;
            if(stack[index].stage == 100) {
                Player *player = stack[index].player;
                stack[index].stage = 101;
                pushFrame(player, true, stack[index].planEntry,
                          stack[index].pass, stack[index].anchorRules,
                          stack[index].visual);
                continue;
            }
            if(stack[index].stage == 1) {
                Player *player = stack[index].player;
                Player *child = player->advanceMotionSubNodeStep(
                    stack[index].subNode, stack[index].currentTime);
                if(child) {
                    pushFrame(child, false,
                              stack[index].subNode.pendingChildEntry,
                              stack[index].pass, stack[index].anchorRules,
                              stack[index].visual);
                    continue;
                }
                stack[index].stage = 2;
                continue;
            }
            if(stack[index].stage == 2) {
                Player *player = stack[index].player;
                if(stack[index].evaluateEmoteLayers) {
                    player->evaluateEmoteLayersPostSubNode(
                        stack[index].currentTime, stack[index].visual);
                    if(player->_runtime) {
                        auto &runtime = *player->_runtime;
                        if(stack[index].pass == detail::EvaluationPass::Final) {
                            // A held pose must never authorize a static-leaf
                            // skip on the next full sample or a script query.
                            const bool unchanged =
                                !runtime.hasHeldVisualMesh &&
                                stack[index].entryVersionsCaptured &&
                                runtime.inputVersions ==
                                    stack[index].entryVersions &&
                                runtime.resultEpoch == stack[index].entryEpoch;
                            if(unchanged) {
                                runtime.resultVersions = runtime.inputVersions;
                                runtime.lastResultEpoch = runtime.resultEpoch;
                                ++runtime.resultSerial;
                                saveFingerprint(player);
                                noteEvaluationResult(
                                    runtime,
                                    detail::EvaluationResultKind::Final);
                            } else {
                                runtime.resultFingerprintValid = false;
                                noteEvaluationResult(
                                    runtime,
                                    detail::EvaluationResultKind::Invalid);
                            }
                        } else {
                            noteEvaluationResult(
                                runtime,
                                detail::EvaluationResultKind::AnchorOnly);
                        }
                        player->_runtime->anchorClosureActive = false;
                    }
                    stack[index].stage = 99;
                } else {
                    player->updateLayersPhase3_ParticleEmitter();
                    stack[index].stage = 3;
                }
                continue;
            }
            if(stack[index].stage == 3) {
                Player *player = stack[index].player;
                Player *child = player->advanceParticleSystemStep(
                    stack[index].particle, stack[index].currentTime);
                if(child) {
                    pushFrame(child, false, -1, stack[index].pass,
                              stack[index].anchorRules,
                              detail::VisualUpdate::Exact);
                    continue;
                }
                player->updateLayersPostSubNode(stack[index].currentTime);
                if(player->_runtime) {
                    auto &runtime = *player->_runtime;
                    if(stack[index].pass == detail::EvaluationPass::Final) {
                        const bool unchanged =
                            stack[index].entryVersionsCaptured &&
                            runtime.inputVersions ==
                                stack[index].entryVersions &&
                            runtime.resultEpoch == stack[index].entryEpoch;
                        if(unchanged) {
                            runtime.resultVersions = runtime.inputVersions;
                            runtime.lastResultEpoch = runtime.resultEpoch;
                            ++runtime.resultSerial;
                            saveFingerprint(player);
                            noteEvaluationResult(
                                runtime, detail::EvaluationResultKind::Final);
                        } else {
                            runtime.resultFingerprintValid = false;
                            noteEvaluationResult(
                                runtime, detail::EvaluationResultKind::Invalid);
                        }
                    }
                }
                if(player->_runtime) {
                    player->_runtime->anchorClosureActive = false;
                }
                stack[index].stage = 99;
                continue;
            }
            finish(stack[index], false);
            stack.pop_back();
        }
        // A subsequent prepare can join the projections of several roots
        // whose scripts advanced them separately. All callbacks, physics,
        // tree changes and visible results stay in their original order.
        static const bool parallelRoots =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_PARALLEL_ROOTS", true) &&
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_PARALLEL_CHARACTERS",
                                        true);
        if(parallelRoots && startPass == detail::EvaluationPass::Final &&
           _runtime && _runtime->characterProjections && !parentPlayer() &&
           krkr::imageops::GetThreadCount() > 1)
            detail::CharacterProjectionCache::ready(_runtime);
        return true;
    }

    void Player::evaluateEmoteLayersForPass(
        detail::EvaluationPass pass, const detail::EmotePhysics *anchorRules,
        std::shared_ptr<const detail::MotionEvaluationPlan> plan) {
        runLayerTaskScheduler(true, pass, anchorRules, std::move(plan));
    }

    void Player::evaluateEmoteLayers() {
        runLayerTaskScheduler(true, detail::EvaluationPass::Final, nullptr,
                              nullptr);
    }

    void Player::updateLayers() {
        runLayerTaskScheduler(false, detail::EvaluationPass::Final, nullptr,
                              nullptr);
    }

} // namespace motion
