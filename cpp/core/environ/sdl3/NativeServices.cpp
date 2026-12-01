#include "tjsCommHead.h"
#include "SdlHost.h"
#include "HeadlessHost.h"
#include "Platform.h"
#include "TVPLog.h"
#include <SDL3/SDL.h>
#include <filesystem>

void TVPOpenPatchLibUrl() {
    if(!SDL_OpenURL("https://zeas2.github.io/Kirikiroid2_patch/patch"))
        G_CoreLog.error("Unable to open patch library: {}", SDL_GetError());
}

iWindowLayer *TVPCreateAndAddWindow(tTJSNI_Window *owner) {
    if(krkr::headless::Active())
        return krkr::headless::CreateGameWindow(owner);
    return krkr::sdl::CreateGameWindow(owner);
}

bool TVPGetScreenSize(tjs_int index, tjs_int &width, tjs_int &height) {
    return index == 0 && krkr::sdl::GetScreenSize(width, height);
}

namespace TJS {
    void TVPConsoleLog(const ttstr &line) {
        G_Tjs2Log.info(line.AsStdString());
    }
} // namespace TJS

namespace krkr::video {
    std::unique_ptr<Presentation>
    CreateWindowPresentation(iWindowLayer &window, FrameCallback callback) {
        // The headless host has no window surface. Callers already treat a null
        // presentation as "no picture", so movie audio and timing still run.
        if(krkr::headless::Active())
            return nullptr;
        return sdl::CreateVideoPresentation(window, std::move(callback));
    }
} // namespace krkr::video

int TVPDrawSceneOnce(int interval) {
    // A nested modal pump has nothing to pace without a display.
    if(krkr::headless::Active()) {
        (void)interval;
        return 0;
    }
    return krkr::sdl::DrawOnce(interval);
}
void TVPCaptureHostFrame(const std::string &path,
                         std::function<void(bool)> completion) {
    if(krkr::headless::Active()) {
        (void)path;
        completion(false);
        return;
    }
    krkr::sdl::Capture(path, std::move(completion));
}

bool TVPCopyFile(const std::string &from, const std::string &to) {
    const auto source = std::filesystem::u8path(from);
    const auto destination = std::filesystem::u8path(to);
    std::error_code error;
    const auto sourcePath = std::filesystem::weakly_canonical(source, error);
    if(error)
        return false;
    const auto destinationPath =
        std::filesystem::weakly_canonical(destination, error);
    if(error)
        return false;
    auto src = sourcePath.begin(), dst = destinationPath.begin();
    for(;
        src != sourcePath.end() && dst != destinationPath.end() && *src == *dst;
        ++src, ++dst) {
    }
    if(src == sourcePath.end())
        return false;
    std::filesystem::copy(source, destination,
                          std::filesystem::copy_options::recursive |
                              std::filesystem::copy_options::overwrite_existing,
                          error);
    return !error;
}
