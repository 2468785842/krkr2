#pragma once

namespace krkr::settings {
    enum class MemoryUsage { Unlimited, High, Medium, Low };

    struct PerformanceSettings {
        MemoryUsage memoryUsage = MemoryUsage::Unlimited;
        int softwareDrawThread = 0;
    };
} // namespace krkr::settings
