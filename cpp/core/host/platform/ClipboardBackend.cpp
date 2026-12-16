#include "ClipboardBackend.h"

#include "ClipboardIntf.h"

#include <SDL3/SDL.h>
#include <string>

namespace {

    class SdlClipboardBackend final : public ITVPClipboardBackend {
    public:
        bool hasText() override { return SDL_HasClipboardText(); }

        bool getText(std::string &utf8) override {
            char *text = SDL_GetClipboardText();
            if(!text)
                return false;
            utf8.assign(text);
            SDL_free(text);
            return true;
        }

        bool setText(const std::string &utf8) override {
            return SDL_SetClipboardText(utf8.c_str());
        }
    };

    SdlClipboardBackend g_sdlClipboardBackend;

} // namespace

void TVPInitNativeClipboardBackend() {
    TVPSetClipboardBackend(&g_sdlClipboardBackend);
}
