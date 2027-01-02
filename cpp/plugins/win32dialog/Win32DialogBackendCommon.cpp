#include "Win32DialogBackend.h"
#include "Win32DialogConstants.h"
#include "HostDecls.h"
#include "dialog/SimpleDialogs.h"
#include "TVPDialog.h"
#include "MsgI18n.h"
#include "settings/Settings.h"

#include <charconv>
#include <cstdio>
#include <string>
#include <vector>

namespace krkr::dialog {
    namespace {
        bool UseMemory(const settings::Settings *options) {
            return TVPModalDialogsSuppressed() ||
                (options &&
                 (options->run.headless ||
                  options->launch.dialog == settings::DialogMode::Headless));
        }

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
        const auto options = settings::CurrentSettings();
        if(UseMemory(options.get())) {
            if(options && options->launch.dialogResult)
                return *options->launch.dialogResult;
            const auto index = (type >> 8) & 3u;
            return specs[index < specs.size() ? index : 0].id;
        }
        // The host returns a button index. Keep the visual order intact.
        std::vector<ttstr> labels;
        labels.reserve(specs.size());
        for(const auto &spec : specs)
            labels.emplace_back(spec.label);
        const ttstr title(caption), message(text);
        const int cancel = buttons == win32::MB_CANCELTRYCONTINUE ? 0 : -1;
        if(const auto selected = TryShowSimpleDialog(
               title, message, labels, nullptr, (type >> 8) & 3u, cancel)) {
            if(*selected >= 0 &&
               static_cast<std::size_t>(*selected) < specs.size())
                return specs[*selected].id;
            return win32::IDCANCEL;
        }
        const int index = TVPShowSimpleMessageBox(message, title, labels);
        if(index >= 0 && static_cast<std::size_t>(index) < specs.size())
            return specs[static_cast<std::size_t>(index)].id;
        // Android can dismiss the Activity while a prompt is pending.
        for(const auto &spec : specs)
            if(spec.id == win32::IDCANCEL)
                return win32::IDCANCEL;
        return specs.back().id;
    }

    namespace {
        constexpr int previewId = 100;
        constexpr int editBase = 101;
        constexpr int hexId = 104;
        constexpr int sliderBase = 201;

        DialogTemplate ColorTemplate(unsigned rgb) {
            constexpr int visible = win32::WS_CHILD | win32::WS_VISIBLE;
            constexpr int tab = visible | win32::WS_TABSTOP;
            DialogTemplate t;
            t.title = "RGB";
            t.style = static_cast<int>(win32::WS_POPUP | win32::WS_CAPTION |
                                       win32::WS_SYSMENU | win32::DS_CENTER);
            t.cx = 234;
            t.cy = 114;
            t.items.push_back({ previewId, "Static", ItemType::Static,
                                visible | win32::SS_BITMAP, 0, 12, 12, 56, 48,
                                "" });
            t.items.push_back({ hexId, "Static", ItemType::Static,
                                visible | win32::SS_CENTER, 0, 12, 62, 56, 13,
                                "" });
            for(int i = 0; i < 3; ++i) {
                const int y = 12 + i * 23;
                const auto channel = (rgb >> (16 - 8 * i)) & 255;
                t.items.push_back({ 110 + i, "Static", ItemType::Static,
                                    visible | win32::SS_CENTER, 0, 76, y + 2,
                                    12, 13, std::string(1, "RGB"[i]) });
                t.items.push_back(
                    { sliderBase + i, "msctls_trackbar32", ItemType::TrackBar,
                      tab | win32::TBS_NOTICKS, 0, 92, y, 92, 17, "" });
                t.items.push_back({ editBase + i, "Edit", ItemType::Edit,
                                    tab | win32::ES_RIGHT | win32::WS_BORDER, 0,
                                    189, y, 33, 17, std::to_string(channel) });
            }
            t.items.push_back({ win32::IDOK, "Button", ItemType::Button,
                                tab | win32::BS_DEFPUSHBUTTON, 0, 112, 83, 52,
                                19, std::string(i18n::Get("ui.dialog.ok")) });
            t.items.push_back({ win32::IDCANCEL, "Button", ItemType::Button,
                                tab, 0, 170, 83, 52, 19,
                                std::string(i18n::Get("ui.dialog.cancel")) });
            return t;
        }

