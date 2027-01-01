// Cross-platform WIN32Dialog plugin (template dialog API).
//
// The TJS classes, constants, template storage and item/message semantics
// live here.  Platform UI is behind krkr::dialog::DialogBackend; the macOS
// implementation is in Win32DialogBackend_macos.mm.  Other platforms currently
// throw a clear runtime error when a dialog is opened (see
// Win32DialogBackend_stub.cpp).

#define NCB_MODULE_NAME TJS_W("win32dialog.dll")

#include "ncbind.hpp"

#include "Win32DialogBackend.h"
#include "Win32DialogConstants.h"

#include "LayerIntf.h"
#include "TVPDialog.h"
#include "DebugIntf.h"
#include "MsgIntf.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

    using namespace krkr::dialog;
    namespace win32 = krkr::dialog::win32;

    // ------------------------------------------------------------------
    // TJS <-> UTF-8 helpers
    // ------------------------------------------------------------------
    std::string ToU8(const ttstr &s) { return s.AsU8String(); }
    ttstr FromU8(const std::string &s) { return ttstr(s); }

    int GetInt(ncbPropAccessor &elm, const tjs_char *name, int def = 0) {
        return elm.HasValue(name) ? elm.getIntValue(name) : def;
    }
    std::string GetStr(ncbPropAccessor &elm, const tjs_char *name,
                       const std::string &def = {}) {
        if(!elm.HasValue(name))
            return def;
        return ToU8(elm.getStrValue(name));
    }
    bool GetBool(ncbPropAccessor &elm, const tjs_char *name, bool def = false) {
        return elm.HasValue(name) ? (elm.getIntValue(name) != 0) : def;
    }

    std::string WindowClassToString(ncbPropAccessor &elm) {
        if(!elm.HasValue(TJS_W("windowClass")))
            return {};
        tTJSVariantType type = tvtVoid;
        elm.HasValue(TJS_W("windowClass"), nullptr, &type);
        if(type == tvtString)
            return ToU8(elm.getStrValue(TJS_W("windowClass")));
        const int cls = elm.getIntValue(TJS_W("windowClass"));
        switch(cls) {
            case 0x80:
                return "Button";
            case 0x81:
                return "Edit";
            case 0x82:
                return "Static";
            case 0x83:
                return "ListBox";
            case 0x84:
                return "ScrollBar";
            case 0x85:
                return "ComboBox";
            default:
                return std::to_string(cls);
        }
    }

    ItemType ClassifyItem(const std::string &windowClass, int style) {
        if(windowClass == "Button" || windowClass == "BUTTON" ||
           windowClass == "0x80") {
            // BS_* button types occupy the low nibble (BS_TYPEMASK); they are
            // not independent bit flags (e.g. BS_DEFPUSHBUTTON=1 overlaps
            // BS_GROUPBOX=7 under a naive bitwise test).
            switch(style & win32::BS_TYPEMASK) {
                case win32::BS_GROUPBOX:
                    return ItemType::GroupBox;
                case win32::BS_CHECKBOX:
                case win32::BS_AUTOCHECKBOX:
                case win32::BS_3STATE:
                case win32::BS_AUTO3STATE:
                    return ItemType::CheckBox;
                case win32::BS_RADIOBUTTON:
                case win32::BS_AUTORADIOBUTTON:
                    return ItemType::Radio;
                default:
                    return ItemType::Button;
            }
        }
        if(windowClass == "Edit" || windowClass == "EDIT" ||
           windowClass == "0x81")
            return ItemType::Edit;
        if(windowClass == "Static" || windowClass == "STATIC" ||
           windowClass == "0x82")
            return ItemType::Static;
        if(windowClass == "ListBox" || windowClass == "LISTBOX" ||
           windowClass == "0x83")
            return ItemType::ListBox;
        if(windowClass == "ScrollBar" || windowClass == "SCROLLBAR" ||
           windowClass == "0x84")
            return ItemType::ScrollBar;
        if(windowClass == "ComboBox" || windowClass == "COMBOBOX" ||
           windowClass == "0x85")
            return ItemType::ComboBox;
        if(windowClass == "msctls_trackbar32" || windowClass == "TRACKBAR")
            return ItemType::TrackBar;
        if(windowClass == "SysListView32" || windowClass == "LISTVIEW")
            return ItemType::ListView;
        return ItemType::Unknown;
    }

    // ------------------------------------------------------------------
    // Header / Items / Bitmap native subclasses
    // ------------------------------------------------------------------
    struct HeaderData {
        int style = 0;
        int exStyle = 0;
        int x = 0;
        int y = 0;
        int cx = 100;
        int cy = 100;
        int pointSize = 9;
        int weight = 400;
        bool italic = false;
        std::string title = "Dialog";
        std::string typeFace;
        int dlgItems = 0;
    };

    class Header {
    public:
        HeaderData data;

        void store(tTJSVariant elmobj) {
            if(elmobj.Type() != tvtObject)
                return;
            ncbPropAccessor elm(elmobj);
            if(!elm.IsValid())
                return;
            data.style = GetInt(elm, TJS_W("style"), data.style);
            data.exStyle = GetInt(elm, TJS_W("exStyle"), data.exStyle);
            data.x = GetInt(elm, TJS_W("x"), data.x);
            data.y = GetInt(elm, TJS_W("y"), data.y);
            data.cx = GetInt(elm, TJS_W("cx"), data.cx);
            data.cy = GetInt(elm, TJS_W("cy"), data.cy);
            data.pointSize = GetInt(elm, TJS_W("pointSize"), data.pointSize);
            data.weight = GetInt(elm, TJS_W("weight"), data.weight);
            data.italic = GetBool(elm, TJS_W("italic"), data.italic);
            data.title = GetStr(elm, TJS_W("title"), data.title);
            data.typeFace = GetStr(elm, TJS_W("typeFace"), data.typeFace);
        }
        int get_dlgItems() const { return data.dlgItems; }
        void set_dlgItems(int n) { data.dlgItems = n; }
    };

    class Items {
    public:
        DialogItemTemplate data;

        void store(tTJSVariant elmobj) {
            if(elmobj.Type() != tvtObject)
                return;
            ncbPropAccessor elm(elmobj);
            if(!elm.IsValid())
                return;
            data.id = GetInt(elm, TJS_W("id"), data.id);
            data.style = GetInt(elm, TJS_W("style"), data.style);
            data.exStyle = GetInt(elm, TJS_W("exStyle"), data.exStyle);
            data.x = GetInt(elm, TJS_W("x"), data.x);
            data.y = GetInt(elm, TJS_W("y"), data.y);
            data.cx = GetInt(elm, TJS_W("cx"), data.cx);
            data.cy = GetInt(elm, TJS_W("cy"), data.cy);
            data.text = GetStr(elm, TJS_W("title"), data.text);
            data.windowClass = WindowClassToString(elm);
            data.type = ClassifyItem(data.windowClass, data.style);
        }
    };

    class Bitmap {
    public:
        iTJSDispatch2 *layer = nullptr;
        explicit Bitmap(iTJSDispatch2 *layer_ = nullptr) {
            if(layer_) {
                layer = layer_;
                layer->AddRef();
            }
        }
        ~Bitmap() {
            if(layer)
                layer->Release();
        }
    };

    // ------------------------------------------------------------------
    // Headless/state-only backend.  Used when modal dialogs are suppressed
    // (headless control host) so TJS onInit/onCommand/close still run and
    // item results are meaningful.
    // ------------------------------------------------------------------
    struct MemoryItem {
        DialogItemTemplate templ;
        std::string text;
        int intValue = 0;
        bool enabled = true;
        int check = 0;
        std::vector<std::string> list;
        int sel = -1;
        int rangeMin = 0;
        int rangeMax = 100;
        int pos = 0;
        int ticFreq = 0;
        int editSelStart = 0;
        int editSelEnd = 0;
        int editLimit = -1;
        int style = 0;
        int exStyle = 0;
        int px = 0;
        int py = 0;
        int pw = 0;
        int ph = 0;
        std::vector<std::string> lvColumns;
        std::vector<std::vector<std::string>> lvRows;
        int lvSel = -1;
    };

    class MemoryDialogBackend final : public DialogBackend {
    public:
        bool Create(const DialogTemplate &templ,
                    DialogCallback *callback) override {
            templ_ = templ;
            callback_ = callback;
            baseX_ = 8;
            baseY_ = 16;
            clientW_ = DluToPxX(templ_.cx);
            clientH_ = DluToPxY(templ_.cy);
            left_ = templ_.x;
            top_ = templ_.y;
            items_.clear();
            order_.clear();
            for(const auto &it : templ_.items) {
                MemoryItem m;
                m.templ = it;
                m.text = it.text;
                m.style = it.style;
                m.exStyle = it.exStyle;
                m.enabled = true;
                m.check = 0;
                m.px = DluToPxX(it.x);
                m.py = DluToPxY(it.y);
                m.pw = DluToPxX(it.cx);
                m.ph = DluToPxY(it.cy);
                items_[it.id] = m;
                order_.push_back(it.id);
            }
            // Windows checks the first radio in a group by default.
            bool inRadio = false;
            for(const auto &it : templ_.items) {
                if(it.type == ItemType::Radio) {
                    if(!inRadio) {
                        if(auto p = Find(it.id))
                            p->check = 1;
                    }
                    inRadio = true;
                } else {
                    inRadio = false;
                }
            }
            created_ = true;
            closed_ = false;
            result_ = 0;
            return true;
        }

        int Open(bool modeless) override {
            if(!created_)
                return 0;
            if(callback_)
                callback_->OnInit(win32::WM_INITDIALOG, 0, 0);
            if(modeless)
                return 0;
            if(!closed_ && callback_)
                callback_->OnCommand(win32::WM_COMMAND, win32::IDOK, 0);
            if(!closed_)
                closed_ = true;
            return result_ ? result_ : win32::IDOK;
        }
        void Close(int id) override {
            result_ = id;
            closed_ = true;
        }
        void Show(int) override {}
        void Destroy() override {
            created_ = false;
            closed_ = true;
            items_.clear();
            order_.clear();
        }
        bool IsValid() const override { return created_ && !closed_; }
        void Pump() override {}

        void SetWindowPos(int x, int y) override {
            left_ = x;
            top_ = y;
        }
        void SetWindowSize(int w, int h) override {
            clientW_ = w;
            clientH_ = h;
        }
        void SetActive() override {}
        int GetLeft() const override { return left_; }
        int GetTop() const override { return top_; }
        int GetWidth() const override { return clientW_; }
        int GetHeight() const override { return clientH_; }
        DialogRect GetWindowRect() const override {
            return { left_, top_, left_ + clientW_, top_ + clientH_ };
        }
        DialogRect GetClientRect() const override {
            return { 0, 0, clientW_, clientH_ };
        }
        void SetIcon(const DialogImage &) override {}
        void GetBaseUnits(int &h, int &v) const override {
            h = baseX_;
            v = baseY_;
        }
        DialogRect MapRect(const DialogRect &r) const override {
            return { DluToPxX(r.left), DluToPxY(r.top), DluToPxX(r.right),
                     DluToPxY(r.bottom) };
        }

        std::string GetItemText(int id) const override {
            auto *m = Find(id);
            return m ? m->text : std::string();
        }
        void SetItemText(int id, const std::string &text) override {
            if(auto *m = Find(id))
                m->text = text;
        }
        int GetItemInt(int id) const override {
            auto *m = Find(id);
            if(!m)
                return 0;
            if(!m->text.empty()) {
                try {
                    return std::stoi(m->text);
                } catch(...) {
                }
            }
            return m->intValue;
        }
        void SetItemInt(int id, int value) override {
            if(auto *m = Find(id)) {
                m->intValue = value;
                m->text = std::to_string(value);
            }
        }
        bool GetItemEnabled(int id) const override {
            auto *m = Find(id);
            return m ? m->enabled : false;
        }
        void SetItemEnabled(int id, bool enabled) override {
            if(auto *m = Find(id))
                m->enabled = enabled;
        }
        void SetItemFocus(int) override {}
        void SetItemPos(int id, int x, int y) override {
            if(auto *m = Find(id)) {
                m->px = x;
                m->py = y;
            }
        }
        void SetItemSize(int id, int w, int h) override {
            if(auto *m = Find(id)) {
                m->pw = w;
                m->ph = h;
            }
        }
        DialogRect GetItemRect(int id) const override {
            auto *m = Find(id);
            if(!m)
                return {};
            return { m->px, m->py, m->px + m->pw, m->py + m->ph };
        }
        void SetItemBitmap(int, const DialogImage &) override {}
        void SetItemLong(int id, int index, long value) override {
            auto *m = Find(id);
            if(!m)
                return;
            if(index == win32::GWL_STYLE)
                m->style = static_cast<int>(value);
            else if(index == win32::GWL_EXSTYLE)
                m->exStyle = static_cast<int>(value);
        }
        long GetItemLong(int id, int index) const override {
            auto *m = Find(id);
            if(!m)
                return 0;
            if(index == win32::GWL_STYLE)
                return m->style;
            if(index == win32::GWL_EXSTYLE)
                return m->exStyle;
            return 0;
        }
        std::string GetItemClassName(int id) const override {
            auto *m = Find(id);
            return m ? m->templ.windowClass : std::string();
        }
        bool IsExistentItem(int id) const override {
            return Find(id) != nullptr;
        }
        void LockItemUpdate(int) override {}
        void UnlockItemUpdate() override {}
        void InvalidateRect(const DialogRect &, bool) override {}
        void InvalidateAll(bool) override {}

        long SendItemMessage(int id, unsigned msg, std::uintptr_t wparam,
                             std::uintptr_t lparam) override {
            auto *m = Find(id);
            if(!m)
                return 0;
            switch(msg) {
                case win32::BM_SETCHECK:
                    SetCheckInternal(id, static_cast<int>(wparam));
                    return 0;
                case win32::BM_GETCHECK:
                    return m->check;
                case win32::BM_GETSTATE:
                    return m->check ? win32::BST_CHECKED : 0;
                case win32::EM_SETSEL:
                    m->editSelStart = static_cast<int>(wparam);
                    m->editSelEnd = static_cast<int>(lparam);
                    return 0;
                case win32::EM_LIMITTEXT:
                    m->editLimit = static_cast<int>(wparam);
                    return 0;
                case win32::EM_GETLIMITTEXT:
                    return m->editLimit;
                case win32::EM_REPLACESEL:
                    if(lparam) {
                        const auto *s =
                            reinterpret_cast<const tjs_char *>(lparam);
                        m->text = ToU8(ttstr(s));
                    }
                    return 0;
                case win32::LB_ADDSTRING:
                case win32::CB_ADDSTRING:
                    m->list.push_back(TextFromPtr(lparam));
                    return static_cast<long>(m->list.size() - 1);
                case win32::LB_INSERTSTRING:
                case win32::CB_INSERTSTRING: {
                    const int at = wparam < 0
                        ? static_cast<int>(m->list.size())
                        : std::min<int>(static_cast<int>(wparam),
                                        static_cast<int>(m->list.size()));
                    m->list.insert(m->list.begin() + at, TextFromPtr(lparam));
                    return at;
                }
                case win32::LB_DELETESTRING:
                case win32::CB_DELETESTRING:
                    if(wparam < m->list.size()) {
                        m->list.erase(m->list.begin() + wparam);
                        if(m->sel >= static_cast<int>(wparam))
                            --m->sel;
                    }
                    return 0;
                case win32::LB_RESETCONTENT:
                case win32::CB_RESETCONTENT:
                    m->list.clear();
                    m->sel = -1;
                    return 0;
                case win32::LB_SETCURSEL:
                case win32::CB_SETCURSEL:
                    m->sel = static_cast<int>(wparam);
                    return 0;
                case win32::LB_GETCURSEL:
                case win32::CB_GETCURSEL:
                    return m->sel;
                case win32::LB_GETCOUNT:
                case win32::CB_GETCOUNT:
                    return static_cast<long>(m->list.size());
                case win32::LB_GETSEL:
                    return m->sel == static_cast<int>(wparam) ? 1 : 0;
                case win32::LB_SETSEL:
                    if(wparam && lparam < m->list.size())
                        m->sel = static_cast<int>(lparam);
                    return 0;
                case win32::LB_GETTOPINDEX:
                case win32::CB_GETTOPINDEX:
                    return 0;
                case win32::TBM_SETPOS:
                    m->pos = static_cast<int>(lparam);
                    return 0;
                case win32::TBM_GETPOS:
                    return m->pos;
                case win32::TBM_SETRANGEMIN:
                    m->rangeMin = static_cast<int>(wparam);
                    return 0;
                case win32::TBM_SETRANGEMAX:
                    m->rangeMax = static_cast<int>(wparam);
                    return 0;
                case win32::TBM_SETTICFREQ:
                    m->ticFreq = static_cast<int>(wparam);
                    return 0;
                case win32::LVM_DELETEALLITEMS:
                    m->lvRows.clear();
                    m->lvSel = -1;
                    return 0;
                case win32::LVM_DELETECOLUMN:
                    if(wparam < m->lvColumns.size())
                        m->lvColumns.erase(m->lvColumns.begin() + wparam);
                    return 0;
                case win32::LVM_INSERTCOLUMNW: {
                    if(lparam) {
                        const auto *col =
                            reinterpret_cast<const struct LvColumn *>(lparam);
                        m->lvColumns.push_back(ToU8(ttstr(col->pszText)));
                    } else {
                        m->lvColumns.push_back({});
                    }
                    return static_cast<long>(m->lvColumns.size() - 1);
                }
                default:
                    return 0;
            }
        }

        bool OpenProgress(const std::string &, int, bool, bool, bool) override {
            progress_ = true;
            progressValue_ = 0;
            progressCanceled_ = false;
            return true;
        }
        void CloseProgress() override { progress_ = false; }
        void SetProgressValue(double v) override { progressValue_ = v; }
        double GetProgressValue() const override { return progressValue_; }
        void SetProgressCanceled(bool b) override { progressCanceled_ = b; }
        bool GetProgressCanceled() const override { return progressCanceled_; }
        bool IsProgress() const override { return progress_; }

    private:
        struct LvColumn {
            unsigned mask;
            int fmt;
            int cx;
            const tjs_char *pszText;
            int cchTextMax;
            int iSubItem;
            int iImage;
            int iOrder;
            int cxMin;
            int cxDefault;
            int cxIdeal;
        };

        int DluToPxX(int dlu) const { return (dlu * baseX_ + 2) / 4; }
        int DluToPxY(int dlu) const { return (dlu * baseY_ + 4) / 8; }
        MemoryItem *Find(int id) {
            auto it = items_.find(id);
            return it == items_.end() ? nullptr : &it->second;
        }
        const MemoryItem *Find(int id) const {
            auto it = items_.find(id);
            return it == items_.end() ? nullptr : &it->second;
        }
        static std::string TextFromPtr(std::uintptr_t ptr) {
            if(!ptr)
                return {};
            return ToU8(ttstr(reinterpret_cast<const tjs_char *>(ptr)));
        }
        void SetCheckInternal(int id, int state) {
            auto *m = Find(id);
            if(!m)
                return;
            m->check = state ? 1 : 0;
            if(m->templ.type != ItemType::Radio)
                return;
            // Uncheck the other radios in the contiguous group.
            int pos = -1;
            for(std::size_t i = 0; i < order_.size(); ++i)
                if(order_[i] == id) {
                    pos = static_cast<int>(i);
                    break;
                }
            if(pos < 0)
                return;
            for(int i = pos - 1; i >= 0; --i) {
                auto *other = Find(order_[i]);
                if(!other || other->templ.type != ItemType::Radio)
                    break;
                other->check = 0;
            }
            for(std::size_t i = pos + 1; i < order_.size(); ++i) {
                auto *other = Find(order_[i]);
                if(!other || other->templ.type != ItemType::Radio)
                    break;
                other->check = 0;
            }
        }

        DialogTemplate templ_;
        DialogCallback *callback_ = nullptr;
        std::unordered_map<int, MemoryItem> items_;
        std::vector<int> order_;
        int baseX_ = 8;
        int baseY_ = 16;
        int clientW_ = 200;
        int clientH_ = 200;
        int left_ = 0;
        int top_ = 0;
        int result_ = 0;
        bool created_ = false;
        bool closed_ = false;
        bool progress_ = false;
        double progressValue_ = 0;
        bool progressCanceled_ = false;
    };

    // ------------------------------------------------------------------
    // WIN32Dialog native class
    // ------------------------------------------------------------------
    class WIN32Dialog : public DialogCallback {
    public:
        explicit WIN32Dialog(iTJSDispatch2 *owner = nullptr) {
            if(owner) {
                owner_ = owner;
                owner_->AddRef();
            }
        }
        ~WIN32Dialog() override { finalize(); }

        // DialogCallback
        bool OnInit(int msg, long wparam, long lparam) override {
            return CallTJS(TJS_W("onInit"), 3, msg, wparam, lparam);
        }
        bool OnCommand(int msg, long wparam, long lparam) override {
            return CallTJS(TJS_W("onCommand"), 3, msg, wparam, lparam);
        }
        bool OnNotify(long wparam, int idFrom, int code, long lparam) override {
            (void)lparam;
            iTJSDispatch2 *dict = TJSCreateDictionaryObject();
            if(!dict)
                return false;
            tTJSVariant v;
            v = static_cast<tjs_int64>(idFrom);
            dict->PropSet(TJS_MEMBERENSURE, TJS_W("idFrom"), nullptr, &v, dict);
            v = static_cast<tjs_int64>(code);
            dict->PropSet(TJS_MEMBERENSURE, TJS_W("code"), nullptr, &v, dict);
            v = static_cast<tjs_int64>(0);
            dict->PropSet(TJS_MEMBERENSURE, TJS_W("hwndFrom"), nullptr, &v,
                          dict);
            tTJSVariant vwp(static_cast<tjs_int64>(wparam));
            tTJSVariant vdict(dict, dict);
            tTJSVariant *params[] = { &vwp, &vdict };
            const bool r = CallTJS(TJS_W("onNotify"), 2, params);
            dict->Release();
            return r;
        }
        bool OnSize(int msg, long wparam, long lparam) override {
            return CallTJS(TJS_W("onSize"), 3, msg, wparam, lparam);
        }
        bool OnHScroll(int msg, long wparam, long lparam) override {
            return CallTJS(TJS_W("onHScroll"), 3, msg, wparam, lparam);
        }
        bool OnVScroll(int msg, long wparam, long lparam) override {
            return CallTJS(TJS_W("onVScroll"), 3, msg, wparam, lparam);
        }

        // ---- raw callbacks ----
        static tjs_error makeTemplate(tTJSVariant *result, tjs_int numparams,
                                      tTJSVariant **param, WIN32Dialog *self) {
            (void)result;
            if(numparams < 1)
                return TJS_E_BADPARAMCOUNT;
            if(!self)
                return TJS_E_NATIVECLASSCRASH;
            if(param[0]->Type() != tvtObject)
                return TJS_E_INVALIDPARAM;
            auto *head = ncbInstanceAdaptor<Header>::GetNativeInstance(
                param[0]->AsObjectNoAddRef(), true);
            if(!head)
                return TJS_E_INVALIDPARAM;
            DialogTemplate templ;
            templ.title = head->data.title;
            templ.style = head->data.style;
            templ.exStyle = head->data.exStyle;
            templ.x = head->data.x;
            templ.y = head->data.y;
            templ.cx = head->data.cx;
            templ.cy = head->data.cy;
            templ.pointSize = head->data.pointSize;
            templ.weight = head->data.weight;
            templ.italic = head->data.italic;
            templ.typeFace = head->data.typeFace;
            templ.items.reserve(static_cast<std::size_t>(numparams - 1));
            for(tjs_int i = 1; i < numparams; ++i) {
                if(param[i]->Type() != tvtObject)
                    continue;
                auto *item = ncbInstanceAdaptor<Items>::GetNativeInstance(
                    param[i]->AsObjectNoAddRef(), true);
                if(item)
                    templ.items.push_back(item->data);
            }
            self->templ_ = std::move(templ);
            self->items_ = self->templ_.items;
            return TJS_S_OK;
        }

        static tjs_error open(tTJSVariant *result, tjs_int numparams,
                              tTJSVariant **param, iTJSDispatch2 *objthis) {
            (void)param;
            WIN32Dialog *self =
                ncbInstanceAdaptor<WIN32Dialog>::GetNativeInstance(objthis);
            if(!self)
                return TJS_E_NATIVECLASSCRASH;
            try {
                self->objthis_ = objthis;
                if(self->opened_)
                    TVPThrowExceptionMessage(
                        TJS_W("Dialog is already opened."));
                if(!PlatformDialogBackendAvailable()) {
                    TVPThrowExceptionMessage(TJS_W(
                        "win32dialog: platform backend is not implemented"));
                }
                if(TVPModalDialogsSuppressed())
                    self->backend_ = std::make_unique<MemoryDialogBackend>();
                else
                    self->backend_ = CreatePlatformDialogBackend();
                if(!self->backend_ ||
                   !self->backend_->Create(self->templ_, self))
                    TVPThrowExceptionMessage(
                        TJS_W("win32dialog: failed to create dialog"));
                self->opened_ = true;
                self->closed_ = false;
                self->closeResult_ = 0;
                const bool modeless = self->modeless_;
                const int r = self->backend_->Open(modeless);
                if(modeless) {
                    if(result)
                        *result = static_cast<tjs_int32>(r);
                    return TJS_S_OK;
                }
                self->opened_ = false;
                self->backend_->Destroy();
                self->backend_.reset();
                if(result)
                    *result = static_cast<tjs_int32>(r);
                return TJS_S_OK;
            } catch(const TJS::eTJSScriptError &) {
                throw;
            } catch(const std::exception &e) {
                TVPThrowExceptionMessage(ttstr(e.what()).c_str());
            } catch(...) {
                TVPThrowExceptionMessage(TJS_W("win32dialog: open failed"));
            }
            return TJS_E_FAIL;
        }

        static tjs_error setItemBitmap(tTJSVariant *result, tjs_int numparams,
                                       tTJSVariant **param, WIN32Dialog *self) {
            (void)result;
            if(numparams < 2 || !self)
                return TJS_E_BADPARAMCOUNT;
            const int id = static_cast<int>(param[0]->AsInteger());
            // createShrinkImage() can return void when the thumbnail could
            // not be generated; TJS then still calls setItemBitmap(id, void).
            if(param[1]->Type() != tvtObject)
                return TJS_S_OK;
            auto *bmp = ncbInstanceAdaptor<Bitmap>::GetNativeInstance(
                param[1]->AsObjectNoAddRef(), true);
            if(!bmp || !self->backend_)
                return TJS_S_OK;
            DialogImage img;
            if(ExtractLayerImage(bmp->layer, img))
                self->backend_->SetItemBitmap(id, img);
            return TJS_S_OK;
        }

        static tjs_error sendItemMessage(tTJSVariant *result, tjs_int numparams,
                                         tTJSVariant **param,
                                         WIN32Dialog *self) {
            if(numparams < 2 || !self)
                return TJS_E_BADPARAMCOUNT;
            const int id = static_cast<int>(param[0]->AsInteger());
            const unsigned msg = static_cast<unsigned>(param[1]->AsInteger());
            const std::uintptr_t wp = numparams > 2
                ? static_cast<std::uintptr_t>(param[2]->AsInteger())
                : 0;
            bool isstr = false;
            std::uintptr_t lp = 0;
            if(numparams > 3) {
                if(param[3]->Type() == tvtString) {
                    isstr = true;
                    lp =
                        reinterpret_cast<std::uintptr_t>(param[3]->GetString());
                } else {
                    lp = static_cast<std::uintptr_t>(param[3]->AsInteger());
                }
            }
            long r = 0;
            if(self->backend_)
                r = self->backend_->SendItemMessage(id, msg, wp, lp);
            (void)isstr;
            if(result)
                *result = static_cast<tjs_int64>(r);
            return TJS_S_OK;
        }

        // ---- item access ----
        ttstr GetItemText(int id) {
            return backend_ ? ttstr(backend_->GetItemText(id)) : ttstr();
        }
        void SetItemText(int id, tTJSVariant text) {
            if(backend_)
                backend_->SetItemText(id, ToU8(ttstr(text)));
        }
        int GetItemInt(int id) {
            return backend_ ? backend_->GetItemInt(id) : 0;
        }
        void SetItemInt(int id, int v) {
            if(backend_)
                backend_->SetItemInt(id, v);
        }
        bool GetItemEnabled(int id) {
            return backend_ ? backend_->GetItemEnabled(id) : true;
        }
        void SetItemEnabled(int id, bool b) {
            if(backend_)
                backend_->SetItemEnabled(id, b);
        }
        void SetItemFocus(int id) {
            if(backend_)
                backend_->SetItemFocus(id);
        }
        void SetItemPos(int id, int x, int y) {
            if(backend_)
                backend_->SetItemPos(id, x, y);
        }
        void SetItemSize(int id, int w, int h) {
            if(backend_)
                backend_->SetItemSize(id, w, h);
        }
        int GetItemLeft(int id) {
            return backend_ ? backend_->GetItemRect(id).left : 0;
        }
        int GetItemTop(int id) {
            return backend_ ? backend_->GetItemRect(id).top : 0;
        }
        int GetItemWidth(int id) {
            const auto r = backend_ ? backend_->GetItemRect(id) : DialogRect{};
            return r.right - r.left;
        }
        int GetItemHeight(int id) {
            const auto r = backend_ ? backend_->GetItemRect(id) : DialogRect{};
            return r.bottom - r.top;
        }
        tjs_int64 GetItem(int id) { return id; }
        int GetItemID(int id) { return id; }
        ttstr GetItemClassName(int id) {
            return backend_ ? ttstr(backend_->GetItemClassName(id)) : ttstr();
        }
        void SetItemLong(int id, int index, long v) {
            if(backend_)
                backend_->SetItemLong(id, index, v);
        }
        long GetItemLong(int id, int index) {
            return backend_ ? backend_->GetItemLong(id, index) : 0;
        }
        bool IsExistentItem(int id) {
            return backend_ ? backend_->IsExistentItem(id) : false;
        }
        bool LockItemUpdate(int id) {
            if(backend_)
                backend_->LockItemUpdate(id);
            return true;
        }
        bool UnlockItemUpdate() {
            if(backend_)
                backend_->UnlockItemUpdate();
            return true;
        }

        // ---- dialog lifecycle ----
        void close(tjs_int id) {
            closeResult_ = id;
            closed_ = true;
            if(!backend_)
                return;
            backend_->Close(id);
            if(modeless_) {
                backend_->Destroy();
                backend_.reset();
                opened_ = false;
            }
        }
        void finalize() {
            if(backend_) {
                backend_->Destroy();
                backend_.reset();
            }
            opened_ = false;
            objthis_ = nullptr;
            if(owner_) {
                owner_->Release();
                owner_ = nullptr;
            }
        }
        void loadResource(tTJSVariant, tTJSVariant) {}
        bool IsValid() const { return backend_ && backend_->IsValid(); }
        tjs_int64 GetHWND() const { return 0; }
        bool GetModeless() const { return modeless_; }
        void SetModeless(bool b) { modeless_ = b; }
        void show(int cmd) {
            if(backend_)
                backend_->Show(cmd);
        }
        void setPos(int x, int y) {
            left_ = x;
            top_ = y;
            if(backend_)
                backend_->SetWindowPos(x, y);
        }
        void setSize(int w, int h) {
            width_ = w;
            height_ = h;
            if(backend_)
                backend_->SetWindowSize(w, h);
        }
        void setActive() {
            if(backend_)
                backend_->SetActive();
        }
        int GetLeft() const { return backend_ ? backend_->GetLeft() : left_; }
        int GetTop() const { return backend_ ? backend_->GetTop() : top_; }
        int GetWidth() const {
            return backend_ ? backend_->GetWidth() : width_;
        }
        int GetHeight() const {
            return backend_ ? backend_->GetHeight() : height_;
        }
        tTJSVariant GetWindowRect() {
            return RectToVariant(backend_
                                     ? backend_->GetWindowRect()
                                     : DialogRect{ left_, top_, left_ + width_,
                                                   top_ + height_ });
        }
        tTJSVariant GetClientRect() {
            return RectToVariant(backend_
                                     ? backend_->GetClientRect()
                                     : DialogRect{ 0, 0, width_, height_ });
        }
        void invalidateRect(tTJSVariant rect, bool erase) {
            if(!backend_)
                return;
            ncbPropAccessor p(rect);
            DialogRect r;
            r.left = GetInt(p, TJS_W("left"));
            r.top = GetInt(p, TJS_W("top"));
            r.right = GetInt(p, TJS_W("right"));
            r.bottom = GetInt(p, TJS_W("bottom"));
            backend_->InvalidateRect(r, erase);
        }
        void invalidateAll(bool erase) {
            if(backend_)
                backend_->InvalidateAll(erase);
        }
        tTJSVariant GetBaseUnits() {
            int h = 8, v = 16;
            if(backend_)
                backend_->GetBaseUnits(h, v);
            iTJSDispatch2 *dict = TJSCreateDictionaryObject();
            tTJSVariant val;
            val = static_cast<tjs_int64>(h);
            dict->PropSet(TJS_MEMBERENSURE, TJS_W("h"), nullptr, &val, dict);
            val = static_cast<tjs_int64>(v);
            dict->PropSet(TJS_MEMBERENSURE, TJS_W("v"), nullptr, &val, dict);
            tTJSVariant result(dict, dict);
            dict->Release();
            return result;
        }
        tTJSVariant MapRect(tTJSVariant rect) {
            ncbPropAccessor p(rect);
            DialogRect in;
            in.left = GetInt(p, TJS_W("left"));
            in.top = GetInt(p, TJS_W("top"));
            in.right = GetInt(p, TJS_W("right"));
            in.bottom = GetInt(p, TJS_W("bottom"));
            DialogRect out = backend_ ? backend_->MapRect(in) : in;
            return RectToVariant(out);
        }
        void BringToFront() { setActive(); }

        // ---- callbacks exposed to TJS as super methods ----
        bool onInit(tTJSVariant, tTJSVariant, tTJSVariant) { return false; }
        bool onCommand(tTJSVariant, tTJSVariant, tTJSVariant) { return false; }
        bool onNotify(tTJSVariant, tTJSVariant) { return false; }
        bool onSize(tTJSVariant, tTJSVariant, tTJSVariant) { return false; }
        bool onHScroll(tTJSVariant, tTJSVariant, tTJSVariant) { return false; }
        bool onVScroll(tTJSVariant, tTJSVariant, tTJSVariant) { return false; }

        // ---- progress ----
        bool OpenProgress(tTJSVariant title, int prgid, bool appDisable,
                          bool breathe, bool activate) {
            if(!backend_)
                return false;
            return backend_->OpenProgress(ToU8(ttstr(title)), prgid, appDisable,
                                          breathe, activate);
        }
        void CloseProgress() {
            if(backend_)
                backend_->CloseProgress();
        }
        bool IsProgress() const { return backend_ && backend_->IsProgress(); }
        double GetProgressValue() const {
            return backend_ ? backend_->GetProgressValue() : 0;
        }
        void SetProgressValue(double v) {
            if(backend_)
                backend_->SetProgressValue(v);
        }
        bool GetProgressCanceled() const {
            return backend_ && backend_->GetProgressCanceled();
        }
        void SetProgressCanceled(bool b) {
            if(backend_)
                backend_->SetProgressCanceled(b);
        }

        // ---- pointer helpers ----
        static tjs_int64 GetOctetAddress(tTJSVariant oct) {
            return (oct.Type() == tvtOctet)
                ? reinterpret_cast<tjs_int64>(oct.AsOctetNoAddRef()->GetData())
                : 0;
        }
        static tjs_int64 GetStringAddress(tTJSVariant str) {
            return (str.Type() == tvtString)
                ? reinterpret_cast<tjs_int64>(str.AsStringNoAddRef())
                : 0;
        }

        static tjs_error openProgress(tTJSVariant *result, tjs_int numparams,
                                      tTJSVariant **param,
                                      iTJSDispatch2 *objthis) {
            if(numparams < 1)
                return TJS_E_BADPARAMCOUNT;
            WIN32Dialog *self =
                ncbInstanceAdaptor<WIN32Dialog>::GetNativeInstance(objthis);
            if(!self)
                return TJS_E_NATIVECLASSCRASH;
            const int prgid = static_cast<int>(param[0]->AsInteger());
            const bool defdsapp =
                !(numparams >= 2 && param[1]->Type() == tvtObject);
            const bool appDisable =
                numparams >= 3 ? param[2]->operator bool() : defdsapp;
            const bool breathe =
                numparams >= 4 ? param[3]->operator bool() : !defdsapp;
            const bool activate =
                numparams >= 5 ? param[4]->operator bool() : true;
            const bool ok =
                self->OpenProgress(tTJSVariant(ttstr(self->templ_.title)),
                                   prgid, appDisable, breathe, activate);
            if(result)
                *result = ok;
            return TJS_S_OK;
        }

        static int MessageBox(iTJSDispatch2 *obj, const tjs_char *text,
                              const tjs_char *caption, unsigned type) {
            return ShowPlatformMessageBox(obj, ToU8(ttstr(text)),
                                          ToU8(ttstr(caption)), type);
        }

        static tjs_error chooseColor(tTJSVariant *result, tjs_int numparams,
                                     tTJSVariant **param, iTJSDispatch2 *obj) {
            (void)obj;
            unsigned rgb = 0;
            if(numparams >= 2 && param[1]->Type() == tvtObject) {
                ncbPropAccessor p(*param[1]);
                rgb = static_cast<unsigned>(GetInt(p, TJS_W("color")));
            }
            if(ShowPlatformColorDialog(rgb, nullptr) && result)
                *result = static_cast<tjs_int64>(rgb);
            return TJS_S_OK;
        }

        void initCommonControls() {}
        bool initCommonControlsEx(tTJSVariant) { return true; }
        bool GetPropsheet() const { return false; }
        void setMessageResult(tTJSVariant, tTJSVariant) {}
        bool openPropertySheet(tTJSVariant) { return false; }
        bool propSheetMessage(tTJSVariant, tTJSVariant) { return false; }
        bool insertTab(tTJSVariant, tTJSVariant, tTJSVariant) { return false; }
        bool deleteTab(tTJSVariant) { return false; }
        bool deleteAllTab(tTJSVariant) { return false; }
        int getCurSel(tTJSVariant) { return -1; }
        bool setCurSel(tTJSVariant, tTJSVariant) { return false; }
        bool selectTab(tTJSVariant, tTJSVariant) { return false; }
        bool getScrollInfo(tTJSVariant, tTJSVariant) { return false; }
        bool setScrollInfo(tTJSVariant, tTJSVariant, tTJSVariant) {
            return false;
        }

        // ---- template/state ----
        DialogTemplate templ_;
        std::vector<DialogItemTemplate> items_;
        std::unique_ptr<DialogBackend> backend_;
        iTJSDispatch2 *objthis_ = nullptr;
        iTJSDispatch2 *owner_ = nullptr;
        bool modeless_ = false;
        bool opened_ = false;
        bool closed_ = false;
        int closeResult_ = 0;
        int left_ = 0;
        int top_ = 0;
        int width_ = 200;
        int height_ = 200;

    private:
        static tTJSVariant RectToVariant(const DialogRect &r) {
            iTJSDispatch2 *dict = TJSCreateDictionaryObject();
            tTJSVariant val;
            val = static_cast<tjs_int64>(r.left);
            dict->PropSet(TJS_MEMBERENSURE, TJS_W("left"), nullptr, &val, dict);
            val = static_cast<tjs_int64>(r.top);
            dict->PropSet(TJS_MEMBERENSURE, TJS_W("top"), nullptr, &val, dict);
            val = static_cast<tjs_int64>(r.right);
            dict->PropSet(TJS_MEMBERENSURE, TJS_W("right"), nullptr, &val,
                          dict);
            val = static_cast<tjs_int64>(r.bottom);
            dict->PropSet(TJS_MEMBERENSURE, TJS_W("bottom"), nullptr, &val,
                          dict);
            tTJSVariant result(dict, dict);
            dict->Release();
            return result;
        }

        bool CallTJS(const tjs_char *name, int count, tTJSVariant **params) {
            if(!objthis_)
                return false;
            try {
                tTJSVariant res;
                const tjs_error hr = objthis_->FuncCall(
                    0, name, nullptr, &res, count, params, objthis_);
                // Do not use static_cast<bool>(res): tTJSVariant also has an
                // operator iTJSDispatch2* that would be selected and throw for
                // void/Integer results.  Call the bool conversion explicitly.
                return TJS_SUCCEEDED(hr) && res.operator bool();
            } catch(const TJS::eTJSScriptError &e) {
                ttstr msg = ttstr(TJS_W("win32dialog: callback ")) + name +
                    TJS_W(" threw: ") + e.getMessage();
                if(e.GetBlockName() && *e.GetBlockName()) {
                    msg += TJS_W(" @line(");
                    tjs_char tmp[34];
                    msg += TJS_int_to_str(e.GetSourceLine(), tmp);
                    msg += TJS_W(") ");
                    msg += e.GetBlockName();
                }
                if(!e.GetTrace().IsEmpty())
                    msg += TJS_W("\n") + e.GetTrace();
                TVPAddLog(msg);
                return false;
            } catch(const TJS::eTJS &e) {
                TVPAddLog(ttstr(TJS_W("win32dialog: callback ")) + name +
                          TJS_W(" threw: ") + e.getMessage());
                return false;
            } catch(...) {
                TVPAddLog(ttstr(TJS_W("win32dialog: callback ")) + name +
                          TJS_W(" threw"));
                return false;
            }
        }
        bool CallTJS(const tjs_char *name, int count, long a, long b, long c) {
            tTJSVariant va(static_cast<tjs_int64>(a));
            tTJSVariant vb(static_cast<tjs_int64>(b));
            tTJSVariant vc(static_cast<tjs_int64>(c));
            tTJSVariant *params[] = { &va, &vb, &vc };
            return CallTJS(name, count, params);
        }
        static bool ExtractLayerImage(iTJSDispatch2 *layerObj,
                                      DialogImage &img) {
            if(!layerObj)
                return false;
            tTJSNI_Layer *layer = nullptr;
            if(TJS_FAILED(layerObj->NativeInstanceSupport(
                   TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
                   reinterpret_cast<iTJSNativeInstance **>(&layer))) ||
               !layer || !layer->GetHasImage())
                return false;
            const int w = static_cast<int>(layer->GetImageWidth());
            const int h = static_cast<int>(layer->GetImageHeight());
            if(w <= 0 || h <= 0)
                return false;
            const void *buf = layer->GetMainImagePixelBuffer();
            const int pitch = layer->GetMainImagePixelBufferPitch();
            if(!buf || pitch <= 0)
                return false;
            img.width = w;
            img.height = h;
            img.rgba.resize(static_cast<std::size_t>(w) * h * 4);
            for(int y = 0; y < h; ++y) {
                const auto *src = reinterpret_cast<const std::uint8_t *>(
                    static_cast<const std::uint8_t *>(buf) +
                    static_cast<std::size_t>(y) * pitch);
                auto *dst =
                    img.rgba.data() + static_cast<std::size_t>(y) * w * 4;
                for(int x = 0; x < w; ++x) {
                    // Engine main image pixels are BGRA (or Gray for 8bpp).
                    dst[x * 4 + 0] = src[x * 4 + 2];
                    dst[x * 4 + 1] = src[x * 4 + 1];
                    dst[x * 4 + 2] = src[x * 4 + 0];
                    dst[x * 4 + 3] = src[x * 4 + 3];
                }
            }
            return true;
        }
    };

} // namespace

