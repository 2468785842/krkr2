#include "Win32DialogMemory.h"
#include "TVPDialog.h"
#include "settings/Settings.h"
#include "sdl3/SdlHost.h"

#ifdef KRKR2_ENABLE_TGUI_DIALOG
#include "Win32DialogTgui.h"
#include "SdlGpu.h"
#include <SDL3/SDL_init.h>
#endif

#include <cstdio>
#include <stdexcept>

namespace krkr::dialog {
#ifndef _WIN32
    bool InitializeDialogControls(unsigned classes) {
        // Built-in controls don't require registration with the OS.
        return !(classes &
                 ~(win32::ICC_WIN95_CLASSES | win32::ICC_STANDARD_CLASSES));
    }
#endif
    std::shared_ptr<DialogBackend>
    CreateBuiltinDialogHost(DialogIdentity &identity,
                            [[maybe_unused]] const DialogTemplate &templ,
                            [[maybe_unused]] bool modeless) {
        const auto options = settings::CurrentSettings();
        const auto mode =
            options ? options->launch.dialog : settings::DialogMode::Auto;
        if(TVPModalDialogsSuppressed() || (options && options->run.headless) ||
           mode == settings::DialogMode::Headless) {
            const int command = options
                ? options->launch.dialogResult.value_or(win32::IDOK)
                : win32::IDOK;
            return std::make_shared<MemoryDialogBackend>(command);
        }
        bool protocol = mode == settings::DialogMode::Stdio;
#if defined(TVP_PLATFORM_ANDROID)
        protocol = protocol || mode == settings::DialogMode::Auto;
#endif
        if(protocol) {
            // Core prompts and plugin objects share the same session and ID
            // space.
            static std::uint64_t nextId = 0;
            if(!identity.id)
                identity.id = ++nextId;
            ++identity.generation;
            return CreateProtocolDialogHost(identity);
        }
#ifdef KRKR2_ENABLE_TGUI_DIALOG
        if(mode != settings::DialogMode::Native && SDL_IsMainThread() &&
           sdl::Active() && sdl::gpu::CurrentSharedDevice()) {
            if(SupportsTgui(templ, modeless))
                return CreateTguiDialogHost();
            std::fprintf(
                stderr,
                "[dialog] unsupported TGUI template, using native host\n");
        }
#endif
        return {};
    }

    std::shared_ptr<DialogBackend> CreateDialogHost(DialogIdentity &identity,
                                                    const DialogTemplate &templ,
                                                    bool modeless) {
        if(auto backend = CreateBuiltinDialogHost(identity, templ, modeless))
            return backend;
        if(!PlatformDialogBackendAvailable())
            throw std::runtime_error(
                "win32dialog: platform backend is not implemented");
        return CreatePlatformDialogBackend();
    }
} // namespace krkr::dialog
