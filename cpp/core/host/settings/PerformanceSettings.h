#pragma once

namespace krkr::settings {
    enum class MemoryUsage { Unlimited, High, Medium, Low };

    struct PerformanceSettings {
        MemoryUsage memoryUsage = MemoryUsage::Unlimited;
    };
} // namespace krkr::settings
