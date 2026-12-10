#pragma once

#include <filesystem>

namespace krkr::launch {
    // Prefer loose startup.tjs, then data.xp3. Archive contents are validated
    // later by the runtime's existing readers, before creating a GL window.
    std::filesystem::path ResolveTarget(const std::filesystem::path &input);
} // namespace krkr::launch
