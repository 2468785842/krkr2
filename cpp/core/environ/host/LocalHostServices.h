#pragma once

#include "WritableStorage.h"
#include "resources/LocalAssetReader.h"

#include <filesystem>

namespace krkr::host {
    // Install before archive validation, and keep alive through engine cleanup.
    // No window system or graphics backend is needed to construct this scope.
    class LocalServices {
        assets::ScopedReader resources;
        ScopedWritableStorage storage;

    public:
        LocalServices(const std::filesystem::path &resourceDirectory,
                      std::string writableDirectory);
        LocalServices(const LocalServices &) = delete;
        LocalServices &operator=(const LocalServices &) = delete;
    };
} // namespace krkr::host
