#include "Win32DialogBackend.h"
#include "Win32DialogConstants.h"

#include "HostDecls.h"
#include "TVPDialog.h"

#include <string>
#include <vector>

namespace krkr::dialog {
    namespace {
        struct ButtonSpec {
            const char *label;
            int id;
        };
    } // namespace

    int ShowPlatformMessageBox(void *owner, const std::string &text,
                               const std::string &caption, unsigned type) {
        (void)owner;
        const unsigned buttons = type & 0xFu;
        std::vector<ButtonSpec> specs;
        switch(buttons) {
            case 1: // MB_OKCANCEL
                specs = { { "OK", win32::IDOK },
                          { "Cancel", win32::IDCANCEL } };
                break;
            case 2: // MB_ABORTRETRYIGNORE
                specs = { { "Abort", win32::IDABORT },
                          { "Retry", win32::IDRETRY },
                          { "Ignore", win32::IDIGNORE } };
                break;
            case 3: // MB_YESNOCANCEL
                specs = { { "Yes", win32::IDYES },
                          { "No", win32::IDNO },
                          { "Cancel", win32::IDCANCEL } };
                break;
            case 4: // MB_YESNO
                specs = { { "Yes", win32::IDYES }, { "No", win32::IDNO } };
                break;
            case 5: // MB_RETRYCANCEL
                specs = { { "Retry", win32::IDRETRY },
                          { "Cancel", win32::IDCANCEL } };
                break;
            case win32::MB_CANCELTRYCONTINUE:
                specs = { { "Cancel", win32::IDCANCEL },
                          { "Try Again", win32::IDTRYAGAIN },
                          { "Continue", win32::IDCONTINUE } };
                break;
            default: // MB_OK
                specs = { { "OK", win32::IDOK } };
                break;
        }
        if(TVPModalDialogsSuppressed()) {
            const auto index = (type >> 8) & 3u;
            return specs[index < specs.size() ? index : 0].id;
        }
        // The host returns a button index. Keep the visual order intact.
        std::vector<ttstr> labels;
        labels.reserve(specs.size());
        for(const auto &spec : specs)
            labels.emplace_back(spec.label);
        const int index = TVPShowSimpleMessageBox(
            ttstr(text.c_str()), ttstr(caption.c_str()), labels);
        if(index >= 0 && static_cast<std::size_t>(index) < specs.size())
            return specs[static_cast<std::size_t>(index)].id;
        // Android can dismiss the Activity while a prompt is pending.
        for(const auto &spec : specs)
            if(spec.id == win32::IDCANCEL)
                return win32::IDCANCEL;
        return specs.back().id;
    }

    bool ShowPlatformColorDialog(unsigned &rgb, void *owner) {
        (void)rgb;
        (void)owner;
        return false;
    }
} // namespace krkr::dialog
