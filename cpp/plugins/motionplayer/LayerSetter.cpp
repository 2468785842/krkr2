//
// Motion.LayerSetter implementation — see LayerSetter.h for the measured
// provenance of each member.
//
#include "LayerSetter.h"

namespace motion {
    namespace {
        constexpr double kPi = 3.14159265358979323846;

        iTJSDispatch2 *targetOf(const tTJSVariant &v) {
            return v.Type() == tvtObject ? v.AsObjectNoAddRef() : nullptr;
        }
    } // anonymous namespace

    LayerSetter::~LayerSetter() = default;

    void LayerSetter::bindTargetLayer(tTJSVariant layerObject) {
        _targetLayer = std::move(layerObject);
    }

    bool LayerSetter::resolveProp(const tjs_char *name,
                                  tTJSVariant *out) const {
        iTJSDispatch2 *target = targetOf(_targetLayer);
        if(!target) {
            return false;
        }
        tTJSVariant value;
        if(TJS_FAILED(target->PropGet(0, name, nullptr, &value, target))) {
            return false;
        }
        if(value.Type() == tvtVoid) {
            return false;
        }
        if(out) {
            *out = value;
        }
        return true;
    }

    void LayerSetter::forwardNum(const tjs_char *name, double value) {
        iTJSDispatch2 *target = targetOf(_targetLayer);
        if(!target || !resolveProp(name, nullptr)) {
            return;
        }
        tTJSVariant v(value);
        target->PropSet(0, name, nullptr, &v, target);
    }

    void LayerSetter::forwardInt(const tjs_char *name, tjs_int value) {
        iTJSDispatch2 *target = targetOf(_targetLayer);
        if(!target || !resolveProp(name, nullptr)) {
            return;
        }
        tTJSVariant v(value);
        target->PropSet(0, name, nullptr, &v, target);
    }

    // --- own state -----------------------------------------------------------

    void LayerSetter::setVisible(bool v) {
        _visible = v;
        // The bound layer's visibility is the state this facade mirrors.
        iTJSDispatch2 *target = targetOf(_targetLayer);
        if(target && resolveProp(TJS_W("visible"), nullptr)) {
            tTJSVariant value(v);
            target->PropSet(0, TJS_W("visible"), nullptr, &value, target);
        }
    }

    void LayerSetter::setBranchVisible(bool v) {
        _branchVisible = v;
        iTJSDispatch2 *target = targetOf(_targetLayer);
        if(target && resolveProp(TJS_W("nodeVisible"), nullptr)) {
            tTJSVariant value(v);
            target->PropSet(0, TJS_W("nodeVisible"), nullptr, &value, target);
        }
    }

    // --- position ------------------------------------------------------------

    void LayerSetter::setCoord(double x, double y) {
        setX(x);
        setY(y);
    }

    void LayerSetter::setX(double v) {
        _x = v;
        forwardInt(TJS_W("left"), static_cast<tjs_int>(v));
    }

    void LayerSetter::setY(double v) {
        _y = v;
        forwardInt(TJS_W("top"), static_cast<tjs_int>(v));
    }

    // --- flip ----------------------------------------------------------------

    void LayerSetter::setFlip(bool flipX, bool flipY) {
        setFlipX(flipX);
        setFlipY(flipY);
    }

    void LayerSetter::setFlipX(bool v) {
        _flipX = v;
        forwardNum(TJS_W("flipX"), v ? 1.0 : 0.0);
    }

    void LayerSetter::setFlipY(bool v) {
        _flipY = v;
        forwardNum(TJS_W("flipY"), v ? 1.0 : 0.0);
    }

    // --- zoom ----------------------------------------------------------------

    void LayerSetter::setZoom(double zoomX, double zoomY) {
        setZoomX(zoomX);
        setZoomY(zoomY);
    }

    void LayerSetter::setZoomX(double v) {
        _zoomX = v;
        forwardNum(TJS_W("zoomX"), v);
    }

    void LayerSetter::setZoomY(double v) {
        _zoomY = v;
        forwardNum(TJS_W("zoomY"), v);
    }

    // --- angle ---------------------------------------------------------------

    void LayerSetter::setAngleDeg(double v) {
        _angleDeg = v;
        forwardNum(TJS_W("angle"), v);
    }

    double LayerSetter::getAngleRad() const { return _angleDeg * kPi / 180.0; }

    void LayerSetter::setAngleRad(double v) { setAngleDeg(v * 180.0 / kPi); }

    // --- slant ---------------------------------------------------------------

    void LayerSetter::setSlant(double slantX, double slantY) {
        setSlantX(slantX);
        setSlantY(slantY);
    }

    void LayerSetter::setSlantX(double v) {
        _slantX = v;
        forwardNum(TJS_W("slantX"), v);
    }

    void LayerSetter::setSlantY(double v) {
        _slantY = v;
        forwardNum(TJS_W("slantY"), v);
    }

    // --- opacity -------------------------------------------------------------

    void LayerSetter::setOpacity(int v) {
        _opacity = v;
        forwardInt(TJS_W("opacity"), static_cast<tjs_int>(v));
    }

} // namespace motion
