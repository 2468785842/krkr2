#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace krkr::sdl {
    // 用宿主单调时钟计时，脚本的虚拟时钟和窗口重绘都不能代替引擎更新。
    struct FrameRates {
        std::uint64_t start;
        std::uint64_t presented = 0;
        std::uint64_t updates = 0;
        std::uint64_t updateNs = 0;
        unsigned fps = 0;
        unsigned ups = 0;
        double updateMs = 0.0;
        char text[32] = "FPS:0 UPS:0 0.0ms";

        void RecordUpdate(std::uint64_t elapsed) {
            ++updates;
            updateNs += elapsed;
        }

        bool Sample(std::uint64_t now) {
            const auto elapsed = now - start;
            if(elapsed < 500000000)
                return false;
            const auto rate = [elapsed](std::uint64_t count) {
                return static_cast<unsigned>(std::min<std::uint64_t>(
                    99999, count * 1000000000 / elapsed));
            };
            const auto tenths = updates
                ? static_cast<unsigned>(std::min<std::uint64_t>(
                      99999, (updateNs / updates + 50000) / 100000))
                : 0;
            fps = rate(presented);
            ups = rate(updates);
            updateMs = updates ? updateNs / 1e6 / updates : 0.0;
            char next[32]{};
            std::snprintf(next, sizeof(next), "FPS:%u UPS:%u %u.%ums", fps, ups,
                          tenths / 10, tenths % 10);
            start = now;
            presented = updates = updateNs = 0;
            if(std::strcmp(text, next) == 0)
                return false;
            std::memcpy(text, next, sizeof(text));
            return true;
        }
    };
} // namespace krkr::sdl
