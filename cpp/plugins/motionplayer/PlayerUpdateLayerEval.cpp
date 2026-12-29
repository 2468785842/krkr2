// PlayerUpdateLayerEval.cpp — updateLayers phase1 and phase2 evaluation
// Split from PlayerUpdateLayers.cpp for maintainability.
//
#include "Krkr2Profile.h"
#include "EnvSwitch.h"
#include <limits>
#include "FrameDiagnostics.h"
#include "PlayerUpdateLayersInternal.h"
#include "CharacterEvaluation.h"
#include "imageops/ImageOps.h"
#include <system_error>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <xmmintrin.h>
#endif

namespace motion::internal {

    namespace {
        // MSVC 的 deque 每块只容纳一个 MotionNode。提前触及下一批节点
        // 选帧必读的几个位置，不追踪其中的指针，也不提前执行任何脚本。
        inline void prefetchNode(const detail::MotionNode &node) {
            const auto hint = [](const void *address) {
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
                _mm_prefetch(static_cast<const char *>(address), _MM_HINT_T0);
#elif defined(__GNUC__) || defined(__clang__)
                __builtin_prefetch(address, 0, 3);
#else
                (void)address;
#endif
            };
            hint(&node.parentIndex);
            hint(&node.parameterEntry);
            hint(&node.sampled);
            hint(&node.selectionWindow);
            hint(&node.delta);
            hint(&node.slots[0].frameIndex);
            hint(&node.slots[1].frameIndex);
        }

        void readClipSlot(const detail::MotionNode::ClipSlot &slot,
                          int frameType, FrameContentState &state) {
            state.visible = !slot.done;
            state.frameType = slot.frameIndex >= 0 ? slot.frameType : frameType;
            state.src = slot.src;
            state.srcList = slot.srcList;
            state.meshControlPoints = slot.meshControlPoints;
            state.hasMeshControlPoints = slot.hasMeshControlPoints;
            state.x = slot.x;
            state.y = slot.y;
            state.z = slot.z;
            state.ox = slot.ox;
            state.oy = slot.oy;
            state.width = slot.width;
            state.height = slot.height;
            state.opacity = slot.opacity;
            state.angle = slot.angle;
            state.scaleX = slot.scaleX;
            state.scaleY = slot.scaleY;
            state.slantX = slot.slantX;
            state.slantY = slot.slantY;
            state.flipX = slot.flipX;
            state.flipY = slot.flipY;
            state.blendMode = slot.blendMode;
            state.packedColors = slot.packedColors;
            state.ccc.x = slot.ccc.x;
            state.ccc.y = slot.ccc.y;
            state.acc.x = slot.acc.x;
            state.acc.y = slot.acc.y;
            state.zcc.x = slot.zcc.x;
            state.zcc.y = slot.zcc.y;
            state.scc.x = slot.scc.x;
            state.scc.y = slot.scc.y;
            state.occ.x = slot.occ.x;
            state.occ.y = slot.occ.y;
            state.cc.x = slot.cc.x;
            state.cc.y = slot.cc.y;
            state.cp.x = slot.cp.x;
            state.cp.y = slot.cp.y;
            state.cp.t = slot.cp.t;
            state.clipStartTime = slot.clipStartTime;
            state.motionDt = slot.motionDt;
            state.motionFlags = slot.motionFlags;
            state.motionDofst = slot.motionDofst;
            state.motionDocmpl = slot.motionDocmpl;
            state.motionTimeOffset = slot.motionTimeOffset;
            state.motionDtgt = slot.motionDtgt;
            state.prtTrigger = slot.prtTrigger;
            state.prtFmin = slot.prtFmin;
            state.prtF = slot.prtF;
            state.prtVmin = slot.prtVmin;
            state.prtV = slot.prtV;
            state.prtAmin = slot.prtAmin;
            state.prtA = slot.prtA;
            state.prtZmin = slot.prtZmin;
            state.prtZ = slot.prtZ;
            state.prtRange = slot.prtRange;
            state.hasTransformOrder = slot.hasTransformOrder;
            std::copy(slot.transformOrder, slot.transformOrder + 4,
                      state.transformOrder);
            state.action = slot.action;
            state.hasSync = slot.hasSync;
        }

        template <typename Frame>
        void populateInterpolatedCacheFromState(detail::MotionNode &node,
                                                const Frame &state) {
            node.interpolatedCache.src = state.src;
            node.interpolatedCache.srcList = state.srcList;
            if(state.hasMeshControlPoints) {
                node.meshControlPoints.assign(state.meshControlPoints.begin(),
                                              state.meshControlPoints.end());
                node.meshBpControlPoints.assign(state.meshControlPoints.begin(),
                                                state.meshControlPoints.end());
            } else {
                node.meshControlPoints.clear();
                node.meshBpControlPoints.clear();
            }
            node.interpolatedCache.width = state.width;
            node.interpolatedCache.height = state.height;
            node.interpolatedCache.opacity = state.opacity;
            node.interpolatedCache.x = state.x;
            node.interpolatedCache.y = state.y;
            node.interpolatedCache.z = state.z;
            node.interpolatedCache.ox = state.ox;
            node.interpolatedCache.oy = state.oy;
            node.interpolatedCache.angle = state.angle;
            node.interpolatedCache.scaleX = state.scaleX;
            node.interpolatedCache.scaleY = state.scaleY;
            node.interpolatedCache.slantX = state.slantX;
            node.interpolatedCache.slantY = state.slantY;
            node.interpolatedCache.flipX = state.flipX;
            node.interpolatedCache.flipY = state.flipY;
            node.interpolatedCache.blendMode = state.blendMode;
            node.interpolatedCache.packedColors = state.packedColors;
            node.interpolatedCache.hasTransformOrder = state.hasTransformOrder;
            if(state.hasTransformOrder) {
                std::copy(std::begin(state.transformOrder),
                          std::end(state.transformOrder),
                          node.interpolatedCache.transformOrder);
            }
            node.interpolatedCache.action = state.action;
            node.interpolatedCache.hasSync = state.hasSync;
            node.interpolatedCache.motionDt = state.motionDt;
            node.interpolatedCache.motionFlags = state.motionFlags;
            node.interpolatedCache.motionDofst = state.motionDofst;
            node.interpolatedCache.motionDocmpl = state.motionDocmpl;
            node.interpolatedCache.motionTimeOffset = state.motionTimeOffset;
            node.interpolatedCache.clipStartTime = state.clipStartTime;
            node.interpolatedCache.motionDtgt = state.motionDtgt;
            node.interpolatedCache.prtTrigger = state.prtTrigger;
            node.interpolatedCache.prtF = state.prtF;
            node.interpolatedCache.prtV = state.prtV;
            node.interpolatedCache.prtA = state.prtA;
            node.interpolatedCache.prtZ = state.prtZ;
            node.interpolatedCache.prtRange = state.prtRange;
            node.prtTrigger = state.prtTrigger;
            node.interpolatedCache.ccc_x = state.ccc.x;
            node.interpolatedCache.ccc_y = state.ccc.y;
            node.interpolatedCache.cp_x = state.cp.x;
            node.interpolatedCache.cp_y = state.cp.y;
            node.interpolatedCache.cp_t = state.cp.t;
            node.interpolatedCache.hasCpRotation = !state.cp.empty();
            copyPackedColorsToBytes(node.colorBytes, state.packedColors);
        }

