#pragma once
#include <string>
class tTJSNI_Window;
namespace krkr::launch {
    void StartEvents(const std::string &version, bool shareDialogChannel);
    void Event(const char *name);
    void Title(const std::string &title);
    void PumpLauncherMenu(tTJSNI_Window *foreground);
    void FinishEvents();
} // namespace krkr::launch
