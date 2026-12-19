// PlayerFrameProgress.cpp — frameProgress timeline/control stepping
// Split from PlayerRender.cpp for maintainability.
//
#include "FrameDiagnostics.h"
#include "MotionChildStateDump.h"
#include "MotionStateDump.h"
#include "PlayerInternal.h"
#include "ncbind.hpp"

using namespace motion::internal;

namespace {

    template <typename AnimatorState>
    bool stepQueuedAnimator(AnimatorState &state, double dt, double &outValue) {
        double remaining = std::max(dt, 0.0);

        while(remaining > 0.0) {
            if(!state.active) {
                if(state.queue.empty()) {
                    outValue = state.currentValue;
                    return false;
                }
                const auto frame = state.queue.front();
                state.queue.pop_front();
                state.startValue = state.currentValue;
                state.targetValue = frame.value;
                state.duration = std::max(frame.duration, 0.000001f);
                state.weight = frame.weight;
                state.progress = 0.0f;
                state.active = true;
            }

            const double remainingDuration =
                static_cast<double>(state.duration) *
                std::max(0.0f, 1.0f - state.progress);
            const double consume = std::min(remaining, remainingDuration);
            if(state.duration > 0.0f) {
                state.progress = static_cast<float>(std::min(
                    1.0,
                    static_cast<double>(state.progress) +
                        consume / static_cast<double>(state.duration)));
            } else {
                state.progress = 1.0f;
            }

            const double ratio = std::pow(
                std::clamp(static_cast<double>(state.progress), 0.0, 1.0),
                static_cast<double>(state.weight));
            state.currentValue = static_cast<float>(
                state.startValue +
                (state.targetValue - state.startValue) * ratio);
            remaining -= consume;

            if(state.progress >= 1.0f) {
                state.currentValue = state.targetValue;
                state.active = false;
            }

            if(consume <= 0.0) {
                break;
            }
        }

        outValue = state.currentValue;
        return state.active || !state.queue.empty();
    }

    double timelineBlendEaseWeight(double ease) {
        if(ease == 0.0) {
            return 1.0;
        }
        if(ease > 0.0) {
            return ease + 1.0;
        }
        return 1.0 / (1.0 - ease);
    }

    double activeClipTime(const motion::detail::PlayerRuntime &runtime,
                          const motion::detail::MotionClip *clip) {
        if(clip) {
            if(const auto it = runtime.timelines.find(clip->label);
               it != runtime.timelines.end()) {
                return it->second.currentTime;
            }
        }

        for(const auto &label : runtime.playingTimelineLabels) {
            if(const auto it = runtime.timelines.find(label);
               it != runtime.timelines.end()) {
                return it->second.currentTime;
            }
        }
        return 0.0;
    }

} // anonymous namespace

namespace motion {

    void Player::scheduleTimelineControlAnimator(detail::TimelineState &state,
                                                 size_t trackIndex, float value,
                                                 double transition,
                                                 double easeWeight) {
        if(trackIndex >= state.controlTrackAnimators.size()) {
            state.controlTrackAnimators.resize(trackIndex + 1);
        }
        if(trackIndex >= state.controlTrackValues.size()) {
            state.controlTrackValues.resize(trackIndex + 1, 0.0f);
        }

        auto &animator = state.controlTrackAnimators[trackIndex];
        const float targetValue = value;
        if(transition <= 0.0) {
            animator.queue.clear();
            animator.active = false;
            animator.currentValue = targetValue;
            animator.startValue = targetValue;
            animator.targetValue = targetValue;
            animator.progress = 1.0f;
            animator.duration = 0.0f;
            animator.weight = static_cast<float>(easeWeight);
            state.controlTrackValues[trackIndex] = targetValue;
            return;
        }

        animator.queue.push_back(detail::TimelineControlKeyframe{
            targetValue,
            static_cast<float>(transition),
            static_cast<float>(easeWeight),
        });
        if(!animator.active && animator.queue.size() == 1 &&
           animator.progress >= 1.0f) {
            animator.startValue = animator.currentValue;
            animator.targetValue = animator.currentValue;
        }
    }

    void Player::setTimelineBlend(const std::string &label, bool autoStop,
                                  double value, double transition,
                                  double ease) {
        if(!_runtime || label.empty()) {
            return;
        }

        auto timelineIt = _runtime->timelines.find(label);
        if(timelineIt == _runtime->timelines.end()) {
            return;
        }

        auto &state = timelineIt->second;
        state.label = label;
        state.blendAutoStop = autoStop;
        if(detail::isEmoteLikeMotion(*_runtime)) {
            const double tick = _frameTickCount;
            state.controlBlend.set(state.blendRatio, value, tick, transition,
                                   ease);
            state.blendRatio = state.controlBlend.value(tick);
            _emoteDirty = true;
            return;
        }
        const float targetValue = static_cast<float>(value);
        const float easeWeight =
            static_cast<float>(timelineBlendEaseWeight(ease));

        if(transition <= 0.0) {
            state.blendAnimator.queue.clear();
            state.blendAnimator.active = false;
            state.blendAnimator.currentValue = targetValue;
            state.blendAnimator.startValue = targetValue;
            state.blendAnimator.targetValue = targetValue;
            state.blendAnimator.progress = 1.0f;
            state.blendAnimator.duration = 0.0f;
            state.blendAnimator.weight = easeWeight;
            state.blendRatio = value;
            return;
        }

        // A new fade starts from the value in effect right now.
        state.blendAnimator.currentValue = static_cast<float>(state.blendRatio);
        state.blendAnimator.queue.push_back(detail::TimelineControlKeyframe{
            targetValue,
            static_cast<float>(transition),
            easeWeight,
        });
        if(!state.blendAnimator.active &&
           state.blendAnimator.queue.size() == 1 &&
           state.blendAnimator.progress >= 1.0f) {
            state.blendAnimator.startValue = state.blendAnimator.currentValue;
            state.blendAnimator.targetValue = state.blendAnimator.currentValue;
        }
        _emoteDirty = true;
    }

    void Player::stepEmoteVariableAnimators(double frames) {
        for(auto it = _variableAnimators.begin();
            it != _variableAnimators.end();) {
            auto &state = it->second;
            double value = state.currentValue;
            const bool active = stepQueuedAnimator(state, frames, value);
            writeEvalResultValue(it->first, value);
            _emoteDirty = true;
            if(active) {
                ++it;
            } else {
                it = _variableAnimators.erase(it);
            }
        }
    }

    void Player::stepTimelineControlAnimators(double dt) {
        for(const auto &label : _runtime->playingTimelineLabels) {
            const auto timelineIt = _runtime->timelines.find(label);
            if(timelineIt == _runtime->timelines.end()) {
                continue;
            }

            auto &state = timelineIt->second;
            for(size_t trackIndex = 0;
                trackIndex < state.controlTrackAnimators.size(); ++trackIndex) {
                double steppedValue =
                    trackIndex < state.controlTrackValues.size()
                    ? static_cast<double>(state.controlTrackValues[trackIndex])
                    : 0.0;
                const bool stillAnimating = stepQueuedAnimator(
                    state.controlTrackAnimators[trackIndex], dt, steppedValue);
                if(trackIndex >= state.controlTrackValues.size()) {
                    state.controlTrackValues.resize(trackIndex + 1, 0.0f);
                }
                state.controlTrackValues[trackIndex] =
                    static_cast<float>(steppedValue);
                if(stillAnimating) {
                    _emoteDirty = true;
                }
            }
        }
    }

    void Player::stepTimelineBlendAnimators(double dt) {
        for(const auto &label : _runtime->playingTimelineLabels) {
            const auto timelineIt = _runtime->timelines.find(label);
            if(timelineIt == _runtime->timelines.end()) {
                continue;
            }

            auto &state = timelineIt->second;
            double steppedBlend = state.blendRatio;
            const bool stillAnimating =
                stepQueuedAnimator(state.blendAnimator, dt, steppedBlend);
            state.blendRatio = steppedBlend;
            if(stillAnimating) {
                _emoteDirty = true;
            }
        }
    }

    void Player::refreshFixedControllerEvalOutputs() {
        const auto *activeMotion = _runtime->activeMotion.get();
        if(!activeMotion) {
            return;
        }

        for(const auto &binding : activeMotion->fixedControllerOutputs) {
            if(binding.label.empty()) {
                continue;
            }

            double value = 0.0;
            const auto *bucket = controllerAnimatorBucket(binding.type);
            if(bucket != nullptr) {
                if(const auto it = bucket->find(binding.label);
                   it != bucket->end()) {
                    value = static_cast<double>(it->second.currentValue);
                } else if(const auto *state =
                              findControllerAnimatorState(binding.label)) {
                    value = static_cast<double>(state->currentValue);
                } else if(const auto it = _variableValues.find(binding.label);
                          it != _variableValues.end()) {
                    value = it->second;
                } else {
                    value = getVariable(detail::widen(binding.label));
                }
            } else if(const auto it = _variableValues.find(binding.label);
                      it != _variableValues.end()) {
                value = it->second;
            } else {
                value = getVariable(detail::widen(binding.label));
            }

            writeEvalResultValue(binding.label, value);
        }
    }

