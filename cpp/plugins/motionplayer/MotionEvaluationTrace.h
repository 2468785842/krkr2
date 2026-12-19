//
// Opt-in MotionPlayer evaluation trace. KRKR2_MOTION_TRACE=<path> writes one
// JSON object per line; KRKR2_MOTION_TRACE_RANDOM=1 adds per-draw events.
// The trace is diagnostic only: when the env is unset every entry point
// returns before formatting and does not change evaluation.
//
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>

#include "FrameDiagnostics.h"
#include "fmt/format.h"

namespace motion::detail {

    inline std::string traceEscape(const std::string &text) {
        std::string out;
        out.reserve(text.size() + 8);
        for(const unsigned char ch : text) {
            switch(ch) {
                case '\\':
                    out += "\\\\";
                    break;
                case '"':
                    out += "\\\"";
                    break;
                case '\n':
                    out += "\\n";
                    break;
                case '\r':
                    out += "\\r";
                    break;
                case '\t':
                    out += "\\t";
                    break;
                default:
                    if(ch < 0x20) {
                        out += fmt::format("\\u{:04x}", ch);
                    } else {
                        out += static_cast<char>(ch);
                    }
                    break;
            }
        }
        return out;
    }

    class MotionEvaluationTrace {
    public:
        static MotionEvaluationTrace &instance() {
            static MotionEvaluationTrace trace;
            return trace;
        }

        bool enabled() const { return file_ != nullptr; }

        bool randomEnabled() const { return random_; }

        void treeEvent(const char *what, std::uint64_t playerId,
                       std::uint64_t parentId, const char *phase,
                       const std::string &slot, int flags, size_t nodesBefore,
                       size_t nodesAfter, std::uint64_t shapeBefore,
                       std::uint64_t shapeAfter, const std::string &clip,
                       const std::string &detail) {
            if(!file_)
                return;
            write([&](std::string &out) {
                out += fmt::format(
                    "{{\"seq\":{},\"kind\":\"tree\",\"frame\":{},"
                    "\"what\":\"{}\",\"player\":{},\"parent\":{},"
                    "\"phase\":\"{}\",\"slot\":\"{}\",\"flags\":{},"
                    "\"nodes_before\":{},\"nodes_after\":{},"
                    "\"shape_before\":\"{:016x}\","
                    "\"shape_after\":\"{:016x}\",\"clip\":\"{}\","
                    "\"detail\":\"{}\"}}",
                    ++seq_, krkr::frame_stats::engineFrame, what, playerId,
                    parentId, traceEscape(phase ? phase : ""),
                    traceEscape(slot), flags, nodesBefore, nodesAfter,
                    shapeBefore, shapeAfter, traceEscape(clip),
                    traceEscape(detail));
            });
        }

        void randomDraw(std::uint64_t playerId, const char *site,
                        std::uint64_t callIndex, double value) {
            if(!file_ || !random_)
                return;
            write([&](std::string &out) {
                out += fmt::format(
                    "{{\"seq\":{},\"kind\":\"rand\",\"frame\":{},"
                    "\"player\":{},\"site\":\"{}\",\"index\":{},"
                    "\"value\":\"{:.17g}\"}}",
                    ++seq_, krkr::frame_stats::engineFrame, playerId,
                    traceEscape(site ? site : ""), callIndex, value);
            });
        }

        void rawEvent(const std::string &kind, const std::string &body) {
            if(!file_)
                return;
            write([&](std::string &out) {
                out += fmt::format(
                    "{{\"seq\":{},\"kind\":\"{}\",\"frame\":{},{}", ++seq_,
                    traceEscape(kind), krkr::frame_stats::engineFrame, body);
                out += "}";
            });
        }

    private:
        MotionEvaluationTrace() {
            const char *path = std::getenv("KRKR2_MOTION_TRACE");
            if(path && *path) {
#ifdef _MSC_VER
                if(fopen_s(&file_, path, "wb") != 0) {
                    file_ = nullptr;
                }
#else
                file_ = std::fopen(path, "wb");
#endif
            }
            const char *random = std::getenv("KRKR2_MOTION_TRACE_RANDOM");
            random_ = random && *random && std::string(random) != "0" &&
                std::string(random) != "false";
        }

        ~MotionEvaluationTrace() {
            if(file_)
                std::fclose(file_);
        }

        template <class Build>
        void write(Build build) {
            std::string line;
            build(line);
            line += '\n';
            std::lock_guard<std::mutex> lock(mutex_);
            std::fwrite(line.data(), 1, line.size(), file_);
        }

        std::FILE *file_ = nullptr;
        bool random_ = false;
        std::mutex mutex_;
        std::uint64_t seq_ = 0;
    };

    inline thread_local const char *g_motionTracePhase = "startup";

    class MotionPhaseGuard {
        const char *previous;

    public:
        explicit MotionPhaseGuard(const char *phase) :
            previous(g_motionTracePhase) {
            g_motionTracePhase = phase ? phase : "";
        }
        ~MotionPhaseGuard() { g_motionTracePhase = previous; }
        MotionPhaseGuard(const MotionPhaseGuard &) = delete;
        MotionPhaseGuard &operator=(const MotionPhaseGuard &) = delete;
    };

    inline const char *currentMotionPhase() { return g_motionTracePhase; }

    inline thread_local std::string g_motionTraceSlot;

    class MotionSlotGuard {
        std::string previous;

    public:
        explicit MotionSlotGuard(std::string slot) :
            previous(std::move(g_motionTraceSlot)) {
            g_motionTraceSlot = std::move(slot);
        }
        ~MotionSlotGuard() { g_motionTraceSlot = std::move(previous); }
        MotionSlotGuard(const MotionSlotGuard &) = delete;
        MotionSlotGuard &operator=(const MotionSlotGuard &) = delete;
    };

    inline const std::string &currentMotionSlot() { return g_motionTraceSlot; }

} // namespace motion::detail
