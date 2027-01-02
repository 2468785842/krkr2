#pragma once

#include <functional>
#include <string>
#include "VideoPresentation.h"
#include "services/LocalHostServices.h"
#include "settings/RunSettings.h"

class iWindowLayer;
class tTJSNI_Window;
struct SDL_Window;
union SDL_Event;

namespace krkr::sdl {
    std::unique_ptr<krkr::host::LocalServices> CreateHostServices();
    void Capture(const std::string &path, std::function<void(bool)> completion);
    int DrawOnce(int interval);
    // Runs the windowed host. In control mode the engine only advances on
    // JSON-RPC commands, the same way the headless host does; the window,
    // native dialogs and window captures stay available.
    int Run(const std::string &game, const settings::RunSettings &options = {});
    bool Active();
    // Keep OS windows responsive without advancing TJS during external
    // modal waits. Leave close/quit events for the ordinary host loop.
    bool PumpDialogWait(bool entering = false);
    // Engine thread only. The parent is borrowed and can be null at startup.
    SDL_Window *DialogParent();
    // Dispatch dialog events synchronously, outside the SDL queue lock.
    // Return false on host shutdown or a pending game window close.
    bool
    PumpModalDialog(SDL_Window *dialog,
                    const std::function<void(const SDL_Event &)> &dispatch);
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
