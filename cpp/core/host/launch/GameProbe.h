#pragma once
#include <filesystem>
#include <string>
#include <functional>
#include <vector>
namespace krkr::launch {
    std::string Probe(const std::filesystem::path &input,
                      std::string entry = "startup.tjs",
                      const std::function<bool()> &cancel = {},
                      unsigned image = 0,
                      std::vector<std::string> *images = nullptr);
    // Extracts several metadata images from one archive parse. The returned
    // vector is aligned with `images`; unavailable entries are empty strings.
    std::vector<std::string> ProbeImages(const std::filesystem::path &input,
                                         const std::vector<unsigned> &images);
} // namespace krkr::launch
