// MotionTimeline.cpp — pure timeline clock, control track and output
// calculations.
#include "MotionTimeline.h"
#include "EnvSwitch.h"

#include <optional>

namespace motion::detail {

    void TimelineControlTrack::prepareSampleIndex() {
        sortedByTime = true;
        for(size_t i = 1; i < frames.size(); ++i) {
            if(frames[i].time < frames[i - 1].time) {
                sortedByTime = false;
                lastContentBefore.clear();
                return;
            }
        }
        lastContentBefore.assign(frames.size(), -1);
        int last = -1;
        for(size_t i = 0; i < frames.size(); ++i) {
            lastContentBefore[i] = last;
            if(frames[i].hasContent) {
                last = static_cast<int>(i);
            }
        }
    }

    // krkrsdl3 c774f5e, plugins/emoteplayer/emoterunner.cpp: timelineValue.
    std::optional<double>
    TimelineControlTrack::sample(double time, double initialValue) const {
        if(sortedByTime && lastContentBefore.size() == frames.size() &&
           !frames.empty()) {
            size_t lo = 0;
            size_t hi = frames.size();
            while(lo < hi) {
                const size_t mid = lo + (hi - lo) / 2;
                if(frames[mid].time <= time) {
                    lo = mid + 1;
                } else {
                    hi = mid;
                }
            }
            if(lo == 0) {
                return std::nullopt;
            }
            const auto &current = frames[lo - 1];
            const TimelineControlFrame *next =
                lo < frames.size() ? &frames[lo] : nullptr;
            if(!current.hasContent) {
                if(lo == frames.size()) {
                    const int previous = lastContentBefore[lo - 1];
                    if(previous >= 0) {
                        return frames[static_cast<size_t>(previous)].value;
                    }
                }
                return std::nullopt;
            }
            const int previousIndex = lastContentBefore[lo - 1];
            const double previous = previousIndex >= 0
                ? frames[static_cast<size_t>(previousIndex)].value
                : initialValue;
            if(!instantVariable && next && next->time > current.time + 1.0) {
                const double ratio =
                    (time - current.time) / (next->time - current.time - 1.0);
                return previous +
                    (current.value - previous) *
                    emoteEase(ratio, current.easing);
            }
            return current.value;
        }
        const TimelineControlFrame *current = nullptr;
        const TimelineControlFrame *next = nullptr;
        double previous = initialValue;
        for(const auto &frame : frames) {
            if(frame.time > time) {
                next = &frame;
                break;
            }
            if(current && current->hasContent) {
                previous = current->value;
            }
            current = &frame;
        }
        if(!current) {
            return std::nullopt;
        }
        if(!current->hasContent) {
            if(current == &frames.back()) {
                for(auto it = frames.rbegin(); it != frames.rend(); ++it) {
                    if(it->hasContent) {
                        return it->value;
                    }
                }
            }
            return std::nullopt;
        }
        if(!instantVariable && next && next->time > current->time + 1.0) {
            const double ratio =
                (time - current->time) / (next->time - current->time - 1.0);
            return previous +
                (current->value - previous) * emoteEase(ratio, current->easing);
        }
        return current->value;
    }

    bool controllerBatchEnabled() {
        static const bool enabled =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_CONTROLLER_BATCH", true);
        return enabled;
    }

    void scheduleTimelineControlAnimator(TimelineState &state,
                                         size_t trackIndex, float value,
                                         double transition, double easeWeight) {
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

        animator.queue.push_back(TimelineControlKeyframe{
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

    bool advancePlainTimelineTime(TimelineState &state, double dt) {
        state.currentTime += dt;
        if(state.totalFrames > 0.0 && state.currentTime >= state.totalFrames) {
            return wrapTimelineCurrentTime(state.currentTime, state.totalFrames,
                                           state.loopTime);
        }
        return true;
    }

    void advanceEmoteTimelineTime(TimelineState &state,
                                  const TimelineControlBinding &binding,
                                  double dt, double frameTickCount) {
        state.currentTime += dt;
        const double begin = binding.loopBegin;
        const double end = binding.loopEnd;
        if(binding.loops()) {
            if(state.currentTime >= end) {
                state.currentTime =
                    begin + std::fmod(state.currentTime - begin, end - begin);
            }
        } else if(binding.lastTime >= 0.0) {
            state.currentTime = std::min(state.currentTime, binding.lastTime);
        }
        if(state.controlBlend.armed) {
            state.blendRatio = state.controlBlend.value(frameTickCount);
        }
    }

} // namespace motion::detail
