#pragma once

#include <string>
#include "VideoPresentation.h"
#include "ConfigManager/LocalHostServices.h"
#include "launch/LaunchOptions.h"

class iWindowLayer;
class tTJSNI_Window;

namespace krkr::sdl {
    std::unique_ptr<krkr::host::LocalServices> CreateHostServices();
    void Capture(const std::string &path, std::function<void(bool)> completion);
    int DrawOnce(int interval);
    // Runs the windowed host. In control mode the engine only advances on
    // JSON-RPC commands, the same way the headless host does; the window,
    // native dialogs and window captures stay available.
    int Run(const std::string &game, const launch::RunOptions &options = {});
    void ReportPreferenceWriteFailure();
    bool Active();
    iWindowLayer *CreateGameWindow(tTJSNI_Window *window);
    bool GetScreenSize(int &width, int &height);
    std::unique_ptr<video::Presentation>
    CreateVideoPresentation(iWindowLayer &window, video::FrameCallback onFrame);
} // namespace krkr::sdl
