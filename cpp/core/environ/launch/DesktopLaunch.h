#pragma once

#include <functional>
#include <string>

#include "LaunchOptions.h"

namespace krkr::launch {
    // -1: continue runtime startup; 0: help printed; 2: invalid invocation.
    // Called after parsing the host and before archive validation can read
    // configuration. The caller retains ownership of the installed services.
    using PrepareHost = std::function<void(DesktopHost)>;
    int PrepareDesktopLaunch(int argc, char **argv,
                             const PrepareHost &prepareHost = {});
    const std::string &DesktopTarget();
    bool ValidateDesktopArchive();
    int DesktopExitCode();
    const std::string &DesktopLaunchError();

    // Headless mode selected on the command line. Valid after a successful
    // PrepareDesktopLaunch; the desktop entry decides which runner to call.
    struct HeadlessLaunch {
        bool headless = false;
        bool control = false;
        long long frames = -1;
        unsigned long long seed = 0;
    };
    const HeadlessLaunch &DesktopHeadless();
} // namespace krkr::launch
