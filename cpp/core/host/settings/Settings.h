#pragma once

#include "TVPPlatform.h"

#include "AndroidSettings.h"
#include "FontSettings.h"
#include "LaunchSettings.h"
#include "LocaleSettings.h"
#include "PerformanceSettings.h"
#include "RenderSettings.h"
#include "RunSettings.h"

#include <memory>

namespace krkr::settings {
    // 唯一设置对象：由多个职责单一的设置类组合而成。
    struct Settings {
        LaunchSettings launch;
        RunSettings run;
        RenderSettings render;
        FontSettings font;
        LocaleSettings locale;
        PerformanceSettings performance;
#if defined(TVP_PLATFORM_ANDROID)
        AndroidSettings android;
#endif
    };

    void SetActiveSettings(std::shared_ptr<const Settings> settings);
    std::shared_ptr<const Settings> CurrentSettings();
    std::shared_ptr<const Settings> RequireSettings();

    // 测试和宿主作用域使用；生产入口只安装一次进程级设置。
    class ScopedSettings {
        std::shared_ptr<const Settings> previous;

    public:
        explicit ScopedSettings(std::shared_ptr<const Settings> settings);
        ~ScopedSettings();
        ScopedSettings(const ScopedSettings &) = delete;
        ScopedSettings &operator=(const ScopedSettings &) = delete;
    };
} // namespace krkr::settings