    void Player::applyClampControls() {
        const auto *activeMotion = _runtime->activeMotion.get();
        if(!activeMotion) {
            return;
        }

        for(const auto &binding : activeMotion->clampControls) {
            if(binding.varLr.empty() || binding.varUd.empty()) {
                continue;
            }

            const double range = binding.maxValue - binding.minValue;
            if(std::abs(range) <= 0.0000001) {
                continue;
            }

            double lrValue = 0.0;
            double udValue = 0.0;
            if(const auto it = _evalResultValues.find(binding.varLr);
               it != _evalResultValues.end()) {
                lrValue = it->second;
            } else if(const auto it = _variableValues.find(binding.varLr);
                      it != _variableValues.end()) {
                lrValue = it->second;
            } else {
                lrValue = getVariable(detail::widen(binding.varLr));
            }

            if(const auto it = _evalResultValues.find(binding.varUd);
               it != _evalResultValues.end()) {
                udValue = it->second;
            } else if(const auto it = _variableValues.find(binding.varUd);
                      it != _variableValues.end()) {
                udValue = it->second;
            } else {
                udValue = getVariable(detail::widen(binding.varUd));
            }

            double lrNorm = ((lrValue - binding.minValue) / range) * 2.0 - 1.0;
            double udNorm = ((udValue - binding.minValue) / range) * 2.0 - 1.0;

            if(lrNorm != 0.0 && udNorm != 0.0) {
                if(binding.type == 1) {
                    const double radius =
                        std::sqrt(lrNorm * lrNorm + udNorm * udNorm);
                    if(radius > 1.0) {
                        const double angle = std::atan2(udNorm, lrNorm);
                        lrNorm = std::cos(angle);
                        udNorm = std::sin(angle);
                    }
                } else {
                    double ratio = std::abs(lrNorm / udNorm);
                    if(ratio > 1.0) {
                        ratio = 1.0 / ratio;
                    }
                    const double invLen = 1.0 / std::sqrt(ratio * ratio + 1.0);
                    const double projX = lrNorm * invLen;
                    const double projY = udNorm * invLen;
                    const double projLen =
                        std::sqrt(projX * projX + projY * projY);
                    if(projLen > 0.0) {
                        const double scale =
                            (1.0 - std::cos(ratio * 1.57079633)) *
                                ((std::sin(projLen * 1.57079633) / projLen) -
                                 1.0) +
                            1.0;
                        lrNorm = projX * scale;
                        udNorm = projY * scale;
                    }
                }
            }

            double lrFinal = binding.minValue + range * (lrNorm + 1.0) * 0.5;
            const double udFinal =
                binding.minValue + range * (udNorm + 1.0) * 0.5;
            if(shouldMirrorEvalLabel(binding.varLr)) {
                lrFinal = -lrFinal;
            }
            // Derived controls stay in the control lane; the base variables
            // must keep whatever the script set.
            writeEvalOutputValue(binding.varLr, lrFinal);
            writeEvalOutputValue(binding.varUd, udFinal);
        }
    }

    void Player::applyEvalResultPostProcess() {
        const auto *activeMotion =
            _runtime ? _runtime->activeMotion.get() : nullptr;
        // Seed with the value produced earlier this frame (script setVariable,
        // controller, instant timeline variable), else the base variable.
        std::unordered_map<std::string, double> outputs;
        const auto baseOrCurrent = [this](const std::string &label) {
            if(const auto it = _evalResultValues.find(label);
               it != _evalResultValues.end()) {
                return it->second;
            }
            return getVariable(detail::widen(label));
        };
        for(auto &entry : _evalResultList) {
            outputs.emplace(entry.label, baseOrCurrent(entry.label));
        }

        if(activeMotion) {
            const bool sampleControls = detail::isEmoteLikeMotion(*_runtime);
            // Rebuild from the base each frame. Blend the main channels
            // first, then add the difference channels so their values cannot
            // accumulate across frames.
            for(int difference = 0; difference < 2; ++difference) {
                for(const auto &timelineLabel :
                    _runtime->playingTimelineLabels) {
                    const auto timelineIt =
                        _runtime->timelines.find(timelineLabel);
                    const auto controlIt =
                        activeMotion->timelineControlByLabel.find(
                            timelineLabel);
                    if(timelineIt == _runtime->timelines.end() ||
                       controlIt ==
                           activeMotion->timelineControlByLabel.end()) {
                        continue;
                    }
                    const auto &state = timelineIt->second;
                    if(static_cast<bool>(state.flags & 2) !=
                       static_cast<bool>(difference)) {
                        continue;
                    }
                    const auto &binding = controlIt->second;
                    const double ratio = state.blendRatio;
                    for(size_t trackIndex = 0;
                        trackIndex < binding.tracks.size(); ++trackIndex) {
                        const auto &track = binding.tracks[trackIndex];
                        double trackValue;
                        if(sampleControls) {
                            const auto value = state.sampleControlTrack(track);
                            if(!value) {
                                continue;
                            }
                            trackValue = *value;
                        } else {
                            if(track.instantVariable || track.frames.empty() ||
                               trackIndex >= state.controlTrackValues.size()) {
                                continue;
                            }
                            trackValue = state.controlTrackValues[trackIndex];
                        }
                        auto it = outputs.find(track.label);
                        if(it == outputs.end()) {
                            it = outputs
                                     .emplace(track.label,
                                              baseOrCurrent(track.label))
                                     .first;
                        }
                        if(difference) {
                            it->second += trackValue * ratio;
                        } else {
                            it->second += (trackValue - it->second) * ratio;
                        }
                    }
                }
            }

            if(sampleControls) {
                auto &labels = _runtime->playingTimelineLabels;
                labels.erase(
                    std::remove_if(
                        labels.begin(), labels.end(),
                        [&](const std::string &label) {
                            const auto bindingIt =
                                activeMotion->timelineControlByLabel.find(
                                    label);
                            if(bindingIt ==
                               activeMotion->timelineControlByLabel.end()) {
                                return false;
                            }
                            const auto timelineIt =
                                _runtime->timelines.find(label);
                            if(timelineIt == _runtime->timelines.end()) {
                                return true;
                            }
                            auto &state = timelineIt->second;
                            const auto &binding = bindingIt->second;
                            const bool finished = !binding.loops() &&
                                binding.lastTime >= 0.0 &&
                                state.currentTime >= binding.lastTime;
                            if(finished && !(state.flags & 2)) {
                                for(const auto &track : binding.tracks) {
                                    if(const auto value =
                                           state.sampleControlTrack(track)) {
                                        auto &base =
                                            _variableValues[track.label];
                                        base +=
                                            (*value - base) * state.blendRatio;
                                    }
                                }
                            }
                            if(!finished &&
                               !(state.blendAutoStop &&
                                 state.controlBlend.done(_frameTickCount))) {
                                return false;
                            }
                            state.playing = false;
                            state.wasPlaying = false;
                            state.controlBlend.reset();
                            state.controlInitialValues.clear();
                            _runtime->pendingEvents.push_back({ 1, label, {} });
                            return true;
                        }),
                    labels.end());
            }
        }

        for(const auto &[label, outputValue] : outputs) {
            double value = outputValue;
            if(shouldMirrorEvalLabel(label)) {
                value = -value;
            }
            writeEvalOutputValue(label, value);
        }

        applyClampControls();

        // mouthControl talkLabel：face_talk 变化时同步到 talk 变量（口型）
        if(activeMotion) {
            double faceTalk = 0.0;
            bool hasFaceTalk = false;
            if(const auto it = _evalResultValues.find("face_talk");
               it != _evalResultValues.end()) {
                faceTalk = it->second;
                hasFaceTalk = true;
            } else if(const auto it = _variableValues.find("face_talk");
                      it != _variableValues.end()) {
                faceTalk = it->second;
                hasFaceTalk = true;
            }
            if(hasFaceTalk) {
                for(const auto &binding :
                    activeMotion->fixedControllerOutputs) {
                    if(binding.type == 6 && binding.role == "talkLabel" &&
                       !binding.label.empty()) {
                        writeEvalResultValue(binding.label, faceTalk);
                    }
                }
            }
        }
    }