        template <typename Frame>
        void writeTimelineState(detail::MotionNode &node, const Frame &state,
                                bool dirtyArg) {
            // Player_evaluateTimeline (0x699AE4) updates the node+1507+
            // payload, but leaves node+1504/+1505/+1506
            // (dirty/active/visible) to Player_updateLayers.
            populateTimelinePayloadFromFrameState(node.accumulated, state);
            populateTransformStateFromFrameState(node.localState, state);
            node.localState.dirty = dirtyArg || node.flags != 0;
            populateInterpolatedCacheFromState(node, state);
        }

        void restoreTimelineWork(detail::MotionNode &node) {
            // Geometry, anchors and particles overwrite these scratch fields.
            const auto &cache = node.interpolatedCache;
            copyPackedColorsToBytes(node.colorBytes, cache.packedColors);
            node.prtTrigger = cache.prtTrigger;
            node.meshControlPoints.assign(node.meshBpControlPoints.begin(),
                                          node.meshBpControlPoints.end());
        }

        bool reuseTimelineState(detail::MotionNode &node, double ratio) {
            // 非根节点的坐标模式随建树确定。两槽重载时清除
            // hasTimelineEvalRatio，只有完整写入后才能复用。脏检查使用
            // 的容差不适合这里，父级变化时必须保留精确的插值结果。
            static const bool enabled = krkr::sdl::EnvSwitchEnabled(
                "KRKR2_MOTION_TIMELINE_CACHE", true);
            const auto &selection = node.selectionWindow;
            if(!enabled || node.index <= 0 || node.flags != 0 ||
               !node.hasTimelineEvalRatio || !selection.frames ||
               selection.current < 0 ||
               selection.current != node.activeSlot().frameIndex ||
               selection.next != node.otherSlot().frameIndex ||
               !std::isfinite(ratio) ||
               std::memcmp(&node.timelineEvalRatio, &ratio, sizeof(ratio)) != 0)
                return false;

            // localState、interpolatedCache 和归一化 bp 保留上次插值结果。
            // 继承、锚点、粒子和几何阶段会改写以下工作字段，逐项恢复。
            populateTimelinePayloadFromFrameState(node.accumulated,
                                                  node.interpolatedCache);
            restoreTimelineWork(node);
            return true;
        }

        void markNodePayloadDirty(detail::MotionNode &node) {
            const auto &state = node.activeSlot();
            const bool payloadChanged = !node.hasLastActivePayload ||
                node.lastActiveFrameIndex != state.frameIndex ||
                node.lastActiveSrc != state.src ||
                node.lastActiveMotionFlags != state.motionFlags ||
                node.lastActiveMotionDtgt != state.motionDtgt;
            if(!payloadChanged)
                return;
            node.flags |= 0x01;
            node.hasLastActivePayload = true;
            node.lastActiveFrameIndex = state.frameIndex;
            node.lastActiveSrc = state.src;
            node.lastActiveMotionFlags = state.motionFlags;
            node.lastActiveMotionDtgt = state.motionDtgt;
        }

        void markNodeNoActiveFrame(detail::MotionNode &node) {
            node.hasLastActivePayload = true;
            node.lastActiveFrameIndex = -1;
            node.lastActiveSrc.clear();
            node.lastActiveMotionFlags = 0;
            node.lastActiveMotionDtgt.clear();
        }

        struct NodeTransformOrder {
            int order[4] = { 0, 1, 2, 3 };
            bool has = false;
        };

        NodeTransformOrder readNodeTransformOrder(
            const std::shared_ptr<const PSB::PSBDictionary> &nodeDict) {
            NodeTransformOrder out;
            if(auto toList = psbDictionaryList(nodeDict, "transformOrder")) {
                for(int i = 0; i < 4 && i < static_cast<int>(toList->size());
                    ++i) {
                    if(auto v = psbNumberValue((*toList)[i])) {
                        out.order[i] = static_cast<int>(*v);
                    }
                }
                out.has = true;
            }
            return out;
        }

        void applyNodeTransformOrder(detail::MotionNode::ClipSlot &state,
                                     const NodeTransformOrder &order) {
            if(!order.has) {
                return;
            }
            std::copy(order.order, order.order + 4, state.transformOrder);
            state.hasTransformOrder = true;
        }

        void resetClipSlot(detail::MotionNode::ClipSlot &slot) {
            slot = detail::MotionNode::ClipSlot{};
        }

        std::shared_ptr<const PSB::PSBDictionary> resolveFrameDictionaryLike(
            const std::shared_ptr<PSB::PSBList> &frames, int frameIndex,
            const std::vector<std::shared_ptr<const PSB::PSBDictionary>>
                *rootLayerList) {
            if(!frames || frameIndex < 0 ||
               frameIndex >= static_cast<int>(frames->size())) {
                return nullptr;
            }
            auto frame = std::dynamic_pointer_cast<const PSB::PSBDictionary>(
                (*frames)[frameIndex]);
            if(!frame && rootLayerList) {
                frame = detail::resolveLayerDictionaryReference(
                    (*frames)[frameIndex], *rootLayerList);
            }
            return frame;
        }

        bool populateClipSlotFromFrame(
            detail::MotionNode &node,
            const std::shared_ptr<PSB::PSBList> &frames, int frameIndex,
            const NodeTransformOrder &transformOrder,
            detail::MotionNode::ClipSlot &slot,
            const std::vector<std::shared_ptr<const PSB::PSBDictionary>>
                *rootLayerList,
            detail::PlayerRuntime::CachedFrame *cached = nullptr) {
            if(!frames || frameIndex < 0 ||
               frameIndex >= static_cast<int>(frames->size())) {
                resetClipSlot(slot);
                return false;
            }

            auto frame =
                resolveFrameDictionaryLike(frames, frameIndex, rootLayerList);
            if(!frame) {
                resetClipSlot(slot);
                slot.frameIndex = frameIndex;
                return false;
            }

            // A numeric PSB reference can resolve to a different dictionary
            // under a new root list even when the layer itself is unchanged.
            if(cached && cached->decoded.frameIndex == frameIndex &&
               cached->frame.lock() == frame) {
                slot = cached->decoded;
            } else {
                ParsedFrame parsed = parseFrame(
                    std::const_pointer_cast<PSB::PSBDictionary>(frame),
                    node.nodeType);
                auto &state = parsed.slot;
                state.visible = !parsed.invisible;
                state.debugActiveIndex = frameIndex;
                state.clipStartTime = parsed.time;
                populateSlotFromState(slot, state);
                slot.crossfading = !parsed.invisible && parsed.interpolate;
                if(cached) {
                    cached->frame.reset();
                    cached->decoded = slot;
                    cached->frame = frame;
                }
            }
            if(!slot.done)
                applyNodeTransformOrder(slot, transformOrder);
            return true;
        }

        int initialFrameIndexForTime(
            const std::shared_ptr<PSB::PSBList> &frames, double currentTime,
            const std::vector<std::shared_ptr<const PSB::PSBDictionary>>
                *rootLayerList) {
            if(!frames || frames->size() == 0) {
                return -1;
            }

            int selected = 0;
            for(size_t index = 0; index < frames->size(); ++index) {
                const auto frame = resolveFrameDictionaryLike(
                    frames, static_cast<int>(index), rootLayerList);
                if(!frame) {
                    continue;
                }
                const double frameTime =
                    psbDictionaryNumber(frame, "time").value_or(0.0);
                if(currentTime < frameTime) {
                    selected = static_cast<int>(index == 0 ? 0 : index - 1);
                    break;
                }
                selected = static_cast<int>(index);
            }

            if(frames->size() > 1) {
                selected =
                    std::min(selected, static_cast<int>(frames->size()) - 2);
            }
            return std::max(selected, 0);
        }

