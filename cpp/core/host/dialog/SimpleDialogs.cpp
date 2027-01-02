#include "Win32DialogBackend.h"
#include "Win32DialogConstants.h"
#include "SimpleDialogs.h"

#include "TVPDialog.h"
#include "app/SystemControl.h"
#include "sdl3/SdlHost.h"
#include "settings/Settings.h"

#include <algorithm>
#include <cstdio>

namespace krkr::dialog {
    namespace {
        constexpr int promptId = 0x7ffe;
        constexpr int inputId = 0x7fff;

        // Keep the visual order. Reserve IDCANCEL even when the Cancel
        // button comes first, as in MB_CANCELTRYCONTINUE.
        int ButtonId(int index, int count, int cancel) {
            if(count > 1 && index == cancel)
                return win32::IDCANCEL;
            if(index > cancel)
                --index;
            return index == 0 ? win32::IDOK : index + 2;
        }

        DialogTemplate MakeTemplate(const ttstr &caption, const ttstr &prompt,
                                    const std::vector<ttstr> &buttons,
                                    const ttstr *input, int count, int primary,
                                    int cancel) {
            DialogTemplate t;
            t.title = caption.AsU8String();
            t.style = static_cast<int>(win32::WS_POPUP | win32::WS_CAPTION |
                                       win32::WS_SYSMENU | win32::DS_CENTER);
            constexpr int margin = 12;
            constexpr int gap = 6;
            constexpr int visible = win32::WS_CHILD | win32::WS_VISIBLE;
            constexpr int columns = 4;
            int buttonWidth = 54;
            for(const auto &label : buttons)
                buttonWidth = std::max(
                    buttonWidth, 14 + 8 * std::min<int>(label.GetLen(), 10));
            const int stride = buttonWidth + gap;
            const int width =
                std::max(196, stride * std::min(columns, count) - gap);
            t.cx = width + 2 * margin;

            // Estimate wrapped lines conservatively for CJK. Long diagnostics
            // need a scrollable, read-only field rather than a clipped label.
            int lines = 1;
            int length = 0;
            for(const auto *p = prompt.c_str(); *p; ++p) {
                if(*p == '\n' || length >= width) {
                    ++lines;
                    length = 0;
                }
                if(*p != '\n')
                    length += *p < 128 ? 5 : 8;
            }
            const bool scroll = lines > 8;
            const int height = std::max(16, 12 * std::min(lines, 8) + 4);
            const int style = scroll
                ? win32::ES_READONLY | win32::ES_MULTILINE | win32::WS_VSCROLL
                : win32::SS_NOPREFIX;
            t.items.push_back({ promptId, scroll ? "Edit" : "Static",
                                scroll ? ItemType::Edit : ItemType::Static,
                                visible | style, 0, margin, margin, width,
                                height, prompt.AsU8String() });
            int y = margin + height + gap;
            if(input) {
                t.items.push_back(
                    { inputId, "Edit", ItemType::Edit,
                      visible | win32::WS_TABSTOP | win32::WS_BORDER |
                          win32::ES_AUTOHSCROLL,
                      0, margin, y, width, 18, input->AsU8String() });
                y += 18 + gap;
            }
            y += 4;
            for(int i = 0; i < count; ++i) {
                const int remaining =
                    std::min(columns - i % columns, count - i);
                const int x = margin + width + gap - remaining * stride;
                const int buttonStyle = i == primary ? win32::BS_DEFPUSHBUTTON
                                                     : win32::BS_PUSHBUTTON;
                t.items.push_back(
                    { ButtonId(i, count, cancel), "Button", ItemType::Button,
                      visible | static_cast<int>(win32::WS_TABSTOP) |
                          buttonStyle,
                      0, x, y, buttonWidth, 19,
                      buttons.empty() ? "OK" : buttons[i].AsU8String() });
                if(i % columns == columns - 1 && i + 1 < count)
                    y += 19 + gap;
            }
            t.cy = y + 19 + margin;
            return t;
        }

        struct SimpleCallback final : DialogCallback {
            DialogBackend &host;
            const int focus;
            ttstr *input;

            SimpleCallback(DialogBackend &backend, int button, ttstr *value) :
                host(backend), focus(value ? inputId : button), input(value) {}

            bool OnInit(int, long, long) override {
                host.SetItemFocus(focus);
                if(input)
                    host.SendItemMessage(inputId, win32::EM_SETSEL, 0, -1);
                return true;
            }
            bool OnCommand(int, long wp, long) override {
                if(wp <= 0 || wp >= promptId)
                    return false; // Ignore EN_CHANGE and other notifications.
                if(input && wp == win32::IDOK)
                    *input = ttstr(host.GetItemText(inputId));
                host.Close(static_cast<int>(wp));
                return true;
            }
            bool OnNotify(long, int, int, long) override { return false; }
            bool OnSize(int, long, long) override { return false; }
            bool OnHScroll(int, long, long) override { return false; }
            bool OnVScroll(int, long, long) override { return false; }
        };
    } // namespace

    std::optional<int>
    TryShowSimpleDialog(const ttstr &caption, const ttstr &prompt,
                        const std::vector<ttstr> &buttons, ttstr *input,
                        std::size_t defaultButton, int cancelButton) {
        const auto options = settings::CurrentSettings();
        const auto mode =
            options ? options->launch.dialog : settings::DialogMode::Auto;
        const bool memory = mode == settings::DialogMode::Headless;
        if(TVPModalDialogsSuppressed() || (options && options->run.headless)) {
            if(!input)
                std::fprintf(stderr, "[%s] %s\n", caption.AsU8String().c_str(),
                             prompt.AsU8String().c_str());
            if(!memory)
                return 0;
        }
        // Script exceptions disable event dispatch before showing a single
        // acknowledgement. Scripts can also disable events around a prompt.
        // Keep input and multi-button prompts interactive in that case.
        if(!memory &&
           (!sdl::Active() || std::this_thread::get_id() != TVPMainThreadID ||
            (!input && buttons.size() <= 1 &&
             mode != settings::DialogMode::Stdio && TVPSystemControl &&
             !TVPSystemControl->GetEventEnabled())))
            return std::nullopt;
        if(buttons.size() >= promptId)
            return -1;
        const int count = std::max(1, static_cast<int>(buttons.size()));
        const int primary = defaultButton < buttons.size()
            ? static_cast<int>(defaultButton)
            : 0;
        const int cancel = cancelButton >= 0 && cancelButton < count
            ? cancelButton
            : count - 1;
        auto t = MakeTemplate(caption, prompt, buttons, input, count, primary,
                              cancel);
        DialogIdentity identity;
        auto backend = CreateBuiltinDialogHost(identity, t, false);
#ifdef _WIN32
        // The native adapter preserves button order and focus for script
        // prompts even if stderr is redirected. Startup errors still use the
        // original SDL path, which can run without an active engine window.
        if(!backend && (input || mode == settings::DialogMode::Native))
            backend = CreatePlatformDialogBackend();
#endif
        if(!backend)
            return std::nullopt;
        SimpleCallback callback(*backend, ButtonId(primary, count, cancel),
                                input);
        if(!backend->Create(t, &callback))
            return -1;
        int id;
        try {
            id = backend->Open(false);
        } catch(...) {
            backend->Destroy();
            throw;
        }
        backend->Destroy();
        for(int i = 0; i < count; ++i)
            if(ButtonId(i, count, cancel) == id)
                return i;
        return input ? -1 : cancel;
    }
} // namespace krkr::dialog