        class ColorPicker final : public DialogCallback {
            DialogBackend &host;
            bool updating = false;

            bool Update() {
                unsigned value = 0;
                bool valid = true;
                for(int i = 0; i < 3; ++i) {
                    const auto text = host.GetItemText(editBase + i);
                    unsigned n = 0;
                    const auto end = text.data() + text.size();
                    const auto parsed = std::from_chars(text.data(), end, n);
                    if(parsed.ec != std::errc{} || parsed.ptr != end ||
                       n > 255) {
                        valid = false;
                        continue;
                    }
                    host.SendItemMessage(sliderBase + i, win32::TBM_SETPOS, 1,
                                         n);
                    value |= n << (16 - 8 * i);
                }
                host.SetItemEnabled(win32::IDOK, valid);
                if(valid && value != selected) {
                    selected = value;
                    char hex[8];
                    std::snprintf(hex, sizeof(hex), "#%06X", selected);
                    host.SetItemText(hexId, hex);
                    // A solid RGBA swatch fits into one stdio image chunk.
                    DialogImage image;
                    image.width = 112;
                    image.height = 96;
                    image.rgba.resize(image.width * image.height * 4);
                    for(std::size_t p = 0; p < image.rgba.size(); p += 4) {
                        image.rgba[p] = static_cast<std::uint8_t>(value >> 16);
                        image.rgba[p + 1] =
                            static_cast<std::uint8_t>(value >> 8);
                        image.rgba[p + 2] = static_cast<std::uint8_t>(value);
                        image.rgba[p + 3] = 255;
                    }
                    host.SetItemBitmap(previewId, image);
                }
                return valid;
            }

        public:
            unsigned selected = 0x1000000; // No swatch has been published yet.
            explicit ColorPicker(DialogBackend &backend) : host(backend) {}
            bool OnInit(int, long, long) override {
                for(int i = 0; i < 3; ++i) {
                    host.SendItemMessage(sliderBase + i, win32::TBM_SETRANGEMAX,
                                         1, 255);
                    host.SendItemMessage(editBase + i, win32::EM_LIMITTEXT, 3,
                                         0);
                }
                Update();
                host.SetItemFocus(editBase);
                host.SendItemMessage(editBase, win32::EM_SETSEL, 0, -1);
                return true;
            }
            bool OnCommand(int, long wp, long) override {
                if(wp == win32::IDOK) {
                    if(Update())
                        host.Close(win32::IDOK);
                } else if(wp == win32::IDCANCEL)
                    host.Close(win32::IDCANCEL);
                else if(!updating && (wp >> 16) == win32::EN_CHANGE)
                    Update();
                return true;
            }
            bool OnHScroll(int, long, long id) override {
                // GTK and AppKit report zero for lParam. Compare all channels
                // there, and leave unrelated, partially edited fields alone.
                updating = true;
                for(int i = 0; i < 3; ++i) {
                    if(id && id != sliderBase + i)
                        continue;
                    const auto value = host.SendItemMessage(
                        sliderBase + i, win32::TBM_GETPOS, 0, 0);
                    if(id || value != ((selected >> (16 - 8 * i)) & 255))
                        host.SetItemInt(editBase + i, static_cast<int>(value));
                }
                updating = false;
                Update();
                return true;
            }
            bool OnNotify(long, int, int, long) override { return false; }
            bool OnSize(int, long, long) override { return false; }
            bool OnVScroll(int, long, long) override { return false; }
        };
    } // namespace

    bool ShowPlatformColorDialog(unsigned &rgb, void *owner) {
        (void)owner;
        const auto t = ColorTemplate(rgb);
        DialogIdentity identity;
        auto backend = CreateDialogHost(identity, t, false);
        ColorPicker picker(*backend);
        if(!backend->Create(t, &picker))
            return false;
        int result;
        try {
            result = backend->Open(false);
        } catch(...) {
            backend->Destroy();
            throw;
        }
        backend->Destroy();
        if(result != win32::IDOK || picker.selected > 0xffffff)
            return false;
        rgb = picker.selected;
        return true;
    }
} // namespace krkr::dialog
