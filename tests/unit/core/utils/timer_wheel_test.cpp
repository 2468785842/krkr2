#include <catch2/catch_test_macros.hpp>

#include "TVPTimer.h"
#include "VirtualClock.h"

namespace {
    struct TimerCounter {
        int hits = 0;

        void OnTimer() { ++hits; }
    };

    void RunTicks(int count) {
        for(int i = 0; i < count; ++i) {
            krkr::virtualclock::Advance(1);
            TVPTimer::ProgressAllTimer();
        }
    }
} // namespace

TEST_CASE("TVPTimer follows the virtual clock epoch",
          "[core][timer][virtual-clock]") {
    krkr::virtualclock::Enable(0);
    TimerCounter counter;
    TVPTimer timer;
    timer.SetInterval(60);
    timer.SetOnTimerHandler(&counter, &TimerCounter::OnTimer);

    RunTicks(60);
    CHECK(counter.hits == 0);
    RunTicks(1);
    CHECK(counter.hits == 1);
    RunTicks(61);
    CHECK(counter.hits == 2);
    RunTicks(61);
    CHECK(counter.hits == 3);
}

TEST_CASE("TVPTimer rebases armed timers when the clock epoch changes",
          "[core][timer][virtual-clock]") {
    krkr::virtualclock::Enable(0);
    TimerCounter fastCounter;
    TimerCounter slowCounter;
    TVPTimer fast;
    TVPTimer slow;
    fast.SetInterval(60);
    fast.SetOnTimerHandler(&fastCounter, &TimerCounter::OnTimer);
    slow.SetInterval(100);
    slow.SetOnTimerHandler(&slowCounter, &TimerCounter::OnTimer);

    RunTicks(30);
    CHECK(fastCounter.hits == 0);
    CHECK(slowCounter.hits == 0);

    // A new virtual epoch starts at zero again while both timers are armed.
    // Their old absolute buckets must not cause a catch-up burst or vanish.
    krkr::virtualclock::Enable(0);
    TVPTimer::ProgressAllTimer();
    CHECK(fastCounter.hits == 0);
    CHECK(slowCounter.hits == 0);

    RunTicks(59);
    CHECK(fastCounter.hits == 0);
    CHECK(slowCounter.hits == 0);
    RunTicks(2);
    CHECK(fastCounter.hits == 1);
    CHECK(slowCounter.hits == 0);
    RunTicks(40);
    CHECK(fastCounter.hits == 1);
    CHECK(slowCounter.hits == 1);
    RunTicks(21);
    CHECK(fastCounter.hits == 2);
    CHECK(slowCounter.hits == 1);
}
