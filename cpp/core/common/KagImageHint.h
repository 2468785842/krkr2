#pragma once
#include <memory>
#include <string>
#include <vector>

namespace krkr::kag {
    // The parser is the sole long-lived owner. No script object or scenario
    // buffer crosses the frame boundary. Workers only test weak expiration.
    struct ImageHint {
        std::u16string storage;
        int line = 0;
        int column = 0;
        bool reached = false;
    };

    // Engine thread only. The host drains these once per frame.
    inline bool predictionEnabled = false;
    inline std::vector<std::weak_ptr<ImageHint>> suggestions;
} // namespace krkr::kag