    void Player::preProgressPlayingTimelines(
        double dt, std::unordered_map<std::string, double> *prevTimes) {
        if(dt <= 0.0) {
            return;
        }

        const auto *activeMotion = _runtime->activeMotion.get();
        size_t writeIndex = 0;
        for(size_t readIndex = 0;
            readIndex < _runtime->playingTimelineLabels.size(); ++readIndex) {
            const std::string label =
                _runtime->playingTimelineLabels[readIndex];
            const auto it = _runtime->timelines.find(label);
            if(it == _runtime->timelines.end()) {
                continue;
            }

            auto &state = it->second;
            if(prevTimes != nullptr) {
                (*prevTimes)[label] = state.currentTime;
            }

            if(!state.playing) {
                continue;
            }

            state.wasPlaying = true;
            bool keepPlaying = true;

            const detail::TimelineControlBinding *binding = nullptr;
            if(activeMotion) {
                if(const auto controlIt =
                       activeMotion->timelineControlByLabel.find(label);
                   controlIt != activeMotion->timelineControlByLabel.end()) {
                    binding = &controlIt->second;
                }
            }

            if(!binding) {
                state.currentTime += dt;
                if(state.totalFrames > 0.0 &&
                   state.currentTime >= state.totalFrames) {
                    if(!detail::wrapTimelineCurrentTime(state.currentTime,
                                                        state.totalFrames,
                                                        state.loopTime)) {
                        state.playing = false;
                        keepPlaying = false;
                    }
                }
            } else if(detail::isEmoteLikeMotion(*_runtime)) {
                state.currentTime += dt;
                const double begin = binding->loopBegin;
                const double end = binding->loopEnd;
                if(binding->loops()) {
                    if(state.currentTime >= end) {
                        state.currentTime = begin +
                            std::fmod(state.currentTime - begin, end - begin);
                    }
                } else if(binding->lastTime >= 0.0) {
                    state.currentTime =
                        std::min(state.currentTime, binding->lastTime);
                }
                if(state.controlBlend.armed) {
                    state.blendRatio =
                        state.controlBlend.value(_frameTickCount);
                }
            } else {
                const auto stepInternalRoute = [this, &state,
                                                binding](double routeDt) {
                    if(routeDt <= 0.0) {
                        return;
                    }

                    // Only step the blend while a fade is armed. The idle
                    // animator's currentValue starts at 0, so stepping it
                    // unconditionally zeroed the script-given blendRatio
                    // (t20/t22: tick stayed neutral at 30).
                    if(state.blendAnimator.active ||
                       !state.blendAnimator.queue.empty()) {
                        double steppedBlend = state.blendRatio;
                        const bool blendAnimating = stepQueuedAnimator(
                            state.blendAnimator, routeDt, steppedBlend);
                        state.blendRatio = steppedBlend;
                        if(blendAnimating) {
                            _emoteDirty = true;
                        }
                    }

                    if(state.controlTrackValues.size() <
                       binding->tracks.size()) {
                        state.controlTrackValues.resize(binding->tracks.size(),
                                                        0.0f);
                    }
                    if(state.controlTrackAnimators.size() <
                       binding->tracks.size()) {
                        state.controlTrackAnimators.resize(
                            binding->tracks.size());
                    }

                    for(size_t trackIndex = 0;
                        trackIndex < binding->tracks.size(); ++trackIndex) {
                        const auto &track = binding->tracks[trackIndex];
                        if(track.instantVariable || track.frames.empty()) {
                            continue;
                        }

                        double steppedValue = static_cast<double>(
                            state.controlTrackValues[trackIndex]);
                        const bool trackAnimating = stepQueuedAnimator(
                            state.controlTrackAnimators[trackIndex], routeDt,
                            steppedValue);
                        state.controlTrackValues[trackIndex] =
                            static_cast<float>(steppedValue);
                        if(trackAnimating) {
                            _emoteDirty = true;
                        }
                    }
                };

                const double loopBegin = binding->loopBegin;
                const double loopEnd = binding->loopEnd;
                const double lastTime = binding->lastTime >= 0.0
                    ? binding->lastTime
                    : state.totalFrames;

                if(!state.controlInitialized ||
                   state.controlFrameCursor.size() != binding->tracks.size()) {
                    resetTimelineControlState(state, *binding,
                                              std::max(state.currentTime, 0.0));
                }

                if(loopBegin < 0.0) {
                    applyTimelineControlWindow(state, *binding,
                                               state.currentTime + dt, true);
                    stepInternalRoute(dt);

                    const bool blendAnimatorPending =
                        state.blendAnimator.active ||
                        !state.blendAnimator.queue.empty();
                    if(lastTime <= state.currentTime ||
                       (state.blendAutoStop && !blendAnimatorPending)) {
                        state.currentTime = lastTime;
                        state.playing = false;
                        keepPlaying = false;
                    }
                } else if(loopEnd > loopBegin) {
                    double remaining = dt;
                    while(remaining > 0.0 &&
                          state.currentTime + remaining >= loopEnd) {
                        const double currentTime = state.currentTime;
                        const double segment =
                            std::max(loopEnd - currentTime, 0.0);
                        if(segment <= 0.0) {
                            // applyTimelineControlWindow sets currentTime to
                            // loopEnd; without wrapping, remaining never drops.
                            state.currentTime = loopBegin;
                            resetTimelineControlState(state, *binding,
                                                      loopBegin);
                            remaining -= std::min(remaining, 1.0);
                            continue;
                        }
                        applyTimelineControlWindow(state, *binding, loopEnd,
                                                   false);
                        remaining -= segment;
                        state.currentTime = loopBegin;
                        resetTimelineControlState(state, *binding, loopBegin);
                    }
                    applyTimelineControlWindow(
                        state, *binding, state.currentTime + remaining, true);
                    stepInternalRoute(remaining);

                    const bool blendAnimatorPending =
                        state.blendAnimator.active ||
                        !state.blendAnimator.queue.empty();
                    if(state.blendAutoStop && !blendAnimatorPending) {
                        state.playing = false;
                        keepPlaying = false;
                    }
                } else {
                    applyTimelineControlWindow(state, *binding,
                                               state.currentTime + dt, true);
                    stepInternalRoute(dt);

                    const bool blendAnimatorPending =
                        state.blendAnimator.active ||
                        !state.blendAnimator.queue.empty();
                    if(lastTime <= state.currentTime ||
                       (state.blendAutoStop && !blendAnimatorPending)) {
                        state.currentTime = lastTime;
                        state.playing = false;
                        keepPlaying = false;
                    }
                }
            }

            if(!keepPlaying && state.wasPlaying) {
                _runtime->pendingEvents.push_back({ 1, label, {} });
                state.wasPlaying = false;
            }

            // krkrsdl3 updateTimelineControl 在移除已结束的主轨之前，仍用
            // lastTime 采最后一帧并把终值按 blend 写回 base。这里先保留标签
            // 给 applyEvalResultPostProcessLike 做终值采样/写回，再由它移除；
            // 否则 timeline 设过的变量（如 face_cheek 腮红）在结束瞬间弹回
            // base，表现为亮一下又恢复。
            const bool keepForFinalSample = !keepPlaying && binding &&
                detail::isEmoteLikeMotion(*_runtime) && !binding->loops() &&
                binding->lastTime >= 0.0 &&
                state.currentTime >= binding->lastTime;
            if((state.playing && keepPlaying) || keepForFinalSample) {
                _runtime->playingTimelineLabels[writeIndex++] = label;
            }
        }
        _runtime->playingTimelineLabels.resize(writeIndex);
    }

    void Player::resetTimelineControlState(
        detail::TimelineState &state,
        const detail::TimelineControlBinding &binding, double time) {
        state.controlFrameCursor.assign(binding.tracks.size(), -1);
        state.controlTrackValues.assign(binding.tracks.size(), 0.0f);
        state.controlTrackAnimators.assign(binding.tracks.size(), {});
        for(size_t trackIndex = 0; trackIndex < binding.tracks.size();
            ++trackIndex) {
            const auto &track = binding.tracks[trackIndex];
            int cursor = -1;
            for(size_t frameIndex = 0; frameIndex < track.frames.size();
                ++frameIndex) {
                const auto &frame = track.frames[frameIndex];
                if(frame.time <= time) {
                    cursor = static_cast<int>(frameIndex);
                    continue;
                }
                break;
            }
            state.controlFrameCursor[trackIndex] = cursor;

            // Reset samples the active segment, not the track's last key: the
            // reference starts from the frame at/before the query time and
            // ramps from the previous content value over the following
            // interval (emoterunner.cpp:1021-1048 timelineValue). Taking the
            // last non-empty key here skipped loop2's first segment (frame0
            // -5/+10) and flipped the sign (G02).
            if(cursor < 0) {
                continue;
            }
            const auto &frame = track.frames[static_cast<size_t>(cursor)];
            if(frame.isTypeZero) {
                continue;
            }
            float previous = 0.0f;
            for(int i = 0; i < cursor; ++i) {
                const auto &earlier = track.frames[static_cast<size_t>(i)];
                if(!earlier.isTypeZero) {
                    previous = earlier.value;
                }
            }
            state.controlTrackValues[trackIndex] = previous;
            state.controlTrackAnimators[trackIndex].currentValue = previous;

            const size_t nextIndex = static_cast<size_t>(cursor + 1);
            const double transition = nextIndex < track.frames.size()
                ? std::max(track.frames[nextIndex].time - time - 1.0, 0.0)
                : 0.0;
            if(!track.instantVariable) {
                // Both main and difference channels are sampled per frame into
                // the control values; the base variables are never touched by
                // timeline playback (retail updateTimelineControl).
                scheduleTimelineControlAnimator(state, trackIndex, frame.value,
                                                transition, frame.easingWeight);
            } else {
                setVariableResolvedWeight(track.label,
                                          static_cast<double>(frame.value),
                                          transition, frame.easingWeight);
            }
        }
        state.controlInitialized = true;
        state.controlLastAppliedTime = time;
    }

    void Player::applyTimelineControlWindow(
        detail::TimelineState &state,
        const detail::TimelineControlBinding &binding, double targetTime,
        bool inclusiveEnd) {
        if(state.controlFrameCursor.size() != binding.tracks.size()) {
            state.controlFrameCursor.assign(binding.tracks.size(), -1);
        }
        if(state.controlTrackValues.size() < binding.tracks.size()) {
            state.controlTrackValues.resize(binding.tracks.size(), 0.0f);
        }
        if(state.controlTrackAnimators.size() < binding.tracks.size()) {
            state.controlTrackAnimators.resize(binding.tracks.size());
        }

        for(size_t trackIndex = 0; trackIndex < binding.tracks.size();
            ++trackIndex) {
            const auto &track = binding.tracks[trackIndex];
            if(track.label.empty() || track.frames.empty()) {
                continue;
            }
            if((state.flags & 4) != 0 && track.instantVariable) {
                continue;
            }

            int cursor = state.controlFrameCursor[trackIndex];
            const int lastCursor = static_cast<int>(track.frames.size()) - 1;
            if(cursor >= lastCursor) {
                continue;
            }

            while(cursor + 1 < static_cast<int>(track.frames.size())) {
                const auto nextIndex = static_cast<size_t>(cursor + 1);
                const auto &nextFrame = track.frames[nextIndex];
                const bool crossed = inclusiveEnd ? nextFrame.time <= targetTime
                                                  : nextFrame.time < targetTime;
                if(!crossed) {
                    break;
                }

                if(!nextFrame.isTypeZero &&
                   nextIndex + 1 < track.frames.size()) {
                    const auto &followingFrame = track.frames[nextIndex + 1];
                    const double transition =
                        std::max(followingFrame.time - targetTime - 1.0, 0.0);
                    if(!track.instantVariable) {
                        scheduleTimelineControlAnimator(
                            state, trackIndex, nextFrame.value, transition,
                            nextFrame.easingWeight);
                    } else {
                        setVariableResolvedWeight(
                            track.label, static_cast<double>(nextFrame.value),
                            transition, nextFrame.easingWeight);
                    }
                }

                cursor = static_cast<int>(nextIndex);
            }

            state.controlFrameCursor[trackIndex] = cursor;
        }

        state.currentTime = targetTime;
        state.controlLastAppliedTime = targetTime;
    }