        double frameSelectionTime(const detail::MotionNode &node,
                                  double currentTime) {
            if(node.parameterizeIndex >= 0 && node.parameterEntry != nullptr) {
                return node.parameterEntry->value;
            }
            return currentTime;
        }

        bool sameSampleSlots(const detail::MotionNode &node, double time,
                             const void *layers) {
            if(!node.sampled || node.flags || node.delta.dirty ||
               !std::isfinite(time) ||
               (!node.activeSlot().done && !node.hasTimelineEvalRatio) ||
               node.timelineParameterOverride || node.groundCorrection)
                return false;
            const auto &window = node.selectionWindow;
            const auto &slot = node.activeSlot();
            return window.frames && window.layer == node.psbNode &&
                window.rootLayers == layers && window.type == node.nodeType &&
                window.count == static_cast<int>(window.frames->size()) &&
                window.current == slot.frameIndex &&
                window.next == node.otherSlot().frameIndex &&
                time >= window.begin && time < window.end;
        }

        // krkrsdl3 c774f5e, plugins/emoteplayer/emoteframeselect.h.
        std::pair<int, int> selectEmoteNodeFrames(
            detail::MotionNode &node,
            const std::shared_ptr<PSB::PSBList> &frames, double time,
            const std::vector<std::shared_ptr<const PSB::PSBDictionary>>
                *rootLayerList) {
            int current = -1;
            int next = -1;
            std::shared_ptr<const PSB::PSBDictionary> currentFrame;
            const int count = static_cast<int>(frames->size());
            static const bool reuseSelection = krkr::sdl::EnvSwitchEnabled(
                "KRKR2_MOTION_SELECTION_CACHE", true);
            auto &cached = node.selectionWindow;
            const bool sameList = reuseSelection && cached.frames == frames &&
                cached.rootLayers == rootLayerList && cached.count == count &&
                cached.type == node.nodeType;
            if(sameList && time >= cached.begin && time < cached.end)
                return { cached.current, cached.next };

            // Each inspected timestamp contributes one comparison. Preserve
            // the intersection even for repeated or out-of-order keys. The
            // terminal empty-key fallback may choose an earlier visible slot,
            // so the slot's own clipStartTime is not a safe lower bound.
            // 正向跨键时，旧 next 之前每个有效时间戳都已知不大于本次
            // tick。仍从 next 自身开始检查，不能跳过重复键、乱序或空键。
            // 倒放以及没有可借用的 next 时继续从头找。
            const bool advance =
                sameList && cached.next >= 0 && time >= cached.end;
            double begin = advance ? cached.begin
                                   : -std::numeric_limits<double>::infinity();
            double end = std::numeric_limits<double>::infinity();
            for(int i = advance ? cached.next : 0; i < count; ++i) {
                auto frame =
                    resolveFrameDictionaryLike(frames, i, rootLayerList);
                if(!frame)
                    continue;
                const auto keyTime =
                    psbDictionaryNumber(frame, "time").value_or(0.0);
                if(keyTime > time) {
                    end = keyTime;
                    if(psbDictionaryValue(frame, "content"))
                        next = i;
                    break;
                }
                begin = std::max(begin, keyTime);
                current = i;
                currentFrame = std::move(frame);
            }
            if(next < 0 && currentFrame &&
               !psbDictionaryValue(currentFrame, "content")) {
                for(int i = current - 1; i >= 0; --i) {
                    const auto content = psbDictionaryValue(
                        resolveFrameDictionaryLike(frames, i, rootLayerList),
                        "content");
                    if(!content) {
                        continue;
                    }
                    const auto src = psbDictionaryString(content, "src");
                    if(node.nodeType == 1 || !(*content)["src"] ||
                       src == "layout" || src == "clip" ||
                       src.rfind("blank/", 0) == 0 ||
                       src.rfind("src/blank/", 0) == 0 ||
                       src.rfind("shape/", 0) == 0 ||
                       src.rfind("src/shape/", 0) == 0) {
                        current = i;
                    }
                    break;
                }
            }
            if(reuseSelection && std::isfinite(time))
                cached = { node.psbNode, frames,        rootLayerList,
                           count,        node.nodeType, begin,
                           end,          current,       next };
            return { current, next };
        }

        bool initializeNodeTimelineSlots(
            detail::MotionNode &node,
            const std::shared_ptr<PSB::PSBList> &frames, double currentTime,
            const NodeTransformOrder &transformOrder,
            const std::vector<std::shared_ptr<const PSB::PSBDictionary>>
                *rootLayerList) {
            if(!frames || frames->size() == 0) {
                resetClipSlot(node.slots[0]);
                resetClipSlot(node.slots[1]);
                node.activeSlotIndex = 0;
                markNodeNoActiveFrame(node);
                return false;
            }

            const double selectionTime = frameSelectionTime(node, currentTime);
            const int activeIndex =
                initialFrameIndexForTime(frames, selectionTime, rootLayerList);
            node.activeSlotIndex = 0;
            populateClipSlotFromFrame(node, frames, activeIndex, transformOrder,
                                      node.slots[0], rootLayerList);
            populateClipSlotFromFrame(node, frames, activeIndex + 1,
                                      transformOrder, node.slots[1],
                                      rootLayerList);
            node.flags |= 0x01;
            node.hasTimelineEvalRatio = false;
            return true;
        }

        void readSelectionDiagnostics(const detail::MotionNode &node,
                                      double currentTime,
                                      FrameContentState &state) {
            const auto &active = node.activeSlot();
            const auto &other = node.otherSlot();
            state.debugFrameATime = active.clipStartTime;
            state.debugFrameAType = active.frameType;
            state.debugFrameAInvisible = active.done;
            state.debugFrameAOpacity = active.opacity;
            state.debugFrameAScaleX = active.scaleX;
            state.debugFrameAScaleY = active.scaleY;
            state.debugFrameASrc = active.src;

            if(other.frameIndex >= 0) {
                state.debugNextIndex = other.frameIndex;
                state.debugFrameBTime = other.clipStartTime;
                state.debugFrameBType = other.frameType;
                state.debugFrameBInvisible = other.done;
                state.debugFrameBOpacity = other.opacity;
                state.debugFrameBScaleX = other.scaleX;
                state.debugFrameBScaleY = other.scaleY;
                state.debugFrameBSrc = other.src;
            }

            if(active.crossfading && other.frameIndex >= 0) {
                const double duration =
                    other.clipStartTime - active.clipStartTime;
                if(duration > 0.0) {
                    state.debugInterpT = std::clamp(
                        (currentTime - active.clipStartTime) / duration, 0.0,
                        1.0);
                    state.debugInterpolated =
                        state.debugInterpT > 0.0 && !other.done;
                }
            }
        }
    } // namespace

    bool isEmptyRootLayout(
        const detail::MotionNode &node,
        const std::vector<std::shared_ptr<const PSB::PSBDictionary>>
            *rootLayerList) {
        if(node.nodeType != LayerTypeLayout || node.parentIndex != 0 ||
           node.parameterizeIndex >= 0)
            return false;
        const auto frames = psbDictionaryList(node.psbNode, "frameList");
        if(!frames || frames->size() != 2)
            return false;
        for(int i = 0; i < 2; ++i) {
            const auto frame =
                resolveFrameDictionaryLike(frames, i, rootLayerList);
            if(!frame || psbDictionaryNumber(frame, "type") != 0 ||
               psbDictionaryValue(frame, "content"))
                return false;
        }
        return true;
    }

