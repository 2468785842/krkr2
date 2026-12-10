#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

class tTJSNI_Window;

namespace krkr::control {
    // Last frame a host presented, copied out of the engine software frame.
    struct Frame {
        unsigned width = 0;
        unsigned height = 0;
        std::uint64_t serial = 0;
        std::uint64_t hash = 0;
        std::vector<std::uint8_t> rgba;

        [[nodiscard]] bool Valid() const {
            return width != 0 && height != 0 && !rgba.empty();
        }
    };

    // Stable content hash of an RGBA buffer; independent of allocation address
    // and of how many rows a renderer wrote.
    std::uint64_t HashPixels(const std::vector<std::uint8_t> &rgba);

    // 把一帧 RGBA 写成 32 位 BMP（`scale` 为整数降采样）。BMP 行自下而上，
    // 这里负责翻转，两种宿主因此写出同一份像素。
    void WriteBmp(const std::string &path, const Frame &frame, int scale);

    // Layer tree in draw order. Bounded so a pathological scene cannot make a
    // single response unbounded.
    nlohmann::json DescribeLayers(tTJSNI_Window *window, int maxDepth,
                                  int maxNodes);

    // One window: geometry, visibility and optionally its layer tree.
    nlohmann::json DescribeWindow(tTJSNI_Window *window, bool withLayers);

    nlohmann::json DescribeWindows(bool withLayers);

    // Which layer would receive a click at this window coordinate. Mirrors the
    // real input path, so a script's onHitTest handlers run and may change the
    // answer or have side effects.
    nlohmann::json HitTest(tTJSNI_Window *window, int x, int y);

    // Current scenario position and dialogue text as the running script
    // exposes them. Fields the game does not provide come back as null.
    nlohmann::json ScriptText();

    // Evaluate one TJS expression and convert the result to JSON. Throws on
    // script errors so callers can report them instead of guessing.
    nlohmann::json EvaluateExpression(const std::string &expression);
} // namespace krkr::control