    void Player::applyTimelineControlFrameCrossing(
        const std::unordered_map<std::string, double> &prevTimes) {
        const auto *activeMotion = _runtime->activeMotion.get();
        if(!activeMotion) {
            return;
        }

        for(const auto &label : _runtime->playingTimelineLabels) {
            const auto timelineIt = _runtime->timelines.find(label);
            const auto controlIt =
                activeMotion->timelineControlByLabel.find(label);
            if(timelineIt == _runtime->timelines.end() ||
               controlIt == activeMotion->timelineControlByLabel.end()) {
                continue;
            }

            auto &state = timelineIt->second;
            const auto &binding = controlIt->second;
            const auto prevIt = prevTimes.find(label);
            const double prevTime =
                prevIt != prevTimes.end() ? prevIt->second : state.currentTime;
            const bool rewound = !state.controlInitialized ||
                state.currentTime < prevTime ||
                state.controlFrameCursor.size() != binding.tracks.size();
            if(rewound) {
                // Aligned to sub_671A50: re-seek per-track cursors using the
                // timeline time before the current crossing scan.
                resetTimelineControlState(state, binding,
                                          std::max(prevTime, 0.0));
            }

            for(size_t trackIndex = 0; trackIndex < binding.tracks.size();
                ++trackIndex) {
                const auto &track = binding.tracks[trackIndex];
                if(track.label.empty() || track.frames.empty()) {
                    continue;
                }
                int cursor = trackIndex < state.controlFrameCursor.size()
                    ? state.controlFrameCursor[trackIndex]
                    : -1;
                size_t nextIndex =
                    cursor >= 0 ? static_cast<size_t>(cursor + 1) : 0;
                while(nextIndex < track.frames.size() &&
                      track.frames[nextIndex].time <= state.currentTime) {
                    const auto &frame = track.frames[nextIndex];
                    if(!frame.isTypeZero) {
                        if(track.instantVariable) {
                            setVariableResolvedWeight(
                                track.label, static_cast<double>(frame.value),
                                frame.time, frame.easingWeight);
                        } else {
                            scheduleTimelineControlAnimator(
                                state, trackIndex, frame.value, frame.time,
                                frame.easingWeight);
                        }
                    }
                    cursor = static_cast<int>(nextIndex);
                    ++nextIndex;
                }

                if(trackIndex >= state.controlFrameCursor.size()) {
                    state.controlFrameCursor.resize(trackIndex + 1, -1);
                }
                state.controlFrameCursor[trackIndex] = cursor;
            }

            state.controlLastAppliedTime = state.currentTime;
        }
    }

    void Player::applyEyeBlink() {
        const auto *activeMotion = _runtime->activeMotion.get();
        if(!activeMotion || activeMotion->eyeBlinkControls.empty()) {
            return;
        }
        if(_eyeBlinkStates.size() != activeMotion->eyeBlinkControls.size()) {
            _eyeBlinkStates.assign(activeMotion->eyeBlinkControls.size(), {});
        }

        for(size_t i = 0; i < activeMotion->eyeBlinkControls.size(); ++i) {
            const auto &binding = activeMotion->eyeBlinkControls[i];
            double value = 0.0;
            if(const auto it = _evalResultValues.find(binding.label);
               it != _evalResultValues.end()) {
                value = it->second;
            } else {
                value = getVariable(detail::widen(binding.label));
            }

            const double unit = random("blink");
            const bool wasBlinking = _eyeBlinkStates[i].blinking;
            const bool changed =
                detail::advanceEyeBlink(binding.blink, _eyeBlinkStates[i],
                                        _frameTickCount, unit, value);
            if(!wasBlinking && _eyeBlinkStates[i].blinking) {
                G_PluginLog.debug("eye blink: label={} tick={:.2f}",
                                  binding.label, _frameTickCount);
            }
            if(!changed) {
                continue;
            }
            writeEvalOutputValue(binding.label, value);
            _emoteDirty = true;
        }
    }

    // Mirrors the reference's per-tick sampling of coordX/coordY/scale/scaleY/
    // rotation (emoteplayerclass.cpp:840-844). Values keep being written after
    // the tween finishes, but the inequality guards stop them from marking the
    // root dirty, so an expired tween costs only a few comparisons.
    void Player::applyTransformTweens() {
        if(!_runtime || _runtime->nodes.empty()) {
            return;
        }
        auto &root = _runtime->nodes[0];
        const double tick = _frameTickCount;
        bool changed = false;

        if(_coordTweenX.armed || _coordTweenY.armed) {
            const double x =
                _coordTweenX.armed ? _coordTweenX.value(tick) : root.delta.posX;
            const double y =
                _coordTweenY.armed ? _coordTweenY.value(tick) : root.delta.posY;
            if(root.delta.posX != x || root.delta.posY != y) {
                root.delta.posX = x;
                root.delta.posY = y;
                _pendingRootX = x;
                _pendingRootY = y;
                _hasPendingRootPos = true;
                changed = true;
            }
        }

        if(_scaleTweenX.armed || _scaleTweenY.armed) {
            const double sx = _scaleTweenX.armed ? _scaleTweenX.value(tick)
                                                 : root.delta.scaleX;
            const double sy = _scaleTweenY.armed ? _scaleTweenY.value(tick)
                                                 : root.delta.scaleY;
            if(root.delta.scaleX != sx || root.delta.scaleY != sy) {
                root.delta.scaleX = sx;
                root.delta.scaleY = sy;
                changed = true;
            }
        }

        if(_rotTween.armed) {
            // The tween runs in degrees (setRotate converts at the script
            // boundary); `_rotateAngle` mirrors it in radians for physics and
            // getAngleRad() (emoteplayerclass.cpp:842-868 keeps currAngle in
            // degrees and feeds radians to physics).
            const double angleDegrees = _rotTween.value(tick);
            _rotateAngle = angleDegrees * 3.14159265358979323846 / 180.0;
            _emoteRotState.value = _rotateAngle;
            if(root.delta.angle != angleDegrees) {
                root.delta.angle = angleDegrees;
                changed = true;
            }
        }

        if(changed) {
            root.delta.dirty = true;
            _emoteDirty = true;
        }
    }

    void Player::resetTransformTweens() {
        _coordTweenX.reset();
        _coordTweenY.reset();
        _scaleTweenX.reset();
        _scaleTweenY.reset();
        _rotTween.reset();
    }

    bool Player::hasActiveTransformTweens() const {
        const double tick = _frameTickCount;
        const auto active = [tick](const detail::EmoteTween &tween) {
            return tween.armed && !tween.done(tick);
        };
        return active(_coordTweenX) || active(_coordTweenY) ||
            active(_scaleTweenX) || active(_scaleTweenY) || active(_rotTween);
    }

