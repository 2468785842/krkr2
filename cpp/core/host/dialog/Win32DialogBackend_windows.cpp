#include "Win32DialogBackend.h"
#include "Win32DialogDrawing.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace krkr::dialog {
    bool InitializeDialogControls(unsigned classes) {
        const INITCOMMONCONTROLSEX controls{ sizeof(INITCOMMONCONTROLSEX),
                                             classes };
        return InitCommonControlsEx(&controls) != FALSE;
    }

    namespace {
        std::wstring Wide(const std::string &s) {
            const auto size =
                MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
            std::wstring result(size, L'\0');
            if(size) {
                MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, result.data(),
                                    size);
                result.pop_back();
            }
            return result;
        }

        std::string Utf8(const wchar_t *s, int length) {
            const auto size = WideCharToMultiByte(CP_UTF8, 0, s, length,
                                                  nullptr, 0, nullptr, nullptr);
            std::string result(size, '\0');
            if(size)
                WideCharToMultiByte(CP_UTF8, 0, s, length, result.data(), size,
                                    nullptr, nullptr);
            return result;
        }

        // Only instantiate standard control classes. A script-supplied class
        // name must never start an arbitrary registered window procedure.
        const wchar_t *ControlClass(const DialogItemTemplate &item) {
            switch(item.type) {
                case ItemType::Button:
                case ItemType::CheckBox:
                case ItemType::Radio:
                case ItemType::GroupBox:
                    return WC_BUTTONW;
                case ItemType::Edit:
                    return WC_EDITW;
                case ItemType::Static:
                case ItemType::Bitmap:
                    return WC_STATICW;
                case ItemType::ListBox:
                    return WC_LISTBOXW;
                case ItemType::ComboBox:
                    return WC_COMBOBOXW;
                case ItemType::ScrollBar:
                    return WC_SCROLLBARW;
                case ItemType::TrackBar:
                    return TRACKBAR_CLASSW;
                case ItemType::ListView:
                    return WC_LISTVIEWW;
                case ItemType::Tab:
                    return WC_TABCONTROLW;
                case ItemType::Progress:
                    return PROGRESS_CLASSW;
                default:
                    break;
            }
            const auto name = Wide(item.windowClass);
            for(auto cls :
                { WC_BUTTONW, WC_EDITW, WC_STATICW, WC_LISTBOXW, WC_COMBOBOXW,
                  WC_SCROLLBARW, TRACKBAR_CLASSW, WC_LISTVIEWW, WC_TABCONTROLW,
                  PROGRESS_CLASSW, WC_TREEVIEWW, WC_HEADERW, UPDOWN_CLASSW,
                  STATUSCLASSNAMEW, HOTKEY_CLASSW })
                if(_wcsicmp(name.c_str(), cls) == 0)
                    return cls;
            return nullptr;
        }

        DWORD ChildStyle(const wchar_t *cls, long style) {
            // Owner-drawn controls without HASSTRINGS keep an ADDSTRING
            // pointer as item data. Our temporary UTF-16 buffers must be
            // copied by USER32. Numeric item data is supplied separately.
            if(_wcsicmp(cls, WC_LISTBOXW) == 0 &&
               (style & (LBS_OWNERDRAWFIXED | LBS_OWNERDRAWVARIABLE)))
                style = (style & ~LBS_NODATA) | LBS_HASSTRINGS;
            if(_wcsicmp(cls, WC_COMBOBOXW) == 0 &&
               (style & (CBS_OWNERDRAWFIXED | CBS_OWNERDRAWVARIABLE)))
                style |= CBS_HASSTRINGS;
            return (style & ~WS_POPUP) | WS_CHILD;
        }

        // DLGTEMPLATEEX is a variable-length sequence of WORDs. Each control
        // starts on a DWORD boundary. Let the OS do DLU layout, font selection,
        // keyboard navigation, radio grouping and default button handling.
        class NativeTemplate {
            std::vector<WORD> words_;

            void Dword(DWORD value) {
                words_.push_back(LOWORD(value));
                words_.push_back(HIWORD(value));
            }
            void Text(const std::wstring &s) {
                // 0xffff would start a resource ordinal instead of a string.
                if(!s.empty() && s.front() == 0xffff)
                    throw std::invalid_argument("Invalid dialog text");
                words_.insert(words_.end(), s.begin(), s.end());
                words_.push_back(0);
            }
            void Bounds(int x, int y, int cx, int cy) {
                for(int v : { x, y, cx, cy }) {
                    if(v < SHRT_MIN || v > SHRT_MAX)
                        throw std::invalid_argument("Invalid dialog bounds");
                    words_.push_back(static_cast<WORD>(v));
                }
            }

        public:
            bool Build(const DialogTemplate &t) {
                if(t.items.size() > USHRT_MAX)
                    return false;
                words_ = { 1, 0xffff };
                Dword(0); // help ID
                Dword(t.exStyle);
                auto style = t.style ? static_cast<DWORD>(t.style)
                                     : WS_CAPTION | WS_SYSMENU | DS_CENTER;
                Dword((style & ~(WS_CHILD | WS_VISIBLE | DS_CONTROL)) |
                      WS_POPUP | DS_SETFONT);
                words_.push_back(static_cast<WORD>(t.items.size()));
                Bounds(t.x, t.y, t.cx, t.cy);
                words_.push_back(0); // no menu
                words_.push_back(0); // standard dialog class
                Text(Wide(t.title));
                words_.push_back(
                    static_cast<WORD>(std::clamp(t.pointSize, 1, 255)));
                words_.push_back(
                    static_cast<WORD>(std::clamp(t.weight, 0, 1000)));
                words_.push_back(MAKEWORD(t.italic, DEFAULT_CHARSET));
                Text(t.typeFace.empty() ? L"Segoe UI" : Wide(t.typeFace));

                for(const auto &item : t.items) {
                    const auto cls = ControlClass(item);
                    if(!cls)
                        return false;
                    if(words_.size() % 2)
                        words_.push_back(0);
                    Dword(0);
                    Dword(item.exStyle);
                    DWORD control = item.style;
                    if(!(control & WS_CHILD))
                        control |= WS_VISIBLE;
                    Dword(ChildStyle(cls, control));
                    Bounds(item.x, item.y, item.cx, item.cy);
                    Dword(item.id);
                    Text(cls);
                    Text(Wide(item.text));
                    words_.push_back(0); // no creation data
                }
                return true;
            }

            const DLGTEMPLATE *Data() const {
                return reinterpret_cast<const DLGTEMPLATE *>(words_.data());
            }
        };

        // Both paths use top-down BGRA. STATIC needs opaque colors with a
        // zero reserved byte. GdiAlphaBlend needs premultiplied channels.
        HBITMAP MakeBitmap(const DialogImage &image, bool keepAlpha = false) {
            if(image.width <= 0 || image.height <= 0 ||
               image.rgba.size() / 4 / image.width <
                   static_cast<size_t>(image.height))
                return nullptr;
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth = image.width;
            info.bmiHeader.biHeight = -image.height;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            info.bmiHeader.biCompression = BI_RGB;
            void *bits = nullptr;
            auto bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS,
                                           &bits, nullptr, 0);
            if(!bitmap)
                return nullptr;
            auto *dst = static_cast<RGBQUAD *>(bits);
            const auto *src = image.rgba.data();
            const auto bg =
                keepAlpha ? RGB(0, 0, 0) : GetSysColor(COLOR_BTNFACE);
            const auto count = static_cast<size_t>(image.width) * image.height;
            for(size_t i = 0; i < count; ++i, src += 4) {
                const auto blend = [alpha = src[3]](int channel, int face) {
                    return static_cast<BYTE>(
                        (channel * alpha + face * (255 - alpha) + 127) / 255);
                };
                dst[i] = { blend(src[2], GetBValue(bg)),
                           blend(src[1], GetGValue(bg)),
                           blend(src[0], GetRValue(bg)),
                           static_cast<BYTE>(keepAlpha ? src[3] : 0) };
            }
            return bitmap;
        }

        void PaintDrawing(HDC target, const RECT &rect,
                          const DialogImage &image) {
            auto bitmap = MakeBitmap(image, true);
            if(!bitmap)
                return;
            if(auto source = CreateCompatibleDC(target)) {
                if(auto old = SelectObject(source, bitmap)) {
                    GdiAlphaBlend(target, rect.left, rect.top, image.width,
                                  image.height, source, 0, 0, image.width,
                                  image.height,
                                  { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA });
                    SelectObject(source, old);
                }
                DeleteDC(source);
            }
            DeleteObject(bitmap);
        }

        bool IsClass(HWND item, const wchar_t *name) {
            wchar_t cls[64];
            return GetClassNameW(item, cls, 64) && _wcsicmp(cls, name) == 0;
        }

        // Never send an arbitrary script value as a pointer or OS handle.
        // WM_USER offsets overlap between common controls, so match both
        // the message and the actual class of the receiving HWND.
        bool IsScalarMessage(HWND item, UINT msg) {
            switch(msg) {
                case WM_GETTEXTLENGTH:
                    return true;
                case BM_GETCHECK:
                case BM_SETCHECK:
                case BM_GETSTATE:
                case BM_SETSTATE:
                case BM_SETSTYLE:
                case BM_CLICK:
                    return IsClass(item, WC_BUTTONW);
                case EM_SETSEL:
                case EM_SCROLL:
                case EM_LINESCROLL:
                case EM_SCROLLCARET:
                case EM_GETMODIFY:
                case EM_SETMODIFY:
                case EM_GETLINECOUNT:
                case EM_LINEINDEX:
                case EM_LINELENGTH:
                case EM_LIMITTEXT:
                case EM_GETLIMITTEXT:
                case EM_LINEFROMCHAR:
                case EM_EMPTYUNDOBUFFER:
                case EM_GETFIRSTVISIBLELINE:
                case EM_SETREADONLY:
                case EM_SETMARGINS:
                case EM_GETMARGINS:
                    return IsClass(item, WC_EDITW);
                case LB_DELETESTRING:
                case LB_RESETCONTENT:
                case LB_SETSEL:
                case LB_SETCURSEL:
                case LB_SELITEMRANGE:
                case LB_SELITEMRANGEEX:
                case LB_GETSEL:
                case LB_GETSELCOUNT:
                case LB_GETCURSEL:
                case LB_GETCARETINDEX:
                case LB_SETCARETINDEX:
                case LB_GETANCHORINDEX:
                case LB_SETANCHORINDEX:
                case LB_GETTEXTLEN:
                case LB_GETCOUNT:
                case LB_GETTOPINDEX:
                case LB_SETTOPINDEX:
                case LB_GETITEMDATA:
                case LB_SETITEMDATA:
                case LB_SETITEMHEIGHT:
                case LB_GETITEMHEIGHT:
                    return IsClass(item, WC_LISTBOXW);
                case CB_DELETESTRING:
                case CB_GETCOUNT:
                case CB_GETCURSEL:
                case CB_GETLBTEXTLEN:
                case CB_LIMITTEXT:
                case CB_SETEDITSEL:
                case CB_RESETCONTENT:
                case CB_SETCURSEL:
                case CB_GETTOPINDEX:
                case CB_SETTOPINDEX:
                case CB_GETITEMDATA:
                case CB_SETITEMDATA:
                case CB_GETITEMHEIGHT:
                case CB_SETITEMHEIGHT:
                case CB_SHOWDROPDOWN:
                case CB_GETDROPPEDSTATE:
                case CB_GETDROPPEDWIDTH:
                case CB_SETDROPPEDWIDTH:
                    return IsClass(item, WC_COMBOBOXW);
                case TCM_DELETEITEM:
                case TCM_DELETEALLITEMS:
                case TCM_GETITEMCOUNT:
                case TCM_GETCURSEL:
                case TCM_SETCURSEL:
                    return IsClass(item, WC_TABCONTROLW);
                case LVM_GETITEMCOUNT:
                case LVM_DELETEITEM:
                case LVM_DELETEALLITEMS:
                case LVM_GETNEXTITEM:
                case LVM_DELETECOLUMN:
                case LVM_GETCOLUMNWIDTH:
                case LVM_SETCOLUMNWIDTH:
                case LVM_GETTOPINDEX:
                case LVM_GETITEMSTATE:
                case LVM_GETSELECTEDCOUNT:
                case LVM_SETEXTENDEDLISTVIEWSTYLE:
                case LVM_GETEXTENDEDLISTVIEWSTYLE:
                case LVM_GETSELECTIONMARK:
                case LVM_SETSELECTIONMARK:
                    return IsClass(item, WC_LISTVIEWW);
                default:
                    if(IsClass(item, TRACKBAR_CLASSW))
                        return (msg >= TBM_GETPOS && msg <= TBM_SETSELEND) ||
                            (msg >= TBM_GETTICPOS && msg <= TBM_GETLINESIZE);
                    if(IsClass(item, PROGRESS_CLASSW))
                        return msg == PBM_SETRANGE || msg == PBM_SETPOS ||
                            msg == PBM_SETRANGE32 || msg == PBM_GETPOS ||
                            msg == PBM_SETSTATE;
                    return false;
            }
        }

        bool IsTextMessage(HWND item, UINT msg) {
            switch(msg) {
                case WM_SETTEXT:
                    return true;
                case EM_REPLACESEL:
                    return IsClass(item, WC_EDITW);
                case LB_ADDSTRING:
                case LB_INSERTSTRING:
                case LB_SELECTSTRING:
                case LB_FINDSTRING:
                case LB_FINDSTRINGEXACT:
                    return IsClass(item, WC_LISTBOXW);
                case CB_ADDSTRING:
                case CB_INSERTSTRING:
                case CB_SELECTSTRING:
                case CB_FINDSTRING:
                case CB_FINDSTRINGEXACT:
                    return IsClass(item, WC_COMBOBOXW);
                default:
                    return false;
            }
        }

        // The script passes a row/column index and a UTF-8 string. Keep both
        // the converted text and the control-specific struct local to this
        // synchronous call. Never interpret a numeric lParam as a pointer.
        long InsertText(HWND item, UINT msg, WPARAM index,
                        const std::string *text) {
            if(!text || index > INT_MAX)
                return -1;
            auto value = Wide(*text);
            if(msg == TCM_INSERTITEMW && IsClass(item, WC_TABCONTROLW)) {
                TCITEMW tab{};
                tab.mask = TCIF_TEXT;
                tab.pszText = value.data();
                return static_cast<long>(SendMessageW(
                    item, msg, index, reinterpret_cast<LPARAM>(&tab)));
            }
            if(!IsClass(item, WC_LISTVIEWW))
                return -1;
            if(msg == LVM_INSERTITEMW) {
                LVITEMW row{};
                row.mask = LVIF_TEXT;
                row.iItem = static_cast<int>(index);
                row.pszText = value.data();
                return static_cast<long>(
                    SendMessageW(item, msg, 0, reinterpret_cast<LPARAM>(&row)));
            }
            if(msg == LVM_INSERTCOLUMNW) {
                LVCOLUMNW column{};
                column.mask = LVCF_TEXT | LVCF_WIDTH;
                column.pszText = value.data();
                column.cx = 80;
                return static_cast<long>(SendMessageW(
                    item, msg, index, reinterpret_cast<LPARAM>(&column)));
            }
            return -1;
        }

        std::string WindowText(HWND item) {
            if(!item)
                return {};
            const int size = GetWindowTextLengthW(item) + 1;
            std::wstring text(size, L'\0');
            const int n = GetWindowTextW(item, text.data(), size);
            return Utf8(text.c_str(), n);
        }

        std::string RowText(HWND control, int type, int index) {
            if(index < 0)
                return {};
            if(type == ODT_LISTBOX || type == ODT_COMBOBOX) {
                const bool combo = type == ODT_COMBOBOX;
                const auto n = SendMessageW(
                    control, combo ? CB_GETLBTEXTLEN : LB_GETTEXTLEN, index, 0);
                if(n < 0 || n >= INT_MAX)
                    return {};
                std::wstring text(static_cast<size_t>(n) + 1, L'\0');
                const auto copied =
                    SendMessageW(control, combo ? CB_GETLBTEXT : LB_GETTEXT,
                                 index, reinterpret_cast<LPARAM>(text.data()));
                return copied > 0 ? Utf8(text.data(), static_cast<int>(copied))
                                  : std::string{};
            }
            // Tabs and list views have no length query. Retry when the
            // returned string may have been truncated.
            for(int size = 128; size <= 65536; size *= 2) {
                std::wstring text(size, L'\0');
                if(type == ODT_TAB) {
                    TCITEMW tab{};
                    tab.mask = TCIF_TEXT;
                    tab.pszText = text.data();
                    tab.cchTextMax = size;
                    if(!SendMessageW(control, TCM_GETITEMW, index,
                                     reinterpret_cast<LPARAM>(&tab)))
                        return {};
                } else if(type == ODT_LISTVIEW) {
                    LVITEMW row{};
                    row.pszText = text.data();
                    row.cchTextMax = size;
                    SendMessageW(control, LVM_GETITEMTEXTW, index,
                                 reinterpret_cast<LPARAM>(&row));
                } else {
                    return {};
                }
                const int length = static_cast<int>(wcslen(text.c_str()));
                if(length < size - 1 || size == 65536)
                    return Utf8(text.data(), length);
            }
            return {};
        }

        void PaintItem(const DRAWITEMSTRUCT &native,
                       const DialogDrawItem &draw) {
            const auto text = Wide(draw.text);
            const auto dc = native.hDC;
            auto bounds = native.rcItem;
            const auto image = RasterizeDrawing(
                draw, bounds.right - bounds.left, bounds.bottom - bounds.top);
            const int saved = SaveDC(dc);
            if(!saved)
                return;
            IntersectClipRect(dc, bounds.left, bounds.top, bounds.right,
                              bounds.bottom);
            const auto color = [](int rgb, int fallback) {
                return rgb < 0 ? GetSysColor(fallback)
                               : RGB(rgb >> 16, rgb >> 8, rgb);
            };
            const bool button = native.CtlType == ODT_BUTTON;
            const bool panel = button || native.CtlType == ODT_STATIC ||
                native.CtlType == ODT_TAB;
            const bool selected = (native.itemState & ODS_SELECTED) != 0;
            const bool disabled =
                (native.itemState & (ODS_DISABLED | ODS_GRAYED)) != 0;
            const int bg = panel ? COLOR_BTNFACE
                : selected       ? COLOR_HIGHLIGHT
                                 : COLOR_WINDOW;
            const int fg = disabled ? COLOR_GRAYTEXT
                : panel             ? COLOR_BTNTEXT
                : selected          ? COLOR_HIGHLIGHTTEXT
                                    : COLOR_WINDOWTEXT;
            SetDCBrushColor(dc, color(draw.background, bg));
            FillRect(dc, &bounds,
                     static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            if(button)
                DrawEdge(dc, &bounds, selected ? EDGE_SUNKEN : EDGE_RAISED,
                         BF_RECT | BF_ADJUST);
            // DrawEdge adjusts the text box. Commands always use the whole
            // item, including the original origin and the DC's existing clip.
            if(!image.rgba.empty())
                PaintDrawing(dc, native.rcItem, image);
            SetTextColor(dc, color(draw.foreground, fg));
            SetBkMode(dc, TRANSPARENT);
            if((native.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS)
                DrawFocusRect(dc, &bounds);
            InflateRect(&bounds, -3, 0);
            const UINT alignment =
                button || native.CtlType == ODT_TAB ? DT_CENTER : DT_LEFT;
            DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &bounds,
                      alignment | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX |
                          DT_END_ELLIPSIS);
            RestoreDC(dc, saved);
        }

        class WindowsDialog final : public DialogBackend {
            NativeTemplate template_;
            DialogCallback *callback_ = nullptr;
            HWND window_ = nullptr;
            HWND locked_ = nullptr;
            bool modal_ = false;
            bool closed_ = false;
            std::unordered_map<HWND, HBITMAP> bitmaps_;
            HICON icon_ = nullptr;
            HWND progress_ = nullptr;
            double progressValue_ = 0;
            bool progressCanceled_ = false;
            const std::string *inserting_ = nullptr;
            bool inOwnerCallback_ = false;

            HWND Item(int id) const {
                return window_ ? GetDlgItem(window_, id) : nullptr;
            }

            bool OwnerCallback(HWND child, UINT msg, DialogDrawItem &draw) {
                if(!IsValid() || !callback_ || GetParent(child) != window_)
                    return false;
                const auto owner = window_;
                if(!inOwnerCallback_) {
                    inOwnerCallback_ = true;
                    callback_->OnOwnerItem(msg, draw);
                    inOwnerCallback_ = false;
                }
                // A script may close, destroy or replace a dialog from the
                // callback. In particular its borrowed HDC may be gone.
                return IsValid() && window_ == owner && callback_ &&
                    GetParent(child) == owner;
            }

            bool MeasureItem(MEASUREITEMSTRUCT &native) {
                const auto child = Item(native.CtlID);
                if(!child)
                    return false;
                DialogDrawItem draw;
                draw.id = static_cast<int>(native.CtlID);
                draw.type = static_cast<int>(native.CtlType);
                const auto style = GetWindowLongW(child, GWL_STYLE);
                bool variable = false;
                if(draw.type == ODT_LISTBOX && IsClass(child, WC_LISTBOXW))
                    variable = (style & LBS_OWNERDRAWVARIABLE) != 0;
                else if(draw.type == ODT_COMBOBOX &&
                        IsClass(child, WC_COMBOBOXW))
                    variable = (style & CBS_OWNERDRAWVARIABLE) != 0;
                else if(draw.type != ODT_LISTVIEW ||
                        !IsClass(child, WC_LISTVIEWW))
                    return false;
                // Fixed controls do not initialize itemID or itemData.
                // For a variable row USER32 can put a temporary text pointer
                // in itemData. Use the UTF-8 argument of the active insertion.
                if(variable) {
                    draw.index = static_cast<int>(native.itemID);
                    if(draw.index < 0)
                        return false;
                    if(inserting_)
                        draw.text = *inserting_;
                }
                if(OwnerCallback(child, WM_MEASUREITEM, draw))
                    native.itemHeight = draw.height > 0 && draw.height <= 255
                        ? draw.height
                        : 22;
                return true;
            }

            void MeasureFixedControls() {
                // USER32 sent the initial WM_MEASUREITEM before WM_INITDIALOG
                // established DWLP_USER. Repeat that measurement before TJS
                // onInit, using the native row-height API of each control.
                for(auto child = GetWindow(window_, GW_CHILD); child;
                    child = GetWindow(child, GW_HWNDNEXT)) {
                    const auto style = GetWindowLongW(child, GWL_STYLE);
                    MEASUREITEMSTRUCT measure{};
                    measure.CtlID = GetDlgCtrlID(child);
                    if((style & LBS_OWNERDRAWFIXED) &&
                       IsClass(child, WC_LISTBOXW))
                        measure.CtlType = ODT_LISTBOX;
                    else if((style & CBS_OWNERDRAWFIXED) &&
                            IsClass(child, WC_COMBOBOXW))
                        measure.CtlType = ODT_COMBOBOX;
                    else if((style & LVS_OWNERDRAWFIXED) &&
                            IsClass(child, WC_LISTVIEWW)) {
                        // List views measure their report rows on a size
                        // notification. Repeat it with the existing dimensions
                        // instead of moving or resizing the user's control.
                        RECT r{};
                        ::GetWindowRect(child, &r);
                        WINDOWPOS pos{ child,
                                       nullptr,
                                       0,
                                       0,
                                       r.right - r.left,
                                       r.bottom - r.top,
                                       SWP_NOZORDER | SWP_NOACTIVATE |
                                           SWP_NOMOVE | SWP_FRAMECHANGED };
                        SendMessageW(child, WM_WINDOWPOSCHANGED, 0,
                                     reinterpret_cast<LPARAM>(&pos));
                    }
                    if(measure.CtlType && MeasureItem(measure) && IsValid() &&
                       measure.itemHeight)
                        SendMessageW(child,
                                     measure.CtlType == ODT_LISTBOX
                                         ? LB_SETITEMHEIGHT
                                         : CB_SETITEMHEIGHT,
                                     0, measure.itemHeight);
                    if(!IsValid())
                        break;
                }
            }

            bool DrawItem(const DRAWITEMSTRUCT &native) {
                const auto child = native.hwndItem;
                if(native.CtlType == ODT_MENU || !native.hDC || !child ||
                   GetParent(child) != window_)
                    return false;
                DialogDrawItem draw;
                draw.id = static_cast<int>(native.CtlID);
                draw.type = static_cast<int>(native.CtlType);
                draw.action = static_cast<int>(native.itemAction);
                draw.state = static_cast<int>(native.itemState);
                const auto &r = native.rcItem;
                draw.rect = { r.left, r.top, r.right, r.bottom };
                draw.height = r.bottom - r.top;
                if((draw.type == ODT_BUTTON && IsClass(child, WC_BUTTONW)) ||
                   (draw.type == ODT_STATIC && IsClass(child, WC_STATICW))) {
                    draw.index = 0;
                    // Several static labels may share IDC_STATIC.
                    draw.text = WindowText(child);
                } else {
                    draw.index = static_cast<int>(native.itemID);
                    const bool list =
                        draw.type == ODT_LISTBOX && IsClass(child, WC_LISTBOXW);
                    const bool combo = draw.type == ODT_COMBOBOX &&
                        IsClass(child, WC_COMBOBOXW);
                    if(!list && !combo &&
                       !(draw.type == ODT_TAB &&
                         IsClass(child, WC_TABCONTROLW)) &&
                       !(draw.type == ODT_LISTVIEW &&
                         IsClass(child, WC_LISTVIEWW)))
                        return false;
                    draw.text = RowText(child, draw.type, draw.index);
                    if((list || combo) && draw.index >= 0)
                        draw.data = static_cast<long>(SendMessageW(
                            child, list ? LB_GETITEMDATA : CB_GETITEMDATA,
                            draw.index, 0));
                }
                if(OwnerCallback(child, WM_DRAWITEM, draw))
                    PaintItem(native, draw);
                return true;
            }

            static INT_PTR CALLBACK Procedure(HWND hwnd, UINT msg, WPARAM wp,
                                              LPARAM lp) noexcept {
                if(msg == WM_INITDIALOG)
                    SetWindowLongPtrW(hwnd, DWLP_USER, lp);
                auto *self = reinterpret_cast<WindowsDialog *>(
                    GetWindowLongPtrW(hwnd, DWLP_USER));
                if(!self)
                    return FALSE;
                if(msg == WM_NCDESTROY) {
                    SetWindowLongPtrW(hwnd, DWLP_USER, 0);
                    self->window_ = nullptr;
                    self->locked_ = nullptr;
                    self->progress_ = nullptr;
                    // EndDialog defers destruction until the callback exits.
                    // Keep the graphics alive until the controls are gone.
                    self->ReleaseImages();
                    return FALSE;
                }
                // SDL can dispatch modeless messages outside Pump(). A TJS
                // callback can synchronously finalize the owning instance.
                const auto lifetime = self->weak_from_this().lock();
                try {
                    return self->Handle(hwnd, msg, wp, lp);
                } catch(...) {
                    // Never unwind a C++ exception through USER32.
                    self->Close(IDCANCEL);
                    return TRUE;
                }
            }

            void ReleaseImages() {
                for(const auto &entry : bitmaps_)
                    DeleteObject(entry.second);
                bitmaps_.clear();
                if(icon_) {
                    DestroyIcon(icon_);
                    icon_ = nullptr;
                }
            }

            INT_PTR Handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
                if(msg == WM_INITDIALOG)
                    window_ = hwnd;
                if(msg == WM_DESTROY)
                    closed_ = true;
                if(!callback_ || closed_)
                    return FALSE;
                const auto code = static_cast<long>(wp);
                switch(msg) {
                    case WM_INITDIALOG:
                        MeasureFixedControls();
                        if(!IsValid())
                            return TRUE;
                        callback_->OnInit(msg, 0, 0);
                        return IsValid() && !IsChild(hwnd, GetFocus());
                    case WM_MEASUREITEM:
                        return lp &&
                            MeasureItem(
                                   *reinterpret_cast<MEASUREITEMSTRUCT *>(lp));
                    case WM_DRAWITEM:
                        return lp &&
                            DrawItem(*reinterpret_cast<const DRAWITEMSTRUCT *>(
                                lp));
                    case WM_CLOSE:
                        if(progress_) {
                            progressCanceled_ = true;
                            return TRUE;
                        }
                        if(!callback_->OnCommand(WM_COMMAND, IDCANCEL, 0))
                            Close(IDCANCEL);
                        return TRUE;
                    case WM_COMMAND: {
                        const int id = LOWORD(wp);
                        if(progress_ && id == IDCANCEL &&
                           HIWORD(wp) == BN_CLICKED) {
                            progressCanceled_ = true;
                            return TRUE;
                        }
                        const bool handled =
                            callback_->OnCommand(msg, code, lp ? id : 0);
                        if(!handled && HIWORD(wp) == BN_CLICKED &&
                           (id == IDOK || id == IDCANCEL))
                            Close(id);
                        return TRUE;
                    }
                    case WM_NOTIFY: {
                        const auto *info = reinterpret_cast<const NMHDR *>(lp);
                        return info &&
                            callback_->OnNotify(
                                code, static_cast<int>(info->idFrom),
                                static_cast<int>(info->code), 0);
                    }
                    case WM_SIZE:
                        return callback_->OnSize(msg, code,
                                                 static_cast<long>(lp));
                    case WM_HSCROLL:
                    case WM_VSCROLL: {
                        const int id =
                            lp ? GetDlgCtrlID(reinterpret_cast<HWND>(lp)) : 0;
                        return msg == WM_HSCROLL
                            ? callback_->OnHScroll(msg, code, id)
                            : callback_->OnVScroll(msg, code, id);
                    }
                    default:
                        return FALSE;
                }
            }

        public:
            ~WindowsDialog() override { Destroy(); }

            bool Create(const DialogTemplate &t,
                        DialogCallback *callback) override {
                Destroy();
                if(!InitializeDialogControls(ICC_WIN95_CLASSES) ||
                   !template_.Build(t))
                    return false;
                callback_ = callback;
                closed_ = false;
                return true;
            }

            int Open(bool modeless) override {
                modal_ = !modeless;
                auto instance = GetModuleHandleW(nullptr);
                auto owner = GetActiveWindow();
                const auto data = reinterpret_cast<LPARAM>(this);
                // USER32 creates the HWND and all controls before
                // WM_INITDIALOG. Its modal loop also disables and restores the
                // owning window.
                if(modal_) {
                    const auto result = DialogBoxIndirectParamW(
                        instance, template_.Data(), owner, Procedure, data);
                    if(result == -1 && !closed_)
                        throw std::runtime_error(
                            "win32dialog: DialogBoxIndirectParamW failed");
                    return static_cast<int>(result);
                }
                if(!CreateDialogIndirectParamW(instance, template_.Data(),
                                               owner, Procedure, data) &&
                   !closed_)
                    throw std::runtime_error(
                        "win32dialog: CreateDialogIndirectParamW failed");
                if(IsValid())
                    Show(SW_SHOW);
                return 0;
            }

            void Close(int id) override {
                if(!IsValid())
                    return;
                closed_ = true;
                if(modal_)
                    EndDialog(window_, id);
                else
                    DestroyWindow(window_);
            }
            void Show(int cmd) override {
                if(IsValid())
                    ShowWindow(window_, cmd);
            }
            void Destroy() override {
                callback_ = nullptr;
                Close(IDCANCEL);
            }
            bool IsValid() const override { return window_ && !closed_; }
            std::uintptr_t GetWindowHandle() const override {
                return IsValid() ? reinterpret_cast<std::uintptr_t>(window_)
                                 : 0;
            }
            void Pump() override {
                MSG msg;
                while(!modal_ && IsValid() &&
                      PeekMessageW(&msg, window_, 0, 0, PM_REMOVE)) {
                    if(msg.message == WM_QUIT) {
                        PostQuitMessage(static_cast<int>(msg.wParam));
                        break;
                    }
                    if(IsValid() && !IsDialogMessageW(window_, &msg)) {
                        TranslateMessage(&msg);
                        DispatchMessageW(&msg);
                    }
                }
            }

            bool
            AppendItems(const std::vector<DialogItemTemplate> &items) override {
                if(!IsValid() || items.size() > USHRT_MAX)
                    return false;
                // Validate all classes, IDs and geometry before creating the
                // first child. Page controls may intentionally start hidden.
                struct Child {
                    const wchar_t *cls;
                    std::wstring text;
                    RECT rect;
                    HWND window = nullptr;
                };
                std::vector<Child> children;
                children.reserve(items.size());
                std::unordered_set<int> ids;
                for(const auto &item : items) {
                    const auto cls = ControlClass(item);
                    if(!cls || Item(item.id) || !ids.insert(item.id).second ||
                       (item.exStyle & WS_EX_MDICHILD))
                        return false;
                    RECT rect{ item.x, item.y, item.cx, item.cy };
                    for(auto v : { item.x, item.y, item.cx, item.cy })
                        if(v < SHRT_MIN || v > SHRT_MAX)
                            return false;
                    if(!MapDialogRect(window_, &rect))
                        return false;
                    children.push_back({ cls, Wide(item.text), rect });
                }
                const auto font = SendMessageW(window_, WM_GETFONT, 0, 0);
                for(size_t i = 0; i < items.size(); ++i) {
                    auto &child = children[i];
                    const auto &item = items[i];
                    const auto &r = child.rect;
                    child.window = CreateWindowExW(
                        item.exStyle, child.cls, child.text.c_str(),
                        ChildStyle(child.cls, item.style), r.left, r.top,
                        r.right, r.bottom, window_,
                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(item.id)),
                        GetModuleHandleW(nullptr), nullptr);
                    if(!IsValid())
                        return false;
                    if(!child.window) {
                        for(auto &created : children)
                            if(created.window)
                                DestroyWindow(created.window);
                        return false;
                    }
                    SendMessageW(child.window, WM_SETFONT, font, TRUE);
                    if(!IsValid())
                        return false;
                }
                return true;
            }

            bool GetScrollInfo(int id, DialogScrollInfo &info) const override {
                const auto item = Item(id);
                if(!item || !IsClass(item, WC_SCROLLBARW))
                    return false;
                SCROLLINFO native{ sizeof(SCROLLINFO),
                                   SIF_RANGE | SIF_PAGE | SIF_POS };
                if(!::GetScrollInfo(item, SB_CTL, &native))
                    return false;
                info = { native.nPos, native.nMin, native.nMax,
                         static_cast<int>(native.nPage) };
                return true;
            }
            bool SetScrollInfo(int id, const DialogScrollInfo &info) override {
                const auto item = Item(id);
                if(!item || !IsClass(item, WC_SCROLLBARW))
                    return false;
                SCROLLINFO native{ sizeof(SCROLLINFO),
                                   SIF_RANGE | SIF_PAGE | SIF_POS };
                native.nMin = info.min;
                native.nMax = info.max;
                native.nPage = static_cast<UINT>(std::max(0, info.page));
                native.nPos = info.pos;
                // SetScrollInfo returns the resulting position, including 0.
                ::SetScrollInfo(item, SB_CTL, &native, TRUE);
                return true;
            }

            void SetWindowPos(int x, int y) override {
                ::SetWindowPos(window_, nullptr, x, y, 0, 0,
                               SWP_NOZORDER | SWP_NOSIZE | SWP_NOACTIVATE);
            }
            void SetWindowSize(int w, int h) override {
                ::SetWindowPos(window_, nullptr, 0, 0, w, h,
                               SWP_NOZORDER | SWP_NOMOVE | SWP_NOACTIVATE);
            }
            void SetActive() override {
                if(IsValid())
                    SetActiveWindow(window_);
            }
            int GetLeft() const override { return GetWindowRect().left; }
            int GetTop() const override { return GetWindowRect().top; }
            int GetWidth() const override {
                auto r = GetWindowRect();
                return r.right - r.left;
            }
            int GetHeight() const override {
                auto r = GetWindowRect();
                return r.bottom - r.top;
            }
            DialogRect GetWindowRect() const override {
                RECT r{};
                ::GetWindowRect(window_, &r);
                return { r.left, r.top, r.right, r.bottom };
            }
            DialogRect GetClientRect() const override {
                RECT r{};
                ::GetClientRect(window_, &r);
                return { r.left, r.top, r.right, r.bottom };
            }
            void SetIcon(const DialogImage &image) override {
                if(!IsValid())
                    return;
                auto bitmap = MakeBitmap(image);
                if(!bitmap)
                    return;
                auto mask =
                    CreateBitmap(image.width, image.height, 1, 1, nullptr);
                ICONINFO info{ TRUE, 0, 0, mask, bitmap };
                auto icon = mask ? CreateIconIndirect(&info) : nullptr;
                DeleteObject(mask);
                DeleteObject(bitmap);
                if(icon) {
                    SendMessageW(window_, WM_SETICON, ICON_SMALL,
                                 reinterpret_cast<LPARAM>(icon));
                    if(icon_)
                        DestroyIcon(icon_);
                    icon_ = icon;
                }
            }
            void GetBaseUnits(int &h, int &v) const override {
                const auto r = MapRect({ 0, 0, 4, 8 });
                h = r.right;
                v = r.bottom;
            }
            DialogRect MapRect(const DialogRect &r) const override {
                RECT mapped{ r.left, r.top, r.right, r.bottom };
                MapDialogRect(window_, &mapped);
                return { mapped.left, mapped.top, mapped.right, mapped.bottom };
            }

            std::string GetItemText(int id) const override {
                return WindowText(Item(id));
            }
            void SetItemText(int id, const std::string &text) override {
                SetDlgItemTextW(window_, id, Wide(text).c_str());
            }
            int GetItemInt(int id) const override {
                return static_cast<int>(
                    GetDlgItemInt(window_, id, nullptr, TRUE));
            }
            void SetItemInt(int id, int value) override {
                SetDlgItemInt(window_, id, value, TRUE);
            }
            bool GetItemEnabled(int id) const override {
                return IsWindowEnabled(Item(id)) != FALSE;
            }
            void SetItemEnabled(int id, bool enabled) override {
                if(auto item = Item(id))
                    EnableWindow(item, enabled);
            }
            void SetItemFocus(int id) override {
                if(auto item = Item(id))
                    SendMessageW(window_, WM_NEXTDLGCTL,
                                 reinterpret_cast<WPARAM>(item), TRUE);
            }
            void SetItemPos(int id, int x, int y) override {
                ::SetWindowPos(Item(id), nullptr, x, y, 0, 0,
                               SWP_NOZORDER | SWP_NOSIZE | SWP_NOACTIVATE);
            }
            void SetItemSize(int id, int w, int h) override {
                ::SetWindowPos(Item(id), nullptr, 0, 0, w, h,
                               SWP_NOZORDER | SWP_NOMOVE | SWP_NOACTIVATE);
            }
            DialogRect GetItemRect(int id) const override {
                RECT r{};
                if(!::GetWindowRect(Item(id), &r))
                    return {};
                MapWindowPoints(nullptr, window_, reinterpret_cast<POINT *>(&r),
                                2);
                return { r.left, r.top, r.right, r.bottom };
            }
            void SetItemBitmap(int id, const DialogImage &image) override {
                auto item = Item(id);
                if(!item || !IsClass(item, WC_STATICW))
                    return;
                auto &stored = bitmaps_[item];
                auto bitmap = MakeBitmap(image);
                if(!bitmap)
                    return;
                const auto style = GetWindowLongW(item, GWL_STYLE);
                SetWindowLongW(item, GWL_STYLE,
                               (style & ~SS_TYPEMASK) | SS_BITMAP |
                                   SS_REALSIZECONTROL);
                SendMessageW(item, STM_SETIMAGE, IMAGE_BITMAP,
                             reinterpret_cast<LPARAM>(bitmap));
                if(stored)
                    DeleteObject(stored);
                stored = bitmap;
            }
            void SetItemLong(int id, int index, long value) override {
                const auto item = Item(id);
                if(!item)
                    return;
                if(index == GWL_STYLE) {
                    // selectTab restores each item's template style. Keep
                    // the child relationship and let USER32 redraw the page.
                    const long old = GetWindowLongW(item, GWL_STYLE);
                    wchar_t cls[64]{};
                    if(!GetClassNameW(item, cls, 64))
                        return;
                    const auto style =
                        (value & ~WS_VISIBLE) | (old & WS_VISIBLE);
                    SetWindowLongW(item, index, ChildStyle(cls, style));
                    if((old ^ value) & WS_VISIBLE)
                        ShowWindow(item,
                                   value & WS_VISIBLE ? SW_SHOWNA : SW_HIDE);
                } else if(index == GWL_EXSTYLE)
                    SetWindowLongW(item, index, value);
            }
            long GetItemLong(int id, int index) const override {
                if(index == GWL_STYLE || index == GWL_EXSTYLE)
                    return GetWindowLongW(Item(id), index);
                return 0;
            }
            std::string GetItemClassName(int id) const override {
                wchar_t cls[64];
                const auto n = GetClassNameW(Item(id), cls, 64);
                return n ? Utf8(cls, n) : std::string();
            }
            bool IsExistentItem(int id) const override {
                return Item(id) != nullptr;
            }
            void LockItemUpdate(int id) override {
                UnlockItemUpdate();
                if(auto item = Item(id)) {
                    locked_ = item;
                    SendMessageW(item, WM_SETREDRAW, FALSE, 0);
                }
            }
            void UnlockItemUpdate() override {
                if(locked_) {
                    SendMessageW(locked_, WM_SETREDRAW, TRUE, 0);
                    ::InvalidateRect(locked_, nullptr, TRUE);
                    locked_ = nullptr;
                }
            }
            void InvalidateRect(const DialogRect &r, bool erase) override {
                const RECT rect{ r.left, r.top, r.right, r.bottom };
                if(IsValid())
                    ::InvalidateRect(window_, &rect, erase);
            }
            void InvalidateAll(bool erase) override {
                if(IsValid())
                    ::InvalidateRect(window_, nullptr, erase);
            }

            std::vector<int> GetSelectedItems(int id) const override {
                const auto item = Item(id);
                if(!item || !IsClass(item, WC_LISTBOXW))
                    return {};
                const auto count = SendMessageW(item, LB_GETSELCOUNT, 0, 0);
                if(count <= 0)
                    return {};
                // USER32 writes the selected indices in ascending order.
                // Only pass it a buffer owned and sized by the backend.
                std::vector<int> indices(static_cast<size_t>(count));
                const auto copied =
                    SendMessageW(item, LB_GETSELITEMS, indices.size(),
                                 reinterpret_cast<LPARAM>(indices.data()));
                if(copied < 0 || copied > count)
                    return {};
                indices.resize(static_cast<size_t>(copied));
                return indices;
            }

            long SendItemMessage(int id, unsigned msg, std::uintptr_t wp,
                                 std::uintptr_t lp,
                                 const std::string *text) override {
                const auto item = Item(id);
                if(!item)
                    return 0;
                if(msg == TCM_INSERTITEMW || msg == LVM_INSERTITEMW ||
                   msg == LVM_INSERTCOLUMNW)
                    return InsertText(item, msg, wp, text);
                if(text && IsTextMessage(item, msg)) {
                    const auto s = Wide(*text);
                    const auto previous = inserting_;
                    if(msg == LB_ADDSTRING || msg == LB_INSERTSTRING ||
                       msg == CB_ADDSTRING || msg == CB_INSERTSTRING)
                        inserting_ = text;
                    const auto result = static_cast<long>(SendMessageW(
                        item, msg, wp, reinterpret_cast<LPARAM>(s.c_str())));
                    inserting_ = previous;
                    return result;
                }
                // Both selection queries accept optional output pointers.
                // Only use their packed return value.
                if((msg == EM_GETSEL && IsClass(item, WC_EDITW)) ||
                   (msg == CB_GETEDITSEL && IsClass(item, WC_COMBOBOXW)))
                    return static_cast<long>(SendMessageW(item, msg, 0, 0));
                if(msg == LB_GETSELITEMS && IsClass(item, WC_LISTBOXW)) {
                    if(text || lp || wp > INT_MAX)
                        return LB_ERR;
                    const auto count = SendMessageW(item, LB_GETSELCOUNT, 0, 0);
                    return static_cast<long>(
                        std::min(count, static_cast<LRESULT>(wp)));
                }
                if(!text && IsScalarMessage(item, msg))
                    return static_cast<long>(SendMessageW(item, msg, wp, lp));
                return 0;
            }

            bool OpenProgress(const std::string &, int id, bool, bool,
                              bool) override {
                auto bar = Item(id);
                if(!bar || !IsClass(bar, PROGRESS_CLASSW))
                    return false;
                progress_ = bar;
                progressCanceled_ = false;
                SendMessageW(bar, PBM_SETRANGE32, 0, 100);
                SetProgressValue(0);
                ShowWindow(bar, SW_SHOW);
                return true;
            }
            void CloseProgress() override {
                if(progress_)
                    ShowWindow(progress_, SW_HIDE);
                progress_ = nullptr;
            }
            void SetProgressValue(double value) override {
                progressValue_ =
                    std::isfinite(value) ? std::clamp(value, 0.0, 100.0) : 0.0;
                if(progress_)
                    SendMessageW(progress_, PBM_SETPOS,
                                 static_cast<WPARAM>(progressValue_), 0);
            }
            double GetProgressValue() const override { return progressValue_; }
            void SetProgressCanceled(bool b) override { progressCanceled_ = b; }
            bool GetProgressCanceled() const override {
                return progressCanceled_;
            }
            bool IsProgress() const override { return progress_ != nullptr; }
        };
    } // namespace

    std::unique_ptr<DialogBackend> CreatePlatformDialogBackend() {
        return std::make_unique<WindowsDialog>();
    }
    bool PlatformDialogBackendAvailable() { return true; }
} // namespace krkr::dialog
