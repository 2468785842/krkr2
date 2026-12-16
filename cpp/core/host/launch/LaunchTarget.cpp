#include "LaunchTarget.h"

#include <stdexcept>

namespace krkr::launch {
    std::filesystem::path ResolveTarget(const std::filesystem::path &input) {
        namespace fs = std::filesystem;
        if(input.empty())
            throw std::invalid_argument("Empty game path");
        const auto path = fs::absolute(input).lexically_normal();
        if(fs::is_directory(path)) {
            if(fs::is_regular_file(path / "startup.tjs"))
                return path / "";
            if(fs::is_regular_file(path / "data.xp3"))
                return path / "data.xp3";
            throw std::invalid_argument(
                "Game directory needs startup.tjs or data.xp3: " +
                path.u8string());
        }
        if(!fs::is_regular_file(path))
            throw std::invalid_argument(
                "Game path is not a regular file or directory: " +
                path.u8string());
        return path;
    }
} // namespace krkr::launch
