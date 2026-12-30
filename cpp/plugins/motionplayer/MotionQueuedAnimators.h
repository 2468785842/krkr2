#pragma once

#include "MotionCompute.h"
#include <algorithm>
#include <array>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace motion::detail {

    struct VariableKeyframe {
        float value = 0.0f;
        float duration = 0.0f;
        float weight = 1.0f;
    };
    struct VariableAnimatorState {
        std::deque<VariableKeyframe> queue;
        bool active = false;
        float currentValue = 0.0f;
        float startValue = 0.0f;
        float targetValue = 0.0f;
        float progress = 1.0f;
        float duration = 0.0f;
        float weight = 1.0f;
    };
    using VariableAnimatorBucket =
        std::unordered_map<std::string, VariableAnimatorState>;

    // A partial step only queues its final sample. The caller must resolve
    // the batch before reading currentValue or mutating the animator maps.
    template <typename AnimatorState>
    bool stepQueuedAnimator(AnimatorState &state, double dt,
                            std::vector<QueuedSample> *batch = nullptr) {
        double remaining = std::max(dt, 0.0);

        while(remaining > 0.0) {
            if(!state.active) {
                if(state.queue.empty()) {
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
                state.currentValue =
                    sampleQueuedValue(state.startValue, state.targetValue,
                                      state.progress, state.weight);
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

        return state.active || !state.queue.empty();
    }

    // Variables consume the full delta once. Controller buckets instead
    // advance in lockstep, with fixed outputs visible after every substep.
    template <typename Write, typename Refresh>
    void stepQueuedBuckets(
        VariableAnimatorBucket &variables,
        const std::array<VariableAnimatorBucket *, 5> &controllers,
        double frames, bool batchControllers, Write write, Refresh refresh,
        bool allowSmallCpu = false) {
        if(!(frames > 0))
            return;
        std::vector<QueuedSample> batch;
        for(auto &entry : variables)
            stepQueuedAnimator(entry.second, frames, &batch);

        bool first = true;
        for(double remaining = frames; remaining > 0;) {
            const double dt = std::min(remaining, 1.1);
            // Each state only reads its own keyframes. Include the variables
            // in the first dispatch and keep all writes in the original order.
            if(batchControllers) {
                for(auto *bucket : controllers)
                    for(auto &entry : *bucket)
                        stepQueuedAnimator(entry.second, dt, &batch);
            }
            sampleQueuedBatch(batch.data(), batch.size(), allowSmallCpu);
            batch.clear();
            if(first) {
                for(auto it = variables.begin(); it != variables.end();) {
                    const auto &state = it->second;
                    write(it->first, state.currentValue, true);
                    if(state.active || !state.queue.empty())
                        ++it;
                    else
                        it = variables.erase(it);
                }
                first = false;
            }
            for(auto *bucket : controllers) {
                for(auto &[label, state] : *bucket) {
                    if(!batchControllers)
                        stepQueuedAnimator(state, dt);
                    write(label, state.currentValue,
                          state.active || !state.queue.empty());
                }
            }
            refresh();
            remaining -= dt;
        }
    }
} // namespace motion::detail
