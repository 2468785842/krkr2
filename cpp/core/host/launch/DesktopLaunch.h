#pragma once

#include "settings/Settings.h"

#include <functional>
#include <string>

namespace krkr::launch {
    using settings::DefaultDesktopHost;
    using settings::DesktopHost;

    // -1: continue runtime startup; 0: help/schema printed; 2: invalid
    // invocation. Called after parsing the host and before archive validation
    // can read configuration. The caller retains ownership of the installed
    // services.
    using PrepareHost = std::function<void(settings::DesktopHost)>;
    int PrepareDesktopLaunch(int argc, char **argv,
                             const PrepareHost &prepareHost = {});
    const std::string &DesktopTarget();
    bool ValidateDesktopArchive();
    int DesktopExitCode();
    const std::string &DesktopLaunchError();

    // 已解析并安装的唯一设置对象；成功 PrepareDesktopLaunch 后有效。
    const settings::Settings &DesktopSettings();
    const settings::RunSettings &DesktopRunOptions();
} // namespace krkr::launch
