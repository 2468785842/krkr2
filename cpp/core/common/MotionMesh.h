#pragma once
#include <array>
#include <cstddef>
#include <atomic>
#include <memory>
#include <vector>

namespace krkr::mesh {
    // The renderer consumes this immutable snapshot during the synchronous
    // MeshCopy call. GPU compute copies its inputs into a transient storage
    // buffer before submission.
    struct Surface {
        static constexpr size_t maxDepth = 16;
        std::vector<double> stages;
        int depth = 0;
    };
    struct Projection {
        std::shared_ptr<const Surface> surface;
        std::array<double, 6> affine{};
        double cameraX = 0, cameraY = 0;
        bool translated = false;
    };
    inline std::atomic_uint activeDevices{ 0 };
    struct DrawScope {
        inline static thread_local const DrawScope *current = nullptr;
        const DrawScope *previous = current;
        const void *points;
        const Projection &projection;
        int left, top;
        DrawScope(const void *points, const Projection &projection, int left,
                  int top) :
            points(points), projection(projection), left(left), top(top) {
            current = this;
        }
        ~DrawScope() { current = previous; }
        DrawScope(const DrawScope &) = delete;
        DrawScope &operator=(const DrawScope &) = delete;
    };
} // namespace krkr::mesh
