// PlayerTimelineControl.cpp — timeline control progression and output blending
// orchestration for Player.
#include "MotionTimeline.h"
#include "PlayerInternal.h"

#include <algorithm>
#include <vector>

namespace motion {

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
            static_cast<float>(detail::timelineBlendEaseWeight(ease));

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

    void Player::advanceLegacyTimelineControl(
        detail::TimelineState &state,
        const detail::TimelineControlBinding &binding, double dt,
        bool &keepPlaying) {
        const auto stepInternalRoute = [this, &state,
                                        &binding](double routeDt) {
            if(routeDt <= 0.0) {
                return;
            }

            // Only step the blend while a fade is armed. The idle animator's
            // currentValue starts at 0, so stepping it unconditionally zeroed
            // the script-given blendRatio (t20/t22: tick stayed neutral at 30).
            std::vector<detail::QueuedSample> batch;
            const bool stepBlend = state.blendAnimator.active ||
                !state.blendAnimator.queue.empty();
            if(stepBlend &&
               detail::stepQueuedAnimator(
                   state.blendAnimator, routeDt,
                   detail::controllerBatchEnabled() ? &batch : nullptr))
                _emoteDirty = true;

            if(state.controlTrackValues.size() < binding.tracks.size()) {
                state.controlTrackValues.resize(binding.tracks.size(), 0.0f);
            }
            if(state.controlTrackAnimators.size() < binding.tracks.size()) {
                state.controlTrackAnimators.resize(binding.tracks.size());
            }

            for(size_t i = 0; i < binding.tracks.size(); ++i) {
                const auto &track = binding.tracks[i];
                if(track.instantVariable || track.frames.empty())
                    continue;
                if(detail::stepQueuedAnimator(state.controlTrackAnimators[i],
                                              routeDt, &batch))
                    _emoteDirty = true;
            }
            detail::sampleQueuedBatch(batch.data(), batch.size(), true);
            if(stepBlend)
                state.blendRatio = state.blendAnimator.currentValue;
            for(size_t i = 0; i < binding.tracks.size(); ++i) {
                const auto &track = binding.tracks[i];
                if(!track.instantVariable && !track.frames.empty())
                    state.controlTrackValues[i] =
                        state.controlTrackAnimators[i].currentValue;
            }
        };

        const double loopBegin = binding.loopBegin;
        const double loopEnd = binding.loopEnd;
        const double lastTime =
            binding.lastTime >= 0.0 ? binding.lastTime : state.totalFrames;

        if(!state.controlInitialized ||
           state.controlFrameCursor.size() != binding.tracks.size()) {
            resetTimelineControlState(state, binding,
                                      std::max(state.currentTime, 0.0));
        }

        if(loopBegin < 0.0) {
            applyTimelineControlWindow(state, binding, state.currentTime + dt,
                                       true);
            stepInternalRoute(dt);

            const bool blendAnimatorPending = state.blendAnimator.active ||
                !state.blendAnimator.queue.empty();
            if(lastTime <= state.currentTime ||
               (state.blendAutoStop && !blendAnimatorPending)) {
                state.currentTime = lastTime;
                state.playing = false;
                keepPlaying = false;
            }
        } else if(loopEnd > loopBegin) {
            double remaining = dt;
            while(remaining > 0.0 && state.currentTime + remaining >= loopEnd) {
                const double currentTime = state.currentTime;
                const double segment = std::max(loopEnd - currentTime, 0.0);
                if(segment <= 0.0) {
                    // applyTimelineControlWindow sets currentTime to loopEnd;
                    // without wrapping, remaining never drops.
                    state.currentTime = loopBegin;
                    resetTimelineControlState(state, binding, loopBegin);
                    remaining -= std::min(remaining, 1.0);
                    continue;
                }
                applyTimelineControlWindow(state, binding, loopEnd, false);
                remaining -= segment;
                state.currentTime = loopBegin;
                resetTimelineControlState(state, binding, loopBegin);
            }
            applyTimelineControlWindow(state, binding,
                                       state.currentTime + remaining, true);
            stepInternalRoute(remaining);

            const bool blendAnimatorPending = state.blendAnimator.active ||
                !state.blendAnimator.queue.empty();
            if(state.blendAutoStop && !blendAnimatorPending) {
                state.playing = false;
                keepPlaying = false;
            }
        } else {
            applyTimelineControlWindow(state, binding, state.currentTime + dt,
                                       true);
            stepInternalRoute(dt);

            const bool blendAnimatorPending = state.blendAnimator.active ||
                !state.blendAnimator.queue.empty();
            if(lastTime <= state.currentTime ||
               (state.blendAutoStop && !blendAnimatorPending)) {
                state.currentTime = lastTime;
                state.playing = false;
                keepPlaying = false;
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
            const std::string &label =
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
                keepPlaying = detail::advancePlainTimelineTime(state, dt);
                if(!keepPlaying) {
                    state.playing = false;
                }
            } else if(detail::isEmoteLikeMotion(*_runtime)) {
                detail::advanceEmoteTimelineTime(state, *binding, dt,
                                                 _frameTickCount);
            } else {
                advanceLegacyTimelineControl(state, *binding, dt, keepPlaying);
            }

            if(!keepPlaying && state.wasPlaying) {
                _runtime->pendingEvents.push_back({ 1, label, {} });
                state.wasPlaying = false;
            }

            // krkrsdl3 updateTimelineControl 在移除已结束的主轨之前，仍用
            // lastTime 采最后一帧并把终值按 blend 写回 base。这里先保留标签
            // 给终值采样/写回，再由 finishEmoteTimelines 移除；否则 timeline
            // 设过的变量（如 face_cheek 腮红）在结束瞬间弹回 base，表现为
            // 亮一下又恢复。
            const bool keepForFinalSample = !keepPlaying && binding &&
                detail::isEmoteLikeMotion(*_runtime) &&
                detail::timelineReachedLastTime(state, *binding);
            if((state.playing && keepPlaying) || keepForFinalSample) {
                if(writeIndex != readIndex) {
                    _runtime->playingTimelineLabels[writeIndex] =
                        std::move(_runtime->playingTimelineLabels[readIndex]);
                }
                ++writeIndex;
            }
        }
        _runtime->playingTimelineLabels.resize(writeIndex);
        if(timelineTouched) {
            noteEvaluationInput(detail::EvaluationInputKind::Timeline,
                                /*continuous=*/true);
        }
    }