    static MOTIONPLAYER_NOINLINE bool
    selectNodeSlots(detail::MotionNode &node, double currentTime,
                    bool isEmoteMode,
                    const std::vector<std::shared_ptr<const PSB::PSBDictionary>>
                        *rootLayerList,
                    FrameContentState *diagnostics = nullptr,
                    detail::PlayerRuntime *runtime = nullptr) {
        node.sampled = false;
        // The PSB layer owns its frame list for its lifetime. Keep the
        // selected list alive rather than resolving the dictionary and RTTI
        // again for every key interval hit. A rebuilt node starts uncached.
        auto &window = node.selectionWindow;
        const bool sameLayer =
            isEmoteMode && window.frames && window.layer == node.psbNode;
        const auto resolved =
            sameLayer ? nullptr : psbDictionaryList(node.psbNode, "frameList");
        const auto &frames = sameLayer ? window.frames : resolved;
        if(!frames || frames->size() == 0) {
            if(isEmoteMode) {
                // An empty layer breaks the slot pair even if the next
                // selection returns to the previous layer at the same tick.
                window = {};
                node.activeSlot().frameIndex = -1;
                node.otherSlot().frameIndex = -1;
                node.hasTimelineEvalRatio = false;
            }
            node.activeSlot().done = true;
            node.activeSlot().crossfading = false;
            node.otherSlot().done = true;
            markNodeNoActiveFrame(node);
            // 保留旧槽的变换给 delta，但不能把旧帧号视为有效选帧。
            return false;
        }

        // krkrsdl3 emotenoderef::progress: motion 节点在时间轴末尾的
        // 2→0 / 3→0 终止键上冻结 tick，避免越过终止帧/空帧。
        double motionTime = currentTime;
        if(!isEmoteMode) {
            const auto frameTypeAt = [&](int index) -> int {
                if(index < 0 || index >= static_cast<int>(frames->size())) {
                    return -1;
                }
                const auto frame =
                    resolveFrameDictionaryLike(frames, index, rootLayerList);
                if(!frame) {
                    return -1;
                }
                return static_cast<int>(
                    psbDictionaryNumber(frame, "type").value_or(-1.0));
            };
            const auto frameTimeAt = [&](int index) -> double {
                if(index < 0 || index >= static_cast<int>(frames->size())) {
                    return 0.0;
                }
                const auto frame =
                    resolveFrameDictionaryLike(frames, index, rootLayerList);
                return frame ? psbDictionaryNumber(frame, "time").value_or(0.0)
                             : 0.0;
            };
            const int count = static_cast<int>(frames->size());
            const int lastType = frameTypeAt(count - 1);
            const int previousType = count > 1 ? frameTypeAt(count - 2) : -1;
            if(count == 2 && previousType == 2 && lastType == 0) {
                motionTime = frameTimeAt(0);
            } else if(count > 1 && previousType == 2 && lastType == 0) {
                motionTime = std::min(motionTime, frameTimeAt(count - 2));
            } else if(count > 1 && previousType == 3 && lastType == 0) {
                motionTime = std::min(motionTime, frameTimeAt(count - 2));
            }
        }

        const double selectionTime = frameSelectionTime(node, motionTime);
        if(isEmoteMode) {
            const bool replaced = window.layer && window.layer != node.psbNode;
            if(replaced)
                window = {};
            if(!window.layer)
                window.layer = node.psbNode;
            const auto [current, next] = selectEmoteNodeFrames(
                node, frames, selectionTime, rootLayerList);
            if(replaced || current != node.activeSlot().frameIndex ||
               next != node.otherSlot().frameIndex) {
                const auto transformOrder =
                    readNodeTransformOrder(node.psbNode);
                detail::PlayerRuntime::CachedFrame *decoded = nullptr;
                if(runtime && runtime->reloadNodeDefaults && node.index > 0 &&
                   static_cast<size_t>(node.index) <=
                       runtime->reloadNodeDefaults->size()) {
                    auto &entry =
                        (*runtime->reloadNodeDefaults)[node.index - 1];
                    if(entry.defaults.nodeType == node.nodeType &&
                       entry.layer.lock() == node.psbNode) {
                        entry.frames.resize(2);
                        decoded = entry.frames.data();
                    }
                }
                populateClipSlotFromFrame(node, frames, current, transformOrder,
                                          node.activeSlot(), rootLayerList,
                                          decoded);
                populateClipSlotFromFrame(node, frames, next, transformOrder,
                                          node.otherSlot(), rootLayerList,
                                          decoded ? decoded + 1 : nullptr);
                auto &active = node.activeSlot();
                active.crossfading = !active.done && !node.otherSlot().done &&
                    (active.frameType != 2 || node.otherSlot().frameType == 2);
                node.flags |= 0x01;
                node.hasTimelineEvalRatio = false;
            }
        } else {
            const auto transformOrder = readNodeTransformOrder(node.psbNode);
            if(node.activeSlot().frameIndex < 0 &&
               node.otherSlot().frameIndex < 0) {
                initializeNodeTimelineSlots(node, frames, currentTime,
                                            transformOrder, rootLayerList);
            }

            const int lastForwardFrameIndex =
                static_cast<int>(frames->size()) - 2;
            while(node.otherSlot().frameIndex >= 0 &&
                  node.activeSlot().frameIndex < lastForwardFrameIndex &&
                  selectionTime >= node.otherSlot().clipStartTime) {
                node.activeSlotIndex ^= 1;
                const int nextIndex = node.activeSlot().frameIndex + 1;
                populateClipSlotFromFrame(node, frames, nextIndex,
                                          transformOrder, node.otherSlot(),
                                          rootLayerList);
                node.flags |= 0x01;
                node.hasTimelineEvalRatio = false;
            }

            while(node.activeSlot().frameIndex > 0 &&
                  selectionTime < node.activeSlot().clipStartTime) {
                const int previousIndex = node.activeSlot().frameIndex - 1;
                node.activeSlotIndex ^= 1;
                populateClipSlotFromFrame(node, frames, previousIndex,
                                          transformOrder, node.activeSlot(),
                                          rootLayerList);
                node.flags |= 0x01;
                node.hasTimelineEvalRatio = false;
            }
        }
        const auto &active = node.activeSlot();
        if(diagnostics) {
            readClipSlot(active, active.frameType, *diagnostics);
            diagnostics->debugEvaluated = active.frameIndex >= 0;
            diagnostics->debugActiveIndex = active.frameIndex;
            readSelectionDiagnostics(node, selectionTime, *diagnostics);
        }
        if(active.frameIndex < 0) {
            markNodeNoActiveFrame(node);
            return false;
        }
        node.currentFrameType = active.frameType;
        markNodePayloadDirty(node);
        return true;
    }

    MOTIONPLAYER_NOINLINE FrameContentState advanceNodeFrameSelection(
        detail::MotionNode &node, double currentTime, bool isEmoteMode,
        const std::vector<std::shared_ptr<const PSB::PSBDictionary>>
            *rootLayerList) {
        FrameContentState state;
        selectNodeSlots(node, currentTime, isEmoteMode, rootLayerList, &state);
        return state;
    }

