// Compiled only for isolated fixtures in explicit UI contract builds.
// Send through SDL's queue, never directly to the TGUI or TJS callbacks.
#include <SDL3/SDL.h>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <stdexcept>
#include <string>

void TVPUpdateSDLDialogContract(const std::filesystem::path &request) {
    std::ifstream input(request);
    if(!input)
        return;

    std::string title, action;
    if(!(input >> std::quoted(title) >> action))
        throw std::runtime_error("Incomplete dialog contract request");
    int count = 0;
    std::unique_ptr<SDL_Window *, decltype(&SDL_free)> windows(
        SDL_GetWindows(&count), SDL_free);
    SDL_Window *window = nullptr;
    for(int i = 0; i < count; ++i) {
        if(title == SDL_GetWindowTitle(windows.get()[i])) {
            window = windows.get()[i];
            break;
        }
    }

    // Only acknowledge the requested window state, including hidden vs.
    // destroyed, after the engine has actually reached it.
    if(action == "absent") {
        if(window)
            return;
    } else {
        if(!window)
            return;
        const bool hidden = SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN;
        if(hidden != (action == "hidden"))
            return;
        const auto id = SDL_GetWindowID(window);
        SDL_Event event{};
        const auto push = [&](SDL_EventType type) {
            event.type = type;
            if(!SDL_PushEvent(&event))
                throw std::runtime_error(SDL_GetError());
        };
        if(action == "click") {
            float x, y;
            int width, height;
            if(!(input >> x >> y) || !(0 <= x && x < 1 && 0 <= y && y < 1) ||
               !SDL_GetWindowSize(window, &width, &height))
                throw std::runtime_error("Invalid dialog click");
            event.motion.windowID = id;
            event.motion.x = x * width;
            event.motion.y = y * height;
            push(SDL_EVENT_MOUSE_MOTION);
            event = {};
            event.button.windowID = id;
            event.button.x = x * width;
            event.button.y = y * height;
            event.button.button = SDL_BUTTON_LEFT;
            event.button.clicks = 1;
            event.button.down = true;
            push(SDL_EVENT_MOUSE_BUTTON_DOWN);
            event.button.down = false;
            push(SDL_EVENT_MOUSE_BUTTON_UP);
        } else if(action == "key") {
            std::string name, modifier;
            if(!(input >> name >> modifier))
                throw std::runtime_error("Missing dialog key");
            const auto code = SDL_GetScancodeFromName(name.c_str());
            if(code == SDL_SCANCODE_UNKNOWN ||
               (modifier != "none" && modifier != "ctrl" &&
                modifier != "shift"))
                throw std::runtime_error("Invalid dialog key");
            event.key.windowID = id;
            event.key.scancode = code;
            event.key.mod = modifier == "ctrl" ? SDL_KMOD_LCTRL
                : modifier == "shift"          ? SDL_KMOD_LSHIFT
                                               : SDL_KMOD_NONE;
            event.key.key = SDL_GetKeyFromScancode(code, event.key.mod, true);
            event.key.down = true;
            push(SDL_EVENT_KEY_DOWN);
            event.key.mod = SDL_KMOD_NONE;
            event.key.down = false;
            push(SDL_EVENT_KEY_UP);
        } else if(action == "text") {
            // One command per engine pump. SDL owns no copy of pushed text.
            static std::string text;
            if(!(input >> std::quoted(text)))
                throw std::runtime_error("Missing dialog text");
            event.text.windowID = id;
            event.text.text = text.c_str();
            push(SDL_EVENT_TEXT_INPUT);
        } else if(action == "close") {
            event.window.windowID = id;
            push(SDL_EVENT_WINDOW_CLOSE_REQUESTED);
        } else if(action == "restore") {
            event.window.windowID = id;
            push(SDL_EVENT_WINDOW_FOCUS_GAINED);
            event = {};
            event.key.windowID = id;
            event.key.key = SDLK_F3;
            event.key.scancode = SDL_SCANCODE_F3;
            event.key.down = true;
            push(SDL_EVENT_KEY_DOWN);
            event.key.down = false;
            push(SDL_EVENT_KEY_UP);
        } else if(action != "visible" && action != "hidden")
            throw std::runtime_error("Unknown dialog contract request");
    }
    input.close();
    std::filesystem::remove(request);
}
