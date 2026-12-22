#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>

namespace krkr::preload {
    using Bytes = std::uint64_t;
    using Clock = std::chrono::steady_clock;

    constexpr Bytes Limit(Bytes capacity, std::int64_t requested) {
        if(!requested)
            return capacity;
        if(requested > 0)
            return (std::min)(capacity, Bytes(requested));
        const Bytes reserved = Bytes(0) - Bytes(requested);
        return reserved >= capacity ? 0 : capacity - reserved;
    }

    struct Batch {
        // Only the loader thread spends the batch budget.
        Bytes remaining;
        const Bytes timeoutMs;
        const Clock::time_point start = Clock::now();
        Batch(Bytes limit, Bytes timeout) :
            remaining(limit), timeoutMs(timeout) {}
        bool Expired(Clock::time_point now = Clock::now()) const {
            return timeoutMs &&
                Bytes(std::chrono::duration_cast<std::chrono::milliseconds>(
                          now - start)
                          .count()) >= timeoutMs;
        }
    };

    // A completed bitmap still consumes memory until the main thread drains it.
    class Reservation {
        std::atomic<Bytes> &pending;
        Bytes bytes = 0;

    public:
        std::shared_ptr<Batch> batch;
        explicit Reservation(std::atomic<Bytes> &total) : pending(total) {}
        Reservation(const Reservation &) = delete;
        Reservation &operator=(const Reservation &) = delete;
        ~Reservation() {
            if(bytes)
                pending.fetch_sub(bytes);
        }
        bool Reserve(std::uint32_t width, std::uint32_t height,
                     Bytes capacity) {
            const Bytes pixels = Bytes(width) * height;
            if(!pixels || batch->Expired() || pixels > batch->remaining / 4)
                return false;
            const Bytes size = pixels * 4;
            auto used = pending.load();
            do {
                if(used > capacity || size > capacity - used)
                    return false;
            } while(!pending.compare_exchange_weak(used, used + size));
            bytes += size;
            batch->remaining -= size;
            return true;
        }
    };
} // namespace krkr::preload