    MOTIONPLAYER_NOINLINE bool evaluateTimeline(detail::MotionNode &node,
                                                bool dirtyArg,
                                                double currentTime,
                                                FrameContentState &scratch) {
        // Standalone selection / evaluation may replace either slot or the
        // interpolation result outside the main loop.
        node.sampled = false;
        const bool dirty = dirtyArg || node.flags != 0;
        const auto &active = node.activeSlot();
        const auto &other = node.otherSlot();

        currentTime = frameSelectionTime(node, currentTime);

        if(active.done) {
            return dirty;
        }

        if(!active.crossfading || other.done) {
            if(!dirty) {
                return false;
            }
            if(reuseTimelineState(node, 0.0))
                return true;
            node.hasTimelineEvalRatio = false;
            writeTimelineState(node, active, true);
            node.timelineEvalRatio = 0.0;
            node.hasTimelineEvalRatio = true;
            return true;
        }

        if(node.timelineParameterOverride) {
            currentTime = node.timelineParameterValue;
        }

        const double duration = other.clipStartTime - active.clipStartTime;
        double ratio = duration != 0.0
            ? (currentTime - active.clipStartTime) / duration
            : 0.0;
        ratio = std::clamp(ratio, 0.0, 1.0);

        const bool ratioChanged = !node.hasTimelineEvalRatio ||
            std::fabs(node.timelineEvalRatio - ratio) > 1.0e-12;
        if(!dirty && !ratioChanged) {
            return false;
        }
        if(reuseTimelineState(node, ratio))
            return true;
        node.hasTimelineEvalRatio = false;

        // krkrsdl3 emotenoderef::checkDrawStatus: nextframe != nullptr 且
        // (frame->type != 2 || nextframe->type == 2) 时总是走插值分支；
        // isNeedBp = frame->hasbp || nextframe->hasbp，即使 ratio 恰为 0 也
        // 保持 mesh 模式（当前帧取默认单位网格）。只在 ratio>0 时才调用
        // 插值会让“当前帧无 bp、下一帧有 bp”的边界帧在 mesh
        // 与 affine 之间跳变，眼皮/眉/口/鼻在帧边界闪断。
        if(ratio > 0.0 ||
           active.hasMeshControlPoints != other.hasMeshControlPoints) {
            readClipSlot(active, node.currentFrameType, scratch);
            interpolateSlotsInPlace(scratch, other, node.coordinateMode, ratio);
            writeTimelineState(node, scratch, true);
        } else {
            writeTimelineState(node, active, true);
        }
        node.timelineEvalRatio = ratio;
        node.hasTimelineEvalRatio = true;
        return true;
    }
} // namespace motion::internal

namespace motion {
    namespace {
        int inheritedParent(const std::deque<detail::MotionNode> &nodes,
                            const detail::MotionNode &node) {
            int i = node.parentIndex;
            while(i > 0 && i < static_cast<int>(nodes.size())) {
                if(!(nodes[i].inheritFlags & 0x00400000))
                    return i;
                i = nodes[i].parentIndex;
            }
            return 0;
        }

        struct RecentCharacter {
            std::weak_ptr<detail::PlayerRuntime> root, player;
            std::weak_ptr<detail::CharacterSamples> samples;
        };
        thread_local std::vector<RecentCharacter> recentCharacters;
        thread_local std::uint64_t recentFrame = 0;
    } // namespace

    void detail::CharacterSamples::remember(
        const std::shared_ptr<PlayerRuntime> &root,
        const std::shared_ptr<PlayerRuntime> &player) {
        // Small clips rebuilt by onFindMotion cost more to register than to
        // evaluate in place.
        if(player->nodes.size() < 24 || recentCharacters.size() >= 256)
            return;
        auto &samples = player->characterSamples;
        if(!samples)
            samples = std::make_shared<CharacterSamples>();
        if(samples->seen != recentFrame) {
            samples->seen = recentFrame;
            recentCharacters.push_back({ root, player, samples });
        }
    }

    void detail::CharacterSamples::beginFrame() {
        const auto frame = krkr::frame_stats::engineFrame;
        if(frame == recentFrame)
            return;
        const auto previous = std::exchange(recentFrame, frame);
        if(previous + 1 != frame || recentCharacters.size() < 2) {
            recentCharacters.clear();
            return;
        }

        // The script alternates progress and draw. Use the last frame only
        // to discover live players. No worker touches script dispatch, looks
        // up a child, advances time, or writes a player's observable state.
        struct Job {
            std::shared_ptr<PlayerRuntime> owner;
            CharacterSamples *samples;
        };
        std::vector<Job> work;
        std::vector<const PlayerRuntime *> roots;
        size_t count = 0;
        for(const auto &entry : recentCharacters) {
            auto player = entry.player.lock();
            auto root = entry.root.lock();
            if(!root || !player || root->evaluationInProgress ||
               player->evaluationInProgress || !player->activeMotion ||
               !player->characterSamples || player->nodes.size() < 24 ||
               player->characterSamples != entry.samples.lock())
                continue;
            auto *samples = player->characterSamples.get();
            samples->layers = &player->activeMotion->layerList;
            count += player->nodes.size() - 1;
            if(std::find(roots.begin(), roots.end(), root.get()) == roots.end())
                roots.push_back(root.get());
            work.push_back({ std::move(player), samples });
        }
        recentCharacters.clear();
        if(roots.size() < 2 || count < 512 ||
           krkr::imageops::GetThreadCount() < 2)
            return;

        KRKR2_ZONE("motion.characterSamples");
        for(auto &job : work)
            job.samples->values.resize(job.owner->nodes.size());
        try {
            krkr::imageops::ForRanges(
                static_cast<int>(work.size()), 4, [&](int first, int end) {
                    for(int j = first; j < end; ++j) {
                        const auto &job = work[j];
                        const auto &nodes = job.owner->nodes;
                        for(size_t i = 1; i < nodes.size(); ++i) {
                            if(i + 4 < nodes.size())
                                prefetchNode(nodes[i + 4]);
                            const auto &node = nodes[i];
                            auto &local = job.samples->values[i];
                            local.parent = inheritedParent(nodes, node);
                            local.valid = sameSampleSlots(node, node.sampleTime,
                                                          job.samples->layers);
                            if(!local.valid)
                                continue;
                            local.interpolated =
                                node.activeSlot().crossfading &&
                                !node.otherSlot().done;
                            local.begin = node.selectionWindow.begin;
                            local.end = node.selectionWindow.end;
                            populateDeltaStateFromFrameState(local.delta,
                                                             node.activeSlot());
                            local.delta.dirty = false;
                        }
                    }
                });
        } catch(const std::system_error &) {
            // ForRanges has joined every submitted worker. Publish nothing.
            return;
        }
        for(auto &job : work)
            job.samples->prepared = frame;
        if(auto *stats = krkr::frame_stats::current) {
            stats->parallelEvalRoots += static_cast<unsigned>(roots.size());
            stats->parallelEvalNodes += static_cast<unsigned>(count);
        }
    }