    void Player::updateSwingPhysics(double frames) {
        krkr::frame_stats::MotionCallGuard statsGuard(
            krkr::frame_stats::MotionCallKind::UpdateSwingPhysics, this);
        detail::MotionPhaseGuard phaseGuard("advance.physics");
        const auto *activeMotion =
            _runtime ? _runtime->activeMotion.get() : nullptr;
        if(!activeMotion) {
            return;
        }
        if(activeMotion != _physicsMotion && !_physicsRulesFromScript) {
            _physics.reset(activeMotion->bustRules, activeMotion->hairRules,
                           activeMotion->partsRules);
            if(_runtime)
                ++_runtime->evaluationGeneration.physicsRules;
            _physicsMotion = activeMotion;
        }
        if(_physics.empty()) {
            return;
        }
        if(_runtime->nodes.empty() || _physicsDisabled) {
            return;
        }

        // Reference feeds the per-part scales, the root rotation and the outer
        // forces into the integrators before stepping (emoteplayerclass.cpp:
        // 845-870). `_rotateAngle` holds the root rotation in radians, which is
        // exactly what physics.rotation expects; node accumulated angles are
        // degrees and are not read here.
        _physics.bustScale = _bustScale;
        _physics.hairScale = _hairScale;
        _physics.partsScale = _partsScale;
        _physics.rotation = _rotateAngle;
        _physics.bustForce = { _bustOuterForce.active ? _bustOuterForce.x : 0.0,
                               _bustOuterForce.active ? _bustOuterForce.y : 0.0,
                               0.0 };
        _physics.hairForce = { _hairOuterForce.active ? _hairOuterForce.x : 0.0,
                               _hairOuterForce.active ? _hairOuterForce.y : 0.0,
                               0.0 };
        _physics.partsForce = {
            _partsOuterForce.active ? _partsOuterForce.x : 0.0,
            _partsOuterForce.active ? _partsOuterForce.y : 0.0, 0.0
        };

        // Physics reads the layer the anchored controller hangs from; the
        // accumulated transform is the one the render pass just produced.
        _physics.beginAnchors();
        // The controllers hang from labelled nodes such as center_bust /
        // center_fronthair, and those live inside the body sub-motions, i.e.
        // in child players (type=3 nodes), not in this player's own tree.
        // The reference keeps sub-motions inline (emoterunner.cpp:632
        // currentMtnRef->progress(tick + offset)) so its anchor pass sees
        // every level. Sample the child trees too, otherwise no anchor is ever
        // available and the swing integrators are skipped, leaving body_UD /
        // body_LR / hair_* at their defaults.
        // Explicit pre-order DFS: sample the Player's own anchors first, then
        // its motion children in node order. Pushing children in reverse keeps
        // the original depth-first "last writer wins" label order without
        // recursing through Player::sampleAnchors.
        std::vector<const Player *> pendingAnchorPlayers;
        pendingAnchorPlayers.push_back(this);
        while(!pendingAnchorPlayers.empty()) {
            const Player *player = pendingAnchorPlayers.back();
            pendingAnchorPlayers.pop_back();
            if(!player || !player->_runtime) {
                continue;
            }
            krkr::frame_stats::MotionCallGuard anchorGuard(
                krkr::frame_stats::MotionCallKind::AnchorSample, player);
            if(_physics.anchorBaseLayers().empty()) {
                continue;
            }
            const auto &anchorCache =
                player->_runtime->ensurePhysicsAnchorCache(_physics);
            for(const auto &hit : anchorCache.hits) {
                const auto &label =
                    anchorCache.labels[static_cast<size_t>(hit.ruleIndex)];
                const int index = hit.nodeIndex;
                const auto &node =
                    player->_runtime->nodes[static_cast<size_t>(index)];
                // krkrsdl3 emoteengine::recordPhysicsAnchor 用
                // evaluateSurfaceChain(renderMethod, 0.5, 0.5) 采样节点曲面
                // 中心，而不是节点 translation (accumulated.pos)。对带 bp 的
                // 网格节点，中心还要经过 Bezier patch；对普通四边形则取四个
                // 顶点中心。直接用 translation 会把锚点偏到 origin/父级
                // 旋转之前的位置，导致头发/胸部摆动相位和幅度漂移。
                double ax = node.accumulated.posX;
                double ay = node.accumulated.posY;
                const auto &v = node.vertices;
                if(node.surfaceGeometryValid) {
                    // 精确 sdl3 物理采样：evaluateSurfaceChain(chain,0.5,0.5)
                    // 的模型空间中心（根节点按 1/modelScale 归一化，不受展示
                    // 用 setScale 缩放影响）。
                    ax = node.surfaceAnchorX;
                    ay = node.surfaceAnchorY;
                } else if(v[0] != 0.0f || v[1] != 0.0f || v[2] != 0.0f ||
                          v[3] != 0.0f || node.accumulated.m11 != 0.0) {
                    ax =
                        (static_cast<double>(v[0]) + v[2] + v[4] + v[6]) * 0.25;
                    ay =
                        (static_cast<double>(v[1]) + v[3] + v[5] + v[7]) * 0.25;
                }
                if(!node.surfaceGeometryValid && node.meshType == 1 &&
                   node.meshDivX >= 2 && node.meshDivY >= 2 &&
                   node.meshControlPoints.size() >=
                       static_cast<size_t>(node.meshDivX * node.meshDivY * 2)) {
                    const double fx = 0.5 * (node.meshDivX - 1);
                    const double fy = 0.5 * (node.meshDivY - 1);
                    const int x0 = static_cast<int>(std::floor(fx));
                    const int y0 = static_cast<int>(std::floor(fy));
                    const int x1 = std::min(x0 + 1, node.meshDivX - 1);
                    const int y1 = std::min(y0 + 1, node.meshDivY - 1);
                    const double tx = fx - x0;
                    const double ty = fy - y0;
                    auto gridPoint = [&](int gx, int gy) {
                        const size_t o =
                            (static_cast<size_t>(gy) * node.meshDivX +
                             static_cast<size_t>(gx)) *
                            2;
                        return std::pair<double, double>{
                            node.meshControlPoints[o],
                            node.meshControlPoints[o + 1]
                        };
                    };
                    const auto p00 = gridPoint(x0, y0);
                    const auto p10 = gridPoint(x1, y0);
                    const auto p01 = gridPoint(x0, y1);
                    const auto p11 = gridPoint(x1, y1);
                    const double topX =
                        p00.first + (p10.first - p00.first) * tx;
                    const double topY =
                        p00.second + (p10.second - p00.second) * tx;
                    const double botX =
                        p01.first + (p11.first - p01.first) * tx;
                    const double botY =
                        p01.second + (p11.second - p01.second) * tx;
                    ax = topX + (botX - topX) * ty;
                    ay = topY + (botY - topY) * ty;
                }
                _physics.setAnchor(label, { ax, ay, 0.0 });
            }
            const auto &indices = player->_runtime->motionSubNodeIndices;
            for(auto it = indices.rbegin(); it != indices.rend(); ++it) {
                const int index = *it;
                if(index < 0 ||
                   static_cast<size_t>(index) >=
                       player->_runtime->nodes.size()) {
                    continue;
                }
                const auto &childNode =
                    player->_runtime->nodes[static_cast<size_t>(index)];
                if(auto *child = childNode.getChildPlayer()) {
                    pendingAnchorPlayers.push_back(child);
                }
            }
        }

        _physics.update(frames, [this](const std::string &label, double value) {
            if(label.empty()) {
                return;
            }
            // krkrsdl3 updatePhysics 只写 controlVariables；摆动输出不能
            // 写回 base，否则下一帧 timeline 混合/脚本 getVariable 会累积漂移。
            writeEvalOutputValue(label, value);
            _emoteDirty = true;
        });
    }

    void Player::skip() {
        // Reference: coordX/coordY/rotation/scale durations and every force
        // tween are zeroed, then the controls skip to their end. Zeroing the
        // queued keyframe durations is the same statement for our animators.
        const auto collapse = [](auto &bucket) {
            for(auto &entry : bucket) {
                auto &state = entry.second;
                for(auto &keyframe : state.queue) {
                    keyframe.duration = 0.0f;
                }
                state.duration = 0.0f;
            }
        };
        collapse(_variableAnimators);
        collapse(_type4ControllerAnimators);
        collapse(_type5ControllerAnimators);
        collapse(_type6ControllerAnimators);
        collapse(_type7ControllerAnimators);
        collapse(_type8ControllerAnimators);
        // Reference zeroes coordX/coordY/rotation/scale/scaleY durations too
        // (emoteplayerclass.cpp:1137-1139); with a zero duration the next
        // sample lands on the target.
        _coordTweenX.duration = 0.0;
        _coordTweenY.duration = 0.0;
        _scaleTweenX.duration = 0.0;
        _scaleTweenY.duration = 0.0;
        _rotTween.duration = 0.0;
        if(detail::isEmoteLikeMotion(*_runtime)) {
            for(const auto &[label, state] : _variableAnimators) {
                writeEvalResultValue(label, state.targetValue);
            }
            _variableAnimators.clear();
            for(const auto &label : _runtime->playingTimelineLabels) {
                if(auto it = _runtime->timelines.find(label);
                   it != _runtime->timelines.end() &&
                   it->second.controlBlend.armed) {
                    auto &state = it->second;
                    state.controlBlend.duration = 0.0;
                    state.blendRatio = state.controlBlend.to;
                }
            }
            advanceEmoteFrame(0.0, nullptr);
        }
        _emoteDirty = true;
    }

    void Player::frameProgress(double dt) {
        krkr::frame_stats::MotionCallGuard recursionGuard(
            krkr::frame_stats::MotionCallKind::FrameProgress, this);
        detail::MotionPhaseGuard phaseGuard("frameProgress");
        if(auto *stats = krkr::frame_stats::current) {
            ++stats->frameProgress;
            if(_parentPlayer) {
                ++stats->childProgress;
                if(dt == 0.0)
                    ++stats->zeroChildProgress;
            }
        }
        if(_stopped) {
            return;
        }
        // Aligned to libkrkr2.so Player_progress_inner (0x6C106C):
        // _speed is a bool flag (play/pause). When false, skip progress
        // entirely.
        if(!_speed) {
            return;
        }
        const double actualDelta = dt;
        _frameLastTime = actualDelta;

        _evalResultValues.clear();

        // Aligned to Player_progress_inner (0x6C106C): player+480 is a
        // one-shot first-frame gate. While it is set, progress records the
        // incoming delta but does not advance player+1120/player+456.
        if(_queuing) {
            _allplaying = !_runtime->playingTimelineLabels.empty();
            _syncActive = _syncWaiting && _allplaying;
            return;
        }

        _frameLoopTime += actualDelta;
        _loopTime += actualDelta;
        _frameTickCount += actualDelta;
        applyTransformTweens();

        // Aligned to Player_preProgress (0x671764): timeline advancement
        // happens before controller stepping inside Player_progress.
        std::unordered_map<std::string, double> prevTimes;
        preProgressPlayingTimelines(actualDelta, &prevTimes);
        if(actualDelta > 0.0) {
            stepEmoteVariableAnimators(actualDelta);
        }

        double remainingControllerStep = actualDelta;
        const auto stepControllerBucket = [this](auto &bucket,
                                                 double controllerDt) {
            for(auto &[label, state] : bucket) {
                double steppedValue = state.currentValue;
                const bool stillAnimating =
                    stepQueuedAnimator(state, controllerDt, steppedValue);
                writeEvalResultValue(label, steppedValue);
                if(stillAnimating) {
                    _emoteDirty = true;
                }
            }
        };
        while(remainingControllerStep > 0.0) {
            const double controllerDt = std::min(remainingControllerStep, 1.1);
            // Aligned to 0x67D01C container order: type4 -> type5 -> type6
            // -> type8 -> type7, then generic eval animators.
            stepControllerBucket(_type4ControllerAnimators, controllerDt);
            stepControllerBucket(_type5ControllerAnimators, controllerDt);
            stepControllerBucket(_type6ControllerAnimators, controllerDt);
            stepControllerBucket(_type8ControllerAnimators, controllerDt);
            stepControllerBucket(_type7ControllerAnimators, controllerDt);
            refreshFixedControllerEvalOutputs();
            remainingControllerStep -= controllerDt;
        }

        applyEvalResultPostProcess();

        // Reference order: controllers advance first, then updateEyeControl
        // rewrites the eye variables the layers read later in this frame.
        applyEyeBlink();

        // Camera velocity/friction moved to updateLayers pre-loop
        // (0x6BB360..0x6BB42C)

        // Inference from libkrkr2.so Player_progress_inner (0x6C106C):
        // player+456 is the selected clip/timeline eval time consumed by
        // Player_updateLayers (0x6BB33C), not an arbitrary primary-label entry.
        _clampedEvalTime = activeClipTime(*_runtime, selectActiveClip());

        // Scan PSB layers for action/sync events crossed this frame
        // Aligned to libkrkr2.so: updateLayers queues events during evaluation
        if(_runtime->activeMotion && actualDelta > 0) {
            for(const auto &[name, prev] : prevTimes) {
                const auto stateIt = _runtime->timelines.find(name);
                if(stateIt == _runtime->timelines.end()) {
                    continue;
                }
                if(stateIt->second.currentTime > prev) {
                    detail::scanLayerActions(*_runtime->activeMotion, prev,
                                             stateIt->second.currentTime,
                                             _runtime->pendingEvents);
                }
            }
        }

        _allplaying = !_runtime->playingTimelineLabels.empty();
        _syncActive = _syncWaiting && _allplaying;
    }