    void Player::resetTimelineControlState(
        detail::TimelineState &state,
        const detail::TimelineControlBinding &binding, double time) {
        detail::resetTimelineControlState(
            state, binding, time,
            [&state](size_t trackIndex, float value, double transition,
                     double easeWeight) {
                detail::scheduleTimelineControlAnimator(
                    state, trackIndex, value, transition, easeWeight);
            },
            [this](const std::string &label, double value, double transition,
                   double easeWeight) {
                setVariableResolvedWeight(label, value, transition, easeWeight);
            });
    }

    void Player::applyTimelineControlWindow(
        detail::TimelineState &state,
        const detail::TimelineControlBinding &binding, double targetTime,
        bool inclusiveEnd) {
        detail::applyTimelineControlWindow(
            state, binding, targetTime, inclusiveEnd,
            [&state](size_t trackIndex, float value, double transition,
                     double easeWeight) {
                detail::scheduleTimelineControlAnimator(
                    state, trackIndex, value, transition, easeWeight);
            },
            [this](const std::string &label, double value, double transition,
                   double easeWeight) {
                setVariableResolvedWeight(label, value, transition, easeWeight);
            });
    }

    void Player::finishEmoteTimelines() {
        const auto *activeMotion =
            _runtime ? _runtime->activeMotion.get() : nullptr;
        if(!activeMotion) {
            return;
        }
        auto &labels = _runtime->playingTimelineLabels;
        labels.erase(
            std::remove_if(
                labels.begin(), labels.end(),
                [&](const std::string &label) {
                    const auto bindingIt =
                        activeMotion->timelineControlByLabel.find(label);
                    if(bindingIt ==
                       activeMotion->timelineControlByLabel.end()) {
                        return false;
                    }
                    const auto timelineIt = _runtime->timelines.find(label);
                    if(timelineIt == _runtime->timelines.end()) {
                        return true;
                    }
                    auto &state = timelineIt->second;
                    const auto &binding = bindingIt->second;
                    const bool finished =
                        detail::timelineReachedLastTime(state, binding);
                    if(finished && !(state.flags & 2)) {
                        for(const auto &track : binding.tracks) {
                            if(const auto value =
                                   state.sampleControlTrack(track)) {
                                auto &base = _variableValues[track.label];
                                base += (*value - base) * state.blendRatio;
                            }
                        }
                    }
                    if(!finished &&
                       !detail::timelineAutoStopComplete(state,
                                                         _frameTickCount)) {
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

} // namespace motion
