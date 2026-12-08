//
// Motion.LayerSetter — writable per-layer transform proxy.
//
// Retail shape: `ncbNativeClassAutoRegister<VLayerSetter@Player>`
// (RTTI 0xF77D8..0xF8B60, plus `ncbInstanceAdaptor<VLayerSetter@Player>` and
// `ncbSubClassItem`), reachable both as the top-level `LayerSetter` class and
// as `Motion.LayerSetter`. 20 members besides finalize/constructor.
//
// Measured against the retail runtime (out/impl-vol1/probe_surface*.jsonl):
//
//   typeof Motion.LayerSetter                  -> Object
//   new Motion.LayerSetter()                   -> Object
//   (new ...).visible   / .branchVisible       -> 0    (instance bytes)
//   (new ...).opacity                          -> 0    (instance bytes)
//   (new ...).x/.y/.flipX/.zoomX/.slantX/...   -> access violation 0x52x
//   (new ...).setZoom(2,3)                     -> succeeds
//   (new ...).setSlant(...) / .setCoord(...)   -> access violation 0x520
//
// The 0x52x faults show the proxied numeric members are read/written through a
// target pointer that a bare instance does not have; which call faults varies
// between identical fresh instances, i.e. the pointer is uninitialised. A bare
// instance therefore reads undefined memory in the retail build. Reproducing a
// null-dereference is not behaviour worth preserving, so this implementation is
// null-safe and reports each member's neutral value while unbound.
//
// The proxied members are only forwarded to the bound layer when that layer
// already exposes the property. Writing blindly would create new members on the
// layer's TJS object (TJS_MEMBERENSURE) and silently pretend the transform was
// applied, which is worse than keeping the value locally.
//
// `left`/`top` are the deprecated spellings; the retail DLL carries
// "Motion::LayerSetter::left is obsolete property. use Motion::LayerSetter::x
// instead." (emoteplayer.dll strings 0x0D3D20 / 0x0D3DC8), so they alias x/y.
//
#pragma once

#include <string>

#include "tjs.h"

namespace motion {

    class LayerSetter {
    public:
        LayerSetter() = default;
        ~LayerSetter();

        // Binds the TJS object every proxied member reads and writes. An empty
        // variant leaves the proxy unbound (all members keep local state).
        void bindTargetLayer(tTJSVariant layerObject);
        [[nodiscard]] tTJSVariant getTargetLayer() const {
            return _targetLayer;
        }

        bool getVisible() const { return _visible; }
        void setVisible(bool v);

        bool getBranchVisible() const { return _branchVisible; }
        void setBranchVisible(bool v);

        void setCoord(double x, double y);
        double getX() const { return _x; }
        void setX(double v);
        double getY() const { return _y; }
        void setY(double v);
        double getLeft() const { return getX(); }
        void setLeft(double v) { setX(v); }
        double getTop() const { return getY(); }
        void setTop(double v) { setY(v); }

        void setFlip(bool flipX, bool flipY);
        bool getFlipX() const { return _flipX; }
        void setFlipX(bool v);
        bool getFlipY() const { return _flipY; }
        void setFlipY(bool v);

        void setZoom(double zoomX, double zoomY);
        double getZoomX() const { return _zoomX; }
        void setZoomX(double v);
        double getZoomY() const { return _zoomY; }
        void setZoomY(double v);

        double getAngleDeg() const { return _angleDeg; }
        void setAngleDeg(double v);
        double getAngleRad() const;
        void setAngleRad(double v);

        void setSlant(double slantX, double slantY);
        double getSlantX() const { return _slantX; }
        void setSlantX(double v);
        double getSlantY() const { return _slantY; }
        void setSlantY(double v);

        int getOpacity() const { return _opacity; }
        void setOpacity(int v);

    private:
        // Forwarding helpers. `resolve` reports whether the bound layer already
        // carries the name; writes are skipped otherwise so no member is
        // invented on the layer object.
        bool resolveProp(const tjs_char *name, tTJSVariant *out) const;
        void forwardNum(const tjs_char *name, double value);
        void forwardInt(const tjs_char *name, tjs_int value);

        tTJSVariant _targetLayer;

        // Instance state, matching the retail layout where these are bytes on
        // the instance rather than reads through the target pointer.
        bool _visible = false;
        bool _branchVisible = false;
        bool _flipX = false;
        bool _flipY = false;
        double _x = 0.0;
        double _y = 0.0;
        double _zoomX = 1.0;
        double _zoomY = 1.0;
        double _angleDeg = 0.0;
        double _slantX = 0.0;
        double _slantY = 0.0;
        int _opacity = 0;
    };

} // namespace motion