    // Phase 1: Camera velocity, root evaluation, variable interpolation
    void Player::updateLayersPhase1_PreLoop(double currentTime) {
        auto &nodes = _runtime->nodes;
        // === PHASE 1: Pre-loop setup ===

        // Camera velocity → root delta block (0x6BB360..0x6BB3DC).
        // Writes node+1584 (delta.dirty) and node+1592/+1600/+1608 (delta pos).
        {
            auto &rootNode = nodes[0];
            if(_cameraVelocityX != 0.0) {
                rootNode.delta.dirty = true;
                rootNode.delta.posX += _frameLastTime * _cameraVelocityX;
            }
            if(_cameraVelocityY != 0.0) {
                rootNode.delta.dirty = true;
                rootNode.delta.posY += _frameLastTime * _cameraVelocityY;
            }
            if(_cameraVelocityZ != 0.0) {
                rootNode.delta.dirty = true;
                rootNode.delta.posZ += _frameLastTime * _cameraVelocityZ;
            }
            // Camera friction (0x6BB3E0..0x6BB428)
            if(_cameraDamping != 1.0 && _frameLastTime > 0.0) {
                const double dampFactor =
                    std::pow(_cameraDamping, _frameLastTime / 60.0);
                _cameraVelocityX *= dampFactor;
                _cameraVelocityY *= dampFactor;
                _cameraVelocityZ *= dampFactor;
            }
        }

        // Step 2: Evaluate root node (index 0)
        auto &root = nodes[0];
        root.prevPosX = root.accumulated.posX;
        root.prevPosY = root.accumulated.posY;
        root.prevPosZ = root.accumulated.posZ;
        {
            FrameContentState rootState;
            const bool syntheticRoot = !root.psbNode;
            if(root.psbNode) {
                rootState = evaluateLayerContent(root.psbNode, currentTime,
                                                 root.nodeType);
            } else {
                // Aligned to Player_buildNodeTree (0x6B51F0): node 0 is a
                // synthetic root. Player_updateLayers @ 0x6BB4D4 copies its
                // existing delta block directly to accumulated state.
                root.delta.flipX = _rootFlipX;
                rootState.visible = root.delta.visibleOverride;
                rootState.opacity = std::clamp(
                    static_cast<double>(root.delta.opacity) / 255.0, 0.0, 1.0);
                rootState.x = root.delta.posX;
                rootState.y = root.delta.posY;
                rootState.z = root.delta.posZ;
                rootState.angle = root.delta.angle;
                rootState.scaleX = root.delta.scaleX;
                rootState.scaleY = root.delta.scaleY;
                rootState.slantX = root.delta.slantX;
                rootState.slantY = root.delta.slantY;
                rootState.flipX = root.delta.flipX;
                rootState.flipY = root.delta.flipY;
                rootState.blendMode = 16;
            }
            // Populate root active clip slot
            populateSlotFromState(root.activeSlot(), rootState);
            root.currentFrameType = rootState.frameType;
            populateTransformStateFromFrameState(root.localState, rootState);
            root.localState.dirty = root.delta.dirty;

            if(!syntheticRoot) {
                const bool deltaDirty = root.delta.dirty;
                const double deltaPosX = root.delta.posX;
                const double deltaPosY = root.delta.posY;
                const double deltaPosZ = root.delta.posZ;
                populateDeltaStateFromFrameState(root.delta, rootState);
                root.delta.posX = deltaPosX;
                root.delta.posY = deltaPosY;
                root.delta.posZ = deltaPosZ;
                root.delta.flipX = rootState.flipX ^ _rootFlipX;
                root.delta.dirty = deltaDirty;
            }

            // Aligned to libkrkr2.so 0x6BB4E0..0x6BB4E8:
            //   memcpy(root+1504, root+1584, 0x50); *(root+1584) = 0;
            copyDeltaBlockToAccum(root.accumulated, root.delta);
            root.accumulated.blendMode = root.localState.blendMode;
            root.delta.dirty = false;
            // Cache interpolated data for rendering
            root.interpolatedCache.src = rootState.src;
            root.interpolatedCache.width = rootState.width;
            root.interpolatedCache.height = rootState.height;
            root.interpolatedCache.opacity = rootState.opacity;
            root.interpolatedCache.x = rootState.x;
            root.interpolatedCache.y = rootState.y;
            root.interpolatedCache.z = rootState.z;
            root.interpolatedCache.ox = rootState.ox;
            root.interpolatedCache.oy = rootState.oy;
            root.interpolatedCache.angle = rootState.angle;
            root.interpolatedCache.scaleX = rootState.scaleX;
            root.interpolatedCache.scaleY = rootState.scaleY;
            root.interpolatedCache.slantX = rootState.slantX;
            root.interpolatedCache.slantY = rootState.slantY;
            root.interpolatedCache.flipX = root.delta.flipX;
            root.interpolatedCache.flipY = rootState.flipY;
            root.interpolatedCache.blendMode = rootState.blendMode;
            root.interpolatedCache.packedColors = rootState.packedColors;
            copyPackedColorsToBytes(root.colorBytes, rootState.packedColors);
            root.interpolatedCache.hasTransformOrder =
                rootState.hasTransformOrder;
            if(rootState.hasTransformOrder) {
                std::copy(std::begin(rootState.transformOrder),
                          std::end(rootState.transformOrder),
                          root.interpolatedCache.transformOrder);
            }
            root.interpolatedCache.action = rootState.action;
            root.interpolatedCache.hasSync = rootState.hasSync;
            root.interpolatedCache.prtTrigger = rootState.prtTrigger;
            root.interpolatedCache.prtF = rootState.prtF;
            root.interpolatedCache.prtV = rootState.prtV;
            root.interpolatedCache.prtA = rootState.prtA;
            root.interpolatedCache.prtZ = rootState.prtZ;
            root.interpolatedCache.prtRange = rootState.prtRange;

            refreshSourceGeometryFromSourceName(root, _runtime->activeMotion,
                                                rootState.src);

            // Step 3: Build root local 2x2 matrix via sub_699940
            // Reuse applyLocalTransform logic but on raw 2x2
            Affine2x3 rootAffine = { 1.0, 0.0, 0.0, 1.0, 0.0, 0.0 };
            applyLocalTransform(rootAffine, root);
            root.accumulated.m11 = rootAffine[0];
            root.accumulated.m21 = rootAffine[1];
            root.accumulated.m12 = rootAffine[2];
            root.accumulated.m22 = rootAffine[3];
        }

        // --- sub_6BBE20: Variable interpolation (pre-loop) ---
        // Aligned to 0x6BBE20. Interpolates variable values and binds to nodes.
        // In libkrkr2.so this operates on a 160-byte item deque (player+1312).
        // Each variable is interpolated then bound to nodes via sub_6C4668.
        //
        // sub_6C4668 binding: resolves variable name to a source entry in
        // player+264 map, then updates child Player timeline parameters for
        // nodeType=3 and nodeType=4 nodes. In our architecture, variable values
        // are stored in _variableValues and exposed via
        // getVariable()/setVariable() TJS API. The binding to child Players
        // happens implicitly when child Players re-evaluate their timelines.
        if(_runtime->activeMotion) {
            if(!detail::isEmoteLikeMotion(*_runtime)) {
                const auto &varFrames = _runtime->activeMotion->variableFrames;
                for(const auto &[label, frames] : varFrames) {
                    if(frames.empty())
                        continue;
                    // User-set value takes precedence
                    if(_variableValues.find(label) != _variableValues.end())
                        continue;
                    // Default: use first frame value
                    writeEvalResultValue(label, 0, frames.front().value);
                }
            }
            // Aligned to sub_6C4668: refresh parameter entries directly. This
            // intentionally does not call public setVariable() on child
            // players.
            {
                KRKR2_ZONE("motion.bind");
                bindVariableTable();
            }
            // 参考 sdl3 emotemotion::getTickByIdx（不编译）：每帧从变量表刷新
            // parameter entry，驱动 parameterize 节点（口/眼等）帧选择。
            syncParameterEntriesFromVariables();
        }
    }

