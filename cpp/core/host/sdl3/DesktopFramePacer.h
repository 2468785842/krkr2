#pragma once

#include <algorithm>
#include <cstdint>

namespace krkr::sdl {
    // 桌面宿主只扣除上一轮实际更新和呈现的时间。每次更新重新起算，
    // 不累计逾期时间，也不安排补帧。0 表示本轮没有前台游戏帧。
    class DesktopFramePacer {
        std::uint64_t startNs = 0;
        std::uint32_t lastWindow = 0;
        bool continuous = false;

    public:
        static constexpr int IdleWaitMs = 16;

        void Record(std::uint32_t window, std::uint64_t updateStartNs) {
            continuous = window != 0 && window == lastWindow;
            lastWindow = window;
            startNs = updateStartNs;
        }

        int WaitMs(std::uint32_t activeWindow, std::uint64_t nowNs) const {
            if(!continuous || activeWindow != lastWindow || nowNs < startNs)
                return IdleWaitMs;
            constexpr std::uint64_t budget = 1'000'000'000 / 60;
            constexpr std::uint64_t ms = 1'000'000;
            const auto elapsed = nowNs - startNs;
            if(elapsed >= budget)
                return 0;
            // SDL 按毫秒等待。向上取整避免短帧空转，最长沿用空闲等待。
            const auto remaining = (budget - elapsed + ms - 1) / ms;
            return std::min(IdleWaitMs, static_cast<int>(remaining));
        }
    };
} // namespace krkr::sdl
