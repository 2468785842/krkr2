// Cross-platform WIN32Dialog plugin (template dialog API).
//
// The TJS classes, constants, template storage and item/message semantics
// live here. Platform UI is behind krkr::dialog::DialogBackend.

#define NCB_MODULE_NAME TJS_W("win32dialog.dll")

#include "ncbind.hpp"

#include "Win32DialogBackend.h"
#include "Win32DialogConstants.h"
#include "Win32DialogImage.h"
#include "Win32DialogResource.h"
#include "Win32DialogMemory.h"
#include "StorageIntf.h"
#include "tjsArray.h"
#include <algorithm>
#include <unordered_map>
#include "EventIntf.h"

#include "LayerIntf.h"
#include "LayerBitmapIntf.h"
#include "DebugIntf.h"
#include "MsgIntf.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace {

    using namespace krkr::dialog;
    namespace win32 = krkr::dialog::win32;

    // ------------------------------------------------------------------
    // TJS <-> UTF-8 helpers
    // ------------------------------------------------------------------
    std::string ToU8(const ttstr &s) { return s.AsU8String(); }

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

    ItemType ClassifyItem(std::string windowClass, int style) {
        // Standard Win32 control names are ASCII and case-insensitive.
        for(char &c : windowClass)
            if(c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
        if(windowClass == "button" || windowClass == "0x80") {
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
        if(windowClass == "edit" || windowClass == "0x81")
            return ItemType::Edit;
        if(windowClass == "static" || windowClass == "0x82")
            return ItemType::Static;
        if(windowClass == "listbox" || windowClass == "0x83")
            return ItemType::ListBox;
        if(windowClass == "scrollbar" || windowClass == "0x84")
            return ItemType::ScrollBar;
        if(windowClass == "combobox" || windowClass == "0x85")
            return ItemType::ComboBox;
        if(windowClass == "msctls_trackbar32" || windowClass == "trackbar")
            return ItemType::TrackBar;
        if(windowClass == "syslistview32" || windowClass == "listview")
            return ItemType::ListView;
        if(windowClass == "msctls_progress32" || windowClass == "progress")
            return ItemType::Progress;
        if(windowClass == "systabcontrol32" || windowClass == "tabcontrol")
            return ItemType::Tab;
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
        std::weak_ptr<const DialogImage> drawing;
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
    // WIN32Dialog native class
    // ------------------------------------------------------------------
    class WIN32Dialog : public DialogCallback,
                        public tTVPContinuousEventCallbackIntf {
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
            if(icon_.Type() != tvtVoid)
                ApplyIcon();
            return CallTJS(TJS_W("onInit"), 3, msg, wparam, lparam);
        }
        bool OnCommand(int msg, long wparam, long lparam) override {
            if(auto page = TabPageFor(static_cast<int>(wparam) & 0xffff))
                return page->Command(msg, wparam, lparam);
            return CallTJS(TJS_W("onCommand"), 3, msg, wparam, lparam);
        }
        bool OnOwnerItem(int message, DialogDrawItem &item) override {
            if(auto page = TabPageFor(item.id))
                return page->OwnerItem(message, item);
            auto *dict = TJSCreateDictionaryObject();
            if(!dict)
                return false;
            tTJSVariant info(dict, dict);
            dict->Release();
            const auto put = [&](const tjs_char *name,
                                 const tTJSVariant &value) {
                dict->PropSet(TJS_MEMBERENSURE, name, nullptr, &value, dict);
            };
            put(TJS_W("ctlID"), item.id);
            put(TJS_W("ctlType"), item.type);
            put(TJS_W("itemID"), item.index);
            put(TJS_W("itemData"), static_cast<tjs_int64>(item.data));
            put(TJS_W("itemAction"), item.action);
            put(TJS_W("itemState"), item.state);
            put(TJS_W("itemHeight"), item.height);
            put(TJS_W("rcItem"), RectToVariant(item.rect));
            put(TJS_W("text"), ttstr(item.text));
            put(TJS_W("foreground"), item.foreground);
            put(TJS_W("background"), item.background);
            tTJSVariant id(item.id);
            tTJSVariant *args[] = { &id, &info };
            const bool measure = message == win32::WM_MEASUREITEM;
            if(!measure) {
                auto *array = TJSCreateArrayObject();
                tTJSVariant commands(array, array);
                array->Release();
                put(TJS_W("commands"), commands);
            }
            const bool handled =
                CallTJS(measure ? TJS_W("onMeasureItem") : TJS_W("onDrawItem"),
                        2, args);
            ncbPropAccessor values(info);
            if(measure) {
                const int height =
                    GetInt(values, TJS_W("itemHeight"), item.height);
                if(height >= 1 && height <= 255)
                    item.height = height;
            } else {
                item.text = GetStr(values, TJS_W("text"), item.text);
                const auto color = [&](const tjs_char *name) {
                    const int rgb = GetInt(values, name, -1);
                    return rgb >= 0 && rgb <= 0xffffff ? rgb : -1;
                };
                item.foreground = color(TJS_W("foreground"));
                item.background = color(TJS_W("background"));
                ReadDrawCommands(dict, item);
            }
            return handled;
        }
        bool OnNotify(long wparam, int idFrom, int code, long lparam) override {
            if(auto page = TabPageFor(idFrom))
                return page->Notify(wparam, idFrom, code, lparam);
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
            if(auto page = TabPageFor(static_cast<int>(lparam)))
                return page->Scroll(msg, wparam, lparam);
            return CallTJS(TJS_W("onHScroll"), 3, msg, wparam, lparam);
        }
        bool OnVScroll(int msg, long wparam, long lparam) override {
            if(auto page = TabPageFor(static_cast<int>(lparam)))
                return page->Scroll(msg, wparam, lparam);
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
            return TJS_S_OK;
        }

        static tjs_error open(tTJSVariant *result, tjs_int numparams,
                              tTJSVariant **param, iTJSDispatch2 *objthis) {
            return OpenImpl(result, objthis);
        }

        static tjs_error
        OpenImpl(tTJSVariant *result, iTJSDispatch2 *objthis,
                 std::shared_ptr<DialogBackend> *progress = nullptr,
                 bool activate = true) {
            WIN32Dialog *self =
                ncbInstanceAdaptor<WIN32Dialog>::GetNativeInstance(objthis);
            if(!self)
                return TJS_E_NATIVECLASSCRASH;
            // Callbacks can close, finalize, reopen or invalidate the TJS
            // object. Keep this particular native dialog alive through Open.
            if(self->backend_) {
                if(self->pumping_ && !self->backend_->IsValid())
                    self->Detach();
                else
                    TVPThrowExceptionMessage(
                        TJS_W("Dialog is already opened."));
            }
            std::shared_ptr<DialogBackend> backend;
            try {
                const bool modeless = progress || self->modeless_;
                self->templ_.activate = activate;
                backend =
                    CreateDialogHost(self->identity_, self->templ_, modeless);
                if(!backend || !backend->Create(self->templ_, self))
                    TVPThrowExceptionMessage(
                        TJS_W("win32dialog: failed to create dialog"));
                self->objthis_ = objthis;
                self->backend_ = backend;
                self->openedModeless_ = modeless;
                self->progressWindow_ = progress != nullptr;
                if(progress)
                    *progress = backend;
                int r;
                try {
                    r = backend->Open(modeless);
                    if(IsCurrent(objthis, backend)) {
                        if(modeless && backend->IsValid()) {
                            TVPAddContinuousEventHook(self);
                            self->pumping_ = true;
                        } else {
                            self->Detach();
                        }
                    }
                } catch(...) {
                    if(IsCurrent(objthis, backend))
                        self->Detach();
                    throw;
                }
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
            if(msg == win32::LB_GETSELITEMS && numparams > 3 &&
               param[3]->Type() == tvtObject) {
                auto *out = param[3]->AsObjectNoAddRef();
                const auto backend = self->backend_;
                long count = out && backend
                    ? backend->SendItemMessage(id, msg, wp, 0)
                    : -1;
                if(count > 0) {
                    const auto indices = backend->GetSelectedItems(id);
                    count = std::min(count, static_cast<long>(indices.size()));
                    for(long i = 0; i < count; ++i) {
                        tTJSVariant value(indices[i]);
                        auto hr =
                            out->PropSetByNum(TJS_MEMBERENSURE, i, &value, out);
                        if(TJS_FAILED(hr))
                            return hr;
                    }
                }
                if(result)
                    *result = static_cast<tjs_int64>(count);
                return TJS_S_OK;
            }
            const bool isString =
                numparams > 3 && param[3]->Type() == tvtString;
            std::string text;
            std::uintptr_t lp = 0;
            if(isString)
                text = ToU8(ttstr(*param[3]));
            else if(numparams > 3)
                lp = static_cast<std::uintptr_t>(param[3]->AsInteger());
            const auto backend = self->backend_;
            const long r = backend
                ? backend->SendItemMessage(id, msg, wp, lp,
                                           isString ? &text : nullptr)
                : 0;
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
        // WM_COMMAND and scroll callbacks use a control ID as the portable
        // handle. A missing control cannot be resolved in either direction.
        tjs_int64 GetItem(int id) { return IsExistentItem(id) ? id : 0; }
        int GetItemID(int id) { return IsExistentItem(id) ? id : 0; }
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
            if(!IsValid() || !IsExistentItem(id))
                return false;
            backend_->LockItemUpdate(id);
            return true;
        }
        bool UnlockItemUpdate() {
            if(!IsValid())
                return false;
            backend_->UnlockItemUpdate();
            return true;
        }

        // ---- dialog lifecycle ----
        void OnContinuousCallback(tjs_uint64) override {
            const auto backend = backend_;
            auto *obj = objthis_;
            tTJSVariant pin(obj, obj);
            try {
                backend->Pump();
            } catch(const std::exception &e) {
                if(IsCurrent(obj, backend))
                    Detach();
                TVPAddLog(
                    ttstr(TJS_W("win32dialog: event processing failed: ")) +
                    ttstr(e.what()));
                return;
            }
            if(!backend->IsValid() && IsCurrent(obj, backend))
                Detach();
        }
        void close(tjs_int id) {
            if(auto backend = backend_)
                backend->Close(id);
            // Defer modeless destruction until Pump returns. A native event
            // handler may still be using its controls after onCommand.
        }
        void finalize() {
            Detach();
            if(owner_) {
                owner_->Release();
                owner_ = nullptr;
            }
        }
        void loadResource(tTJSVariant storage, tTJSVariant resource) {
            const auto local =
                TVPGetLocallyAccessibleName(TVPGetPlacedPath(ttstr(storage)));
            if(local.IsEmpty())
                TVPThrowExceptionMessage(
                    TJS_W("Dialog resource requires a local file."));
            const auto name = resource.Type() == tvtInteger
                ? "#" + std::to_string(resource.AsInteger())
                : ToU8(ttstr(resource));
            try {
                auto loaded = LoadDialogResource(ToU8(local), name);
                for(auto &item : loaded.items)
                    item.type = ClassifyItem(item.windowClass, item.style);
                templ_ = std::move(loaded);
            } catch(const std::exception &e) {
                TVPThrowExceptionMessage(ttstr(e.what()).c_str());
            }
        }
        bool IsValid() const { return backend_ && backend_->IsValid(); }
        tTJSVariant GetIcon() const { return icon_; }
        void SetIcon(tTJSVariant value) {
            icon_ = value;
            if(IsValid())
                ApplyIcon();
        }
        void ApplyIcon() {
            auto *obj =
                icon_.Type() == tvtObject ? icon_.AsObjectNoAddRef() : nullptr;
            DialogImage image;
            if(obj) {
                auto *bitmap =
                    ncbInstanceAdaptor<Bitmap>::GetNativeInstance(obj, true);
                if(!bitmap || !ExtractLayerImage(bitmap->layer, image))
                    return;
            }
            backend_->SetIcon(image);
        }
        tjs_int64 GetHWND() const {
            return IsValid()
                ? static_cast<tjs_int64>(backend_->GetWindowHandle())
                : 0;
        }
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
        bool onMeasureItem(tTJSVariant, tTJSVariant) { return false; }
        bool onDrawItem(tTJSVariant, tTJSVariant) { return false; }
        bool onNotify(tTJSVariant, tTJSVariant) { return false; }
        bool onSize(tTJSVariant, tTJSVariant, tTJSVariant) { return false; }
        bool onHScroll(tTJSVariant, tTJSVariant, tTJSVariant) { return false; }
        bool onVScroll(tTJSVariant, tTJSVariant, tTJSVariant) { return false; }

        // ---- progress ----
        bool OpenProgress(tTJSVariant title, int prgid, bool appDisable,
                          bool breathe, bool activate) {
            const auto backend = backend_;
            if(!backend)
                return false;
            return backend->OpenProgress(ToU8(ttstr(title)), prgid, appDisable,
                                         breathe, activate);
        }
        void CloseProgress() {
            if(backend_)
                backend_->CloseProgress();
            if(progressWindow_)
                Detach();
        }
        bool IsProgress() const { return backend_ && backend_->IsProgress(); }
        double GetProgressValue() const {
            return backend_ ? backend_->GetProgressValue() : 0;
        }
        void SetProgressValue(double v) {
            if(auto backend = backend_)
                backend->SetProgressValue(v);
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
            // Progress cancellation is polled by the caller. A blocking
            // modal open cannot return to that caller to close the window.
            if(self->IsValid() && !self->openedModeless_) {
                if(result)
                    *result = false;
                return TJS_S_OK;
            }
            if(!self->IsValid()) {
                std::shared_ptr<DialogBackend> opened;
                const auto status =
                    OpenImpl(nullptr, objthis, &opened, activate);
                if(TJS_FAILED(status))
                    return status;
                if(!IsCurrent(objthis, opened)) {
                    if(result)
                        *result = false;
                    return TJS_S_OK;
                }
                self =
                    ncbInstanceAdaptor<WIN32Dialog>::GetNativeInstance(objthis);
            }
            const bool ok = self && self->IsValid() &&
                self->OpenProgress(tTJSVariant(ttstr(self->templ_.title)),
                                   prgid, appDisable, breathe, activate);
            if(!ok && self && self->progressWindow_)
                self->Detach();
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

        void initCommonControls() {
            InitializeDialogControls(win32::ICC_WIN95_CLASSES);
        }
        bool initCommonControlsEx(int classes) {
            return InitializeDialogControls(classes);
        }
#include "Win32DialogPropertySheet.h"

        bool insertTab(int id, int index, ttstr label) {
            const auto text = ToU8(label);
            return backend_ &&
                backend_->SendItemMessage(id, win32::TCM_INSERTITEMW, index, 0,
                                          &text) >= 0;
        }
        bool deleteTab(int id, int index) {
            return backend_ &&
                backend_->SendItemMessage(id, win32::TCM_DELETEITEM, index, 0);
        }
        bool deleteAllTab(int id) {
            return backend_ &&
                backend_->SendItemMessage(id, win32::TCM_DELETEALLITEMS, 0, 0);
        }
        int getCurSel(int id) {
            return backend_ ? static_cast<int>(backend_->SendItemMessage(
                                  id, win32::TCM_GETCURSEL, 0, 0))
                            : -1;
        }
        bool setCurSel(int id, int index) {
            if(!backend_ || index < -1 ||
               index >=
                   backend_->SendItemMessage(id, win32::TCM_GETITEMCOUNT, 0, 0))
                return false;
            backend_->SendItemMessage(id, win32::TCM_SETCURSEL, index, 0);
            return getCurSel(id) == index;
        }
        tTJSVariant getScrollInfo(int id) {
            DialogScrollInfo info;
            if(!backend_ || !backend_->GetScrollInfo(id, info))
                return {};
            iTJSDispatch2 *dict = TJSCreateDictionaryObject();
            tTJSVariant result(dict, dict);
            dict->Release();
            const auto put = [dict](const tjs_char *key, int value) {
                tTJSVariant val(static_cast<tjs_int64>(value));
                dict->PropSet(TJS_MEMBERENSURE, key, nullptr, &val, dict);
            };
            put(TJS_W("pos"), info.pos);
            put(TJS_W("min"), info.min);
            put(TJS_W("max"), info.max);
            put(TJS_W("page"), info.page);
            return result;
        }
        bool setScrollInfo(int id, int pos, int min, int max, int page) {
            return backend_ &&
                backend_->SetScrollInfo(id, { pos, min, max, page });
        }

        // ---- template/state ----
        DialogTemplate templ_;
        DialogIdentity identity_;
        tTJSVariant icon_;
        std::shared_ptr<DialogBackend> backend_;
        iTJSDispatch2 *objthis_ = nullptr;
        iTJSDispatch2 *owner_ = nullptr;
        bool modeless_ = false;
        bool pumping_ = false;
        bool openedModeless_ = false;
        bool progressWindow_ = false;
        int left_ = 0;
        int top_ = 0;
        int width_ = 200;
        int height_ = 200;

    private:
        static bool IsCurrent(iTJSDispatch2 *obj,
                              const std::shared_ptr<DialogBackend> &backend) {
            auto *current =
                ncbInstanceAdaptor<WIN32Dialog>::GetNativeInstance(obj);
            return current && current->backend_ == backend;
        }

        void Detach() {
            DetachTabPages();
            openedModeless_ = false;
            progressWindow_ = false;
            if(pumping_) {
                TVPRemoveContinuousEventHook(this);
                pumping_ = false;
            }
            objthis_ = nullptr;
            auto backend = std::move(backend_);
            if(backend) {
                if(backend->IsValid())
                    backend->Close(win32::IDCANCEL);
                backend->Destroy();
            }
        }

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
        // Snapshot value-only operations on the engine thread. Do not retain
        // script objects or borrowed Layer storage in a paint callback.
        static void ReadDrawCommands(iTJSDispatch2 *info,
                                     DialogDrawItem &item) {
            const auto field = [](iTJSDispatch2 *object, const tjs_char *key) {
                tTJSVariant value;
                object->PropGet(TJS_IGNOREPROP, key, nullptr, &value, object);
                return value;
            };
            const auto arrayValue = field(info, TJS_W("commands"));
            auto *array = arrayValue.Type() == tvtObject
                ? arrayValue.AsObjectNoAddRef()
                : nullptr;
            iTJSNativeInstance *instance = nullptr;
            if(!array ||
               TJS_FAILED(array->NativeInstanceSupport(
                   TJS_NIS_GETINSTANCE, TJSGetArrayClassID(), &instance)) ||
               !instance)
                return;
            constexpr int maxCommands = 256;
            const int count =
                std::min<int>(TJSGetArrayElementCount(array), maxCommands);
            for(int i = 0; i < count; ++i) {
                tTJSVariant entry;
                if(TJS_FAILED(
                       array->PropGetByNum(TJS_IGNOREPROP, i, &entry, array)) ||
                   entry.Type() != tvtObject || !entry.AsObjectNoAddRef())
                    continue;
                auto *object = entry.AsObjectNoAddRef();
                const auto op = field(object, TJS_W("op"));
                if(op.Type() != tvtString)
                    continue;
                const auto name = ToU8(ttstr(op));
                bool valid = true;
                const auto number = [&](const tjs_char *key, int fallback,
                                        int low, int high) {
                    const auto value = field(object, key);
                    if(value.Type() == tvtVoid)
                        return fallback;
                    if(value.Type() == tvtInteger || value.Type() == tvtReal) {
                        const double n = value.AsReal();
                        if(n >= low && n <= high)
                            return static_cast<int>(n);
                    }
                    valid = false;
                    return fallback;
                };
                const auto position = [&](const tjs_char *key) {
                    return number(key, 0, -65535, 65535);
                };
                DialogDrawCommand cmd;
                using Kind = DialogDrawCommand::Kind;
                if(name == "line") {
                    cmd.kind = Kind::Line;
                    cmd.x1 = position(TJS_W("x1"));
                    cmd.y1 = position(TJS_W("y1"));
                    cmd.x2 = position(TJS_W("x2"));
                    cmd.y2 = position(TJS_W("y2"));
                } else if(name == "rect" || name == "image") {
                    cmd.kind = name == "rect" ? Kind::Rect : Kind::Image;
                    cmd.x1 = position(TJS_W("x"));
                    cmd.y1 = position(TJS_W("y"));
                    if(cmd.kind == Kind::Image) {
                        const auto source = field(object, TJS_W("bitmap"));
                        auto *obj = source.Type() == tvtObject
                            ? source.AsObjectNoAddRef()
                            : nullptr;
                        if(!valid || !obj)
                            continue;
                        auto *bitmap =
                            ncbInstanceAdaptor<Bitmap>::GetNativeInstance(obj);
                        DialogImage image;
                        if(!ExtractLayerImage(bitmap ? bitmap->layer : obj,
                                              image, 4 * 1024 * 1024))
                            continue;
                        const auto cached =
                            bitmap ? bitmap->drawing.lock() : nullptr;
                        if(cached && cached->width == image.width &&
                           cached->height == image.height &&
                           cached->rgba == image.rgba)
                            cmd.image = cached;
                        else {
                            cmd.image =
                                std::make_shared<DialogImage>(std::move(image));
                            if(bitmap)
                                bitmap->drawing = cmd.image;
                        }
                    }
                    const int w =
                        number(TJS_W("width"), cmd.image ? cmd.image->width : 0,
                               1, 65535);
                    const int h =
                        number(TJS_W("height"),
                               cmd.image ? cmd.image->height : 0, 1, 65535);
                    if(w <= 0 || h <= 0 || w > 65535 || h > 65535)
                        continue;
                    cmd.x2 = cmd.x1 + w;
                    cmd.y2 = cmd.y1 + h;
                } else
                    continue;
                if(cmd.kind != Kind::Image) {
                    if(cmd.kind == Kind::Rect)
                        cmd.fill = number(TJS_W("fill"), -1, -1, 0xffffff);
                    cmd.color = number(TJS_W("color"), cmd.fill < 0 ? 0 : -1,
                                       -1, 0xffffff);
                    cmd.stroke = number(TJS_W("stroke"), 1, 1, 64);
                }
                if(valid)
                    item.commands.push_back(std::move(cmd));
            }
        }

        static bool ExtractLayerImage(iTJSDispatch2 *layerObj, DialogImage &img,
                                      std::size_t maxPixels = SIZE_MAX) {
            if(!layerObj)
                return false;
            tTJSNI_Layer *layer = nullptr;
            if(TJS_FAILED(layerObj->NativeInstanceSupport(
                   TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
                   reinterpret_cast<iTJSNativeInstance **>(&layer))) ||
               !layer || !layer->GetHasImage())
                return false;
            const auto *image = layer->GetMainImage();
            return image && image->GetHeight() &&
                image->GetWidth() <= maxPixels / image->GetHeight() &&
                CopyDialogImage(*image, layer->GetType() == ltOpaque, img);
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
    Method(TJS_W("onMeasureItem"), &Class::onMeasureItem);
    Method(TJS_W("onDrawItem"), &Class::onDrawItem);
    Method(TJS_W("onNotify"), &Class::onNotify);
    Method(TJS_W("onHScroll"), &Class::onHScroll);
    Method(TJS_W("onVScroll"), &Class::onVScroll);
    Method(TJS_W("onSize"), &Class::onSize);

    Method(TJS_W("show"), &Class::show);
    Property(TJS_W("modeless"), &Class::GetModeless, &Class::SetModeless);
    Property(TJS_W("HWND"), &Class::GetHWND, (int)0);
    Property(TJS_W("icon"), &Class::GetIcon, &Class::SetIcon);
    Property(TJS_W("isValid"), &Class::IsValid, (int)0);
    Property(TJS_W("propsheet"), &Class::GetPropsheet, (int)0);

    Method(TJS_W("initCommonControls"), &Class::initCommonControls);
    Method(TJS_W("initCommonControlsEx"), &Class::initCommonControlsEx);
    Method(TJS_W("InitCommonControls"), &Class::initCommonControls);
    Method(TJS_W("InitCommonControlsEx"), &Class::initCommonControlsEx);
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

    // Property sheets, tabs and scrollbars
    RawCallback(TJS_W("openPropertySheet"), &Class::openPropertySheet, 0);
    RawCallback(TJS_W("propSheetMessage"), &Class::propSheetMessage, 0);
    Method(TJS_W("setMessageResult"), &Class::setMessageResult);
    Method(TJS_W("insertTab"), &Class::insertTab);
    Method(TJS_W("deleteTab"), &Class::deleteTab);
    Method(TJS_W("deleteAllTab"), &Class::deleteAllTab);
    Method(TJS_W("getCurSel"), &Class::getCurSel);
    Method(TJS_W("setCurSel"), &Class::setCurSel);
    RawCallback(TJS_W("selectTab"), &Class::selectTab, 0);
    Method(TJS_W("getScrollInfo"), &Class::getScrollInfo);
    Method(TJS_W("setScrollInfo"), &Class::setScrollInfo);

// On LP64 platforms tTVInteger can be long, while the table uses LL literals.
#define XI(name, value) Variant(TJS_W(#name), static_cast<tjs_int64>(value), 0);
#define XS(name, value) Variant(TJS_W(#name), TJS_W(value), 0);
#include "Win32DialogConstants.inc"
#undef XI
#undef XS
}