    void Player::dispatchPendingMotionEvents(iTJSDispatch2 *objthis) {
        if(!_runtime || _runtime->pendingEvents.empty() || !objthis) {
            return;
        }
        for(const auto &ev : _runtime->pendingEvents) {
            try {
                if(ev.type == 0) {
                    tTJSVariant p1(detail::widen(ev.param1));
                    tTJSVariant p2(detail::widen(ev.param2));
                    tTJSVariant *args[] = { &p1, &p2 };
                    objthis->FuncCall(0, TJS_W("onAction"), nullptr, nullptr, 2,
                                      args, objthis);
                } else if(ev.type == 1) {
                    objthis->FuncCall(0, TJS_W("onSync"), nullptr, nullptr, 0,
                                      nullptr, objthis);
                }
            } catch(...) {
            }
        }
        _runtime->pendingEvents.clear();
    }

    void Player::ensureMotionEvaluationPlan() {
        if(!_runtime) {
            return;
        }
        struct Item {
            const Player *player = nullptr;
            int parentEntry = -1;
            int depth = 0;
            int edge = 0;
        };
        std::vector<detail::MotionEvaluationPlanEntry> entries;
        std::vector<Item> stack;
        stack.push_back({ this, -1, 0, 0 });
        std::uint64_t shape = 1469598103934665603ull;
        std::uint64_t resourceStamp = 1469598103934665603ull;
        std::uint64_t physicsStamp = 1469598103934665603ull;
        const auto mix = [](std::uint64_t &hash, std::uint64_t value) {
            hash ^= value;
            hash *= 1099511628211ull;
        };
        while(!stack.empty()) {
            const Item item = stack.back();
            stack.pop_back();
            if(!item.player || !item.player->_runtime) {
                continue;
            }
            const int entryIndex = static_cast<int>(entries.size());
            entries.push_back({ item.player->_runtime->debugPlayerId,
                                item.parentEntry, item.depth, item.edge });
            mix(shape, item.player->_runtime->debugPlayerId);
            mix(shape, static_cast<std::uint64_t>(item.parentEntry + 1));
            mix(shape, static_cast<std::uint64_t>(item.depth));
            mix(shape, static_cast<std::uint64_t>(item.edge));
            mix(shape, detail::playerTreeShape(*item.player->_runtime));
            mix(resourceStamp,
                item.player->_runtime->evaluationGeneration.resource);
            mix(physicsStamp,
                item.player->_runtime->evaluationGeneration.physicsRules);
            std::vector<Item> children;
            for(const auto &node : item.player->_runtime->nodes) {
                if(node.nodeType == 3) {
                    if(auto *child = node.getChildPlayer()) {
                        children.push_back(
                            { child, entryIndex, item.depth + 1, 1 });
                    }
                } else if(node.nodeType == 4) {
                    const int count = node.getParticleCount();
                    for(int i = 0; i < count; ++i) {
                        if(auto *child = node.getParticleChild(i)) {
                            children.push_back(
                                { child, entryIndex, item.depth + 1, 2 });
                        }
                    }
                }
            }
            for(auto it = children.rbegin(); it != children.rend(); ++it) {
                stack.push_back(*it);
            }
        }
        auto &plan = _runtime->evaluationPlan;
        auto *stats = krkr::frame_stats::current;
        if(!plan) {
            plan = std::make_shared<detail::MotionEvaluationPlan>();
            plan->entries = std::move(entries);
            plan->shape = shape;
            plan->resourceStamp = resourceStamp;
            plan->physicsStamp = physicsStamp;
            plan->generation = _runtime->evaluationGeneration;
            if(stats)
                ++stats->planBuilds;
            return;
        }
        if(plan->shape != shape) {
            plan->entries = std::move(entries);
            plan->shape = shape;
            plan->resourceStamp = resourceStamp;
            plan->physicsStamp = physicsStamp;
            plan->generation = _runtime->evaluationGeneration;
            if(stats) {
                ++stats->planBuilds;
                ++stats->planTopologyRebuilds;
            }
            return;
        }
        if(stats)
            ++stats->planHits;
        if(plan->resourceStamp != resourceStamp) {
            plan->resourceStamp = resourceStamp;
            if(stats)
                ++stats->planResourceRebinds;
        }
        if(plan->physicsStamp != physicsStamp) {
            plan->physicsStamp = physicsStamp;
            if(stats)
                ++stats->planRuleUpdates;
        }
    }