    // Phase 2: Main node evaluation loop (non-root nodes)
    void Player::updateLayersPhase2_MainLoop(double currentTime) {
        KRKR2_ZONE("motion.selection");
        krkr::frame_stats::Timer selectionTimer(
            &krkr::frame_stats::Counters::selection);
        auto &nodes = _runtime->nodes;
        const auto *layerList = _runtime->activeMotion
            ? &_runtime->activeMotion->layerList
            : nullptr;
        // 参考 sdl3 emoteplayerclass::progress：只有 metadata.variableList
        // 非空时 body motion 才用 tick=0， 表情/口/眼由 variable+parameter
        // 驱动；type=1 但无 variableList 的 PSB 仍按播放时钟推进。
        const bool emoteLike = detail::isEmoteLikeMotion(*_runtime);
        const bool freezeBodyTimeline =
            detail::emoteUsesVariableTimeline(*_runtime);
        if(nodes.size() < 2)
            return;
        if(auto *stats = krkr::frame_stats::current)
            stats->nodes += static_cast<unsigned>(nodes.size() - 1);
        static const bool reuseNodes =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_NODE_CACHE", true) &&
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_SELECTION_CACHE", true) &&
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_TIMELINE_CACHE", true);
        const bool cache = reuseNodes && emoteLike;
        // Consume at most once, including when a physics prepass precedes
        // Final. Rebuilding a tree drops the buffer. Standalone slot changes
        // clear node.sampled, and parameter updates are checked below.
        const auto &samples = _runtime->characterSamples;
        const auto *prepared = samples &&
                std::exchange(samples->prepared, 0) ==
                    krkr::frame_stats::engineFrame &&
                krkr::frame_stats::engineFrame && cache &&
                samples->layers == layerList &&
                samples->values.size() == nodes.size()
            ? samples->values.data()
            : nullptr;
        static const bool prefetch =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_NODE_PREFETCH", true);
        // 每次遍历独占插值缓冲，不能让子 Player 覆盖父节点状态。
        FrameContentState scratch;
        for(size_t i = 1; i < nodes.size(); ++i) {
            constexpr size_t ahead = 4;
            if(prefetch && i + ahead < nodes.size())
                prefetchNode(nodes[i + ahead]);
            auto &node = nodes[i];
            // Only the root has changed before this pass. Snapshot each
            // non-root position just before its first write.
            node.prevPosX = node.accumulated.posX;
            node.prevPosY = node.accumulated.posY;
            node.prevPosZ = node.accumulated.posZ;
            node.sourceGeometryRefreshed = false;

            double nodeEvalTime = currentTime;
            if(freezeBodyTimeline && node.parameterizeIndex < 0) {
                nodeEvalTime = 0.0;
            }

            const int parentIdx =
                prepared ? prepared[i].parent : inheritedParent(nodes, node);
            const auto &parent = nodes[parentIdx];

            const bool needGround = node.groundCorrection;
            const bool parentDirty = parent.accumulated.dirty;
            const bool deltaDirty = node.delta.dirty;
            const double tick = frameSelectionTime(node, nodeEvalTime);
            bool selected = true;
            const auto *local = prepared && prepared[i].valid && node.sampled &&
                    !node.flags && !deltaDirty &&
                    !node.timelineParameterOverride && !needGround &&
                    std::isfinite(tick) && tick >= prepared[i].begin &&
                    tick < prepared[i].end
                ? &prepared[i]
                : nullptr;
            if(local && krkr::frame_stats::current)
                ++krkr::frame_stats::current->parallelEvalHits;
            const bool sameSlots =
                local || (cache && sameSampleSlots(node, tick, layerList));
            if(sameSlots &&
               ((local ? !local->interpolated
                       : (!node.activeSlot().crossfading ||
                          node.otherSlot().done)) ||
                std::memcmp(&node.sampleTime, &tick, sizeof(tick)) == 0)) {
                if(auto *stats = krkr::frame_stats::current)
                    ++stats->reusedSamples;
                // A clean timeline leaves the raw delta intact and the
                // accumulated pose alone. A dirty one restores work fields.
                if(!parentDirty) {
                    if(local)
                        node.delta = local->delta;
                    else
                        populateDeltaStateFromFrameState(node.delta,
                                                         node.activeSlot());
                    if(auto *stats = krkr::frame_stats::current)
                        ++stats->cleanSamples;
                    continue;
                }
                if(!node.activeSlot().done) {
                    restoreTimelineWork(node);
                    populateTimelinePayloadFromFrameState(
                        node.accumulated, node.interpolatedCache);
                }
            } else {
                if(sameSlots) {
                    // 仅插值比例改变。两槽仍有效，保留载荷变化的脏标记。
                    node.currentFrameType = node.activeSlot().frameType;
                    markNodePayloadDirty(node);
                } else {
                    selected =
                        selectNodeSlots(node, nodeEvalTime, emoteLike,
                                        layerList, nullptr, _runtime.get());
                }
                if(!evaluateTimeline(node,
                                     needGround || parentDirty || deltaDirty,
                                     nodeEvalTime, scratch)) {
                    // 未重新继承时脚本仍能读取活动槽原始的变换。
                    populateDeltaStateFromFrameState(node.delta,
                                                     node.activeSlot());
                    continue;
                }
                node.sampled = cache && selected && !needGround &&
                    !node.timelineParameterOverride && std::isfinite(tick);
                node.sampleTime = tick;
            }

            refreshSourceGeometryFromSourceName(node, _runtime->activeMotion,
                                                node.interpolatedCache.src);
            // 相机约束只改位置，同一遍顶点计算可复用相同源的尺寸和原点。
            node.sourceGeometryRefreshed = selected && _runtime->activeMotion &&
                node.hasSource && !node.interpolatedCache.src.empty() &&
                node.interpolatedCache.src == node.activeSlot().src;

            // Player_updateLayers clears node+1584 after evaluateTimeline but
            // keeps the active/visible override bytes intact.
            node.delta.activeOverride = node.delta.visibleOverride =
                frameVisible(node.activeSlot());
            neutralizeDeltaTransformOverrides(node.delta);
            node.delta.dirty = false;

            if(node.activeSlot().done) {
                node.accumulated = parent.accumulated;
                const bool copiedDirty = node.accumulated.dirty;
                node.accumulated.active = false;
                node.accumulated.dirty = copiedDirty ? true : (node.flags != 0);
                // E-mote 子动画的顶层布局可能只有首尾两个空键。
                // 布局自身不绘制，子层仍继承父级的可见性。
                node.accumulated.visible = parent.accumulated.visible &&
                    (node.delta.visibleOverride ||
                     (freezeBodyTimeline && node.parentIndex == 0 &&
                      node.nodeType == LayerTypeLayout && parentPlayer() &&
                      internal::isEmptyRootLayout(node, layerList)));
                node.accumulated.m11 = parent.accumulated.m11;
                node.accumulated.m21 = parent.accumulated.m21;
                node.accumulated.m12 = parent.accumulated.m12;
                node.accumulated.m22 = parent.accumulated.m22;
                continue;
            }

            if(node.activeSlot().hasSync) {
                node.accumulated.dirty = parent.accumulated.dirty;
                node.accumulated.active = parent.accumulated.active;
                node.accumulated.visible = parent.accumulated.visible;
                node.accumulated.flipX = parent.accumulated.flipX;
                node.accumulated.flipY = parent.accumulated.flipY;
                node.accumulated.posX = parent.accumulated.posX;
                node.accumulated.posY = parent.accumulated.posY;
                node.accumulated.posZ = parent.accumulated.posZ;
                node.accumulated.angle = parent.accumulated.angle;
                node.accumulated.scaleX = parent.accumulated.scaleX;
                node.accumulated.scaleY = parent.accumulated.scaleY;
                node.accumulated.slantX = parent.accumulated.slantX;
                node.accumulated.slantY = parent.accumulated.slantY;
                node.accumulated.opacity = parent.accumulated.opacity;
                const bool postDirty = node.accumulated.dirty;
                const bool postVisible = node.accumulated.visible;
                node.accumulated.active = false;
                node.accumulated.dirty = postDirty ? true : (node.flags != 0);
                node.accumulated.visible =
                    postVisible ? node.delta.visibleOverride : false;
                node.accumulated.m11 = parent.accumulated.m11;
                node.accumulated.m21 = parent.accumulated.m21;
                node.accumulated.m12 = parent.accumulated.m12;
                node.accumulated.m22 = parent.accumulated.m22;
                continue;
            }

            {
                const bool visResolved = node.delta.visibleOverride
                    ? parent.accumulated.visible
                    : false;
                node.accumulated.dirty = true;
                node.accumulated.flipX ^= node.delta.flipX;
                node.accumulated.flipY ^= node.delta.flipY;
                node.accumulated.visible = visResolved;
                node.accumulated.active =
                    visResolved && node.delta.activeOverride;
            }
            node.accumulated.scaleX *= node.delta.scaleX;
            node.accumulated.scaleY *= node.delta.scaleY;
            node.accumulated.slantX += node.delta.slantX;
            node.accumulated.slantY += node.delta.slantY;
            node.accumulated.opacity =
                node.delta.opacity * node.accumulated.opacity / 255;
            node.accumulated.posX += node.delta.posX;
            node.accumulated.posY += node.delta.posY;
            node.accumulated.posZ += node.delta.posZ;
            node.accumulated.angle += node.delta.angle;

            if(parent.meshType != 0) {
                sub_69AE74_meshDeform(parent, node);
            }

            {
                const double localX = node.accumulated.posX;
                const double localY = node.accumulated.posY;
                const double localZ = node.accumulated.posZ;
                if(parent.coordinateMode != 0) {
                    const double worldX = parent.accumulated.m11 * localX +
                        parent.accumulated.m12 * localZ;
                    const double worldZ = parent.accumulated.m21 * localX +
                        parent.accumulated.m22 * localZ;
                    node.accumulated.posX = worldX + parent.accumulated.posX;
                    node.accumulated.posY = localY + parent.accumulated.posY;
                    node.accumulated.posZ = worldZ + parent.accumulated.posZ;
                } else {
                    const double worldX = parent.accumulated.m11 * localX +
                        parent.accumulated.m12 * localY;
                    const double worldY = parent.accumulated.m21 * localX +
                        parent.accumulated.m22 * localY;
                    node.accumulated.posX = worldX + parent.accumulated.posX;
                    node.accumulated.posY = worldY + parent.accumulated.posY;
                    node.accumulated.posZ = localZ + parent.accumulated.posZ;
                }
            }

            sub_6BAA10_groundCorrection(node, parent);

            {
                const int inheritanceMask = node.inheritFlags;
                if((inheritanceMask & 0x400) != 0) {
                    node.accumulated.opacity = parent.accumulated.opacity *
                        node.accumulated.opacity / 255;
                } else if(!_independentLayerInherit) {
                    const auto &rootNode = nodes[0];
                    node.accumulated.opacity = rootNode.accumulated.opacity *
                        node.accumulated.opacity / 255;
                }
            }

            const int flags = node.inheritFlags;
            if((~flags & 0x1FC) == 0) {
                Affine2x3 localAffine = { 1.0, 0.0, 0.0, 1.0, 0.0, 0.0 };
                applyLocalTransform(localAffine, node);
                const double lm11 = localAffine[0];
                const double lm21 = localAffine[1];
                const double lm12 = localAffine[2];
                const double lm22 = localAffine[3];
                node.accumulated.m11 = parent.accumulated.m11 * lm11 +
                    parent.accumulated.m12 * lm21;
                node.accumulated.m21 = parent.accumulated.m21 * lm11 +
                    parent.accumulated.m22 * lm21;
                node.accumulated.m12 = parent.accumulated.m11 * lm12 +
                    parent.accumulated.m12 * lm22;
                node.accumulated.m22 = parent.accumulated.m21 * lm12 +
                    parent.accumulated.m22 * lm22;
                node.accumulated.flipX ^= parent.accumulated.flipX;
                node.accumulated.flipY ^= parent.accumulated.flipY;
                node.accumulated.angle += parent.accumulated.angle;
                node.accumulated.scaleX *= parent.accumulated.scaleX;
                node.accumulated.scaleY *= parent.accumulated.scaleY;
                node.accumulated.slantX += parent.accumulated.slantX;
                node.accumulated.slantY += parent.accumulated.slantY;
            } else {
                if(flags & 0x004)
                    node.accumulated.flipX ^= parent.accumulated.flipX;
                if(flags & 0x008)
                    node.accumulated.flipY ^= parent.accumulated.flipY;
                if(flags & 0x010)
                    node.accumulated.angle += parent.accumulated.angle;
                if(flags & 0x020)
                    node.accumulated.scaleX *= parent.accumulated.scaleX;
                if(flags & 0x040)
                    node.accumulated.scaleY *= parent.accumulated.scaleY;
                if(flags & 0x080)
                    node.accumulated.slantX += parent.accumulated.slantX;
                if(flags & 0x100)
                    node.accumulated.slantY += parent.accumulated.slantY;

                if(_independentLayerInherit) {
                    Affine2x3 localAffine = { 1.0, 0.0, 0.0, 1.0, 0.0, 0.0 };
                    applyLocalTransform(localAffine, node);
                    node.accumulated.m11 = localAffine[0];
                    node.accumulated.m21 = localAffine[1];
                    node.accumulated.m12 = localAffine[2];
                    node.accumulated.m22 = localAffine[3];
                } else {
                    const auto &rootNode = nodes[0];
                    if(flags & 0x004)
                        node.accumulated.flipX ^= rootNode.accumulated.flipX;
                    if(flags & 0x008)
                        node.accumulated.flipY ^= rootNode.accumulated.flipY;
                    if(flags & 0x010)
                        node.accumulated.angle -= rootNode.accumulated.angle;
                    if(flags & 0x020)
                        node.accumulated.scaleX /= rootNode.accumulated.scaleX;
                    if(flags & 0x040)
                        node.accumulated.scaleY /= rootNode.accumulated.scaleY;
                    if(flags & 0x080)
                        node.accumulated.slantX -= rootNode.accumulated.slantX;
                    if(flags & 0x100)
                        node.accumulated.slantY -= rootNode.accumulated.slantY;

                    Affine2x3 localAffine = { 1.0, 0.0, 0.0, 1.0, 0.0, 0.0 };
                    applyLocalTransform(localAffine, node);

                    if(flags & 0x004)
                        node.accumulated.flipX ^= rootNode.accumulated.flipX;
                    if(flags & 0x008)
                        node.accumulated.flipY ^= rootNode.accumulated.flipY;
                    if(flags & 0x010)
                        node.accumulated.angle += rootNode.accumulated.angle;
                    if(flags & 0x020)
                        node.accumulated.scaleX *= rootNode.accumulated.scaleX;
                    if(flags & 0x040)
                        node.accumulated.scaleY *= rootNode.accumulated.scaleY;
                    if(flags & 0x080)
                        node.accumulated.slantX += rootNode.accumulated.slantX;
                    if(flags & 0x100)
                        node.accumulated.slantY += rootNode.accumulated.slantY;

                    const double lm11 = localAffine[0];
                    const double lm21 = localAffine[1];
                    const double lm12 = localAffine[2];
                    const double lm22 = localAffine[3];
                    node.accumulated.m11 = rootNode.accumulated.m11 * lm11 +
                        rootNode.accumulated.m12 * lm21;
                    node.accumulated.m21 = rootNode.accumulated.m21 * lm11 +
                        rootNode.accumulated.m22 * lm21;
                    node.accumulated.m12 = rootNode.accumulated.m11 * lm12 +
                        rootNode.accumulated.m12 * lm22;
                    node.accumulated.m22 = rootNode.accumulated.m21 * lm12 +
                        rootNode.accumulated.m22 * lm22;
                }
            }
        }
    }

} // namespace motion
