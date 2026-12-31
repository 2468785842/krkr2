#pragma once

#include <string>
#include "VideoPresentation.h"
#include "services/LocalHostServices.h"
#include "settings/RunSettings.h"

class iWindowLayer;
class tTJSNI_Window;

namespace krkr::sdl {
    std::unique_ptr<krkr::host::LocalServices> CreateHostServices();
    void Capture(const std::string &path, std::function<void(bool)> completion);
    int DrawOnce(int interval);
    // Runs the windowed host. In control mode the engine only advances on
    // JSON-RPC commands, the same way the headless host does; the window,
    // native dialogs and window captures stay available.
    int Run(const std::string &game, const settings::RunSettings &options = {});
    bool Active();
    // Engine thread only. Menu operations must re-check the current target.
    tTJSNI_Window *CurrentMenuWindow();
#if defined(TVP_PLATFORM_ANDROID)
    void SetGameMenuOpen(bool open);
    std::string GameSettingValue(const std::string &key);
    bool ApplyGameSetting(const std::string &key, const std::string &value);
#endif
    iWindowLayer *CreateGameWindow(tTJSNI_Window *window);
    bool GetScreenSize(int &width, int &height);
    std::unique_ptr<video::Presentation>
    CreateVideoPresentation(iWindowLayer &window, video::FrameCallback onFrame);
} // namespace krkr::sdl