    void Player::advanceEmoteFrame(double deltaMs, iTJSDispatch2 *objthis) {
        krkr::frame_stats::MotionCallGuard recursionGuard(
            krkr::frame_stats::MotionCallKind::AdvanceEmoteFrame, this);
        detail::MotionPhaseGuard phaseGuard("advance.prelude");
        ensureMotionLoaded();
        if(!_runtime || _stopped) {
            return;
        }
        ensureMotionEvaluationPlan();

        auto &dump = detail::MotionStateDump::instance();
        const int dumpFrame = dump.nextFrame();
        if(dump.enabled()) {
            dump.call("Player.progress", dumpFrame, std::string(),
                      fmt::format("[[\"Real\",{:.6g}]]", deltaMs));
        }

        _runtime->pendingEvents.clear();
        if(!std::isfinite(deltaMs) || deltaMs < 0.0 || deltaMs > 60000.0) {
            deltaMs = 0.0;
        }

        const double dtFrames = deltaMs * kMotionFramesPerMillisecond;
        _frameLastTime = dtFrames;
        // Same per-frame store reset as the non-emote path: labels not written
        // this frame must not be mistaken for a fresh control value.
        _evalResultValues.clear();

        // sdl3: clockPassed += mstime/speedRatio（仅 _playing）；立绘树固定
        // progress(0)。
        if(_speed && dtFrames > 0.0) {
            _frameLoopTime += dtFrames;
            _loopTime += dtFrames;
            _frameTickCount += dtFrames;
            if(_clipPlaying) {
                _clipClock += dtFrames;
                if(_cachedTotalFrames > 0.0 &&
                   _clipClock > _cachedTotalFrames) {
                    _clipPlaying = false;
                }
            }
            preProgressPlayingTimelines(dtFrames, nullptr);

            stepEmoteVariableAnimators(dtFrames);

            // Same bucketed controller stepping as frameProgress(): timeline
            // controls and setVariable() transitions live in these buckets and
            // the emote branch used to skip them, so every transition stayed on
            // its first value.
            double remainingControllerStep = dtFrames;
            const auto stepControllerBucket = [this](auto &bucket,
                                                     double controllerDt) {
                for(auto &[label, state] : bucket) {
                    double steppedValue = state.currentValue;
                    const bool stillAnimating =
                        stepQueuedAnimator(state, controllerDt, steppedValue);
                    writeEvalResultValue(label, steppedValue);
                    if(stillAnimating) {
                        _emoteDirty = true;
                    }
                }
            };
            while(remainingControllerStep > 0.0) {
                const double controllerDt =
                    std::min(remainingControllerStep, 1.1);
                stepControllerBucket(_type4ControllerAnimators, controllerDt);
                stepControllerBucket(_type5ControllerAnimators, controllerDt);
                stepControllerBucket(_type6ControllerAnimators, controllerDt);
                stepControllerBucket(_type8ControllerAnimators, controllerDt);
                stepControllerBucket(_type7ControllerAnimators, controllerDt);
                refreshFixedControllerEvalOutputs();
                remainingControllerStep -= controllerDt;
            }
        }
        // progress(0) 也须 face_talk→talk 与 clamp；否则口型 parameter 不刷新。
        applyEvalResultPostProcess();
        // Blink rewrites the eye variables, so parameters must be re-synced
        // before the layer evaluation below.
        applyEyeBlink();
        syncParameterEntriesFromVariables();

        if(_queuing) {
            _allplaying = !_runtime->playingTimelineLabels.empty();
            _syncActive = _syncWaiting && _allplaying;
        }

        // 参考 prepareFrame: tick = _varList.empty() ? clockPassed : 0。
        // 无 variableList 的 emote PSB 仍须推进 body 时间轴。
        _clampedEvalTime =
            detail::emoteUsesVariableTimeline(*_runtime) ? 0.0 : _clipClock;
        if(!_runtime->nodes.empty()) {
            // Script setCoord/setScale/setRotate transitions feed the layer
            // evaluation below, same as the reference's updateTransMat before
            // its render pass.
            applyTransformTweens();
            // Camera integration in the pre-loop has per-pass side effects.
            // Sync the motion's rule set here so a rule-less motion is not
            // mistaken for a pending physics update on every frame.
            const auto *motion = _runtime->activeMotion.get();
            if(motion && motion != _physicsMotion && !_physicsRulesFromScript) {
                _physics.reset(motion->bustRules, motion->hairRules,
                               motion->partsRules);
                if(_runtime)
                    ++_runtime->evaluationGeneration.physicsRules;
                _physicsMotion = motion;
            }
            const bool hasPhysics =
                motion && !_physicsDisabled && !_physics.empty();
            const bool hasCamera =
                _cameraVelocityX || _cameraVelocityY || _cameraVelocityZ;
            if(hasPhysics || hasCamera) {
                using krkr::frame_stats::EvaluationPass;
                const EvaluationPass pass = hasPhysics && hasCamera
                    ? EvaluationPass::PhysicsAnchorAndCamera
                    : (hasPhysics ? EvaluationPass::PhysicsAnchor
                                  : EvaluationPass::CameraPrepass);
                auto *savedAnchorPass = _physicsAnchorPass;
                _physicsAnchorPass = hasPhysics ? &_physics : nullptr;
                {
                    krkr::frame_stats::EvaluationPassGuard passGuard(pass);
                    detail::MotionPhaseGuard prepassPhase("advance.prepass");
                    evaluateEmoteLayers();
                }
                _physicsAnchorPass = savedAnchorPass;
                updateSwingPhysics(dtFrames);
                syncParameterEntriesFromVariables();
            }
            {
                krkr::frame_stats::EvaluationPassGuard passGuard(
                    krkr::frame_stats::EvaluationPass::Final);
                detail::MotionPhaseGuard finalPhase("advance.final");
                evaluateEmoteLayers();
            }
        }
        detail::MotionPhaseGuard boundsPhase("advance.bounds");
        calcBounds();
        detail::MotionPhaseGuard eventsPhase("advance.events");
        dispatchPendingMotionEvents(objthis);

        _allplaying = !_runtime->playingTimelineLabels.empty();
        _syncActive = _syncWaiting && _allplaying;

        if(!_parentPlayer) {
            debugDumpChildStateTree();
        }

        if(dump.enabled()) {
            std::string params;
            params = "[";
            bool firstParam = true;
            for(const auto &entry : _runtime->parameterEntries) {
                if(entry.id.empty()) {
                    continue;
                }
                if(!firstParam) {
                    params += ",";
                }
                firstParam = false;
                params += fmt::format("[\"{}\",{:.6g}]", entry.id, entry.value);
            }
            params += "]";

            std::string nodes = "[";
            bool firstNode = true;
            for(size_t i = 0; i < _runtime->nodes.size(); ++i) {
                const auto &node = _runtime->nodes[i];
                if(!firstNode) {
                    nodes += ",";
                }
                firstNode = false;
                nodes +=
                    fmt::format("{{\"i\":{},\"pos\":[{:.6g},{:.6g},{:.6g}],"
                                "\"m\":[{:.6g},{:.6g},{:.6g},{:.6g}]}}",
                                static_cast<int>(i), node.accumulated.posX,
                                node.accumulated.posY, node.accumulated.posZ,
                                node.accumulated.m11, node.accumulated.m12,
                                node.accumulated.m21, node.accumulated.m22);
            }
            nodes += "]";
            dump.ret("Player.progress", dumpFrame, "[\"void\",\"\"]");
            dump.state(dumpFrame, params, nodes);
        }
    }

    void Player::advanceByMilliseconds(double deltaMs) {
        if(_runtime && detail::isEmoteLikeMotion(*_runtime)) {
            advanceEmoteFrame(deltaMs, nullptr);
            return;
        }
        ensureMotionLoaded();
        if(!std::isfinite(deltaMs) || deltaMs < 0 || deltaMs > 60000) {
            deltaMs = 0;
        }

        if(_runtime) {
            _runtime->pendingEvents.clear();
        }
        frameProgress(deltaMs * kMotionFramesPerMillisecond);
        if(_runtime && !_runtime->nodes.empty()) {
            updateLayers();
        }
        calcBounds();
        if(_runtime) {
            _runtime->pendingEvents.clear();
        }
    }

    tjs_error Player::progressCompatMethod(tTJSVariant *result,
                                           tjs_int numparams,
                                           tTJSVariant **param,
                                           iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }

        if(!self->_runtime) {
            return TJS_E_FAIL;
        }

        self->ensureMotionLoaded();

        double delta = 0.0;
        if(numparams > 0 && param[0] && param[0]->Type() != tvtVoid) {
            delta = param[0]->AsReal();
        }
        if(delta < 0 || delta > 60000) {
            delta = 0;
        }

        krkr::frame_stats::Timer progressTimer(
            &krkr::frame_stats::Counters::progress);
        if(auto *stats = krkr::frame_stats::current) {
            ++stats->playerApi;
            stats->progressed.insert(self);
            if(delta > stats->maxDelta)
                stats->maxDelta = delta;
        }
        // e-mote：走 sdl3 参考实现，不用 AI 反编译的 frameProgress+全量 phase3
        // 管线。 必须在 ensureMotionLoaded 之后判定（variableLabels 来自
        // activeMotion）。
        if(detail::isEmoteLikeMotion(*self->_runtime)) {
            self->advanceEmoteFrame(delta, objthis);
            if(result) {
                *result = tTJSVariant(self->getProgressCompat());
            }
            return TJS_S_OK;
        }

        self->_runtime->pendingEvents.clear();
        self->frameProgress(delta * kMotionFramesPerMillisecond);

        if(!self->_runtime->nodes.empty()) {
            self->updateLayers();
        }
        self->calcBounds();

        self->dispatchPendingMotionEvents(objthis);

