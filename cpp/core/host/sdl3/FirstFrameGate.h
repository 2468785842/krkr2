#pragma once

namespace krkr::sdl {
    // 每个主窗口事件和 Android 共享 Surface 的加载页通知独立记录。
    // 只有符合条件的已完成呈现才能消耗一次性通知。
    class FirstFrameGate {
        bool reported = false;

    public:
        bool Take(bool eligible) {
            if(!eligible || reported)
                return false;
            reported = true;
            return true;
        }
    };

    struct FirstFrameEvents {
        bool mainWindow;
        bool androidSurface;
    };

    inline FirstFrameEvents ReportFirstFrame(FirstFrameGate &window,
                                             FirstFrameGate *surface, bool main,
                                             bool live, bool front) {
        return { window.Take(main), surface && surface->Take(live && front) };
    }
} // namespace krkr::sdl
