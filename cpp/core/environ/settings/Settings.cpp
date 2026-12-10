#include "Settings.h"

#include <atomic>
#include <stdexcept>
#include <utility>

namespace krkr::settings {
    namespace {
        std::shared_ptr<const Settings> activeSettings;
    }

    void SetActiveSettings(std::shared_ptr<const Settings> settings) {
        std::atomic_store(&activeSettings, std::move(settings));
    }

    std::shared_ptr<const Settings> CurrentSettings() {
        return std::atomic_load(&activeSettings);
    }

    std::shared_ptr<const Settings> RequireSettings() {
        auto settings = CurrentSettings();
        if(!settings)
            throw std::logic_error("Host settings have not been initialized");
        return settings;
    }

    ScopedSettings::ScopedSettings(std::shared_ptr<const Settings> settings) :
        previous(std::atomic_exchange(&activeSettings, std::move(settings))) {}

    ScopedSettings::~ScopedSettings() {
        std::atomic_store(&activeSettings, std::move(previous));
    }
} // namespace krkr::settings
