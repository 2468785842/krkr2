#pragma once

#include "Win32DialogBackend.h"
#include "Win32DialogConstants.h"

#include <unordered_set>

namespace krkr::dialog {
    // Decide before WM_INITDIALOG. Retrying after a script callback could
    // repeat file writes or invalidate the dialog a second time.
    inline bool SupportsTgui(const DialogTemplate &templ, bool /*modeless*/) {
        if(templ.cx <= 0 || templ.cy <= 0 || templ.items.empty())
            return false;
        std::unordered_set<int> ids;
        for(const auto &item : templ.items) {
            if(!ids.insert(item.id).second)
                return false;
            const int style = item.style;
            switch(item.type) {
                case ItemType::Button:
                    if((style & win32::BS_TYPEMASK) == win32::BS_OWNERDRAW)
                        break;
                    if((style & win32::BS_TYPEMASK) > win32::BS_DEFPUSHBUTTON)
                        return false;
                    [[fallthrough]];
                case ItemType::CheckBox:
                case ItemType::Radio:
                case ItemType::GroupBox:
                    if((style & win32::BS_TYPEMASK) == win32::BS_3STATE ||
                       (style & win32::BS_TYPEMASK) == win32::BS_AUTO3STATE ||
                       (style &
                        (win32::BS_ICON | win32::BS_BITMAP |
                         win32::BS_MULTILINE | win32::BS_PUSHLIKE)))
                        return false;
                    break;
                case ItemType::Edit:
                    if((style &
                        (win32::ES_NUMBER | win32::ES_UPPERCASE |
                         win32::ES_LOWERCASE)) ||
                       ((style & win32::ES_MULTILINE) &&
                        (style & win32::ES_PASSWORD)))
                        return false;
                    break;
                case ItemType::ListBox:
                    if(style &
                       (win32::LBS_MULTICOLUMN | win32::LBS_NODATA |
                        win32::LBS_NOSEL))
                        return false;
                    break;
                case ItemType::ComboBox:
                    break;
                case ItemType::ListView:
                    // Report/list layouts use a single selected row.
                    if((style & win32::LVS_TYPEMASK) == win32::LVS_SMALLICON ||
                       (style & win32::LVS_OWNERDATA))
                        return false;
                    break;
                case ItemType::Tab:
                    break;
                case ItemType::Static: {
                    const auto type = style & win32::SS_TYPEMASK;
                    if(type > win32::SS_RIGHT && type != win32::SS_BITMAP &&
                       type != win32::SS_OWNERDRAW)
                        return false;
                    break;
                }
                case ItemType::Bitmap:
                case ItemType::TrackBar:
                case ItemType::ScrollBar:
                case ItemType::Progress:
                    break;
                default:
                    return false;
            }
        }
        return true;
    }

    std::shared_ptr<DialogBackend> CreateTguiDialogHost();
} // namespace krkr::dialog
