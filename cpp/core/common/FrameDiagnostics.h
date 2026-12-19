#pragma once

#include <chrono>
#include <cstdint>
#include <utility>
#include <unordered_set>

// 只统计当前窗口主线程。计时区间可以嵌套，不能把子项加到父项上。
namespace krkr::frame_stats {
    struct Metric {
        unsigned calls = 0;
        std::int64_t ns = 0;
    };

    struct Counters {
        Metric update, present, submit, wait, acquire, eventWait;
        Metric progress, draw, selection, geometry, tree;
        unsigned engineSteps = 0, playerApi = 0;
        unsigned events = 0, continuous = 0, windowUpdates = 0;
        unsigned players = 0, children = 0, builtNodes = 0;
        unsigned frameProgress = 0, childProgress = 0, zeroChildProgress = 0;
        unsigned nodes = 0, grids = 0, vertices = 0, meshHits = 0;
        double maxDelta = 0;
        std::unordered_set<const void *> progressed;
    };

    inline thread_local Counters *current = nullptr;

    class Timer {
        using Clock = std::chrono::steady_clock;
        Metric *metric;
        Clock::time_point start;

    public:
        explicit Timer(Metric Counters::*field) :
            metric(current ? &(current->*field) : nullptr) {
            if(metric) {
                ++metric->calls;
                start = Clock::now();
            }
        }

        ~Timer() {
            if(metric)
                metric->ns +=
                    std::chrono::duration_cast<std::chrono::nanoseconds>(
                        Clock::now() - start)
                        .count();
        }
    };

    template <typename F, typename... Args>
    auto Measure(Metric Counters::*field, F function, Args &&...args) {
        Timer timer(field);
        return function(std::forward<Args>(args)...);
    }
} // namespace krkr::frame_stats
