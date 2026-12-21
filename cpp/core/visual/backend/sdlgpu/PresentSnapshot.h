#pragma once

#include "SdlGpu.h"

namespace krkr::sdl::gpu {
    // 只复制绘制参数。纹理由窗口和呈现引用保活，必须在本次提交前
    // 同步消费，不能把借用的句柄送到下一帧或其他线程。
    struct PresentCommand {
        void *texture;
        PresentRect dst, clip;
        PresentFilter filter;
        bool blend;
    };

    class PresentSnapshot {
        PresentTarget target;
        std::array<PresentCommand, 4> local;
        size_t used = 0;
        std::vector<PresentCommand> extra;

    public:
        template <typename Record>
        PresentSnapshot(PresentTarget output, Record record) : target(output) {
            record([this](PresentCommand command) {
                if(used < local.size())
                    local[used++] = command;
                else
                    extra.push_back(command);
            });
        }
        PresentSnapshot(const PresentSnapshot &) = delete;
        PresentSnapshot &operator=(const PresentSnapshot &) = delete;

        template <typename Sink>
        void Replay(Sink &&sink) const {
            for(size_t i = 0; i < used; ++i)
                sink(target, local[i]);
            for(const auto &command : extra)
                sink(target, command);
        }
    };
} // namespace krkr::sdl::gpu
