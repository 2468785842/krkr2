#pragma once
#include <filesystem>
#include <string>
#include <functional>
namespace krkr::launch {
    std::string Probe(const std::filesystem::path &input,
                      std::string entry = "startup.tjs",
                      const std::function<bool()> &cancel = {},
                      unsigned image = 0);
}
