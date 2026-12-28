// PlayerUpdateChildMotion.cpp — updateLayers motion sub-node phase
// Split from PlayerUpdateLayers.cpp for maintainability.
//
#include "PlayerUpdateLayersInternal.h"

namespace motion {
    bool Player::hasPhysicsAnchor(const detail::EmotePhysics &anchors) const {
        if(!_runtime) {
            krkr::frame_stats::MotionCallGuard recursionGuard(
                krkr::frame_stats::MotionCallKind::HasPhysicsAnchor, this);
            return false;
        }
        if(anchors.anchorBaseLayers().empty()) {
            krkr::frame_stats::MotionCallGuard recursionGuard(
                krkr::frame_stats::MotionCallKind::HasPhysicsAnchor, this);
            return false;
        }
        std::vector<const Player *> pending;
        pending.push_back(this);
        while(!pending.empty()) {
            const Player *player = pending.back();
            pending.pop_back();
            krkr::frame_stats::MotionCallGuard recursionGuard(
                krkr::frame_stats::MotionCallKind::HasPhysicsAnchor, player);
            if(!player || !player->_runtime) {
                continue;
            }
            const auto &anchorCache =
                player->_runtime->ensurePhysicsAnchorCache(anchors);
            if(!anchorCache.hits.empty()) {
                return true;
            }
            const auto &indices = player->_runtime->motionSubNodeIndices;
            for(auto it = indices.rbegin(); it != indices.rend(); ++it) {
                const int index = *it;
                if(index < 0 ||
                   static_cast<size_t>(index) >=
                       player->_runtime->nodes.size()) {
                    continue;
                }
                const auto &node =
                    player->_runtime->nodes[static_cast<size_t>(index)];
                if(auto *child = node.getChildPlayer()) {
                    pending.push_back(child);
                }
            }
        }
        return false;
    }

