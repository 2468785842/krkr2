// PlayerFrameProgress.cpp — frameProgress timeline/control stepping
// Split from PlayerRender.cpp for maintainability.
//
#include "Krkr2Profile.h"
#include "FrameDiagnostics.h"
#include "MotionChildStateDump.h"
#include "MotionCompute.h"
#include "MotionStateDump.h"
#include "PlayerInternal.h"
#include "ncbind.hpp"

using namespace motion::internal;

namespace {

    bool extendedMotionDump() {
        static const bool enabled = [] {
            const char *value = std::getenv("KRKR2_MOTION_VERIFY");
            return value && std::string(value) == "1";
        }();
        return enabled;
    }

    template <typename AnimatorState>
    bool stepQueuedAnimator(
        AnimatorState &state, double dt, double &outValue,
        std::vector<motion::detail::QueuedSample> *batch = nullptr) {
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

            if(state.progress < 1.0f && batch && consume == remaining) {
                batch->push_back({ state.startValue, state.targetValue,
                                   state.progress, state.weight,
                                   &state.currentValue });
            } else if(state.progress < 1.0f) {
                state.currentValue = motion::detail::sampleQueuedValue(
                    state.startValue, state.targetValue, state.progress,
                    state.weight);
            }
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
        noteEvaluationInput(detail::EvaluationInputKind::Timeline);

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
        // Pointers into animator storage remain valid until the ordered
        // writeback.
        std::vector<detail::QueuedSample> batch;
        for(auto &entry : _variableAnimators) {
            double unused = 0;
            stepQueuedAnimator(entry.second, frames, unused, &batch);
        }
        detail::sampleQueuedBatch(batch.data(), batch.size());
        for(auto it = _variableAnimators.begin();
            it != _variableAnimators.end();) {
            auto &state = it->second;
            const bool active = state.active || !state.queue.empty();
            writeEvalResultValue(it->first, state.currentValue);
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
            std::vector<detail::QueuedSample> batch;
            for(auto &animator : state.controlTrackAnimators) {
                double unused = 0;
                if(stepQueuedAnimator(animator, dt, unused, &batch))
                    _emoteDirty = true;
            }
            detail::sampleQueuedBatch(batch.data(), batch.size());
            if(state.controlTrackValues.size() <
               state.controlTrackAnimators.size())
                state.controlTrackValues.resize(
                    state.controlTrackAnimators.size());
            for(size_t i = 0; i < state.controlTrackAnimators.size(); ++i)
                state.controlTrackValues[i] =
                    state.controlTrackAnimators[i].currentValue;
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
        bool timelineTouched = false;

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
            timelineTouched = true;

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

                    std::vector<detail::QueuedSample> batch;
                    for(size_t i = 0; i < binding->tracks.size(); ++i) {
                        const auto &track = binding->tracks[i];
                        if(track.instantVariable || track.frames.empty())
                            continue;
                        double unused = 0;
                        if(stepQueuedAnimator(state.controlTrackAnimators[i],
                                              routeDt, unused, &batch))
                            _emoteDirty = true;
                    }
                    detail::sampleQueuedBatch(batch.data(), batch.size());
                    for(size_t i = 0; i < binding->tracks.size(); ++i) {
                        const auto &track = binding->tracks[i];
                        if(!track.instantVariable && !track.frames.empty())
                            state.controlTrackValues[i] =
                                state.controlTrackAnimators[i].currentValue;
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
        if(timelineTouched) {
            noteEvaluationInput(detail::EvaluationInputKind::Timeline);
        }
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
        const auto values = detail::sampleTransforms(
            { &_coordTweenX, &_coordTweenY, &_scaleTweenX, &_scaleTweenY,
              &_rotTween },
            tick);
        bool changed = false;

        if(_coordTweenX.armed || _coordTweenY.armed) {
            const double x = _coordTweenX.armed ? values[0] : root.delta.posX;
            const double y = _coordTweenY.armed ? values[1] : root.delta.posY;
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
            const double sx =
                _scaleTweenX.armed ? values[2] : root.delta.scaleX;
            const double sy =
                _scaleTweenY.armed ? values[3] : root.delta.scaleY;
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
            const double angleDegrees = values[4];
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
            noteEvaluationInput(detail::EvaluationInputKind::Transform);
            if(_rotTween.armed) {
                noteEvaluationInput(detail::EvaluationInputKind::Physics);
            }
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

        _physics.update(
            frames,
            [this](const std::string &label, double value) {
                if(label.empty()) {
                    return;
                }
                // krkrsdl3 updatePhysics 只写 controlVariables；摆动输出不能
                // 写回 base，否则下一帧 timeline 混合/脚本 getVariable
                // 会累积漂移。
                writeEvalOutputValue(label, value);
                _emoteDirty = true;
            },
            true);
        noteEvaluationInput(detail::EvaluationInputKind::Physics);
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
        noteEvaluationInput(detail::EvaluationInputKind::Timeline);
        noteEvaluationInput(detail::EvaluationInputKind::Transform);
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
            // Record the attempted callback before script reentry or cleanup.
            if(extendedMotionDump() && (ev.type == 0 || ev.type == 1)) {
                auto &dump = detail::MotionChildStateDump::instance();
                if(dump.enabledAt(krkr::frame_stats::engineFrame)) {
                    dump.line(fmt::format(
                        "\"frame\":{},\"player\":{},\"dispatch\":{},"
                        "\"p1\":\"{}\",\"p2\":\"{}\"",
                        krkr::frame_stats::engineFrame, _runtime->debugPlayerId,
                        ev.type, detail::traceEscape(ev.param1),
                        detail::traceEscape(ev.param2)));
                }
            }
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

    void Player::invalidateEvaluationResult() {
        if(!_runtime) {
            return;
        }
        ++_runtime->resultEpoch;
        _runtime->resultFingerprintValid = false;
        if(_runtime->evaluationResultKind !=
           detail::EvaluationResultKind::Invalid) {
            _runtime->evaluationResultKind =
                detail::EvaluationResultKind::Invalid;
            if(auto *stats = krkr::frame_stats::current) {
                ++stats->resultInvalid;
            }
        }
    }

    void Player::noteEvaluationInput(detail::EvaluationInputKind kind) {
        if(!_runtime || _runtime->evaluationInProgress) {
            // Evaluation-time writes are derived outputs of the current pass;
            // a reentrant script callback is handled by the snapshot/fingerprint
            // boundary below.
            return;
        }
        ++detail::evaluationInputVersion(_runtime->inputVersions, kind);
        if(_runtime->evaluationResultKind !=
           detail::EvaluationResultKind::Invalid) {
            auto &trace = detail::MotionEvaluationTrace::instance();
            if(trace.enabled()) {
                trace.rawEvent("invalidate",
                               fmt::format("\"player\":{},\"previous\":{},"
                                           "\"input\":{},\"phase\":\"{}\"",
                                           _runtime->debugPlayerId,
                                           static_cast<unsigned>(
                                               _runtime->evaluationResultKind),
                                           static_cast<unsigned>(kind),
                                           detail::currentMotionPhase()));
            }
        }
        invalidateEvaluationResult();
    }

    bool Player::isEvaluationLeafCandidate() const {
        if(!_runtime) {
            return false;
        }
        for(const auto &node : _runtime->nodes) {
            if(node.nodeType == 3 || node.nodeType == 4) {
                return false;
            }
            if((node.groundCorrection || node.forceVisible) &&
               node.tjsLayerObject != nullptr) {
                return false;
            }
        }
        return true;
    }

    std::uint64_t
    Player::computeEvaluationStateFingerprint(bool diagnosticLocalOnly) const {
        constexpr std::uint64_t kSeed = 1469598103934665603ull;
        constexpr std::uint64_t kPrime = 1099511628211ull;
        std::uint64_t hash = kSeed;
        const auto mix = [&](std::uint64_t value) {
            hash ^= value;
            hash *= kPrime;
        };
        const auto mixDouble = [&](double value) {
            std::uint64_t bits = 0;
            std::memcpy(&bits, &value, sizeof(bits));
            mix(bits);
        };
        const auto mixFloat = [&](float value) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, &value, sizeof(bits));
            mix(bits);
        };
        const auto mixString = [&](const std::string &value) {
            mix(value.size());
            for(const unsigned char ch : value) {
                mix(ch);
            }
        };
        const auto mixFloatVector = [&](
                                        const std::vector<float> &values) {
            mix(values.size());
            for(const float value : values) {
                mixFloat(value);
            }
        };
        if(!_runtime) {
            return hash;
        }
        const auto mixVariables = [&](const Player &player) {
                if(!player._runtime) {
                    return;
                }
                std::vector<std::string> keys;
                keys.reserve(player._variableValues.size());
                for(const auto &[key, value] : player._variableValues) {
                    (void)value;
                    keys.push_back(key);
                }
                std::sort(keys.begin(), keys.end());
                mix(keys.size());
                for(const auto &key : keys) {
                    mixString(key);
                    const auto it = player._variableValues.find(key);
                    mixDouble(it != player._variableValues.end()
                                  ? it->second
                                  : 0.0);
                }
                std::vector<std::string> evalKeys;
                evalKeys.reserve(player._evalResultValues.size());
                for(const auto &[key, value] : player._evalResultValues) {
                    (void)value;
                    evalKeys.push_back(key);
                }
                std::sort(evalKeys.begin(), evalKeys.end());
                mix(evalKeys.size());
                for(const auto &key : evalKeys) {
                    mixString(key);
                    const auto it = player._evalResultValues.find(key);
                    mixDouble(it != player._evalResultValues.end()
                                  ? it->second
                                  : 0.0);
                }
                for(const auto &entry : player._runtime->parameterEntries) {
                    mixString(entry.id);
                    mixDouble(entry.value);
                    mix(static_cast<std::uint64_t>(entry.mode));
                }
            };
        // Ancestor variables feed initialParameterRawValue() during prelude;
        // include them so an unbound ancestor edit cannot be skipped.
        for(const Player *ancestor = diagnosticLocalOnly ? nullptr
                                                         : _parentPlayer;
            ancestor != nullptr; ancestor = ancestor->_parentPlayer) {
            mixVariables(*ancestor);
        }
        mixVariables(*this);
        for(const auto &entry : _evalResultList) {
            mixString(entry.label);
            mixDouble(entry.value);
        }
        mix(static_cast<std::uint64_t>(_runtime->isEmoteMode));
        mix(static_cast<std::uint64_t>(_runtime->visible));
        mix(static_cast<std::uint64_t>(_runtime->flip));
        mixDouble(_runtime->opacity);
        mixDouble(_runtime->zoom);
        mixDouble(_runtime->slant);
        mix(static_cast<std::uint64_t>(_runtime->width));
        mix(static_cast<std::uint64_t>(_runtime->height));
        mix(static_cast<std::uint64_t>(_runtime->pendingEvents.size()));
        mix(static_cast<std::uint64_t>(_runtime->activeMotion.get() != nullptr));
        if(_runtime->activeMotion) {
            mixString(_runtime->activeMotion->path);
        }
        mixDouble(_frameLastTime);
        mixDouble(_frameTickCount);
        mixDouble(_frameLoopTime);
        mixDouble(_loopTime);
        mixDouble(_clampedEvalTime);
        mixDouble(_clipClock);
        mix(static_cast<std::uint64_t>(_clipPlaying));
        mix(static_cast<std::uint64_t>(_speed));
        mix(static_cast<std::uint64_t>(_stopped));
        mix(static_cast<std::uint64_t>(_queuing));
        mix(static_cast<std::uint64_t>(_allplaying));
        mix(static_cast<std::uint64_t>(_noUpdateYet));
        mix(static_cast<std::uint64_t>(_syncWaiting));
        mix(static_cast<std::uint64_t>(_syncActive));
        mixDouble(_zFactor);
        mix(static_cast<std::uint64_t>(_independentLayerInherit));
        mix(static_cast<std::uint64_t>(_physicsDisabled));
        mix(static_cast<std::uint64_t>(_rootFlipX));
        mixDouble(_rootOffsetX);
        mixDouble(_rootOffsetY);
        mixDouble(_rootOffsetZ);
        mixDouble(_pendingRootX);
        mixDouble(_pendingRootY);
        mix(static_cast<std::uint64_t>(_hasPendingRootPos));
        mixDouble(_cameraVelocityX);
        mixDouble(_cameraVelocityY);
        mixDouble(_cameraVelocityZ);
        mixDouble(_cameraDamping);
        mixDouble(_cameraOffsetX);
        mixDouble(_cameraOffsetY);
        mix(static_cast<std::uint64_t>(_hasCamera));
        mix(static_cast<std::uint64_t>(_cameraActive));
        mix(static_cast<std::uint64_t>(_stereovisionActive));
        mixDouble(_cameraAngle);
        mixDouble(_cameraPosX);
        mixDouble(_cameraPosY);
        mixDouble(_cameraPosZ);
        mixDouble(_cameraTargetX);
        mixDouble(_cameraTargetY);
        mixDouble(_cameraTargetZ);
        mixDouble(_rotateAngle);
        mixDouble(_bustScale);
        mixDouble(_hairScale);
        mixDouble(_partsScale);

        for(const auto &[label, state] : _variableAnimators) {
            mixString(label);
            mix(static_cast<std::uint64_t>(state.active));
            mixDouble(state.currentValue);
            mixDouble(state.targetValue);
            mixDouble(state.progress);
            mix(state.queue.size());
        }
        const auto mixControllerBucket =
            [&](const auto &bucket) {
                mix(bucket.size());
                for(const auto &[label, state] : bucket) {
                    mixString(label);
                    mix(static_cast<std::uint64_t>(state.active));
                    mixDouble(state.currentValue);
                    mixDouble(state.targetValue);
                    mixDouble(state.progress);
                    mix(state.queue.size());
                }
            };
        mixControllerBucket(_type4ControllerAnimators);
        mixControllerBucket(_type5ControllerAnimators);
        mixControllerBucket(_type6ControllerAnimators);
        mixControllerBucket(_type7ControllerAnimators);
        mixControllerBucket(_type8ControllerAnimators);

        std::vector<std::string> timelineLabels;
        timelineLabels.reserve(_runtime->timelines.size());
        for(const auto &[label, state] : _runtime->timelines) {
            (void)state;
            timelineLabels.push_back(label);
        }
        std::sort(timelineLabels.begin(), timelineLabels.end());
        mix(timelineLabels.size());
        for(const auto &label : timelineLabels) {
            const auto &state = _runtime->timelines.at(label);
            mixString(label);
            mixDouble(state.currentTime);
            mix(static_cast<std::uint64_t>(state.playing));
            mix(static_cast<std::uint64_t>(state.wasPlaying));
            mix(static_cast<std::uint64_t>(state.flags));
            mixDouble(state.blendRatio);
            mix(static_cast<std::uint64_t>(state.controlInitialized));
            mixDouble(state.controlLastAppliedTime);
            mix(state.controlFrameCursor.size());
            for(const int cursor : state.controlFrameCursor) {
                mix(cursor);
            }
            mix(state.controlTrackValues.size());
            for(const float value : state.controlTrackValues) {
                mixFloat(value);
            }
            const auto mixAnimator = [&](const auto &animator) {
                mix(static_cast<std::uint64_t>(animator.active));
                mix(static_cast<std::uint64_t>(animator.queue.size()));
                mixFloat(animator.currentValue);
                mixFloat(animator.startValue);
                mixFloat(animator.targetValue);
                mixFloat(animator.progress);
                mixFloat(animator.duration);
                mixFloat(animator.weight);
            };
            mix(state.controlTrackAnimators.size());
            for(const auto &animator : state.controlTrackAnimators) {
                mixAnimator(animator);
            }
            mixAnimator(state.blendAnimator);
            mix(static_cast<std::uint64_t>(state.blendAutoStop));
            mix(static_cast<std::uint64_t>(state.controlBlend.armed));
            mixDouble(state.controlBlend.from);
            mixDouble(state.controlBlend.to);
            mixDouble(state.controlBlend.start);
            mixDouble(state.controlBlend.duration);
            mixDouble(state.controlBlend.easing);
        }
        mix(_runtime->playingTimelineLabels.size());
        for(const auto &label : _runtime->playingTimelineLabels) {
            mixString(label);
        }

        for(const auto &node : _runtime->nodes) {
            mix(static_cast<std::uint64_t>(node.index));
            mix(static_cast<std::uint64_t>(node.parentIndex));
            mix(static_cast<std::uint64_t>(node.nodeType));
            mixString(node.layerName);
            mix(static_cast<std::uint64_t>(node.coordinateMode));
            mix(static_cast<std::uint64_t>(node.inheritFlags));
            mix(static_cast<std::uint64_t>(node.hasSource));
            mix(static_cast<std::uint64_t>(node.stencilType));
            mix(static_cast<std::uint64_t>(node.meshType));
            mix(static_cast<std::uint64_t>(node.meshFlags));
            mix(static_cast<std::uint64_t>(node.meshDivision));
            mix(static_cast<std::uint64_t>(node.shapeType));
            mix(static_cast<std::uint64_t>(node.anchorType));
            mix(static_cast<std::uint64_t>(node.parameterizeIndex));
            mix(static_cast<std::uint64_t>(node.flags));
            mix(static_cast<std::uint64_t>(node.currentFrameType));
            mix(static_cast<std::uint64_t>(node.priorDraw));
            mix(static_cast<std::uint64_t>(node.activeSlotIndex));
            mix(static_cast<std::uint64_t>(node.surfaceGeometryValid));
            mixDouble(node.surfaceAnchorX);
            mixDouble(node.surfaceAnchorY);
            mixDouble(node.clipW);
            mixDouble(node.clipH);
            mixDouble(node.originX);
            mixDouble(node.originY);
            if(node.parameterEntry) {
                mixDouble(node.parameterEntry->value);
                mix(static_cast<std::uint64_t>(node.parameterEntry->mode));
            } else {
                mix(0);
            }
            const auto mixDelta = [&](const auto &delta) {
                mix(static_cast<std::uint64_t>(delta.activeOverride));
                mix(static_cast<std::uint64_t>(delta.visibleOverride));
                mix(static_cast<std::uint64_t>(delta.flipX));
                mix(static_cast<std::uint64_t>(delta.flipY));
                mixDouble(delta.posX);
                mixDouble(delta.posY);
                mixDouble(delta.posZ);
                mixDouble(delta.angle);
                mixDouble(delta.scaleX);
                mixDouble(delta.scaleY);
                mixDouble(delta.slantX);
                mixDouble(delta.slantY);
                mix(static_cast<std::uint64_t>(delta.opacity));
            };
            const auto mixAccumulated = [&](const auto &accum) {
                mix(static_cast<std::uint64_t>(accum.active));
                mix(static_cast<std::uint64_t>(accum.visible));
                mix(static_cast<std::uint64_t>(accum.flipX));
                mix(static_cast<std::uint64_t>(accum.flipY));
                mixDouble(accum.posX);
                mixDouble(accum.posY);
                mixDouble(accum.posZ);
                mixDouble(accum.angle);
                mixDouble(accum.scaleX);
                mixDouble(accum.scaleY);
                mixDouble(accum.slantX);
                mixDouble(accum.slantY);
                mix(static_cast<std::uint64_t>(accum.opacity));
                mix(static_cast<std::uint64_t>(accum.blendMode));
                mixDouble(accum.m11);
                mixDouble(accum.m12);
                mixDouble(accum.m21);
                mixDouble(accum.m22);
            };
            mixDelta(node.delta);
            mixAccumulated(node.accumulated);
            const auto mixSlot = [&](const auto &slot) {
                mix(static_cast<std::uint64_t>(slot.done));
                mixString(slot.src);
                mix(slot.srcList.size());
                for(const auto &src : slot.srcList) {
                    mixString(src);
                }
                mixDouble(slot.x);
                mixDouble(slot.y);
                mixDouble(slot.z);
                mixDouble(slot.ox);
                mixDouble(slot.oy);
                mixDouble(slot.width);
                mixDouble(slot.height);
                mixDouble(slot.opacity);
                mixDouble(slot.angle);
                mixDouble(slot.scaleX);
                mixDouble(slot.scaleY);
                mixDouble(slot.slantX);
                mixDouble(slot.slantY);
                mix(static_cast<std::uint64_t>(slot.flipX));
                mix(static_cast<std::uint64_t>(slot.flipY));
                mix(static_cast<std::uint64_t>(slot.blendMode));
                mix(static_cast<std::uint64_t>(slot.frameIndex));
                mix(static_cast<std::uint64_t>(slot.frameType));
                mixDouble(slot.clipStartTime);
                mix(static_cast<std::uint64_t>(slot.motionDt));
                mix(static_cast<std::uint64_t>(slot.motionFlags));
                mixDouble(slot.motionDofst);
                mix(static_cast<std::uint64_t>(slot.motionDocmpl));
                mixDouble(slot.motionTimeOffset);
                mixString(slot.motionDtgt);
                mix(static_cast<std::uint64_t>(slot.hasSync));
                mix(static_cast<std::uint64_t>(slot.crossfading));
            };
            mixSlot(node.slots[0]);
            mixSlot(node.slots[1]);
            const auto &ic = node.interpolatedCache;
            mixString(ic.src);
            mixDouble(ic.width);
            mixDouble(ic.height);
            mixDouble(ic.opacity);
            mixDouble(ic.x);
            mixDouble(ic.y);
            mixDouble(ic.z);
            mixDouble(ic.ox);
            mixDouble(ic.oy);
            mixDouble(ic.angle);
            mixDouble(ic.scaleX);
            mixDouble(ic.scaleY);
            mixDouble(ic.slantX);
            mixDouble(ic.slantY);
            mix(static_cast<std::uint64_t>(ic.flipX));
            mix(static_cast<std::uint64_t>(ic.flipY));
            mix(static_cast<std::uint64_t>(ic.blendMode));
            for(const auto &color : ic.packedColors) {
                mix(static_cast<std::uint64_t>(color));
            }
            mixFloatVector(node.meshBpControlPoints);
            mixFloatVector(node.meshControlPoints);
            for(const float vertex : node.vertices) {
                mixFloat(vertex);
            }
        }
        return hash;
    }

    bool Player::canSkipFinalLayerEvaluation() const {
        auto *stats = krkr::frame_stats::current;
        const auto miss = [stats](unsigned krkr::frame_stats::Counters::*field) {
            if(stats) {
                ++(stats->*field);
            }
            return false;
        };
        if(!_runtime ||
           _runtime->evaluationResultKind !=
               detail::EvaluationResultKind::Final) {
            auto &trace = detail::MotionEvaluationTrace::instance();
            if(_runtime && trace.enabled()) {
                const bool leaf = isEvaluationLeafCandidate();
                const bool matches = leaf && _runtime->resultSerial != 0 &&
                    computeEvaluationStateFingerprint() ==
                        _runtime->resultStateFingerprint;
                trace.rawEvent(
                    "no_final",
                    fmt::format(
                        "\"player\":{},\"previous\":{},\"phase\":\"{}\","
                        "\"leaf\":{},\"matches_last_fingerprint\":{},"
                        "\"serial\":{},\"local\":\"{:016x}\"",
                        _runtime->debugPlayerId,
                        static_cast<unsigned>(_runtime->evaluationResultKind),
                        detail::currentMotionPhase(), leaf, matches,
                        _runtime->resultSerial,
                        leaf ? computeEvaluationStateFingerprint(true) : 0));
            }
            return miss(&krkr::frame_stats::Counters::skipMissNoFinal);
        }
        if(_runtime->inputVersions != _runtime->resultVersions ||
           _runtime->resultEpoch != _runtime->lastResultEpoch) {
            return miss(&krkr::frame_stats::Counters::skipMissVersions);
        }
        if(!isEvaluationLeafCandidate()) {
            return miss(&krkr::frame_stats::Counters::skipMissStructure);
        }
        if(!_runtime->resultFingerprintValid ||
           computeEvaluationStateFingerprint() !=
               _runtime->resultStateFingerprint) {
            return miss(&krkr::frame_stats::Counters::skipMissFingerprint);
        }
        if(_queuing || _noUpdateYet || _stopped || !_speed ||
           !_runtime->pendingEvents.empty()) {
            return miss(&krkr::frame_stats::Counters::skipMissFlags);
        }
        if(_runtime->anchorClosureActive || _clipPlaying ||
           hasActiveTransformTweens() || !_physics.empty() ||
           !_variableAnimators.empty() || _cameraVelocityX != 0.0 ||
           _cameraVelocityY != 0.0 || _cameraVelocityZ != 0.0 ||
           _cameraDamping != 1.0) {
            return miss(&krkr::frame_stats::Counters::skipMissDynamics);
        }
        const auto bucketHasMotion = [](const auto &bucket) {
            for(const auto &[label, state] : bucket) {
                (void)label;
                if(state.active || !state.queue.empty()) {
                    return true;
                }
            }
            return false;
        };
        if(bucketHasMotion(_type4ControllerAnimators) ||
           bucketHasMotion(_type5ControllerAnimators) ||
           bucketHasMotion(_type6ControllerAnimators) ||
           bucketHasMotion(_type7ControllerAnimators) ||
           bucketHasMotion(_type8ControllerAnimators)) {
            return miss(&krkr::frame_stats::Counters::skipMissDynamics);
        }
        if(!_runtime->playingTimelineLabels.empty()) {
            return miss(&krkr::frame_stats::Counters::skipMissDynamics);
        }
        for(const auto &[label, state] : _runtime->timelines) {
            (void)label;
            if(state.playing || state.wasPlaying ||
               state.blendAnimator.active ||
               !state.blendAnimator.queue.empty() ||
               state.controlBlend.armed || state.blendAutoStop) {
                return miss(&krkr::frame_stats::Counters::skipMissDynamics);
            }
            for(const auto &animator : state.controlTrackAnimators) {
                if(animator.active || !animator.queue.empty()) {
                    return miss(&krkr::frame_stats::Counters::skipMissDynamics);
                }
            }
        }
        return true;
    }

    std::shared_ptr<const detail::MotionEvaluationPlan>
    Player::ensureMotionEvaluationPlan() {
        KRKR2_ZONE("motion.plan");
        if(!_runtime) {
            return nullptr;
        }
        constexpr std::uint64_t kPlanSeed = 1469598103934665603ull;
        constexpr std::uint64_t kPlanPrime = 1099511628211ull;
        const auto mix = [&kPlanPrime](std::uint64_t &hash,
                                       std::uint64_t value) {
            hash ^= value;
            hash *= kPlanPrime;
        };
        const auto mixString = [&mix](std::uint64_t &hash,
                                      const std::string &value) {
            mix(hash, value.size());
            for(const unsigned char ch : value) {
                mix(hash, ch);
            }
        };
        const auto collectParticleGroups =
            [](const detail::PlayerRuntime &runtime) {
            std::vector<int> groups;
            for(size_t i = 1; i < runtime.nodes.size(); ++i) {
                if(runtime.nodes[i].nodeType == 4) {
                    groups.push_back(static_cast<int>(i));
                }
            }
            return groups;
        };
        const auto collectMotionSlots =
            [](const detail::PlayerRuntime &runtime) {
                std::vector<int> slots;
                for(size_t i = 1; i < runtime.nodes.size(); ++i) {
                    const auto &node = runtime.nodes[i];
                    if(node.nodeType == 3 && node.getChildPlayer() != nullptr) {
                        slots.push_back(static_cast<int>(i));
                    }
                }
                return slots;
            };
        const auto resourceKeyFor =
            [&mix, &mixString, &kPlanSeed](
                const std::vector<const Player *> &live) {
                std::uint64_t key = kPlanSeed;
                for(const Player *player : live) {
                    if(!player || !player->_runtime) {
                        mix(key, 0);
                        continue;
                    }
                    const auto &rt = *player->_runtime;
                    mix(key, rt.debugPlayerId);
                    mix(key, rt.evaluationGeneration.resource);
                    if(rt.activeMotion) {
                        mixString(key, rt.activeMotion->path);
                    } else {
                        mix(key, 0);
                    }
                }
                return key;
            };
        const auto physicsKeyFor =
            [&mix, &kPlanSeed](const std::vector<const Player *> &live) {
                std::uint64_t key = kPlanSeed;
                for(const Player *player : live) {
                    if(!player || !player->_runtime) {
                        mix(key, 0);
                        continue;
                    }
                    mix(key,
                        player->_runtime->evaluationGeneration.physicsRules);
                }
                return key;
            };
        const auto rebuildAnchorBindings =
            [this](detail::MotionEvaluationPlan &plan,
                   const std::vector<const Player *> &live) {
                plan.anchorBindings.clear();
                if(_physics.empty()) {
                    return;
                }
                const auto &labels = _physics.anchorBaseLayers();
                for(size_t entryIndex = 0; entryIndex < live.size();
                    ++entryIndex) {
                    const Player *player = live[entryIndex];
                    if(!player || !player->_runtime) {
                        continue;
                    }
                    for(const auto &[label, index] :
                        player->_runtime->nodeLabelMap) {
                        const auto ruleIt =
                            std::lower_bound(labels.begin(), labels.end(),
                                             label);
                        if(ruleIt == labels.end() || *ruleIt != label) {
                            continue;
                        }
                        if(index <= 0 ||
                           static_cast<size_t>(index) >=
                               player->_runtime->nodes.size()) {
                            continue;
                        }
                        plan.anchorBindings.push_back(
                            { static_cast<int>(entryIndex), index,
                              static_cast<int>(
                                  ruleIt - labels.begin()) });
                    }
                }
            };

        auto &planRef = _runtime->evaluationPlan;
        auto *stats = krkr::frame_stats::current;
        std::vector<const Player *> live;
        bool topologyOk = planRef && !planRef->entries.empty();
        if(topologyOk) {
            const auto &plan = *planRef;
            live.reserve(plan.entries.size());
            live.push_back(this);
            if(plan.entries[0].parentEntry != -1 ||
               plan.entries[0].edge != 0 ||
               plan.entries[0].treeShape !=
                   detail::playerTreeShape(*_runtime)) {
                topologyOk = false;
            }
            for(size_t i = 1; topologyOk && i < plan.entries.size(); ++i) {
                const auto &entry = plan.entries[i];
                if(entry.parentEntry < 0 ||
                   entry.parentEntry >= static_cast<int>(i)) {
                    topologyOk = false;
                    break;
                }
                const Player *parent = live[static_cast<size_t>(
                    entry.parentEntry)];
                if(!parent || !parent->_runtime ||
                   entry.parentNodeIndex < 1 ||
                   static_cast<size_t>(entry.parentNodeIndex) >=
                       parent->_runtime->nodes.size()) {
                    topologyOk = false;
                    break;
                }
                const auto &parentNode =
                    parent->_runtime->nodes[static_cast<size_t>(
                        entry.parentNodeIndex)];
                const Player *child = parentNode.getChildPlayer();
                if(parentNode.nodeType != 3 || !child || !child->_runtime ||
                   child->_runtime->debugParentPlayerId !=
                       parent->_runtime->debugPlayerId ||
                   detail::playerTreeShape(*child->_runtime) !=
                       entry.treeShape ||
                   collectParticleGroups(*child->_runtime) !=
                       entry.particleGroupNodeIndices) {
                    topologyOk = false;
                    break;
                }
                live.push_back(child);
            }
            if(topologyOk) {
                // The tree-shape fingerprints guard node identity/order, but
                // also verify the cached motion slot order explicitly.
                for(size_t i = 0; topologyOk && i < live.size(); ++i) {
                    const auto slots = collectMotionSlots(*live[i]->_runtime);
                    const auto &childEntries =
                        plan.entries[i].motionChildEntries;
                    if(slots.size() != childEntries.size()) {
                        topologyOk = false;
                        break;
                    }
                    for(size_t s = 0; s < slots.size(); ++s) {
                        const int childEntryIndex = childEntries[s];
                        if(childEntryIndex <= 0 ||
                           childEntryIndex >=
                               static_cast<int>(plan.entries.size()) ||
                           plan.entries[static_cast<size_t>(
                               childEntryIndex)]
                                   .parentNodeIndex != slots[s] ||
                           plan.entries[static_cast<size_t>(
                               childEntryIndex)]
                                   .parentEntry != static_cast<int>(i)) {
                            topologyOk = false;
                            break;
                        }
                    }
                }
            }
        }

        if(topologyOk) {
            auto &plan = *planRef;
            bool resourceChanged = false;
            bool physicsChanged = false;
            for(size_t i = 0; i < live.size(); ++i) {
                auto &entry = plan.entries[i];
                const auto &rt = *live[i]->_runtime;
                if(entry.playerId != rt.debugPlayerId ||
                   entry.resourceStamp !=
                       rt.evaluationGeneration.resource) {
                    resourceChanged = true;
                    entry.playerId = rt.debugPlayerId;
                    entry.resourceStamp =
                        rt.evaluationGeneration.resource;
                }
                if(entry.physicsStamp !=
                   rt.evaluationGeneration.physicsRules) {
                    physicsChanged = true;
                    entry.physicsStamp =
                        rt.evaluationGeneration.physicsRules;
                }
            }
            plan.generation = _runtime->evaluationGeneration;
            plan.resourceKey = resourceKeyFor(live);
            plan.physicsKey = physicsKeyFor(live);
            if(physicsChanged ||
               plan.anchorBindingsTopologyKey != plan.topologyKey) {
                rebuildAnchorBindings(plan, live);
                plan.anchorBindingsTopologyKey = plan.topologyKey;
                plan.anchorBindingsPhysicsKey = plan.physicsKey;
            }
            if(stats) {
                ++stats->planHits;
                if(resourceChanged) {
                    ++stats->planResourceRebinds;
                }
                if(physicsChanged) {
                    ++stats->planRuleUpdates;
                }
            }
            return planRef;
        }

        struct Item {
            const Player *player = nullptr;
            int parentEntry = -1;
            int parentNodeIndex = -1;
            int depth = 0;
            int edge = 0;
            int siblingOrdinal = 0;
        };
        auto next = std::make_shared<detail::MotionEvaluationPlan>();
        next->entries.clear();
        live.clear();
        std::vector<Item> stack;
        stack.push_back({ this, -1, -1, 0, 0, 0 });
        while(!stack.empty()) {
            const Item item = stack.back();
            stack.pop_back();
            if(!item.player || !item.player->_runtime) {
                continue;
            }
            const auto &rt = *item.player->_runtime;
            const int entryIndex = static_cast<int>(next->entries.size());
            detail::MotionEvaluationPlanEntry entry;
            entry.playerId = rt.debugPlayerId;
            entry.parentEntry = item.parentEntry;
            entry.depth = item.depth;
            entry.edge = item.edge;
            entry.parentNodeIndex = item.parentNodeIndex;
            entry.siblingOrdinal = item.siblingOrdinal;
            entry.treeShape = detail::playerTreeShape(rt);
            entry.resourceStamp = rt.evaluationGeneration.resource;
            entry.physicsStamp = rt.evaluationGeneration.physicsRules;
            entry.particleGroupNodeIndices = collectParticleGroups(rt);
            next->entries.push_back(std::move(entry));
            live.push_back(item.player);
            if(item.parentEntry >= 0) {
                next->entries[static_cast<size_t>(item.parentEntry)]
                    .motionChildEntries.push_back(entryIndex);
            }
            std::vector<Item> children;
            int ordinal = 0;
            for(size_t ni = 1; ni < rt.nodes.size(); ++ni) {
                const auto &node = rt.nodes[ni];
                if(node.nodeType != 3) {
                    continue;
                }
                auto *child = node.getChildPlayer();
                if(!child || !child->_runtime) {
                    continue;
                }
                children.push_back({ child, entryIndex,
                                     static_cast<int>(ni),
                                     item.depth + 1, 1, ordinal++ });
            }
            for(auto it = children.rbegin(); it != children.rend(); ++it) {
                stack.push_back(*it);
            }
        }

        std::uint64_t topologyKey = kPlanSeed;
        mix(topologyKey, next->entries.size());
        for(const auto &entry : next->entries) {
            mix(topologyKey,
                static_cast<std::uint64_t>(entry.parentEntry + 1));
            mix(topologyKey, static_cast<std::uint64_t>(entry.depth));
            mix(topologyKey, static_cast<std::uint64_t>(entry.edge));
            mix(topologyKey,
                static_cast<std::uint64_t>(entry.parentNodeIndex + 1));
            mix(topologyKey,
                static_cast<std::uint64_t>(entry.siblingOrdinal));
            mix(topologyKey, entry.treeShape);
            mix(topologyKey, entry.motionChildEntries.size());
            for(const int childIndex : entry.motionChildEntries) {
                mix(topologyKey,
                    static_cast<std::uint64_t>(childIndex + 1));
            }
            mix(topologyKey, entry.particleGroupNodeIndices.size());
            for(const int nodeIndex : entry.particleGroupNodeIndices) {
                mix(topologyKey,
                    static_cast<std::uint64_t>(nodeIndex + 1));
            }
        }
        next->topologyKey = topologyKey;
        next->shape = topologyKey;
        next->generation = _runtime->evaluationGeneration;
        next->resourceKey = resourceKeyFor(live);
        next->physicsKey = physicsKeyFor(live);
        next->resourceStamp = next->resourceKey;
        next->physicsStamp = next->physicsKey;
        next->hasParticleGroups = std::any_of(
            next->entries.begin(), next->entries.end(),
            [](const detail::MotionEvaluationPlanEntry &entry) {
                return !entry.particleGroupNodeIndices.empty();
            });
        rebuildAnchorBindings(*next, live);
        next->anchorBindingsTopologyKey = next->topologyKey;
        next->anchorBindingsPhysicsKey = next->physicsKey;

        const bool hadPlan = static_cast<bool>(planRef);
        planRef = std::move(next);
        if(stats) {
            ++stats->planBuilds;
            if(hadPlan) {
                ++stats->planTopologyRebuilds;
            }
        }
        return planRef;
    }

    void Player::advanceEmoteFrame(double deltaMs, iTJSDispatch2 *objthis) {
        krkr::frame_stats::MotionCallGuard recursionGuard(
            krkr::frame_stats::MotionCallKind::AdvanceEmoteFrame, this);
        detail::MotionPhaseGuard phaseGuard("advance.prelude");
        ensureMotionLoaded();
        if(!_runtime || _stopped) {
            return;
        }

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
            // P0-B plan validation observes the physics rules actually used
            // by this tick, so build/refresh it only after the lazy sync.
            const auto plan = ensureMotionEvaluationPlan();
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
                    KRKR2_ZONE("motion.prepass");
                    runLayerTaskScheduler(true, pass,
                                          hasPhysics ? &_physics : nullptr,
                                          plan);
                }
                _physicsAnchorPass = savedAnchorPass;
                updateSwingPhysics(dtFrames);
                syncParameterEntriesFromVariables();
            }
            {
                krkr::frame_stats::EvaluationPassGuard passGuard(
                    krkr::frame_stats::EvaluationPass::Final);
                detail::MotionPhaseGuard finalPhase("advance.final");
                KRKR2_ZONE("motion.final");
                runLayerTaskScheduler(true, krkr::frame_stats::EvaluationPass::Final,
                                      nullptr, plan);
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

        template <typename Values>
        std::string debugFloatVector(const Values &values) {
            std::string out = "[";
            for(size_t i = 0; i < std::size(values); ++i) {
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
        if(extendedMotionDump()) {
            out += fmt::format(
                "\"bounds\":[{:.17g},{:.17g},{:.17g},{:.17g}],\"geometry\":[",
                _boundsMinX, _boundsMinY, _boundsMaxX, _boundsMaxY);
            for(const auto &node : runtime->nodes) {
                if(&node != &runtime->nodes.front())
                    out += ",";
                out += fmt::format(
                    "{{\"vertices\":{},\"division\":[{},{}],\"mesh\":{}}}",
                    debugFloatVector(node.vertices), node.meshDivX,
                    node.meshDivY, debugFloatVector(node.meshControlPoints));
            }
            out += "],";
        }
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