// ----------------------------------------------------------------------
// ncbind registration
// ----------------------------------------------------------------------
NCB_REGISTER_SUBCLASS(Header) {
    Constructor();
    Method(TJS_W("store"), &Class::store);
    Property(TJS_W("dlgItems"), &Class::get_dlgItems, &Class::set_dlgItems);
}

NCB_REGISTER_SUBCLASS(Items) {
    Constructor();
    Method(TJS_W("store"), &Class::store);
}

NCB_REGISTER_SUBCLASS(Bitmap) { Constructor<iTJSDispatch2 *>(0); }

NCB_REGISTER_CLASS(WIN32Dialog) {
    NCB_SUBCLASS(Header, Header);
    NCB_SUBCLASS(Items, Items);
    NCB_SUBCLASS(Bitmap, Bitmap);

    Constructor<iTJSDispatch2 *>(0);

    RawCallback(TJS_W("makeTemplate"), &Class::makeTemplate, 0);
    RawCallback(TJS_W("open"), &Class::open, 0);
    Method(TJS_W("close"), &Class::close);
    Method(TJS_W("finalize"), &Class::finalize);
    Method(TJS_W("loadResource"), &Class::loadResource);

    Method(TJS_W("getItem"), &Class::GetItem);
    Method(TJS_W("getItemID"), &Class::GetItemID);
    Method(TJS_W("getItemClassName"), &Class::GetItemClassName);
    Method(TJS_W("setItemLong"), &Class::SetItemLong);
    Method(TJS_W("getItemLong"), &Class::GetItemLong);
    Method(TJS_W("setItemInt"), &Class::SetItemInt);
    Method(TJS_W("getItemInt"), &Class::GetItemInt);
    Method(TJS_W("setItemText"), &Class::SetItemText);
    Method(TJS_W("getItemText"), &Class::GetItemText);
    Method(TJS_W("setItemEnabled"), &Class::SetItemEnabled);
    Method(TJS_W("getItemEnabled"), &Class::GetItemEnabled);
    Method(TJS_W("setItemFocus"), &Class::SetItemFocus);
    Method(TJS_W("getItemLeft"), &Class::GetItemLeft);
    Method(TJS_W("getItemTop"), &Class::GetItemTop);
    Method(TJS_W("getItemWidth"), &Class::GetItemWidth);
    Method(TJS_W("getItemHeight"), &Class::GetItemHeight);
    Method(TJS_W("setItemPos"), &Class::SetItemPos);
    Method(TJS_W("setItemSize"), &Class::SetItemSize);
    RawCallback(TJS_W("setItemBitmap"), &Class::setItemBitmap, 0);
    Method(TJS_W("isExistentItem"), &Class::IsExistentItem);
    Method(TJS_W("lockItemUpdate"), &Class::LockItemUpdate);
    Method(TJS_W("unlockItemUpdate"), &Class::UnlockItemUpdate);
    RawCallback(TJS_W("sendItemMessage"), &Class::sendItemMessage, 0);

    Method(TJS_W("getBaseUnits"), &Class::GetBaseUnits);
    Method(TJS_W("mapRect"), &Class::MapRect);
    Method(TJS_W("invalidateRect"), &Class::invalidateRect);
    Method(TJS_W("invalidateAll"), &Class::invalidateAll);

    Method(TJS_W("setPos"), &Class::setPos);
    Method(TJS_W("setSize"), &Class::setSize);
    Method(TJS_W("setActive"), &Class::setActive);
    Property(TJS_W("left"), &Class::GetLeft, (int)0);
    Property(TJS_W("top"), &Class::GetTop, (int)0);
    Property(TJS_W("width"), &Class::GetWidth, (int)0);
    Property(TJS_W("height"), &Class::GetHeight, (int)0);
    Method(TJS_W("getWindowRect"), &Class::GetWindowRect);
    Method(TJS_W("getClientRect"), &Class::GetClientRect);

    Method(TJS_W("onInit"), &Class::onInit);
    Method(TJS_W("onCommand"), &Class::onCommand);
    Method(TJS_W("onNotify"), &Class::onNotify);
    Method(TJS_W("onHScroll"), &Class::onHScroll);
    Method(TJS_W("onVScroll"), &Class::onVScroll);
    Method(TJS_W("onSize"), &Class::onSize);

    Method(TJS_W("show"), &Class::show);
    Property(TJS_W("modeless"), &Class::GetModeless, &Class::SetModeless);
    Property(TJS_W("HWND"), &Class::GetHWND, (int)0);
    Property(TJS_W("isValid"), &Class::IsValid, (int)0);
    Property(TJS_W("propsheet"), &Class::GetPropsheet, (int)0);

    Method(TJS_W("initCommonControls"), &Class::initCommonControls);
    Method(TJS_W("initCommonControlsEx"), &Class::initCommonControlsEx);
    Method(TJS_W("getOctetAddress"), &Class::GetOctetAddress);
    Method(TJS_W("getStringAddress"), &Class::GetStringAddress);
    Method(TJS_W("messageBox"), &Class::MessageBox);
    RawCallback(TJS_W("chooseColor"), &Class::chooseColor, TJS_STATICMEMBER);

    // Progress
    RawCallback(TJS_W("openProgress"), &Class::openProgress, 0);
    Method(TJS_W("closeProgress"), &Class::CloseProgress);
    Property(TJS_W("progress"), &Class::IsProgress, (int)0);
    Property(TJS_W("progressValue"), &Class::GetProgressValue,
             &Class::SetProgressValue);
    Property(TJS_W("progressCanceled"), &Class::GetProgressCanceled,
             &Class::SetProgressCanceled);

    Method(TJS_W("bringToFront"), &Class::BringToFront);

    // Property sheet / tab / scroll stubs (API surface)
    Method(TJS_W("openPropertySheet"), &Class::openPropertySheet);
    Method(TJS_W("propSheetMessage"), &Class::propSheetMessage);
    Method(TJS_W("setMessageResult"), &Class::setMessageResult);
    Method(TJS_W("insertTab"), &Class::insertTab);
    Method(TJS_W("deleteTab"), &Class::deleteTab);
    Method(TJS_W("deleteAllTab"), &Class::deleteAllTab);
    Method(TJS_W("getCurSel"), &Class::getCurSel);
    Method(TJS_W("setCurSel"), &Class::setCurSel);
    Method(TJS_W("selectTab"), &Class::selectTab);
    Method(TJS_W("getScrollInfo"), &Class::getScrollInfo);
    Method(TJS_W("setScrollInfo"), &Class::setScrollInfo);

#define XI(name, value) Variant(TJS_W(#name), value, 0);
#define XS(name, value) Variant(TJS_W(#name), TJS_W(value), 0);
#include "Win32DialogConstants.inc"
#undef XI
#undef XS
}
