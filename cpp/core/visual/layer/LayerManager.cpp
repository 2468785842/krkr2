//---------------------------------------------------------------------------
/*
        TVP2 ( T Visual Presenter 2 )  A script authoring tool
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// Layer Management
//---------------------------------------------------------------------------

#include "tjsCommHead.h"
#include "EnvSwitch.h"
#include "FrameDiagnostics.h"

#include "tjsArray.h"
#include "LayerManager.h"
#include "WindowUpdateRegion.h"
#include "MsgIntf.h"
#include "LayerBitmapIntf.h"
#include "StorageIntf.h"
#include "EventIntf.h"
#include "SysInitIntf.h"
#include "TickCount.h"
#include "DebugIntf.h"
#include "LayerTreeOwner.h"
#include "vkdefine.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <limits>

namespace {
    std::uint64_t LayerManagerRectArea(const tTVPRect &rect) {
        if(rect.is_empty())
            return 0;
        const auto width = static_cast<std::uint64_t>(
            static_cast<std::int64_t>(rect.right) - rect.left);
        const auto height = static_cast<std::uint64_t>(
            static_cast<std::int64_t>(rect.bottom) - rect.top);
        return width * height;
    }

} // namespace

//---------------------------------------------------------------------------
// tTVPLayerManager
//---------------------------------------------------------------------------
tTVPLayerManager::tTVPLayerManager(iTVPLayerTreeOwner *owner) {
    RefCount = 1;
    LayerTreeOwner = owner;
    DrawDeviceData = nullptr;
    DrawBuffer = nullptr;
    DesiredLayerType = ltOpaque;

    CaptureOwner = nullptr;
    LastMouseMoveSent = nullptr;
    Primary = nullptr;
    FocusedLayer = nullptr;
    OverallOrderIndexValid = false;
    EnabledWorkRefCount = 0;
    FocusChangeLock = false;
    VisualStateChanged = true;
    LastMouseMoveX = -1;
    LastMouseMoveY = -1;
    InNotifyingHintOrCursorChange = false;
    tTJSVariant controllerFocus;
    ControllerFocus =
        TVPGetCommandLine(TJS_W("-controllerfocus"), &controllerFocus) &&
        ttstr(controllerFocus) == TJS_W("yes");
}
//---------------------------------------------------------------------------
tTVPLayerManager::~tTVPLayerManager() {
    if(DrawBuffer)
        delete DrawBuffer;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::AddRef() { RefCount++; }
//---------------------------------------------------------------------------
void tTVPLayerManager::Release() {
    if(RefCount == 1)
        delete this;
    else
        RefCount--;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::RegisterSelfToWindow() {
    LayerTreeOwner->RegisterLayerManager(this);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::UnregisterSelfFromWindow() {
    LayerTreeOwner->UnregisterLayerManager(this);
}

void tTVPLayerManager::SetHoldAlpha(bool b) {
    HoldAlpha = b;
    if(!DrawBuffer)
        return;
    static_cast<tTVPDestTexture *>(DrawBuffer)->SetHoldAlpha(b);
}

//---------------------------------------------------------------------------
tTVPBaseTexture *tTVPLayerManager::GetDrawTargetBitmap(const tTVPRect &rect,
                                                       tTVPRect &cliprect) {
    // retrieve draw target bitmap
    tjs_int w = rect.get_width();
    tjs_int h = rect.get_height();

    if(!DrawBuffer) {
        // create draw buffer
        if(Primary) {
            const tTVPRect &rc = Primary->GetRect();
            w = rc.get_width();
            h = rc.get_height();
        }
        DrawBuffer = new tTVPDestTexture(w, h);
        DrawBuffer->Fill(tTVPRect(0, 0, w, h), 0xFF000000);
        static_cast<tTVPDestTexture *>(DrawBuffer)->SetHoldAlpha(HoldAlpha);
    } else {
        tjs_int bw = DrawBuffer->GetWidth();
        tjs_int bh = DrawBuffer->GetHeight();
        if(bw < w || bh < h) {
            // insufficient size; resize the draw buffer
            tjs_uint neww = bw > w ? bw : w, newh = bh > h ? bh : h;
            neww += (neww & 1); // align to even
            DrawBuffer->SetSize(neww, newh, false);
            DrawBuffer->Fill(tTVPRect(0, 0, neww, newh), 0xFF000000);
        }
    }

    cliprect = rect;
    return DrawBuffer;
}
//---------------------------------------------------------------------------
tTVPLayerType tTVPLayerManager::GetTargetLayerType() {
    return DesiredLayerType;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::DrawCompleted(const tTVPRect &destrect,
                                     tTVPBaseTexture *bmp,
                                     const tTVPRect &cliprect,
                                     tTVPLayerType type, tjs_int opacity) {
#if 0
	if (!LayerTreeOwner) return;
	LayerTreeOwner->NotifyBitmapCompleted(this, destrect.left, destrect.top, bmp, cliprect, type, opacity);
#else
    tjs_int w, h;
    if(!/*LayerTreeOwner->*/ GetPrimaryLayerSize(w, h))
        return;
    // Window->GetDrawDevice()->GetSrcSize(w, h);
    if(!DrawBuffer) {
        // create draw buffer
        DrawBuffer = new tTVPDestTexture(w, h);
        DrawBuffer->Fill(tTVPRect(0, 0, w, h), 0xFF000000);
        static_cast<tTVPDestTexture *>(DrawBuffer)->SetHoldAlpha(HoldAlpha);
    } else {
        tjs_int bw = DrawBuffer->GetWidth();
        tjs_int bh = DrawBuffer->GetHeight();
        if(bw < w || bh < h) {
            // insufficient size; resize the draw buffer
            tjs_uint neww = bw > w ? bw : w, newh = bh > h ? bh : h;
            neww += (neww & 1); // align to even
            DrawBuffer->SetSize(neww, newh, false);
            DrawBuffer->Fill(tTVPRect(0, 0, neww, newh), 0xFF000000);
        }
    }

    DrawBuffer->Blt(destrect.left, destrect.top, bmp, cliprect, type, opacity,
                    HoldAlpha);
