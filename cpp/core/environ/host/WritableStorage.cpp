#include "WritableStorage.h"

#include <atomic>
#include <filesystem>
#include <stdexcept>
#include <utility>

namespace krkr::host {
    namespace {
        std::shared_ptr<const WritableStorage> activeStorage;
    }

    LocalWritableStorage::LocalWritableStorage(std::string writableDirectory) :
        writable(std::move(writableDirectory)) {
        if(writable.empty())
            throw std::invalid_argument("Writable storage requires a path");
        if(writable.back() != '/')
            writable += '/';
    }

    std::string LocalWritableStorage::WritableDirectory() const {
        return writable;
    }

    std::string
    LinuxWritableDirectory(const std::string &executable,
                           const std::optional<std::string> &xdgConfigHome,
                           const std::optional<std::string> &home) {
        const auto name =
            std::filesystem::u8path(executable).filename().u8string();
        if(name.empty() || (!xdgConfigHome && !home))
            throw std::invalid_argument(
                "Cannot resolve Linux writable directory");
        return (xdgConfigHome ? *xdgConfigHome : *home + "/.config") + "/" +
            name + "/";
    }

    void SetWritableStorage(std::shared_ptr<const WritableStorage> storage) {
        std::atomic_store(&activeStorage, std::move(storage));
    }

    std::shared_ptr<const WritableStorage> CurrentWritableStorage() {
        return std::atomic_load(&activeStorage);
    }

    std::shared_ptr<const WritableStorage> RequireWritableStorage() {
        auto storage = CurrentWritableStorage();
        if(!storage)
            throw std::logic_error(
                "Host writable storage has not been initialized");
        return storage;
    }

    ScopedWritableStorage::ScopedWritableStorage(
        std::shared_ptr<const WritableStorage> storage) :
        previous(std::atomic_exchange(&activeStorage, std::move(storage))) {}

    ScopedWritableStorage::~ScopedWritableStorage() {
        std::atomic_store(&activeStorage, std::move(previous));
    }
} // namespace krkr::host
