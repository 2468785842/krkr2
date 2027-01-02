#pragma once

#include <SDL3/SDL_events.h>
#include <string>

namespace krkr::sdl {
    // SDL owns IME and committed text only until the next event pump. A
    // callback may pump another dialog before this window has caught up.
    class DialogEvent {
        SDL_Event event_;
        std::string text_;

    public:
        explicit DialogEvent(const SDL_Event &event) : event_(event) {
            if(event.type == SDL_EVENT_TEXT_INPUT && event.text.text)
                text_ = event.text.text;
            if(event.type == SDL_EVENT_TEXT_EDITING && event.edit.text)
                text_ = event.edit.text;
        }

        SDL_Event Get() const {
            auto event = event_;
            if(event.type == SDL_EVENT_TEXT_INPUT)
                event.text.text = text_.c_str();
            if(event.type == SDL_EVENT_TEXT_EDITING)
                event.edit.text = text_.c_str();
            return event;
        }
    };

    // The host never enters TJS while enumerating windows or polling SDL.
    // The owning continuous hook drains these events on the engine thread.
    struct ModelessDialog {
        virtual void QueueEvent(const SDL_Event &event) = 0;
        virtual void OwnerClosing() = 0;

    protected:
        ~ModelessDialog() = default;
    };

    void RegisterModelessDialog(SDL_Window *window, ModelessDialog &dialog);
    void UnregisterModelessDialog(SDL_Window *window);
} // namespace krkr::sdl
