//
// KRKR2_MOTION_STATE_DUMP=<file>: write the JSONL events defined by
// tools/reference-exe/frida/emote-schema.md so the original exe (Frida) and
// this plugin can be diffed call by call.
//
// Off by default: when the variable is unset every entry point returns
// immediately and the renderer is untouched.
//
#pragma once

#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>

namespace motion::detail {

    class MotionStateDump {
    public:
        static MotionStateDump &instance() {
            static MotionStateDump dump;
            return dump;
        }

        bool enabled() const { return file_ != nullptr; }

        void call(const char *func, int frame, const std::string &selfFields,
                  const std::string &args) {
            write([&](std::string &out) {
                out += "{\"seq\":" + std::to_string(++seq_) +
                    ",\"kind\":\"C\",\"frame\":" +
                    std::to_string(frame) + ",\"func\":\"" + func + "\"";
                if(!selfFields.empty()) {
                    out += ",\"self\":" + selfFields;
                }
                out += ",\"args\":" + args + "}";
            });
        }

        void ret(const char *func, int frame, const std::string &ret,
                 const std::string &memory = std::string()) {
            write([&](std::string &out) {
                out += "{\"seq\":" + std::to_string(++seq_) +
                    ",\"kind\":\"R\",\"frame\":" +
                    std::to_string(frame) + ",\"func\":\"" + func +
                    "\",\"ret\":" + ret;
                if(!memory.empty()) {
                    out += ",\"memory\":" + memory;
                }
                out += "}";
            });
        }

        void state(int frame, const std::string &params,
                   const std::string &nodes) {
            write([&](std::string &out) {
                out += "{\"seq\":" + std::to_string(++seq_) +
                    ",\"kind\":\"S\",\"frame\":" +
                    std::to_string(frame) + ",\"params\":" + params +
                    ",\"nodes\":" + nodes + "}";
            });
        }

        int frame() const { return frame_; }
        int nextFrame() { return ++frame_; }

    private:
        MotionStateDump() {
            const char *path = std::getenv("KRKR2_MOTION_STATE_DUMP");
            if(path && *path) {
#ifdef _MSC_VER
                if(fopen_s(&file_, path, "wb") != 0) {
                    file_ = nullptr;
                }
#else
                file_ = std::fopen(path, "wb");
#endif
            }
        }
        ~MotionStateDump() {
            if(file_) {
                std::fclose(file_);
            }
        }
        MotionStateDump(const MotionStateDump &) = delete;
        MotionStateDump &operator=(const MotionStateDump &) = delete;

        template <class Build> void write(Build build) {
            if(!file_) {
                return;
            }
            std::string line;
            build(line);
            line += "\n";
            std::lock_guard<std::mutex> lock(mutex_);
            std::fwrite(line.data(), 1, line.size(), file_);
            std::fflush(file_);
        }

        std::FILE *file_ = nullptr;
        std::mutex mutex_;
        int seq_ = 0;
        int frame_ = 0;
    };

} // namespace motion::detail
