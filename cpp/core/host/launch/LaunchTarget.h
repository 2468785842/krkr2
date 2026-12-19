#pragma once

#include <filesystem>

namespace krkr::launch {
    // Prefer loose startup.tjs, then data.xp3, then another root XP3 archive
    // whose index contains startup.tjs. Explicit archive files are returned
    // as-is and validated by the runtime's existing readers.
    std::filesystem::path ResolveTarget(const std::filesystem::path &input);
} // namespace krkr::launch