#endif
}

tTVPBaseTexture *tTVPLayerManager::GetOrCreateDrawBuffer() {
    if(!DrawBuffer) {
        tjs_int w, h;
        if(!GetPrimaryLayerSize(w, h))
            return nullptr;
        DrawBuffer = new tTVPDestTexture(w, h);
        DrawBuffer->Fill(tTVPRect(0, 0, w, h), 0xFF000000);
        static_cast<tTVPDestTexture *>(DrawBuffer)->SetHoldAlpha(HoldAlpha);
    }
    return DrawBuffer;
}

//---------------------------------------------------------------------------
void tTVPLayerManager::AttachPrimary(tTJSNI_BaseLayer *pri) {
    // attach primary layer to the manager
    DetachPrimary();

    if(!Primary) {
        Primary = pri;
        EnabledWorkRefCount = 0;
        OverallOrderIndexValid = false;
        UpdateRegion.Clear();
        pri->SetVisible(true);
        pri->SetOpacity(255);
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::DetachPrimary() {
    // detach primary layer from the manager
    if(Primary) {
        SetFocusTo(nullptr);
        ReleaseCapture();
        ReleaseTouchCaptureAll();
        ForceMouseLeave();
        NotifyPart(Primary);
        Primary = nullptr;
    }
}
//---------------------------------------------------------------------------
bool tTVPLayerManager::GetPrimaryLayerSize(tjs_int &w, tjs_int &h) const {
    if(IsPrimaryLayerAttached()) {
        w = Primary->GetWidth();
        h = Primary->GetHeight();
        return true;
    } else {
        return false;
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::NotifyPart(tTJSNI_BaseLayer *lay) {
    // notifies layer parting from its parent
    InvalidateOverallIndex();
    BlurTree(lay);
    ReleaseCaptureFromTree(lay);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::InvalidateOverallIndex() {
    OverallOrderIndexValid = false;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::RecreateOverallOrderIndex() {
    // recreate overall order index
    if(!OverallOrderIndexValid) {
        tjs_uint index = 0;
        AllNodes.clear();
        if(Primary)
            Primary->RecreateOverallOrderIndex(index, AllNodes);

        OverallOrderIndexValid = true;
    }
}
//---------------------------------------------------------------------------
std::vector<tTJSNI_BaseLayer *> &tTVPLayerManager::GetAllNodes() {
    if(!OverallOrderIndexValid)
        RecreateOverallOrderIndex();
    return AllNodes;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::QueryUpdateExcludeRect() {
    if(!VisualStateChanged)
        return;
    tTVPRect r;
    r.clear();
    if(Primary)
        Primary->QueryUpdateExcludeRect(r, true);
    VisualStateChanged = false;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::NotifyMouseCursorChange(tTJSNI_BaseLayer *layer,
                                               tjs_int cursor) {
    if(InNotifyingHintOrCursorChange)
        return;

    InNotifyingHintOrCursorChange = true;
    try {

        tTJSNI_BaseLayer *l;

        if(CaptureOwner)
            l = CaptureOwner;
        else
            l = GetMostFrontChildAt(LastMouseMoveX, LastMouseMoveY);

        if(l == layer)
            SetMouseCursor(cursor);
    } catch(...) {
        InNotifyingHintOrCursorChange = false;
        throw;
    }

    InNotifyingHintOrCursorChange = false;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::SetMouseCursor(tjs_int cursor) {
    if(!LayerTreeOwner)
        return;

    LayerTreeOwner->SetMouseCursor(this, cursor);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::GetCursorPos(tjs_int &x, tjs_int &y) {
    if(!LayerTreeOwner)
        return;
    LayerTreeOwner->GetCursorPos(this, x, y);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::SetCursorPos(tjs_int x, tjs_int y) {
    if(!LayerTreeOwner)
        return;
    LayerTreeOwner->SetCursorPos(this, x, y);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::NotifyHintChange(tTJSNI_BaseLayer *layer,
                                        const ttstr &hint) {
    if(InNotifyingHintOrCursorChange)
        return;

    InNotifyingHintOrCursorChange = true;

    try {
        tTJSNI_BaseLayer *l;

        if(CaptureOwner)
            l = CaptureOwner;
        else
            l = GetMostFrontChildAt(LastMouseMoveX, LastMouseMoveY);

        if(l == layer)
            SetHint(l->GetOwnerNoAddRef(), hint);
    } catch(...) {
        InNotifyingHintOrCursorChange = false;
        throw;
    }

    InNotifyingHintOrCursorChange = false;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::SetHint(iTJSDispatch2 *sender, const ttstr &hint) {
    if(!LayerTreeOwner)
        return;
    LayerTreeOwner->SetHint(this, sender, hint);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::NotifyLayerResize() {
    // notifies layer resizing to the LayerTreeOwner
    if(!LayerTreeOwner)
        return;

    LayerTreeOwner->NotifyLayerResize(this);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::NotifyWindowInvalidation() {
    // notifies layer surface is invalidated and should be transfered
    // to LayerTreeOwner.
    if(!LayerTreeOwner)
        return;

    LayerTreeOwner->NotifyLayerImageChange(this);
    // TODO atlernative of LayerTreeOwner->RequestUpdate();
}
//---------------------------------------------------------------------------
void tTVPLayerManager::SetLayerTreeOwner(class iTVPLayerTreeOwner *owner) {
    // sets LayerTreeOwner
    LayerTreeOwner = owner;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::NotifyResizeFromWindow(tjs_uint w, tjs_uint h) {
    // is called by the owner window, notifies windows's client area
    // size has been changed. does not be called if owner window's
    // "autoResize" property is false.

    // currently this function is not used.

    if(Primary)
        Primary->InternalSetSize(w, h);
}
//---------------------------------------------------------------------------
tTJSNI_BaseLayer *tTVPLayerManager::GetMostFrontChildAt(
    tjs_int x, tjs_int y, tTJSNI_BaseLayer *except, bool get_disabled) {
    // return most front layer at given point.
    // this does checking of layer's visibility.
    // x and y are given in primary layer's coordinates.
    if(!Primary)
        return nullptr;

    tTJSNI_BaseLayer *lay = nullptr;
    Primary->GetMostFrontChildAt(x, y, &lay, except, get_disabled);
    return lay;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::PrimaryClick(tjs_int x, tjs_int y) {
    tTJSNI_BaseLayer *l = GetMostFrontChildAt(x, y);
    if(l && CaptureOwner == l) {
        l->FromPrimaryCoordinates(x, y);
        l->FireClick(x, y);
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::PrimaryDoubleClick(tjs_int x, tjs_int y) {
    tTJSNI_BaseLayer *l = GetMostFrontChildAt(x, y);
    if(l /*&& CaptureOwner == l*/) {
        l->FromPrimaryCoordinates(x, y);
        l->FireDoubleClick(x, y);
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::PrimaryMouseDown(tjs_int x, tjs_int y,
                                        tTVPMouseButton mb, tjs_uint32 flags) {
    PrimaryMouseMove(x, y, flags);
    tTJSNI_BaseLayer *l =
        CaptureOwner ? CaptureOwner : GetMostFrontChildAt(x, y);
    if(l) {
        l->FromPrimaryCoordinates(x, y);
        ReleaseCaptureCalled = false;
        l->FireMouseDown(x, y, mb, flags);
        bool no_capture = ReleaseCaptureCalled;

        if(CaptureOwner != l) {
            ReleaseCapture();

            if(!no_capture) {
                CaptureOwner = l;
                if(CaptureOwner->Owner)
                    CaptureOwner->Owner->AddRef(); // addref TJS object
            }
        }

        SetHint(nullptr, ttstr());
    } else {
        ReleaseCapture();
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::PrimaryMouseUp(tjs_int x, tjs_int y, tTVPMouseButton mb,
                                      tjs_uint32 flags) {
    tTJSNI_BaseLayer *l;

    if(CaptureOwner)
        l = CaptureOwner;
    else
        l = GetMostFrontChildAt(x, y);

    if(l) {
        int orig_x = x, orig_y = y;

        l->FromPrimaryCoordinates(x, y);
        l->FireMouseUp(x, y, mb, flags);

        if(!TVPIsAnyMouseButtonPressedInShiftStateFlags(flags)) {
            ReleaseCapture();
            PrimaryMouseMove(orig_x, orig_y,
                             flags); // force recheck current under-cursor layer
        }
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::PrimaryMouseMove(tjs_int x, tjs_int y,
                                        tjs_uint32 flags) {
    bool poschanged = (LastMouseMoveX != x || LastMouseMoveY != y);
    LastMouseMoveX = x;
    LastMouseMoveY = y;

    tTJSNI_BaseLayer *l;

    if(CaptureOwner)
        l = CaptureOwner;
    else
        l = GetMostFrontChildAt(x, y);

    // enter/leave event
    if(LastMouseMoveSent != l) {
        if(LastMouseMoveSent)
            LastMouseMoveSent->FireMouseLeave();

        // recheck l because the layer may become invalid during
        // FireMouseLeave call.
        if(CaptureOwner)
            l = CaptureOwner;
        else
            l = GetMostFrontChildAt(x, y);

        if(l) {
            InNotifyingHintOrCursorChange = true;
            try {
                tTJSNI_BaseLayer *ll;

                l->FireMouseEnter();

                // recheck l because the layer may become invalid
                // during FireMouseEnter call.
                if(CaptureOwner)
                    ll = CaptureOwner;
                else
                    ll = GetMostFrontChildAt(x, y);

                if(l != ll) {
                    l->FireMouseLeave();
                    l = ll;
                    if(l)
                        l->FireMouseEnter();
                }

                // note: rechecking is done only once to avoid
                // infinite loop

                if(l)
                    l->SetCurrentCursorToWindow();
                if(l)
                    l->SetCurrentHintToWindow();
            } catch(...) {
                InNotifyingHintOrCursorChange = false;
                throw;
            }
            InNotifyingHintOrCursorChange = false;
        }

        if(!l) {
            SetMouseCursor(0);
            SetHint(nullptr, ttstr());
        }
    }

    if(LastMouseMoveSent != l) {
        if(LastMouseMoveSent) {
            tTJSNI_BaseLayer *lay = LastMouseMoveSent;
            LastMouseMoveSent = nullptr;
            if(lay->Owner)
                lay->Owner->Release();
        }

        LastMouseMoveSent = l;

        if(LastMouseMoveSent) {
            if(LastMouseMoveSent->Owner)
                LastMouseMoveSent->Owner->AddRef();
        }
    }

    if(l) {
        if(poschanged) {
            l->FromPrimaryCoordinates(x, y);
            l->FireMouseMove(x, y, flags);
        }
    } else {
        // no layer to send the event
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::PrimaryTouchDown(tjs_real x, tjs_real y, tjs_real cx,
                                        tjs_real cy, tjs_uint32 id) {
    tjs_int ix = (tjs_int)x, iy = (tjs_int)y;
    ReleaseTouchCapture(id);
    tTJSNI_BaseLayer *l = GetMostFrontChildAt(ix, iy);
    if(l) {
        l->FromPrimaryCoordinates(x, y);
        ReleaseTouchCaptureIDMark = (tjs_int64)id;
        l->FireTouchDown(x, y, cx, cy, id);
        if(ReleaseTouchCaptureIDMark == (tjs_int64)id) {
            SetTouchCapture(id, l);
        }
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::PrimaryTouchUp(tjs_real x, tjs_real y, tjs_real cx,
                                      tjs_real cy, tjs_uint32 id) {
    tjs_int ix = (tjs_int)x, iy = (tjs_int)y;
    tTJSNI_BaseLayer *l =
        GetTouchCapture(id) ? GetTouchCapture(id) : GetMostFrontChildAt(ix, iy);
    if(l) {
        l->FromPrimaryCoordinates(x, y);
        l->FireTouchUp(x, y, cx, cy, id);
        ReleaseTouchCapture(id);
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::PrimaryTouchMove(tjs_real x, tjs_real y, tjs_real cx,
                                        tjs_real cy, tjs_uint32 id) {
    tjs_int ix = (tjs_int)x, iy = (tjs_int)y;
    tTJSNI_BaseLayer *l =
        GetTouchCapture(id) ? GetTouchCapture(id) : GetMostFrontChildAt(ix, iy);
    if(l) {
        l->FromPrimaryCoordinates(x, y);
        l->FireTouchMove(x, y, cx, cy, id);
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::PrimaryTouchScaling(tjs_real startdist, tjs_real curdist,
                                           tjs_real cx, tjs_real cy,
                                           tjs_int flag) {
    if(FocusedLayer)
        FocusedLayer->FireTouchScaling(startdist, curdist, cx, cy, flag);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::PrimaryTouchRotate(tjs_real startangle,
                                          tjs_real curangle, tjs_real dist,
                                          tjs_real cx, tjs_real cy,
                                          tjs_int flag) {
    if(FocusedLayer)
        FocusedLayer->FireTouchRotate(startangle, curangle, dist, cx, cy, flag);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::PrimaryMultiTouch() {
    if(FocusedLayer)
        FocusedLayer->FireMultiTouch();
}
//---------------------------------------------------------------------------
void tTVPLayerManager::ForceMouseLeave() {
    if(LastMouseMoveSent) {
        tTJSNI_BaseLayer *lay = LastMouseMoveSent;
        LastMouseMoveSent = nullptr;
        lay->FireMouseLeave();
        if(lay->Owner)
            lay->Owner->Release();
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::ForceMouseRecheck() {
    PrimaryMouseMove(LastMouseMoveX, LastMouseMoveY, 0);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::MouseOutOfWindow() {
    // notifys that the mouse cursor goes outside of the window.
    if(!CaptureOwner)
        PrimaryMouseMove(-1, -1,
                         0); // force mouse cursor out of the all
}
//---------------------------------------------------------------------------
void tTVPLayerManager::LeaveMouseFromTree(tTJSNI_BaseLayer *root) {
    // force to leave mouse
    if(LastMouseMoveSent) {
        if(LastMouseMoveSent->IsAncestorOrSelf(root)) {
            tTJSNI_BaseLayer *lay = LastMouseMoveSent;
            LastMouseMoveSent = nullptr;
            lay->FireMouseLeave();
            if(lay->Owner)
                lay->Owner->Release();
        }
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::ReleaseCapture() {
    // release capture state
    ReleaseCaptureCalled = true;
    if(CaptureOwner) {
        tTJSNI_BaseLayer *lay = CaptureOwner;
        CaptureOwner = nullptr;
        if(lay->Owner)
            lay->Owner->Release();
        // release TJS object

        LayerTreeOwner->ReleaseMouseCapture(this);
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::ReleaseCaptureFromTree(tTJSNI_BaseLayer *layer) {
    // Release capture state, if the capture object is descendant of
    // 'layer' or 'layer' itself.
    if(CaptureOwner) {
        if(CaptureOwner->IsAncestorOrSelf(layer)) {
            ReleaseCapture();
        }
    }
    std::vector<tTVPTouchCaptureLayer>::iterator itr = TouchCapture.begin();
    while(itr != TouchCapture.end()) {
        tTJSNI_BaseLayer *l = itr->Owner;
        if(l && l->IsAncestorOrSelf(layer)) {
            if(l->Owner)
                l->Owner->Release();
            if(ReleaseTouchCaptureIDMark == (tjs_int64)(itr->TouchID))
                ReleaseTouchCaptureIDMark = -1;
            itr = TouchCapture.erase(itr);
        } else {
            itr++;
        }
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::ReleaseTouchCapture(tjs_uint32 id) {
    FindTouchID pred(id);
    std::vector<tTVPTouchCaptureLayer>::iterator itr =
        std::find_if(TouchCapture.begin(), TouchCapture.end(), pred);
    if(itr != TouchCapture.end()) {
        tTJSNI_BaseLayer *old = itr->Owner;
        if(old && old->Owner)
            old->Owner->Release();
        TouchCapture.erase(itr);
    }
    if(ReleaseTouchCaptureIDMark == (tjs_int64)id)
        ReleaseTouchCaptureIDMark = -1;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::ReleaseTouchCaptureAll() {
    for(std::vector<tTVPTouchCaptureLayer>::iterator itr = TouchCapture.begin();
        itr != TouchCapture.end(); itr++) {
        tTJSNI_BaseLayer *l = itr->Owner;
        if(l->Owner)
            l->Owner->Release();
    }
    TouchCapture.clear();
    ReleaseTouchCaptureIDMark = -1;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::SetTouchCapture(tjs_uint32 id, tTJSNI_BaseLayer *layer) {
    FindTouchID pred(id);
    std::vector<tTVPTouchCaptureLayer>::iterator itr =
        std::find_if(TouchCapture.begin(), TouchCapture.end(), pred);
    if(itr != TouchCapture.end()) {
        // 既に同一IDのものがある場合は、同じ場所で置き換える
        tTJSNI_BaseLayer *old = itr->Owner;
        if(old && old->Owner)
            old->Owner->Release();
        itr->Owner = layer;
        if(layer->Owner)
            layer->Owner->AddRef();
    } else {
        // ない場合は、末尾に追加。
        TouchCapture.emplace_back(id, layer);
        if(layer->Owner)
            layer->Owner->AddRef();
    }
}
//---------------------------------------------------------------------------
bool tTVPLayerManager::BlurTree(tTJSNI_BaseLayer *root) {
    // (primary only) remove focus from "root"
    RemoveTreeModalState(root);
    LeaveMouseFromTree(root);

    if(!FocusedLayer)
        return false;

    if(!FocusedLayer->IsAncestorOrSelf(root))
        return false;
    // root is not ancestor of current focused layer

    tTJSNI_BaseLayer *next = root->GetNextFocusable();

    if(next != FocusedLayer)
        SetFocusTo(next,
                   true); // focus to root's next focusable layer
    else
        SetFocusTo(nullptr, true);

    return true;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::CheckTreeFocusableState(tTJSNI_BaseLayer *root) {
    // (primary only) check newly added tree's focusable state
    /*	// uncomment here to auto-focus
            if(FocusedLayer) return;

            tTJSNI_BaseLayer *lay = root->SearchFirstFocusable(true);
            if(lay) SetFocusTo(lay, true);
    */
}
//---------------------------------------------------------------------------
tTJSNI_BaseLayer *tTVPLayerManager::FocusPrev() {
    // focus to previous layer
    tTJSNI_BaseLayer *l;
    if(!FocusedLayer)
        l = SearchFirstFocusable(false); // search first focusable layer
    else
        l = FocusedLayer->GetPrevFocusable();

    if(l)
        SetFocusTo(l, false);
    return l;
}
//---------------------------------------------------------------------------
tTJSNI_BaseLayer *tTVPLayerManager::FocusNext() {
    // focus to next layer
    tTJSNI_BaseLayer *l;
    if(!FocusedLayer)
        l = SearchFirstFocusable(false); // search first focusable layer
    else
        l = FocusedLayer->GetNextFocusable();

    if(l)
        SetFocusTo(l, true);
    return l;
}
//---------------------------------------------------------------------------
tTJSNI_BaseLayer *
tTVPLayerManager::SearchFirstFocusable(bool ignore_chain_focusable) {
    // (primary only) search first focusable layer
    if(!Primary)
        return nullptr;
    tTJSNI_BaseLayer *lay =
        Primary->SearchFirstFocusable(ignore_chain_focusable);

    return lay;
}
//---------------------------------------------------------------------------
bool tTVPLayerManager::SetFocusTo(tTJSNI_BaseLayer *layer, bool direction) {
    // set focus to layer

    // direction = true : forward focus
    // direction = false: backward focus

    if(layer && !layer->GetNodeFocusable())
        return false;

    if(layer && !layer->Shutdown)
        layer = layer->FireBeforeFocus(FocusedLayer, direction);

    if(layer && !layer->GetNodeFocusable())
        return false;

    if(FocusedLayer == layer)
        return false;

    if(FocusChangeLock)
        TVPThrowExceptionMessage(TVPCannotChangeFocusInProcessingFocus);
    FocusChangeLock = true;

    tTJSNI_BaseLayer *org = FocusedLayer;
    FocusedLayer = layer;

    try {
        if(org && !org->Shutdown)
            org->FireBlur(layer);

        if(FocusedLayer && !FocusedLayer->Shutdown)
            FocusedLayer->FireFocus(org, direction);
    } catch(...) {
        if(FocusedLayer)
            if(FocusedLayer->Owner)
                FocusedLayer->Owner->AddRef();
        if(org)
            if(org->Owner)
                org->Owner->Release();
        FocusChangeLock = false;
        throw;
    }

    if(FocusedLayer)
        if(FocusedLayer->Owner)
            FocusedLayer->Owner->AddRef();
    if(org)
        if(org->Owner)
            org->Owner->Release();

    if(FocusedLayer)
        SetImeModeOf(FocusedLayer);
    else
        ResetImeMode();
    if(FocusedLayer)
        SetAttentionPointOf(FocusedLayer);
    else
        DisableAttentionPoint();

    FocusChangeLock = false;
    return true;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::ReleaseAllModalLayer() {
    // (primary only) release all modal layer on invalidation
    std::vector<tTJSNI_BaseLayer *> copy(ModalLayerVector);
    ModalLayerVector.clear();

    std::vector<tTJSNI_BaseLayer *>::iterator i;
    for(i = copy.begin(); i < copy.end(); i++) {
        if((*i)->Owner)
            (*i)->Owner->Release();
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::SetModeTo(tTJSNI_BaseLayer *layer) {
    // (primary only) set mode to layer
    if(!layer)
        return;

    SaveEnabledWork();

    try {
        tTJSNI_BaseLayer *current = GetCurrentModalLayer();
        if(current && layer->IsAncestorOrSelf(current))
            TVPThrowExceptionMessage(TVPCannotSetModeToDisabledOrModal);
        // cannot set mode to parent layer
        if(!layer->Visible)
            layer->Visible = true;
        if(!layer->GetParentVisible() || !layer->Enabled)
            TVPThrowExceptionMessage(TVPCannotSetModeToDisabledOrModal);
        // cannot set mode to parent layer
        if(layer == current)
            TVPThrowExceptionMessage(TVPCannotSetModeToDisabledOrModal);
        // cannot set mode to already modal layer

        SetFocusTo(layer->SearchFirstFocusable(), true);

        if(layer->Owner)
            layer->Owner->AddRef();
        ModalLayerVector.push_back(layer);

    } catch(...) {
        NotifyNodeEnabledState();
        throw;
    }

    NotifyNodeEnabledState();
}
//---------------------------------------------------------------------------
void tTVPLayerManager::RemoveModeFrom(tTJSNI_BaseLayer *layer) {
    // remove modal state from given layer
    bool do_notify = false;

    try {
        std::vector<tTJSNI_BaseLayer *>::iterator i;
        for(i = ModalLayerVector.begin(); i < ModalLayerVector.end();) {
            if(layer == *i) {
                if(!do_notify) {
                    do_notify = true;
                    SaveEnabledWork();
                }
                if(layer->Owner)
                    layer->Owner->Release();
                SetFocusTo(layer->GetNextFocusable(), true);
                i = ModalLayerVector.erase(i);
            } else {
                i++;
            }
        }
    } catch(...) {
        if(do_notify)
            NotifyNodeEnabledState();
        throw;
    }

    if(do_notify)
        NotifyNodeEnabledState();
}
//---------------------------------------------------------------------------
void tTVPLayerManager::RemoveTreeModalState(tTJSNI_BaseLayer *root) {
    // remove modal state from given tree
    bool do_notify = false;

    try {
        std::vector<tTJSNI_BaseLayer *>::iterator i;
        for(i = ModalLayerVector.begin(); i < ModalLayerVector.end();) {
            if((*i)->IsAncestorOrSelf(root)) {
                if(!do_notify) {
                    do_notify = true;
                    SaveEnabledWork();
                }
                if((*i)->Owner)
                    (*i)->Owner->Release();
                SetFocusTo(root->GetNextFocusable(), true);
                i = ModalLayerVector.erase(i);
            } else {
                i++;
            }
        }
    } catch(...) {
        if(do_notify)
            NotifyNodeEnabledState();
        throw;
    }

    if(do_notify)
        NotifyNodeEnabledState();
}
//---------------------------------------------------------------------------
tTJSNI_BaseLayer *tTVPLayerManager::GetCurrentModalLayer() const {
    // (primary only) get current modal layer
    tjs_uint size = (tjs_uint)ModalLayerVector.size();
    if(size == 0)
        return nullptr;
    return *(ModalLayerVector.begin() + size - 1);
}
//---------------------------------------------------------------------------
bool tTVPLayerManager::SearchAttentionPoint(tTJSNI_BaseLayer *target,
                                            tjs_int &x, tjs_int &y) {
    // search specified layer 's attention point
    while(target) {
        if(target->UseAttention) {
            x = target->AttentionLeft, y = target->AttentionTop;
            target->ToPrimaryCoordinates(x, y);
            return true;
        }
        target = target->Parent;
    }
    return false;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::SetAttentionPointOf(tTJSNI_BaseLayer *layer) {
    if(!LayerTreeOwner)
        return;
    tjs_int x, y;
    if(SearchAttentionPoint(layer, x, y))
        LayerTreeOwner->SetAttentionPoint(this, layer, x, y);
    else
        LayerTreeOwner->DisableAttentionPoint(this);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::DisableAttentionPoint() {
    if(LayerTreeOwner)
        LayerTreeOwner->DisableAttentionPoint(this);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::NotifyAttentionStateChanged(tTJSNI_BaseLayer *from) {
    if(FocusedLayer == from) {
        SetAttentionPointOf(from);
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::SetImeModeOf(tTJSNI_BaseLayer *layer) {
    if(!LayerTreeOwner)
        return;
    LayerTreeOwner->SetImeMode(this, layer->ImeMode);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::ResetImeMode() {
    if(!LayerTreeOwner)
        return;
    LayerTreeOwner->ResetImeMode(this);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::NotifyImeModeChanged(tTJSNI_BaseLayer *from) {
    if(FocusedLayer == from) {
        SetImeModeOf(from);
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::SaveEnabledWork() {
    // save current node enabled state to EnabledWork
    // this does recursive call
    if(EnabledWorkRefCount == 0)
        if(Primary)
            Primary->SaveEnabledWork();

    EnabledWorkRefCount++;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::NotifyNodeEnabledState() {
    // notify node enabled state change to self and its children
    // this refers EnabledWork which is created by SaveEnabledWork
    EnabledWorkRefCount--;

    if(EnabledWorkRefCount == 0)
        if(Primary)
            Primary->NotifyNodeEnabledState();
}
//---------------------------------------------------------------------------
std::vector<tTVPLayerManager::ControllerButton>
tTVPLayerManager::GetControllerButtons() {
    std::vector<ControllerButton> buttons;
    if(!ControllerFocus || !Primary)
        return buttons;
    std::function<void(tTJSNI_BaseLayer *, double, double, double, double,
                       double, double)>
        visit;
    visit = [&](tTJSNI_BaseLayer *layer, double px, double py, double cl,
                double ct, double cr, double cb) {
        if(!layer || !layer->GetVisible() || !layer->GetEnabled() ||
           layer->GetOpacity() == 0)
            return;
        const double x = px + layer->GetLeft(), y = py + layer->GetTop();
        const double left = std::max(cl, x), top = std::max(ct, y);
        const double right = std::min(cr, x + layer->GetWidth());
        const double bottom = std::min(cb, y + layer->GetHeight());
        if(right <= left || bottom <= top)
            return;
        auto *owner = layer->GetOwnerNoAddRef();
        if(owner && layer->GetNodeEnabled() && layer->GetJoinFocusChain() &&
           owner->IsInstanceOf(0, nullptr, nullptr, TJS_W("ButtonLayer"),
                               owner) == TJS_S_TRUE)
            buttons.push_back(
                { layer, (left + right) / 2, (top + bottom) / 2 });
        for(tjs_uint i = 0; i < layer->GetCount(); ++i)
            visit(layer->GetChildren(i), x, y, left, top, right, bottom);
    };
    visit(Primary, -Primary->GetLeft(), -Primary->GetTop(), 0, 0,
          Primary->GetWidth(), Primary->GetHeight());
    return buttons;
}

bool tTVPLayerManager::FocusControllerButton(tjs_uint key) {
    if(key != VK_UP && key != VK_DOWN && key != VK_LEFT && key != VK_RIGHT)
        return false;
    auto buttons = GetControllerButtons();
    if(buttons.empty())
        return false;
    std::stable_sort(buttons.begin(), buttons.end(),
                     [](const ControllerButton &a, const ControllerButton &b) {
                         return a.y != b.y ? a.y < b.y : a.x < b.x;
                     });
    auto current = std::find_if(
        buttons.begin(), buttons.end(),
        [&](const ControllerButton &b) { return b.layer == FocusedLayer; });
    if(current == buttons.end() && FocusedLayer) {
        bool containsButtons = false;
        for(const auto &button : buttons) {
            for(auto *parent = button.layer->GetParent(); parent;
                parent = parent->GetParent()) {
                if(parent == FocusedLayer)
                    containsButtons = true;
            }
        }
        if(!containsButtons)
            return false;
    }
    const bool forward = key == VK_DOWN || key == VK_RIGHT;
    auto target = forward ? buttons.begin() : std::prev(buttons.end());
    if(current != buttons.end()) {
        const auto index = static_cast<size_t>(current - buttons.begin());
        target = buttons.begin() +
            (forward ? (index + 1) % buttons.size()
                     : (index + buttons.size() - 1) % buttons.size());
        double best = std::numeric_limits<double>::infinity();
        for(auto it = buttons.begin(); it != buttons.end(); ++it) {
            const double dx = it->x - current->x, dy = it->y - current->y;
            const bool vertical = key == VK_UP || key == VK_DOWN;
            const double along = (vertical ? dy : dx) * (forward ? 1 : -1);
            const double across = vertical ? dx : dy;
            if(along <= 0 || std::abs(across) > along * 2)
                continue;
            const double score = along * along + 4 * across * across;
            if(score < best) {
                best = score;
                target = it;
            }
        }
    }
    // Opt-in KAG compatibility: some mouse-oriented UIs disable ButtonLayer
    // focus.
    target->layer->SetFocusable(true);
    SetFocusTo(target->layer, forward);
    return true;
}

bool tTVPLayerManager::ConfirmControllerButton(tjs_uint key, tjs_uint32 shift,
                                               bool down) {
    if(!ControllerFocus || key != VK_RETURN)
        return false;
    if(down && ControllerConfirmDown)
        return true;
    if(down && (shift & (TVP_SS_SHIFT | TVP_SS_ALT | TVP_SS_CTRL)))
        return false;
    if(!down && !ControllerConfirmDown)
        return false;
    auto buttons = GetControllerButtons();
    auto selected = std::find_if(buttons.begin(), buttons.end(),
                                 [&](const ControllerButton &button) {
                                     return button.layer == FocusedLayer;
                                 });
    if(down) {
        if(selected == buttons.end())
            return false;
        ControllerConfirmOwner =
            tTJSVariant(selected->layer->GetOwnerNoAddRef());
        ControllerConfirmDown = true;
        return true;
    }
    ControllerConfirmDown = false;
    tTJSVariant owner = ControllerConfirmOwner;
    ControllerConfirmOwner.Clear();
    if(selected == buttons.end() || CaptureOwner ||
       selected->layer->GetOwnerNoAddRef() != owner.AsObjectNoAddRef())
        return true;
    const auto x = static_cast<tjs_int>(selected->x);
    const auto y = static_cast<tjs_int>(selected->y);
    // Mouse-oriented KAG buttons may implement onExecute rather than key
    // clicks. Use the normal hit-tested click path, without also delivering
    // Enter.
    auto *hit = GetMostFrontChildAt(x, y);
    if(hit != selected->layer)
        return true;
    PrimaryMouseDown(x, y, mbLeft, TVP_SS_LEFT);
    if(CaptureOwner == hit) {
        PrimaryClick(x, y);
        if(CaptureOwner == hit)
            PrimaryMouseUp(x, y, mbLeft, 0);
    }
    return true;
}

void tTVPLayerManager::PrimaryKeyDown(tjs_uint key, tjs_uint32 shift) {
    if(ConfirmControllerButton(key, shift, true))
        return;
    if(!(shift & (TVP_SS_SHIFT | TVP_SS_ALT | TVP_SS_CTRL)) &&
       FocusControllerButton(key))
        return;
    if(FocusedLayer)
        FocusedLayer->FireKeyDown(key, shift);
    else if(Primary)
        Primary->DefaultKeyDown(key, shift);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::PrimaryKeyUp(tjs_uint key, tjs_uint32 shift) {
    if(ConfirmControllerButton(key, shift, false))
        return;
    if(FocusedLayer)
        FocusedLayer->FireKeyUp(key, shift);
    else if(Primary)
        Primary->DefaultKeyUp(key, shift);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::PrimaryKeyPress(tjs_char key) {
    if(ControllerConfirmDown && key == 13)
        return;
    if(FocusedLayer)
        FocusedLayer->FireKeyPress(key);
    else if(Primary)
        Primary->DefaultKeyPress(key);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::PrimaryMouseWheel(tjs_uint32 shift, tjs_int delta,
                                         tjs_int x, tjs_int y) {
    if(FocusedLayer)
        FocusedLayer->FireMouseWheel(shift, delta, x, y);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::AddUpdateRegion(const tTVPComplexRect &rects) {
    if(krkr::render_metrics::current) {
        std::uint64_t redundantRegions = 0;
        std::uint64_t redundantArea = 0;
        tTVPComplexRect::tIterator incoming = rects.GetIterator();
        while(incoming.Step()) {
            tTVPComplexRect::tIterator existing = UpdateRegion.GetIterator();
            while(existing.Step()) {
                tTVPRect intersection;
                if(TVPIntersectRect(&intersection, *incoming, *existing)) {
                    ++redundantRegions;
                    redundantArea += LayerManagerRectArea(intersection);
                }
            }
        }
        krkr::render_metrics::RecordLayerRedundant(redundantRegions,
                                                   redundantArea);
    }
    UpdateRegion.Or(rects);
    if(UpdateRegion.GetCount() > TVP_UPDATE_UNITE_LIMIT)
        UpdateRegion.Unite();
    NotifyWindowInvalidation();
}
//---------------------------------------------------------------------------
void tTVPLayerManager::AddUpdateRegion(const tTVPRect &rect) {
    // the window is invalidated;
    if(krkr::render_metrics::current) {
        std::uint64_t redundantRegions = 0;
        std::uint64_t redundantArea = 0;
        tTVPComplexRect::tIterator existing = UpdateRegion.GetIterator();
        while(existing.Step()) {
            tTVPRect intersection;
            if(TVPIntersectRect(&intersection, rect, *existing)) {
                ++redundantRegions;
                redundantArea += LayerManagerRectArea(intersection);
            }
        }
        krkr::render_metrics::RecordLayerRedundant(redundantRegions,
                                                   redundantArea);
    }
    UpdateRegion.Or(rect);
    NotifyWindowInvalidation();
}
//---------------------------------------------------------------------------
bool tTVPLayerManager::CanSkipRepeatedWindowUpdate() {
    if(WindowCompletionDepth || !Primary || !DrawBuffer ||
       UpdateRegion.GetCount())
        return false;
    // onPaint 可能再次安排绘制，转场也会观察 StartProcess 和 EndProcess。
    for(const auto *layer : GetAllNodes()) {
        if(layer->CallOnPaint || layer->InTransition || layer->TransDest ||
           layer->InCompletion)
            return false;
    }
    return true;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::UpdateToDrawDevice() {
    // drawdevice -> layer
    if(!Primary)
        return;
    struct CompletionScope {
        unsigned &depth;
        explicit CompletionScope(unsigned &value) : depth(value) { ++depth; }
        ~CompletionScope() { --depth; }
    } scope(WindowCompletionDepth);
    Primary->CompleteForWindow(this);
}
//---------------------------------------------------------------------------
void tTVPLayerManager::NotifyUpdateRegionFixed() {
    // 主层缩小时，内部更新已包含新旧边界。等 onPaint 确定最终尺寸后再缩小
    // 窗口目标，避免把旧画面连同右侧/底部残留整体缩放到新视口。嵌套绘制
    // 可能仍在使用外层目标。扩容路径为奇数宽度保留的一列不触发重复分配。
    if(WindowCompletionDepth == 1 && DrawBuffer && Primary &&
       UpdateRegion.GetCount()) {
        const auto w = Primary->GetWidth(), h = Primary->GetHeight();
        if(w > 0 && h > 0 &&
           (DrawBuffer->GetWidth() > std::uint64_t(w) + (w & 1) ||
            DrawBuffer->GetHeight() > h)) {
            DrawBuffer->SetSize(w, h, false);
            DrawBuffer->Fill(tTVPRect(0, 0, w, h), 0xFF000000);
        }
    }
    if(UpdateRegion.GetCount() < 2)
        return;
    // 转场处理器能观察到每次传入的矩形，保留其原始分块与调用顺序。
    for(const auto *layer : GetAllNodes()) {
        if(layer->InTransition)
            return;
    }
    krkr::visual::CompactWindowUpdateRegion(UpdateRegion);
}
//---------------------------------------------------------------------------
bool tTVPLayerManager::TryDrawDenseWindow() {
    static const bool enabled =
        krkr::sdl::EnvSwitchEnabled("KRKR2_WINDOW_DENSE", true);
    if(!enabled || WindowCompletionDepth != 1 || !Primary ||
       Primary->DisplayType != ltOpaque || Primary->Opacity != 255 ||
       !krkr::visual::IsDenseWindowUpdate(UpdateRegion, Primary->Rect))
        return false;
    // 缓存和转场会观察到临时绘制区域或自行更新状态，必须走逐块路径。
    for(const auto *layer : GetAllNodes()) {
        if(layer->InTransition || layer->TransDest ||
           layer->GetCacheEnabled() ||
           (layer != Primary && layer->InCompletion))
            return false;
    }

    const auto w = Primary->GetWidth(), h = Primary->GetHeight();
    if(h < 2 ||
       (DrawBuffer &&
        (DrawBuffer->GetWidth() < w || DrawBuffer->GetHeight() < h)))
        return false;

    // 临时绘制沿用窗口 HoldAlpha，前后搬运则复制全部四通道。
    if(!WindowScratch || WindowScratch->GetWidth() != w ||
       WindowScratch->GetHeight() != h)
        WindowScratch = std::make_unique<tTVPDestTexture>(w, h);
    WindowScratch->SetHoldAlpha(HoldAlpha);
    tTVPRect clip;
    auto *window = GetDrawTargetBitmap(Primary->Rect, clip);
    const auto copy = [](tTVPBaseTexture *dst, tTVPBaseTexture *src,
                         const tTVPRect &r) {
        return dst->iTVPBaseBitmap::CopyRect(
            r.left, r.top, src, r, TVP_BB_COPY_MAIN | TVP_BB_COPY_MASK);
    };
    const tTVPRect bounds = UpdateRegion.GetBound();
    // 整面 CopyRect 会用 AssignTexture 共享窗口纹理。拆成两段以保持
    // 写入隔离，也避免临时纹理在最大窗口尺寸时多申请一列。
    if(bounds == Primary->Rect) {
        const auto mid = bounds.bottom / 2;
        if(!copy(WindowScratch.get(), window,
                 tTVPRect(0, 0, bounds.right, mid)) ||
           !copy(WindowScratch.get(), window,
                 tTVPRect(0, mid, bounds.right, bounds.bottom)))
            return false;
    } else if(!copy(WindowScratch.get(), window, bounds)) {
        return false;
    }

    DrawBuffer = WindowScratch.get();
    try {
        Primary->Draw(this, bounds, false);
    } catch(...) {
        DrawBuffer = window;
        throw;
    }
    DrawBuffer = window;

    // 绝不能把间隙内的临时合成结果写回已经混合过的窗口。
    auto it = UpdateRegion.GetIterator();
    while(it.Step()) {
        if(!copy(window, WindowScratch.get(), *it))
            TVPThrowInternalError;
    }
    return true;
}
//---------------------------------------------------------------------------
void tTVPLayerManager::RequestInvalidation(const tTVPRect &r) {
    // called by the owner window to notify window surface is
    // invalidated by the system or user.
    if(!Primary)
        return;

    tTVPRect ur;
    tTVPRect cr(0, 0, Primary->Rect.get_width(), Primary->Rect.get_height());

    if(TVPIntersectRect(&ur, r, cr)) {
        AddUpdateRegion(ur);
    }
}
//---------------------------------------------------------------------------
void tTVPLayerManager::RecheckInputState() {
    // To re-check current layer under current mouse position
    // and update hint, cursor type and process layer enter/leave.
    // This can be reasonably slow, about 1 sec interval.
    ForceMouseRecheck();
}
//---------------------------------------------------------------------------
void tTVPLayerManager::DumpLayerStructure() {
    if(Primary)
        Primary->DumpStructure();
}
//---------------------------------------------------------------------------

bool tTVPDestTexture::CopyRect(
    tjs_int x, tjs_int y, const iTVPBaseBitmap *ref, tTVPRect refrect,
    tjs_int plane /*= (TVP_BB_COPY_MAIN | TVP_BB_COPY_MASK)*/) {
    if(HoldAlpha) {
        return tTVPBaseTexture::CopyRect(x, y, ref, refrect, TVP_BB_COPY_MAIN);
    } else {
        return tTVPBaseTexture::CopyRect(x, y, ref, refrect, plane);
    }
}
