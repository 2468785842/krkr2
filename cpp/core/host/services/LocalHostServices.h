#pragma once

#include "WritableStorage.h"

#include <filesystem>
#include <string>

namespace krkr::host {
    // Install before archive validation, and keep alive through engine cleanup.
    // No window system or graphics backend is needed to construct this scope.
    class LocalServices {
        ScopedWritableStorage storage;

    public:
        explicit LocalServices(std::string writableDirectory);
        LocalServices(const LocalServices &) = delete;
        LocalServices &operator=(const LocalServices &) = delete;
    };
} // namespace krkr::host
