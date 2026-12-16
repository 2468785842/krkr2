#pragma once

#include <memory>
#include <optional>
#include <string>

namespace krkr::host {
    // 只提供可写数据目录。用户偏好配置已删除，不再有 preference JSON 读写。
    class WritableStorage {
    public:
        virtual ~WritableStorage() = default;
        virtual std::string WritableDirectory() const = 0;
    };

    class LocalWritableStorage final : public WritableStorage {
        std::string writable;

    public:
        explicit LocalWritableStorage(std::string writableDirectory);
        std::string WritableDirectory() const override;
    };

    // Matches the legacy Linux path rules, including an explicitly empty
    // XDG_CONFIG_HOME. Missing HOME is an error when XDG_CONFIG_HOME is unset.
    std::string
    LinuxWritableDirectory(const std::string &executable,
                           const std::optional<std::string> &xdgConfigHome,
                           const std::optional<std::string> &home);

    void SetWritableStorage(std::shared_ptr<const WritableStorage> storage);
    std::shared_ptr<const WritableStorage> CurrentWritableStorage();
    std::shared_ptr<const WritableStorage> RequireWritableStorage();

    class ScopedWritableStorage {
        std::shared_ptr<const WritableStorage> previous;

    public:
        explicit ScopedWritableStorage(
            std::shared_ptr<const WritableStorage> storage);
        ~ScopedWritableStorage();
        ScopedWritableStorage(const ScopedWritableStorage &) = delete;
        ScopedWritableStorage &
        operator=(const ScopedWritableStorage &) = delete;
    };
} // namespace krkr::host