        if(result) {
            *result = tTJSVariant(self->getProgressCompat());
        }
        return TJS_S_OK;
    }

    namespace {
        template <typename Map>
        std::string debugSortedNumberMap(const Map &values) {
            std::vector<const typename Map::value_type *> ordered;
            ordered.reserve(values.size());
            for(const auto &entry : values) {
                ordered.push_back(&entry);
            }
            std::sort(ordered.begin(), ordered.end(),
                      [](const auto *a, const auto *b) {
                          return a->first < b->first;
                      });
            std::string out = "[";
            bool first = true;
            for(const auto *entry : ordered) {
                if(!first) {
                    out += ",";
                }
                first = false;
                out += fmt::format("[\"{}\",{:.17g}]",
                                   detail::traceEscape(entry->first),
                                   static_cast<double>(entry->second));
            }
            out += "]";
            return out;
        }

        std::string debugFloatVector(const std::vector<float> &values) {
            std::string out = "[";
            for(size_t i = 0; i < values.size(); ++i) {
                if(i) {
                    out += ",";
                }
                out += fmt::format("{:.9g}", values[i]);
            }
            out += "]";
            return out;
        }

        std::string debugIntVector(const std::vector<int> &values) {
            std::string out = "[";
            for(size_t i = 0; i < values.size(); ++i) {
                if(i) {
                    out += ",";
                }
                out += std::to_string(values[i]);
            }
            out += "]";
            return out;
        }

        std::string
        debugAnimator(const detail::TimelineControlAnimatorState &state) {
            return fmt::format(
                "{{\"active\":{},\"current\":{:.9g},\"start\":{:.9g},"
                "\"target\":{:.9g},\"progress\":{:.9g},\"duration\":{:.9g},"
                "\"weight\":{:.9g},\"queue\":{}}}",
                state.active ? 1 : 0, state.currentValue, state.startValue,
                state.targetValue, state.progress, state.duration, state.weight,
                state.queue.size());
        }
    } // namespace

    void Player::debugDumpChildStateTree() {
        auto &dump = detail::MotionChildStateDump::instance();
        if(!dump.enabledAt(krkr::frame_stats::engineFrame)) {
            return;
        }
        struct Entry {
            const Player *player;
            int depth;
        };
        std::vector<Entry> stack;
        stack.push_back({ this, 0 });
        std::unordered_set<const Player *> visited;
        while(!stack.empty()) {
            const auto entry = stack.back();
            stack.pop_back();
            if(!entry.player || !visited.insert(entry.player).second) {
                continue;
            }
            std::string out;
            entry.player->debugAppendEvaluationState(out, entry.depth);
            dump.line(out);
            if(!entry.player->_runtime) {
                continue;
            }
            std::vector<Entry> children;
            for(const auto &node : entry.player->_runtime->nodes) {
                if(node.nodeType == 3) {
                    if(auto *child = node.getChildPlayer()) {
                        children.push_back({ child, entry.depth + 1 });
                    }
                } else if(node.nodeType == 4) {
                    const int count = node.getParticleCount();
                    for(int i = 0; i < count; ++i) {
                        if(auto *child = node.getParticleChild(i)) {
                            if(child != entry.player) {
                                children.push_back({ child, entry.depth + 1 });
                            }
                        }
                    }
                }
            }
            for(auto it = children.rbegin(); it != children.rend(); ++it) {
                stack.push_back(*it);
            }
        }
    }

    void Player::debugAppendEvaluationState(std::string &out, int depth) const {
        using detail::traceEscape;
        const auto *runtime = _runtime.get();
        if(!runtime) {
            out += fmt::format("\"frame\":{},\"player\":0,\"depth\":{}",
                               krkr::frame_stats::engineFrame, depth);
            return;
        }
        const char *motionPath =
            runtime->activeMotion ? runtime->activeMotion->path.c_str() : "";
        out += fmt::format(
            "\"frame\":{},\"player\":{},\"parent\":{},\"depth\":{},"
            "\"motion\":\"{}\",",
            krkr::frame_stats::engineFrame, runtime->debugPlayerId,
            runtime->debugParentPlayerId, depth, traceEscape(motionPath));
        out += fmt::format(
            "\"time\":{{\"tick\":{:.17g},\"last\":{:.17g},"
            "\"frameLoop\":{:.17g},\"loop\":{:.17g},\"clamped\":{:.17g},"
            "\"clipClock\":{:.17g},\"clipPlaying\":{},\"allplaying\":{},"
            "\"speed\":{},\"queuing\":{},\"noUpdateYet\":{},\"dirty\":{},"
            "\"stopped\":{}}},"
            "\"random\":{{\"draws\":{},\"hash\":\"{:016x}\",\"last\":{:.17g}}}"
            ",",
            _frameTickCount, _frameLastTime, _frameLoopTime, _loopTime,
            _clampedEvalTime, _clipClock, _clipPlaying ? 1 : 0,
            _allplaying ? 1 : 0, _speed ? 1 : 0, _queuing ? 1 : 0,
            _noUpdateYet ? 1 : 0, _emoteDirty ? 1 : 0, _stopped ? 1 : 0,
            _debugRandomDraws, _debugRandomHash, _debugRandomLast);
        out += "\"variables\":" + debugSortedNumberMap(_variableValues) + ",";
        out +=
            "\"evalResults\":" + debugSortedNumberMap(_evalResultValues) + ",";
        out += "\"parameters\":[";
        bool first = true;
        for(const auto &entry : runtime->parameterEntries) {
            if(entry.id.empty()) {
                continue;
            }
            if(!first) {
                out += ",";
            }
            first = false;
            out += fmt::format(
                "{{\"id\":\"{}\",\"value\":{:.17g},\"mode\":{},"
                "\"discrete\":{},\"range\":[{:.17g},{:.17g},{:.17g}]}}",
                traceEscape(entry.id), entry.value, entry.mode,
                entry.discretization ? 1 : 0, entry.rangeBegin, entry.rangeEnd,
                entry.rangeScale);
        }
        out += "],";
        std::vector<const detail::TimelineState *> timelines;
        timelines.reserve(runtime->timelines.size());
        for(const auto &[label, state] : runtime->timelines) {
            (void)label;
            timelines.push_back(&state);
        }
        std::sort(
            timelines.begin(), timelines.end(),
            [](const auto *a, const auto *b) { return a->label < b->label; });
        out += "\"playingTimelines\":[";
        for(size_t i = 0; i < runtime->playingTimelineLabels.size(); ++i) {
            if(i) {
                out += ",";
            }
            out += "\"" + traceEscape(runtime->playingTimelineLabels[i]) + "\"";
        }
        out += "],\"timelines\":[";
        for(size_t i = 0; i < timelines.size(); ++i) {
            const auto &state = *timelines[i];
            if(i) {
                out += ",";
            }
            out += fmt::format(
                "{{\"label\":\"{}\",\"playing\":{},\"wasPlaying\":{},"
                "\"currentTime\":{:.17g},\"totalFrames\":{:.17g},"
                "\"blend\":{:.17g},\"flags\":{},\"loop\":{},"
                "\"controlInitialized\":{},\"controlLastApplied\":{:.17g},"
                "\"cursor\":{},\"trackValues\":{},\"blendAnimator\":{},"
                "\"controlBlend\":{{\"armed\":{},\"value\":{:.17g},"
                "\"from\":{:.17g},\"to\":{:.17g},\"start\":{:.17g},"
                "\"duration\":{:.17g}}}}}",
                traceEscape(state.label), state.playing ? 1 : 0,
                state.wasPlaying ? 1 : 0, state.currentTime, state.totalFrames,
                state.blendRatio, state.flags, state.loop ? 1 : 0,
                state.controlInitialized ? 1 : 0, state.controlLastAppliedTime,
                debugIntVector(state.controlFrameCursor),
                debugFloatVector(state.controlTrackValues),
                debugAnimator(state.blendAnimator),
                state.controlBlend.armed ? 1 : 0,
                state.controlBlend.value(_frameTickCount),
                state.controlBlend.from, state.controlBlend.to,
                state.controlBlend.start, state.controlBlend.duration);
        }
        out += "],";
        _physics.appendDebugState(out);
        out += ",";
        out += fmt::format(
            "\"physicsFlags\":{{\"disabled\":{},\"fromScript\":{},"
            "\"anchorPass\":{},\"cameraVelocity\":[{:.17g},{:.17g},{:.17g}],"
            "\"cameraPos\":[{:.17g},{:.17g},{:.17g}],\"cameraAngle\":{:.17g},"
            "\"hasCamera\":{},\"cameraActive\":{}}},\"nodes\":[",
            _physicsDisabled ? 1 : 0, _physicsRulesFromScript ? 1 : 0,
            _physicsAnchorPass != nullptr ? 1 : 0, _cameraVelocityX,
            _cameraVelocityY, _cameraVelocityZ, _cameraPosX, _cameraPosY,
            _cameraPosZ, _cameraAngle, _hasCamera ? 1 : 0,
            _cameraActive ? 1 : 0);
        for(size_t i = 0; i < runtime->nodes.size(); ++i) {
            const auto &node = runtime->nodes[i];
            if(i) {
                out += ",";
            }
            out += fmt::format(
                "{{\"i\":{},\"parent\":{},\"type\":{},\"label\":\"{}\","
                "\"flags\":{},\"deltaDirty\":{},\"accDirty\":{},"
                "\"acc\":{{\"visible\":{},\"active\":{},\"pos\":[{:.17g},{:."
                "17g},{:.17g}],"
                "\"angle\":{:.17g},\"scale\":[{:.17g},{:.17g}],"
                "\"m\":[{:.17g},{:.17g},{:.17g},{:.17g}],\"opacity\":{},"
                "\"blend\":{}}},\"delta\":{{\"visible\":{},\"active\":{},"
                "\"pos\":[{:.17g},{:.17g},{:.17g}],\"angle\":{:.17g},"
                "\"scale\":[{:.17g},{:.17g}]}},"
                "\"surface\":{{\"valid\":{},\"active\":{},\"anchor\":[{:.17g},{"
                ":.17g}],"
                "\"clip\":[{:.17g},{:.17g},{:.17g},{:.17g}]}}}}",
                node.index, node.parentIndex, node.nodeType,
                traceEscape(node.layerName), static_cast<unsigned>(node.flags),
                node.delta.dirty ? 1 : 0, node.accumulated.dirty ? 1 : 0,
                node.accumulated.visible ? 1 : 0,
                node.accumulated.active ? 1 : 0, node.accumulated.posX,
                node.accumulated.posY, node.accumulated.posZ,
                node.accumulated.angle, node.accumulated.scaleX,
                node.accumulated.scaleY, node.accumulated.m11,
                node.accumulated.m12, node.accumulated.m21,
                node.accumulated.m22, node.accumulated.opacity,
                node.accumulated.blendMode, node.delta.visibleOverride ? 1 : 0,
                node.delta.activeOverride ? 1 : 0, node.delta.posX,
                node.delta.posY, node.delta.posZ, node.delta.angle,
                node.delta.scaleX, node.delta.scaleY,
                node.surfaceGeometryValid ? 1 : 0,
                node.surfaceMeshActive ? 1 : 0, node.surfaceAnchorX,
                node.surfaceAnchorY, node.clipW, node.clipH, node.originX,
                node.originY);
        }
        out += "],\"blink\":[";
        const auto *activeMotion = runtime->activeMotion.get();
        for(size_t i = 0; i < _eyeBlinkStates.size(); ++i) {
            const auto &state = _eyeBlinkStates[i];
            if(i) {
                out += ",";
            }
            const std::string label =
                activeMotion && i < activeMotion->eyeBlinkControls.size()
                ? activeMotion->eyeBlinkControls[i].label
                : std::string();
            out += fmt::format(
                "{{\"label\":\"{}\",\"started\":{},\"blinking\":{},"
                "\"lastTick\":{:.17g},\"wait\":{:.17g}}}",
                traceEscape(label), state.started ? 1 : 0,
                state.blinking ? 1 : 0, state.lastTick, state.waitInterval);
        }
        out += "],\"events\":[";
        for(size_t i = 0; i < runtime->pendingEvents.size(); ++i) {
            const auto &event = runtime->pendingEvents[i];
            if(i) {
                out += ",";
            }
            out += fmt::format("{{\"type\":{},\"p1\":\"{}\",\"p2\":\"{}\"}}",
                               event.type, traceEscape(event.param1),
                               traceEscape(event.param2));
        }
        out += "]";
    }

} // namespace motion
