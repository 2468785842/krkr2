#pragma once
#include <charconv>
#include <cstdint>
#include <cstring>
#include <deque>
#include <utility>

namespace krkr::images {
    inline unsigned Option(const char *value, unsigned fallback, unsigned max) {
        if(!value)
            return fallback;
        auto end = value + std::strlen(value);
        unsigned parsed = 0;
        auto result = std::from_chars(value, end, parsed);
        return result.ec == std::errc{} && result.ptr == end && parsed &&
                parsed <= max
            ? parsed
            : fallback;
    }

    enum class Lane { Demand, Preload };

    // Caller holds the scheduler mutex. Keep separate FIFO queues so that
    // a preload backlog cannot delay an explicit Bitmap request.
    template <typename T>
    struct Queues {
        std::deque<T> demand, preload, prediction;
        auto &For(Lane lane) { return lane == Lane::Demand ? demand : preload; }
        bool Empty() const {
            return demand.empty() && preload.empty() && prediction.empty();
        }
        T Take() {
            auto &q = !demand.empty() ? demand
                : !preload.empty()    ? preload
                                      : prediction;
            auto item = std::move(q.front());
            q.pop_front();
            return item;
        }
    };

    struct FrameBudget {
        unsigned remaining;
        std::uint64_t bytes;
        bool uploaded = false;

        bool Admit(std::uint64_t cost) {
            if(!remaining || (uploaded && cost > bytes))
                return false;
            --remaining;
            if(cost) {
                // A single oversized texture must still make progress.
                bytes = cost >= bytes ? 0 : bytes - cost;
                uploaded = true;
            }
            return true;
        }
    };
} // namespace krkr::images
