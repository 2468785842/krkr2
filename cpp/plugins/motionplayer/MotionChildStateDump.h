//
// Opt-in child-state JSONL dump. KRKR2_MOTION_CHILD_STATE=<path> writes one
// object per Player (root first, then motion and particle children in
// evaluation order) at the end of each root advanceEmoteFrame() call.
// Existing KRKR2_MOTION_STATE_DUMP keeps its reference-comparison schema.
//
#pragma once

#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <mutex>
#include <string>

namespace motion::detail {

    class MotionChildStateDump {
    public:
        static MotionChildStateDump &instance() {
            static MotionChildStateDump dump;
            return dump;
        }

        bool enabled() const { return file_ != nullptr; }

        bool enabledAt(std::uint64_t frame) const {
            return file_ != nullptr &&
                (fromFrame_ == 0 || frame >= fromFrame_) &&
                (toFrame_ == 0 || frame <= toFrame_);
        }

        void line(const std::string &objectBody) {
            if(!file_)
                return;
            std::string line;
            line.reserve(objectBody.size() + 2);
            line += "{";
            line += objectBody;
            line += "}\n";
            std::lock_guard<std::mutex> lock(mutex_);
            std::fwrite(line.data(), 1, line.size(), file_);
            std::fflush(file_);
        }

    private:
        MotionChildStateDump() {
            const char *path = std::getenv("KRKR2_MOTION_CHILD_STATE");
            if(path && *path) {
#ifdef _MSC_VER
                if(fopen_s(&file_, path, "wb") != 0) {
                    file_ = nullptr;
                }
#else
                file_ = std::fopen(path, "wb");
#endif
            }
            fromFrame_ = parseFrameEnv("KRKR2_MOTION_CHILD_STATE_FROM");
            toFrame_ = parseFrameEnv("KRKR2_MOTION_CHILD_STATE_TO");
        }
        ~MotionChildStateDump() {
            if(file_)
                std::fclose(file_);
        }
        MotionChildStateDump(const MotionChildStateDump &) = delete;
        MotionChildStateDump &operator=(const MotionChildStateDump &) = delete;

        std::FILE *file_ = nullptr;
        std::mutex mutex_;
        std::uint64_t fromFrame_ = 0;
        std::uint64_t toFrame_ = 0;

        static std::uint64_t parseFrameEnv(const char *name) {
            const char *text = std::getenv(name);
            if(!text || !*text) {
                return 0;
            }
            char *end = nullptr;
            const unsigned long long value = std::strtoull(text, &end, 10);
            return end != text ? static_cast<std::uint64_t>(value) : 0;
        }
    };

} // namespace motion::detail