    Player *
    Player::advanceMotionSubNodeStep(detail::MotionSubNodeStepState &state,
                                     double currentTime) {
        detail::MotionPhaseGuard phaseGuard("layers.motionSubNode");
        auto &nodes = _runtime->nodes;
        // Motion sub-node processing — aligned to sub_6BE0C0 (0x6BE0C0).
        // For each nodeType=3 (Motion) node, create/manage child Player
        // instance. Only runs when !isEmoteMode (0x6BE104).
        if(_runtime->isEmoteMode)
            return nullptr;
        if(state.pendingChild) {
            Player *pending = state.pendingChild;
            state.pendingChild = nullptr;
            if(state.nodeIndex > 0 && state.nodeIndex <= nodes.size()) {
                auto &parentNode = nodes[state.nodeIndex - 1];
                if(parentNode.getChildPlayer() == pending) {
                    pending->_physicsAnchorPass = state.savedChildAnchorPass;
                }
            }
            state.savedChildAnchorPass = nullptr;
            state.pendingChildOwner.Clear();
        }
        state.pendingChildEntry = -1;
        const auto consumeNode = [&state]() {
            ++state.nodeIndex;
            if(state.planUsable) {
                ++state.planCursor;
            }
        };
        while(true) {
            int childPlanEntry = -1;
            if(state.planUsable && state.plan && state.planEntry >= 0 &&
               static_cast<size_t>(state.planEntry) <
                   state.plan->entries.size()) {
                const auto &planEntry =
                    state.plan->entries[static_cast<size_t>(state.planEntry)];
                const auto &childEntries = planEntry.motionChildEntries;
                while(state.planCursor < childEntries.size()) {
                    const int candidate = childEntries[state.planCursor];
                    if(candidate < 0 ||
                       static_cast<size_t>(candidate) >=
                           state.plan->entries.size()) {
                        ++state.planCursor;
                        continue;
                    }
                    const int parentNodeIndex =
                        state.plan->entries[static_cast<size_t>(candidate)]
                            .parentNodeIndex;
                    if(parentNodeIndex < 1 ||
                       static_cast<size_t>(parentNodeIndex) >= nodes.size()) {
                        ++state.planCursor;
                        continue;
                    }
                    if(static_cast<size_t>(parentNodeIndex) < state.nodeIndex) {
                        ++state.planCursor;
                        continue;
                    }
                    state.nodeIndex = static_cast<size_t>(parentNodeIndex);
                    childPlanEntry = candidate;
                    break;
                }
                if(state.planCursor >= childEntries.size()) {
                    break;
                }
            } else if(state.nodeIndex >= nodes.size()) {
                break;
            }
            const size_t i = state.nodeIndex;
            auto &motionNode = nodes[i];
            if(motionNode.nodeType != 3) {
                consumeNode();
                continue;
            }

            // Aligned to libkrkr2.so sub_6BE0C0 (0x6BE204..0x6BE214):
            // parameterMode is parameterEntry->mode (entry+48), using the node
            // entry or the Player_initNonEmoteMotion default entry as fallback.
            auto *parameterEntry =
                resolveNodeParameterEntry(*_runtime, motionNode);
            const int parameterMode = parameterEntry ? parameterEntry->mode : 0;

            // Get child Player via TJS dispatch (0x6BE220..0x6BE260)
            // Aligned to binary: node+1912 → NativeInstanceSupport → native
            // Player* Child Player is pre-created in buildNodeTree (sub_6B3C78
            // case 3).
            {
                Player *childPtr = motionNode.getChildPlayer();
                if(!childPtr) {
                    goto advanceChild;
                }
                Player &child = *childPtr;

                // If no parameterMode flags and not dirty -> skip to
                // advanceChild (0x6BE270). sub_6BE0C0 tests node+1504 here;
                // visible is node+1506.
                if(!parameterMode && !motionNode.accumulated.dirty) {
                    goto advanceChild;
                }

                // Check slotDone → clear child (0x6BE31C..0x6BE354)
                // Binary: calls cleanup (sub_6C0DE8, sub_6B56F8), releases TJS
                // variants, then goes to LABEL_3 (next loop iteration),
                // SKIPPING frameProgress/updateLayers.
                if(motionNode.activeSlot().done) {
                    detail::MotionPhaseGuard slotDonePhase(
                        "layers.motionSubNode.slotDone");
                    detail::MotionSlotGuard slotGuard(
                        motionNode.activeSlot().src);
                    // Binary cleanup at 0x6BE328..0x6BE354:
                    // 1. child._allplaying = false (player+1099)
                    // 2. sub_6C0DE8(child+1296) — resets timeline keyframe
                    // cache
                    // 3. sub_6B56F8(child) — releases layer IDs for all
                    // non-root nodes,
                    //    clears nodes (except root), resets label map
                    // 4. Release TJS variants at child+984 and child+976
                    child._allplaying = false;
                    if(child._runtime) {
                        // sub_6C0DE8: reset timeline keyframe cache
                        child._runtime->timelines.clear();
                        child._runtime->playingTimelineLabels.clear();
                        // sub_6B56F8: release layer IDs for non-root nodes,
                        // keep the constructor-created root, and clear the
                        // label map.
                        child.resetNodeTreeForBuild();
                    }
                    consumeNode();
                    continue; // skip to next iteration — binary goes to
                              // LABEL_3, not advanceChild
                }

                {
                    // Get motion source from clip slot (0x6BE364)
                    const auto &src = motionNode.activeSlot().src;
                    if(!src.empty()) {
                        // Re-init gate: (parameterMode & 5) != 0 ||
                        // motionNode.flags (0x6BE37C)
                        if((parameterMode & 5) != 0 ||
                           (motionNode.flags & 0x01)) {
                            motionNode.flags |=
                                0x01; // mark as initialized (0x6BE388)

                            // Binary does NOT flip activeSlotIndex here
                            // (0x6BE21C reads it once and uses it unchanged
                            // throughout). Slot flip is managed elsewhere in
                            // the clip evaluation pipeline.

                            // Resolve motion and play (0x6BE3B4..0x6BE46C)
                            // Aligned to libkrkr2.so sub_6BE0C0 + sub_697D34:
                            // split src by "/" into segments.
                            // - 1 segment: setChara(segment[0]), then
                            // Player_play(raw src)
                            // - otherwise: setChara(segment[1]), then
                            // Player_play(segment[2])
                            //
                            // This is important for paths like
                            // "motion/m2cheeseware_logo/icon25": the native
                            // code ignores the first "motion" prefix and uses
                            // chara="m2cheeseware_logo", motion="icon25".
                            {
                                std::vector<std::string> segments;
                                size_t start = 0;
                                while(start <= src.size()) {
                                    const size_t slashPos =
                                        src.find('/', start);
                                    if(slashPos == std::string::npos) {
                                        segments.push_back(src.substr(start));
                                        break;
                                    }
                                    segments.push_back(
                                        src.substr(start, slashPos - start));
                                    start = slashPos + 1;
                                }

                                if(segments.size() <= 1) {
                                    // Single segment: binary sets chara to src
                                    // itself then Player_play with raw src (no
                                    // "/" prefix)
                                    child.setChara(detail::widen(src));
                                    child.onFindMotion(
                                        detail::widen(src),
                                        motionNode.activeSlot().motionFlags |
                                            parameterMode);
                                } else if(segments.size() >= 3) {
                                    child.setChara(detail::widen(segments[1]));
                                    child.onFindMotion(
                                        detail::widen(segments[2]),
                                        motionNode.activeSlot().motionFlags |
                                            parameterMode);
                                } else {
                                    // Defensive fallback for unexpected
                                    // 2-segment paths.
                                    child.setChara(detail::widen(segments[0]));
                                    child.onFindMotion(
                                        detail::widen(segments[1]),
                                        motionNode.activeSlot().motionFlags |
                                            parameterMode);
                                }
                            }
                            // Stealth motion (0x6BE41C..0x6BE44C): binary reads
                            // from CHILD player+776, plays with flag 16, then
                            // clears child+776.
                            if(!child._stealthMotion.IsEmpty()) {
                                child.onFindMotion(child._stealthMotion,
                                                   PlayFlagStealth);
                                child._stealthMotion.Clear();
                            }

                            // Time sync from parent loop time
                            // (0x6BE478..0x6BE4E8) Binary checks both
                            // _allplaying && _queuing (0x6BE478)
                            if(child._allplaying && child._queuing) {
                                // Binary at 0x6BE49C: childTime = player+1120 -
                                // slot+8 + slot+376 = _frameLoopTime -
                                // clipStartTime + motionTimeOffset
                                double childTime = _frameLoopTime -
                                    motionNode.activeSlot().clipStartTime +
                                    motionNode.activeSlot().motionTimeOffset;
                                if(_frameLastTime < 0.0) {
                                    // Backward play: handle loop wrapping
                                    // Binary reads child+1136 (_loopTime) and
                                    // child+1128 (_cachedTotalFrames)
                                    double loopEnd = child._loopTime;
                                    if(loopEnd >= 0.0) {
                                        childTime = detail::
                                            wrapTimelineCurrentTimeValue(
                                                childTime,
                                                child._cachedTotalFrames,
                                                loopEnd);
                                    }
                                }
                                // Binary reads player+1128 directly (0x6BE4CC)
                                double totalFrames = child._cachedTotalFrames;
                                childTime = std::max(childTime, 0.0);
                                // Binary: writes unclamped time to player+1120
                                // (0x6BE4D4)
                                child._frameLoopTime = childTime;
                                if(childTime > totalFrames)
                                    childTime = totalFrames;
                                // Binary: writes clamped time to player+456
                                // (0x6BE4E4)
                                child._clampedEvalTime = childTime;
                                // Binary at 0x6BE4E8: writes word 0x0101 to
                                // child+480, setting both _queuing (byte+480)
                                // and _allplaying (byte+481) simultaneously.
                                // Does NOT iterate timelines.
                                child._allplaying = true;
                                child._queuing = true;
                                // Binary: if (!*(byte*)(v4 + 480)) — checks
                                // _queuing (0x6BE4EC)
                                if(!_queuing) {
                                    child._needsInternalAssignImages = true;
                                }
                            }
                        }
                    }

                    // Binary at 0x6BE534 unconditionally proceeds to
                    // angle/state propagation (no activeMotion guard). Only
                    // guard for null runtime.
                    if(!child._runtime)
                        goto advanceChild;

                    // === Angle interpolation (0x6BE534..0x6BEC9C) ===
                    int angleMode = motionNode.activeSlot().motionDt;
                    bool hasAngle = false;
                    double computedAngle = 0.0;
                    const double angleOffset =
                        motionNode.activeSlot().motionDofst;
                    // angleMode==0 表示该子 motion 没有独立角度控制：子 root
                    // 必须继承父节点的累积角度/矩阵。原先 computedAngle 保持
                    // 0， 矩阵传播只按 -parentAngle 旋转后把子 root 的
                    // delta.angle 留成
                    // 0，子节点（下半身/头部等）因此丢掉父级旋转（例如 开场立绘
                    // ±20° 倾斜），位置也随 parentAngle 偏移。
                    if(angleMode == 0) {
                        computedAngle = motionNode.accumulated.angle;
                    }

                    // Dual-slot crossfade angle interpolation
                    // (0x6BE85C..0x6BEC9C) When crossfading between two clip
                    // slots, blend angleOffset (effectiveAngleOffset) between
                    // old and new slot values using time-based ratio.
                    double effectiveAngleOffset = angleOffset;
                    if(motionNode.activeSlot().motionDocmpl &&
                       motionNode.activeSlot().crossfading &&
                       !motionNode.otherSlot().done &&
                       motionNode.otherSlot().motionDt != 0) {
                        // Binary at 0x6BE864 reads node+8+40:
                        // parameterEntry->value. Falls back to player+456
                        // (_clampedEvalTime) if node+8 is null.
                        double parentTime = parameterEntry
                            ? parameterEntry->value
                            : _clampedEvalTime;
                        double currentStart =
                            motionNode.activeSlot().clipStartTime;
                        double otherStart =
                            motionNode.otherSlot().clipStartTime;
                        double denom = otherStart - currentStart;
                        // Binary divides directly without denom guard
                        // (0x6BEC6C)
                        double ratio = (parentTime - currentStart) / denom;
                        // Binary at 0x6BEC74: only checks hasEasing (slot+544).
                        if(motionNode.activeSlot().hasEasing) {
                            ratio = evaluateBezierCurve(
                                motionNode.activeSlot().acc, ratio);
                        }
                        // Binary does NOT clamp ratio to [0,1] (0x6BEC9C).
                        double otherAngleOffset =
                            motionNode.otherSlot().motionDofst;
                        // Wrap angle difference > 180 degrees for shortest-path
                        // interpolation
                        if(angleOffset >= otherAngleOffset) {
                            if(angleOffset - otherAngleOffset > 180.0)
                                otherAngleOffset += 360.0;
                        } else {
                            if(otherAngleOffset - angleOffset > 180.0)
                                otherAngleOffset -= 360.0;
                        }
                        effectiveAngleOffset = otherAngleOffset * ratio +
                            angleOffset * (1.0 - ratio);
                        // Normalize to [0, 360)
                        if(effectiveAngleOffset < 0.0)
                            effectiveAngleOffset += 360.0;
                        if(effectiveAngleOffset >= 360.0)
                            effectiveAngleOffset -= 360.0;
                    }

                    if(angleMode != 0) {
                        // Case 2→3 fallthrough: binary at 0x6BE664 checks child
                        // player+608
                        // (_noUpdateYet). If set, case 2 falls through to
                        // LABEL_83 (case 3 logic) because on the first frame
                        // there's no delta position yet.
                        int effectiveMode = angleMode;
                        if(angleMode == 2 && child._noUpdateYet) {
                            effectiveMode =
                                3; // fallthrough to case 3 (0x6BE664→0x6BE668)
                        }

                        switch(effectiveMode) {
                            case 1: // Direct angle (0x6BE5BC)
                                // Binary does NOT normalize case 1 to [0,360).
                                computedAngle =
                                    angleOffset + motionNode.accumulated.angle;
                                hasAngle = true;
                                break;
                            case 2: { // atan2 from delta position (0x6BE8C4)
                                // Binary uses effectiveAngleOffset (potentially
                                // interpolated) not raw angleOffset
                                double directionVertical, directionX;
                                if(motionNode.coordinateMode == 1) {
                                    directionVertical =
                                        motionNode.deltaPosZ; // node+192
                                    directionX =
                                        motionNode.deltaPosX; // node+176
                                } else if(motionNode.coordinateMode == 0) {
                                    directionVertical =
                                        motionNode.deltaPosY; // node+184
                                    directionX =
                                        motionNode.deltaPosX; // node+176
                                } else {
                                    // Binary: non-0/non-1 coordinateMode →
                                    // LABEL_129
                                    hasAngle = true;
                                    break;
                                }
                                computedAngle = effectiveAngleOffset +
                                    std::atan2(directionVertical, directionX) *
                                        360.0 / 6.28318531;
                                hasAngle = true;
                                break;
                            }
                            case 3: { // Interpolated atan2 (LABEL_83:
                                      // 0x6BE668..0x6BE79C)
                                // Binary: guard: crossfading && !otherSlotDone
                                // (0x6BE680). If guard fails → hasAngle=false
                                // (LABEL_119). Otherwise: compute ratio from
                                // parent time, call sub_69A4D4 twice (at t and
                                // t+0.0001) for finite-difference derivative,
                                // then atan2 on delta based on coordinateMode.
                                if(!motionNode.activeSlot().crossfading ||
                                   motionNode.otherSlot().done) {
                                    // Guard fails → LABEL_119: hasAngle=false
                                    break;
                                }
                                // Parent time (0x6BE688..0x6BE6B0): node+8+40
                                // is parameterEntry->value; fallback is
                                // player+456.
                                double parentTime = parameterEntry
                                    ? parameterEntry->value
                                    : _clampedEvalTime;
                                double currentStart =
                                    motionNode.activeSlot().clipStartTime;
                                double otherStart =
                                    motionNode.otherSlot().clipStartTime;
                                double denom = otherStart - currentStart;
                                // Binary divides directly without zero guard
                                // (0x6BE6D0)
                                double ratio =
                                    (parentTime - currentStart) / denom;
                                double t2 = ratio + 0.0001;
                                if(t2 >= 1.0)
                                    ratio = 0.9999;
                                t2 = std::min(t2, 1.0);
                                // sub_69A4D4: interpolate between slot
                                // positions. src = currentSlot+96 = current
                                // evaluated position dst = otherSlot+96 =
                                // position from before crossfade
                                const auto &slot = motionNode.activeSlot();
                                BezierCurve cccCurve;
                                cccCurve.x = slot.ccc.x;
                                cccCurve.y = slot.ccc.y;
                                ControlPointCurve cpCurve;
                                if(slot.hasCpRotation) {
                                    cpCurve.x = slot.cp.x;
                                    cpCurve.y = slot.cp.y;
                                    cpCurve.t = slot.cp.t;
                                }
                                // Use crossfade slot positions: src=current,
                                // dst=other (saved at flip) Binary reads full
                                // {x,y,z} from active slot (a3+96..112).
                                double src[3] = { slot.x, slot.y,
                                                  motionNode.activeSlot().z };
                                double dst[3] = { motionNode.otherSlot().x,
                                                  motionNode.otherSlot().y,
                                                  motionNode.otherSlot().z };
                                double out1[3] = {}, out2[3] = {};
                                interpolatePosition69A4D4(
                                    cccCurve, dst, src, out1,
                                    motionNode.coordinateMode, cpCurve, ratio);
                                interpolatePosition69A4D4(
                                    cccCurve, dst, src, out2,
                                    motionNode.coordinateMode, cpCurve, t2);
                                // Pick dx/dy based on coordinateMode
                                // (0x6BE72C..0x6BE740)
                                double directionX, directionVertical;
                                if(motionNode.coordinateMode == 1) {
                                    directionX = out2[0] - out1[0];
                                    directionVertical = out2[2] - out1[2];
                                } else if(motionNode.coordinateMode == 0) {
                                    directionX = out2[0] - out1[0];
                                    directionVertical = out2[1] - out1[1];
                                } else {
                                    hasAngle = true;
                                    break; // LABEL_129
                                }
                                computedAngle = effectiveAngleOffset +
                                    std::atan2(directionVertical, directionX) *
                                        360.0 / 6.28318531;
                                hasAngle = true;
                                break;
                            }
                            case 4: { // Target node lookup (0x6BE7B4)
                                // Binary: hasAngle is only set to true when
                                // target found and angle computed. LABEL_119
                                // sets hasAngle=false.
                                const auto &dtgt =
                                    motionNode.activeSlot().motionDtgt;
                                if(dtgt.empty())
                                    break; // LABEL_119: hasAngle=false
                                int targetIdx = findNodeByLabel(
                                    _runtime->nodeLabelMap, dtgt);
                                if(targetIdx < 0)
                                    break; // LABEL_119: hasAngle=false
                                const auto &target = nodes[targetIdx];
                                double directionVertical, directionX;
                                if(motionNode.coordinateMode == 1) {
                                    directionVertical =
                                        target.accumulated.posZ -
                                        motionNode.accumulated.posZ;
                                    directionX = target.accumulated.posX -
                                        motionNode.accumulated.posX;
                                } else if(motionNode.coordinateMode == 0) {
                                    directionVertical =
                                        target.accumulated.posY -
                                        motionNode.accumulated.posY;
                                    directionX = target.accumulated.posX -
                                        motionNode.accumulated.posX;
                                } else {
                                    hasAngle = true; // LABEL_129
                                    break;
                                }
                                computedAngle = effectiveAngleOffset +
                                    std::atan2(directionVertical, directionX) *
                                        360.0 / 6.28318531;
                                hasAngle = true;
                                break;
                            }
                            default:
                                break; // LABEL_119: hasAngle=false
                        }
                        // Binary normalizes per-case (cases 2,3,4 each have
                        // inline loops). Case 1 does NOT normalize. Skip
                        // normalization for case 1.
                        if(effectiveMode != 1) {
                            while(computedAngle < 0.0)
                                computedAngle += 360.0;
                            while(computedAngle >= 360.0)
                                computedAngle -= 360.0;
                        }
                    }

                    // === Origin offset (0x6BE994..0x6BE9F4) ===
                    double posX = motionNode.accumulated.posX;
                    double posY = motionNode.accumulated.posY;
                    double posZ = motionNode.accumulated.posZ;

                    const double originX = motionNode.activeSlot().ox;
                    const double originY = motionNode.activeSlot().oy;
                    if(originX != 0.0 || originY != 0.0) {
                        const double negOY = -originY;
                        // v79 = m12*negOY - originX*m11 (0x6BE9E0)
                        const double vx = motionNode.accumulated.m12 * negOY -
                            originX * motionNode.accumulated.m11;
                        // v80 = m22*negOY - originX*m21 (0x6BE9E4)
                        const double vy = motionNode.accumulated.m22 * negOY -
                            originX * motionNode.accumulated.m21;
                        if(motionNode.coordinateMode == 1) {
                            posX += vx;
                            posZ += vy;
                        } else {
                            posX += vx;
                            posY += vy;
                        }
                    }

                    // === State propagation to child root node
                    // (0x6BEA18..0x6BEB74) ===
                    if(child._runtime && !child._runtime->nodes.empty()) {
                        auto &childRoot = child._runtime->nodes[0];
                        childRoot.delta.posX = posX;
                        childRoot.delta.posY = posY;
                        childRoot.delta.posZ = posZ;
                        // Flip — child root delta block node+1587/+1588.
                        if(childRoot.delta.flipX !=
                               motionNode.accumulated.flipX ||
                           childRoot.delta.flipY !=
                               motionNode.accumulated.flipY) {
                            childRoot.delta.flipX =
                                motionNode.accumulated.flipX;
                            childRoot.delta.flipY =
                                motionNode.accumulated.flipY;
                            childRoot.delta.dirty = true;
                        }
                        // Scale — child root delta block node+1624/+1632.
                        if(childRoot.delta.scaleX !=
                               motionNode.accumulated.scaleX ||
                           childRoot.delta.scaleY !=
                               motionNode.accumulated.scaleY) {
                            childRoot.delta.scaleX =
                                motionNode.accumulated.scaleX;
                            childRoot.delta.scaleY =
                                motionNode.accumulated.scaleY;
                            childRoot.delta.dirty = true;
                        }
                        // Slant — child root delta block node+1640/+1648.
                        if(childRoot.delta.slantX !=
                               motionNode.accumulated.slantX ||
                           childRoot.delta.slantY !=
                               motionNode.accumulated.slantY) {
                            childRoot.delta.slantX =
                                motionNode.accumulated.slantX;
                            childRoot.delta.slantY =
                                motionNode.accumulated.slantY;
                            childRoot.delta.dirty = true;
                        }
                        // Opacity — child root delta block node+1656.
                        if(childRoot.delta.opacity !=
                           motionNode.accumulated.opacity) {
                            childRoot.delta.opacity =
                                motionNode.accumulated.opacity;
                            childRoot.delta.dirty = true;
                        }
                        // Active/visible overrides are consumed by the next
                        // child Player_updateLayers root memcpy at 0x6BB4D4.
                        if(childRoot.delta.activeOverride !=
                           motionNode.accumulated.active) {
                            childRoot.delta.activeOverride =
                                motionNode.accumulated.active;
                            childRoot.delta.dirty = true;
                        }
                        if(childRoot.delta.visibleOverride !=
                           motionNode.accumulated.visible) {
                            childRoot.delta.visibleOverride =
                                motionNode.accumulated.visible;
                            childRoot.delta.dirty = true;
                        }
                        // Parent color propagation (0x6BEB7C)
                        // Binary: *(_DWORD *)(v16 + 1156) = *(_DWORD *)(v10 +
                        // 100) Reads node+100 (colorBytes[0..3] packed as
                        // uint32 RGBA), writes to child player+1156
                        // (_parentColorPacked). NOT a blend mode field.
                        {
                            uint32_t packed;
                            std::memcpy(&packed, &motionNode.colorBytes[0],
                                        sizeof(uint32_t));
                            child._parentColorPacked = packed;
                        }

                        // isEmoteMode check + zFactor (0x6BEA90..0x6BEA94)
                        child._zFactor = _zFactor;
                        // Binary at 0x6BEA98: if isEmoteMode, call
                        // Player_initEmoteMotion(child, 2) This syncs emote
                        // bone state. Emote mode is not used in web port.

                        // === Angle → child (0x6BEAA8..0x6BEB08) ===
                        if(!hasAngle && angleMode == 0) {
                            if(childRoot.delta.angle != computedAngle) {
                                childRoot.delta.angle = computedAngle;
                                childRoot.delta.dirty = true;
                            }
                            hasAngle = true;
                        }
                        if(hasAngle) {
                            if(child._runtime->isEmoteMode) {
                                // Emote mode: normalize angle [0,360), set
                                // player+464, reinit
                                double k = computedAngle;
                                while(k < 0.0)
                                    k += 360.0;
                                while(k >= 360.0)
                                    k -= 360.0;
                                // player+464 = emote angle (not mapped in web
                                // port) Player_initEmoteMotion(child, 2) — N/A
                                // for web
                            } else {
                                if(childRoot.delta.angle != computedAngle) {
                                    childRoot.delta.angle = computedAngle;
                                    childRoot.delta.dirty = true;
                                }
                            }
                        }

                        // === Matrix propagation (0x6BEB9C..0x6BEC4C) ===
                        // Binary at 0x6BEB90: condition is hasAngle ||
                        // angle==accAngle || child._directEdit (player+482).
                        // When _directEdit is true, direct-copy path is taken.
                        if(hasAngle ||
                           computedAngle == motionNode.accumulated.angle ||
                           child._directEdit) {
                            // Direct copy (0x6BEB9C)
                            childRoot.accumulated.m11 =
                                motionNode.accumulated.m11;
                            childRoot.accumulated.m12 =
                                motionNode.accumulated.m12;
                            childRoot.accumulated.m21 =
                                motionNode.accumulated.m21;
                            childRoot.accumulated.m22 =
                                motionNode.accumulated.m22;
                        } else {
                            // Rotate by (computedAngle - accumulated.angle)
                            // (0x6BEBC8..0x6BEC4C)
                            double delta =
                                (computedAngle - motionNode.accumulated.angle) *
                                3.14159265 * 2.0 / 360.0;
                            if(motionNode.accumulated.flipX !=
                               motionNode.accumulated.flipY)
                                delta = -delta;
                            const double c = std::cos(delta);
                            const double s = std::sin(delta);
                            childRoot.accumulated.m11 =
                                c * motionNode.accumulated.m11 +
                                s * motionNode.accumulated.m12;
                            childRoot.accumulated.m12 =
                                c * motionNode.accumulated.m12 -
                                motionNode.accumulated.m11 * s;
                            childRoot.accumulated.m21 =
                                c * motionNode.accumulated.m21 +
                                s * motionNode.accumulated.m22;
                            childRoot.accumulated.m22 =
                                c * motionNode.accumulated.m22 -
                                motionNode.accumulated.m21 * s;
                        }
                        // Unconditional child-root delta dirty after matrix
                        // propagation (0x6BEBAC writes childRoot+1584).
                        childRoot.delta.dirty = true;
                        // Note: clip chain propagation is done in advanceChild
                        // below, which ALL paths (active + inactive) fall
                        // through to.
                    }
                }
            } // end childPtr scope — goto advanceChild can jump here
            // Fall through to advanceChild (matches binary: active path →
            // advanceChild)

        advanceChild:
            // advanceChild: shared exit for ALL paths (0x6BE278..0x6BE2F8).
            // Binary always calls frameProgress + updateLayers on child,
            // even for inactive/non-visible nodes.
            if(auto *childP = motionNode.getChildPlayer()) {
                auto &child = *childP;
                const bool emoteLike = detail::isEmoteLikeMotion(*_runtime);
                if(child._runtime && !child._runtime->nodes.empty()) {
                    auto &childRoot = child._runtime->nodes[0];
                    // Clip chain propagation (0x6BE278..0x6BE29C)
                    // Binary: v17+1936 = v10+1936 (parentClipIndex)
                    //         v18 = v10; if (!node+1963) v18 = *(v10+1968)
                    //         v17+1968 = v18 (visibleAncestor with conditional)
                    //         v17+1952 = v10+1952 (third field — not mapped in
                    //         our arch)
                    childRoot.parentClipIndex = motionNode.parentClipIndex;
                    // e-mote 子 Player 自有 nodes[]；父树 node
                    // 下标不能写入子树。
                    if(emoteLike) {
                        childRoot.visibleAncestorIndex = -1;
                    } else if(motionNode.meshCombineEnabled) {
                        childRoot.visibleAncestorIndex = static_cast<int>(i);
                    } else {
                        childRoot.visibleAncestorIndex =
                            motionNode.visibleAncestorIndex;
                    }
                    // Binary 0x6BE29C: propagates node+1952 (forceVisible) to
                    // child root
                    childRoot.forceVisible = motionNode.forceVisible;
                }
                // Non-emote children retain the original dirty gate. Emote
                // children refresh every final pass; the pre-physics pass may
                // skip settled subtrees that contain no requested anchor.
                const bool runChildStep = !emoteLike || _emoteDirty ||
                    (motionNode.flags & 0x01) != 0 || child._queuing ||
                    child._noUpdateYet;
                if(emoteLike) {
                    krkr::frame_stats::MotionCallGuard stepGuard(
                        krkr::frame_stats::MotionCallKind::MotionSubNodeStep,
                        &child);
                    // Sub-motions are loaded once in buildNodeTree(); here we
                    // only advance the child so its parameters (face_eye_open
                    // / face_talk / body_UD ...) and node transforms refresh
                    // every frame. Loading must never happen on this path.
                    if(_physicsAnchorPass && child._runtime &&
                       child._runtime->activeMotion && !child._noUpdateYet &&
                       !child._queuing && (motionNode.flags & 0x01) == 0 &&
                       !child.hasPhysicsAnchor(*_physicsAnchorPass)) {
                        // No integrator reads this subtree before the final
                        // pass. Its full transform/geometry refresh still
                        // happens there in the same tick.
                        consumeNode();
                        continue;
                    }
                    child._clampedEvalTime = 0.0;
                    child.frameProgress(0.0);
                    state.pendingChildOwner = motionNode.childPlayerVar;
                    state.pendingChild = &child;
                    state.savedChildAnchorPass = child._physicsAnchorPass;
                    child._physicsAnchorPass = _physicsAnchorPass;
                    state.nodeIndex = i + 1;
                    if(state.planUsable) {
                        ++state.planCursor;
                    }
                    state.pendingChildEntry = childPlanEntry;
                    return &child;
                } else if(runChildStep) {
                    krkr::frame_stats::MotionCallGuard stepGuard(
                        krkr::frame_stats::MotionCallKind::MotionSubNodeStep,
                        &child);
                    child.frameProgress(_frameLastTime);
                    state.pendingChildOwner = motionNode.childPlayerVar;
                    state.pendingChild = &child;
                    state.savedChildAnchorPass = child._physicsAnchorPass;
                    child._physicsAnchorPass = _physicsAnchorPass;
                    state.nodeIndex = i + 1;
                    if(state.planUsable) {
                        ++state.planCursor;
                    }
                    state.pendingChildEntry = childPlanEntry;
                    return &child;
                }
            }
            consumeNode();
        }
        return nullptr;
    }

} // namespace motion
