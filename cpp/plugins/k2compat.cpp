#include "ncbind.hpp"

#include "DrawDevice.h"
#include "EventIntf.h"

#define NCB_MODULE_NAME TJS_W("k2compat.dll")

namespace {
    bool SetBoolProperty(iTJSDispatch2 *object, const tjs_char *name,
                         bool value) {
        if(!object)
            return false;
        tTJSVariant variant(value);
        return object->PropSet(TJS_MEMBERENSURE, name, nullptr, &variant,
                               object) == TJS_S_OK;
    }

    iTVPDrawDevice *GetDrawDevice(iTJSDispatch2 *window) {
        if(!window)
            return nullptr;
        tTJSVariant drawDevice;
        if(TJS_FAILED(window->PropGet(0, TJS_W("drawDevice"), nullptr,
                                      &drawDevice, window)))
            return nullptr;
        iTJSDispatch2 *device = drawDevice.AsObjectNoAddRef();
        if(!device)
            return nullptr;
        tTJSVariant iface;
        if(TJS_FAILED(
               device->PropGet(0, TJS_W("interface"), nullptr, &iface, device)))
            return nullptr;
        return reinterpret_cast<iTVPDrawDevice *>(
            static_cast<tjs_intptr_t>(iface.AsInteger()));
    }
} // namespace

//---------------------------------------------------------------------------
// System.ModelessOwnerWindow
//---------------------------------------------------------------------------
class ModelessOwnerWindow {
    bool stayOnTop_ = false;
    bool visible_ = false;

public:
    ModelessOwnerWindow() = default;

    tjs_int64 getHWND() const { return 0; }
    bool getStayOnTop() const { return stayOnTop_; }
    void setStayOnTop(bool value) { stayOnTop_ = value; }
    void show(bool visible) { visible_ = visible; }
};

//---------------------------------------------------------------------------
// Window.TouchMouse
//---------------------------------------------------------------------------
class WindowTouchMouse {
    iTJSDispatch2 *window_ = nullptr;
    bool enabled_ = true;

    static void PostMouseEvent(iTJSDispatch2 *window, const tjs_char *name,
                               tjs_uint32 flags, tjs_int numargs,
                               tTJSVariant *args) {
        if(!window)
            return;
        ttstr eventname(name);
        TVPPostEvent(window, window, eventname, 0, flags, numargs, args);
    }

public:
    explicit WindowTouchMouse(iTJSDispatch2 *window) : window_(window) {
        if(window_)
            window_->AddRef();
        SetBoolProperty(window_, TJS_W("touchMouseEnabled"), enabled_);
    }
    ~WindowTouchMouse() {
        if(window_)
            window_->Release();
    }
    WindowTouchMouse(const WindowTouchMouse &) = delete;
    WindowTouchMouse &operator=(const WindowTouchMouse &) = delete;

    bool getEnabled() const { return enabled_; }
    void setEnabled(bool value) {
        enabled_ = value;
        SetBoolProperty(window_, TJS_W("touchMouseEnabled"), enabled_);
    }

    static tjs_error onTouchMouseMove(tTJSVariant *, tjs_int numparams,
                                      tTJSVariant **param,
                                      WindowTouchMouse *self) {
        if(!self || numparams < 3)
            return TJS_S_OK;
        const tjs_int x = static_cast<tjs_int>(param[0]->AsInteger());
        const tjs_int y = static_cast<tjs_int>(param[1]->AsInteger());
        const tjs_uint32 shift = static_cast<tjs_uint32>(param[2]->AsInteger());
        tTJSVariant args[3] = { x, y, static_cast<tjs_int64>(shift) };
        PostMouseEvent(self->window_, TJS_W("onMouseMove"),
                       TVP_EPT_IMMEDIATE | TVP_EPT_DISCARDABLE, 3, args);
        if(auto *device = GetDrawDevice(self->window_))
            device->OnMouseMove(x, y, shift);
        return TJS_S_OK;
    }

    static tjs_error onTouchMouseDown(tTJSVariant *, tjs_int numparams,
                                      tTJSVariant **param,
                                      WindowTouchMouse *self) {
        if(!self || numparams < 4)
            return TJS_S_OK;
        const tjs_int x = static_cast<tjs_int>(param[0]->AsInteger());
        const tjs_int y = static_cast<tjs_int>(param[1]->AsInteger());
        const tjs_int button = static_cast<tjs_int>(param[2]->AsInteger());
        const tjs_uint32 shift = static_cast<tjs_uint32>(param[3]->AsInteger());
        tTJSVariant args[4] = { x, y, button, static_cast<tjs_int64>(shift) };
        PostMouseEvent(self->window_, TJS_W("onMouseDown"), TVP_EPT_IMMEDIATE,
                       4, args);
        if(auto *device = GetDrawDevice(self->window_))
            device->OnMouseDown(x, y, static_cast<tTVPMouseButton>(button),
                                shift);
        return TJS_S_OK;
    }

