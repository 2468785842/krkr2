// MotionTimeline.h — pure timeline clock, control track and output
// calculations.
//
// The functions here operate only on timeline state and resource metadata.
// Player-specific side effects (variable writes, animator queues, events) are
// applied through callbacks or by the caller so the calculation stays testable.
#pragma once

#include "RuntimeSupport.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

namespace motion::detail {

    inline double timelineBlendEaseWeight(double ease) {
        if(ease == 0.0) {
            return 1.0;
        }
        if(ease > 0.0) {
            return ease + 1.0;
        }
        return 1.0 / (1.0 - ease);
    }

    bool controllerBatchEnabled();

    void scheduleTimelineControlAnimator(TimelineState &state,
                                         size_t trackIndex, float value,
                                         double transition, double easeWeight);

    // Advances a timeline that has no control binding. Returns false when the
    // timeline stops at totalFrames.
    bool advancePlainTimelineTime(TimelineState &state, double dt);

    // Advances an E-mote-style control timeline: loops wrap inside the
    // [loopBegin, loopEnd) window, non-looping timelines clamp at lastTime, and
    // an armed blend is resampled at the current frame tick.
    void advanceEmoteTimelineTime(TimelineState &state,
                                  const TimelineControlBinding &binding,
                                  double dt, double frameTickCount);

    template <typename Schedule, typename SetInstant>
    void resetTimelineControlState(TimelineState &state,
                                   const TimelineControlBinding &binding,
                                   double time, Schedule &&schedule,
                                   SetInstant &&setInstant) {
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
                schedule(trackIndex, frame.value, transition,
                         frame.easingWeight);
            } else {
                setInstant(track.label, static_cast<double>(frame.value),
                           transition, frame.easingWeight);
            }
        }
        state.controlInitialized = true;
        state.controlLastAppliedTime = time;
    }

    template <typename Schedule, typename SetInstant>
    void applyTimelineControlWindow(TimelineState &state,
                                    const TimelineControlBinding &binding,
                                    double targetTime, bool inclusiveEnd,
                                    Schedule &&schedule,
                                    SetInstant &&setInstant) {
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
                        schedule(trackIndex, nextFrame.value, transition,
                                 nextFrame.easingWeight);
                    } else {
                        setInstant(track.label,
                                   static_cast<double>(nextFrame.value),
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

    // Blends the main channel first and adds difference channels afterwards.
    // The outputs map is seeded with the base value on first use so the result
    // never accumulates across frames.
    template <typename BaseLookup>
    void accumulateTimelineControlOutputs(
        const std::vector<std::string> &playingLabels,
        const std::unordered_map<std::string, TimelineState> &timelines,
        const std::unordered_map<std::string, TimelineControlBinding> &bindings,
        bool sampleControls, std::unordered_map<std::string, double> &outputs,
        BaseLookup &&baseOrCurrent) {
        for(int difference = 0; difference < 2; ++difference) {
            for(const auto &timelineLabel : playingLabels) {
                const auto timelineIt = timelines.find(timelineLabel);
                if(timelineIt == timelines.end()) {
                    continue;
                }
                const auto &state = timelineIt->second;
                if(static_cast<bool>(state.flags & 2) !=
                   static_cast<bool>(difference)) {
                    continue;
                }
                const auto controlIt = bindings.find(timelineLabel);
                if(controlIt == bindings.end()) {
                    continue;
                }
                const auto &binding = controlIt->second;
                const double ratio = state.blendRatio;
                for(size_t trackIndex = 0; trackIndex < binding.tracks.size();
                    ++trackIndex) {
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
                    auto [it, inserted] = outputs.try_emplace(track.label);
                    if(inserted) {
                        it->second = baseOrCurrent(track.label);
                    }
                    if(difference) {
                        it->second += trackValue * ratio;
                    } else {
                        it->second += (trackValue - it->second) * ratio;
                    }
                }
            }
        }
    }

    inline bool timelineReachedLastTime(const TimelineState &state,
                                        const TimelineControlBinding &binding) {
        return !binding.loops() && binding.lastTime >= 0.0 &&
            state.currentTime >= binding.lastTime;
    }

    inline bool timelineAutoStopComplete(const TimelineState &state,
                                         double frameTickCount) {
        return state.blendAutoStop && state.controlBlend.done(frameTickCount);
    }

} // namespace motion::detail
