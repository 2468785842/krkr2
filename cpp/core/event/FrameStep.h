#pragma once

#include <cstdint>
#include <optional>

namespace krkr::event {
    // Run game logic and recycle textures before notifying the frame hook.
    void UpdateFrame(void (*runEngine)(), void (*recycleTextures)());

    // 每轮引擎更新独立观察本线程是否绘制了实时动画。只提供节拍提示，
    // 不派发事件、不延长对象寿命，也不让上轮的请求影响静态画面。
    class AnimationFrameHint {
        inline static thread_local std::uint64_t sequence = 0;
        const std::uint64_t start = sequence;

    public:
        static void Request() { ++sequence; }
        bool Requested() const { return sequence != start; }
    };

    class ModalFramePacer {
    public:
        // Times and intervals are in milliseconds. Nonpositive intervals
        // force one frame. A positive return value is the delay until due.
        int DrawIfDue(std::uint32_t now, int interval, void (*draw)(),
                      void (*swapBuffers)());

    private:
        std::optional<std::uint32_t> lastDraw;
    };
} // namespace krkr::event