    static tjs_error onTouchMouseUp(tTJSVariant *, tjs_int numparams,
                                    tTJSVariant **param,
                                    WindowTouchMouse *self) {
        if(!self || numparams < 4)
            return TJS_S_OK;
        const tjs_int x = static_cast<tjs_int>(param[0]->AsInteger());
        const tjs_int y = static_cast<tjs_int>(param[1]->AsInteger());
        const tjs_int button = static_cast<tjs_int>(param[2]->AsInteger());
        const tjs_uint32 shift = static_cast<tjs_uint32>(param[3]->AsInteger());
        tTJSVariant args[4] = { x, y, button, static_cast<tjs_int64>(shift) };
        PostMouseEvent(self->window_, TJS_W("onMouseUp"), TVP_EPT_IMMEDIATE, 4,
                       args);
        if(auto *device = GetDrawDevice(self->window_))
            device->OnMouseUp(x, y, static_cast<tTVPMouseButton>(button),
                              shift);
        return TJS_S_OK;
    }

    static tjs_error onTouchMouseClick(tTJSVariant *, tjs_int numparams,
                                       tTJSVariant **param,
                                       WindowTouchMouse *self) {
        if(!self || numparams < 2)
            return TJS_S_OK;
        const tjs_int x = static_cast<tjs_int>(param[0]->AsInteger());
        const tjs_int y = static_cast<tjs_int>(param[1]->AsInteger());
        tTJSVariant args[2] = { x, y };
        PostMouseEvent(self->window_, TJS_W("onClick"), TVP_EPT_IMMEDIATE, 2,
                       args);
        if(auto *device = GetDrawDevice(self->window_))
            device->OnClick(x, y);
        return TJS_S_OK;
    }

    static tjs_error onTouchMouseDblClick(tTJSVariant *, tjs_int numparams,
                                          tTJSVariant **param,
                                          WindowTouchMouse *self) {
        if(!self || numparams < 2)
            return TJS_S_OK;
        const tjs_int x = static_cast<tjs_int>(param[0]->AsInteger());
        const tjs_int y = static_cast<tjs_int>(param[1]->AsInteger());
        tTJSVariant args[2] = { x, y };
        PostMouseEvent(self->window_, TJS_W("onDoubleClick"), TVP_EPT_IMMEDIATE,
                       2, args);
        if(auto *device = GetDrawDevice(self->window_))
            device->OnDoubleClick(x, y);
        return TJS_S_OK;
    }
};

NCB_REGISTER_CLASS_DIFFER(K2CompatModelessOwnerWindow, ModelessOwnerWindow) {
    NCB_CONSTRUCTOR(());
    NCB_PROPERTY_RO(HWND, getHWND);
    NCB_PROPERTY(stayOnTop, getStayOnTop, setStayOnTop);
    NCB_METHOD(show);
}

NCB_REGISTER_CLASS_DIFFER(K2CompatTouchMouse, WindowTouchMouse) {
    NCB_CONSTRUCTOR((iTJSDispatch2 *));
    NCB_PROPERTY(enabled, getEnabled, setEnabled);
    RawCallback(TJS_W("onTouchMouseMove"), &WindowTouchMouse::onTouchMouseMove,
                0);
    RawCallback(TJS_W("onTouchMouseDown"), &WindowTouchMouse::onTouchMouseDown,
                0);
    RawCallback(TJS_W("onTouchMouseUp"), &WindowTouchMouse::onTouchMouseUp, 0);
    RawCallback(TJS_W("onTouchMouseClick"),
                &WindowTouchMouse::onTouchMouseClick, 0);
    RawCallback(TJS_W("onTouchMouseDblClick"),
                &WindowTouchMouse::onTouchMouseDblClick, 0);
}

static void PostRegistCallback() {
    TVPExecuteExpression(ttstr(TJS_W("System.ModelessOwnerWindow = "
                                     "K2CompatModelessOwnerWindow")));
    TVPExecuteExpression(
        ttstr(TJS_W("Window.TouchMouse = K2CompatTouchMouse")));
}
NCB_POST_REGIST_CALLBACK(PostRegistCallback);
