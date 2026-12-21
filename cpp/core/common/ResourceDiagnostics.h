#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>

namespace krkr::resource_stats {
    using Clock = std::chrono::steady_clock;
    using Counter = std::atomic<std::uint64_t>;
    // Worker operations are charged to the reporting interval in which they
    // finish.
    inline std::atomic<bool> enabled{ false };
    inline Counter readNs{ 0 }, xp3Ns{ 0 }, decodeNs{ 0 }, hits{ 0 },
        misses{ 0 };
    inline Counter queued{ 0 }, pendingBytes{ 0 }, duplicates{ 0 },
        skipped{ 0 };
    inline Counter merged{ 0 }, completed{ 0 }, uploadBytes{ 0 }, poolPng{ 0 };
    inline Counter kagQueued{ 0 }, kagUsed{ 0 }, kagDiscarded{ 0 },
        kagReady{ 0 };
    inline Counter cacheLimit{ 0 }, cacheBytes{ 0 };

    inline void Count(Counter &counter) {
        if(enabled.load(std::memory_order_relaxed))
            counter.fetch_add(1, std::memory_order_relaxed);
    }

    class Timer {
        Counter *counter;
        Clock::time_point start;

    public:
        explicit Timer(Counter &target) :
            counter(enabled.load(std::memory_order_relaxed) ? &target
                                                            : nullptr) {
            if(counter)
                start = Clock::now();
        }
        ~Timer() {
            if(counter)
                counter->fetch_add(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(
                        Clock::now() - start)
                        .count(),
                    std::memory_order_relaxed);
        }
    };
} // namespace krkr::resource_stats
