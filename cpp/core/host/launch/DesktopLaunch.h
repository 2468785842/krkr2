#pragma once

#include "settings/Settings.h"

#include <functional>
#include <string>

struct SDL_GPUDevice;
struct SDL_Window;

namespace krkr::launch {
    // -1: continue runtime startup; 0: help/schema printed; 2: invalid
    // invocation. Called after parsing arguments and before archive validation
    // can read configuration. The caller retains ownership of the installed
    // services.
    using PrepareServices = std::function<void()>;
    int PrepareDesktopLaunch(int argc, char **argv,
                             const PrepareServices &prepareServices = {});
    const std::string &DesktopTarget();
    bool ValidateDesktopArchive();
    void CaptureLogGpu(SDL_GPUDevice *device);
    void CaptureLogWindow(SDL_Window *window);
    int FinishDesktopLaunch(int result);
    int DesktopExitCode();
    const std::string &DesktopLaunchError();

    // 已解析并安装的唯一设置对象；成功 PrepareDesktopLaunch 后有效。
    const settings::Settings &DesktopSettings();
    const settings::RunSettings &DesktopRunOptions();
} // namespace krkr::launch
