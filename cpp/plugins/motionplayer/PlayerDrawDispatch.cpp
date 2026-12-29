// PlayerDrawDispatch.cpp — draw raw callback dispatch and draw target routing
// Split out for maintainability.
//
#include "PlayerRenderInternal.h"
#include "RenderItemCache.h"
#include "FrameStep.h"
#include "Krkr2Profile.h"
#include "ncbind.hpp"

using namespace motion::internal;

namespace motion {
    tjs_error Player::setDrawAffineTranslateMatrixCompat(
        tTJSVariant *result, tjs_int numparams, tTJSVariant **param,
        Player *nativeInstance) {
        if(result) {
            result->Clear();
        }
        if(!nativeInstance) {
            return TJS_E_INVALIDOBJECT;
        }

        std::array<double, 6> matrix{ 1.0, 0.0, 0.0, 1.0, 0.0, 0.0 };
        if(numparams >= 6) {
            for(size_t index = 0; index < matrix.size(); ++index) {
                if(!param[index] || param[index]->Type() == tvtVoid) {
                    return TJS_E_INVALIDPARAM;
                }
                matrix[index] = param[index]->AsReal();
            }
        } else if(numparams == 1 && param[0] && param[0]->Type() == tvtObject &&
                  param[0]->AsObjectNoAddRef() != nullptr) {
            const auto object = *param[0];
            tTJSVariant value;
            if(getObjectProperty(object, TJS_W("m11"), value) &&
               value.Type() != tvtVoid) {
                matrix[0] = value.AsReal();
            }
            if(getObjectProperty(object, TJS_W("m21"), value) &&
               value.Type() != tvtVoid) {
                matrix[1] = value.AsReal();
            }
            if(getObjectProperty(object, TJS_W("m12"), value) &&
               value.Type() != tvtVoid) {
                matrix[2] = value.AsReal();
            }
            if(getObjectProperty(object, TJS_W("m22"), value) &&
               value.Type() != tvtVoid) {
                matrix[3] = value.AsReal();
            }
            if(getObjectProperty(object, TJS_W("m14"), value) &&
               value.Type() != tvtVoid) {
                matrix[4] = value.AsReal();
            }
            if(getObjectProperty(object, TJS_W("m24"), value) &&
               value.Type() != tvtVoid) {
                matrix[5] = value.AsReal();
            }
        } else {
            return TJS_E_BADPARAMCOUNT;
        }

        // The game hands over the layer->screen affine (AffineSourceMotion
        // builds it from mtx.transformAreaX/Y).  The reference player stores it
        // as-is and multiplies it into the root matrix
        // (krkrsdl3 emoteplayerclass.cpp:673-686, 963-973), so the figure is
        // drawn once at that scale.  Inverting the linear part here shrank the
        // stand by 1/dam^2 (stand zoom 1.8 -> 0.278x instead of 0.9x).
        nativeInstance->_runtime->drawAffineMatrix = matrix;
        return TJS_S_OK;
    }

    tjs_error Player::captureCanvasCompat(tTJSVariant *result,
                                          tjs_int numparams,
                                          tTJSVariant **param,
                                          Player *nativeInstance) {
        if(result) {
            result->Clear();
        }
        if(!nativeInstance) {
            return TJS_E_INVALIDOBJECT;
        }

        if(numparams > 0 && param[0] && param[0]->Type() == tvtObject &&
           param[0]->AsObjectNoAddRef() != nullptr) {
            if(nativeInstance->renderToLayer(param[0]->AsObjectNoAddRef())) {
                if(result) {
                    *result = *param[0];
                }
                return TJS_S_OK;
            }
        }

        if(result) {
            *result = nativeInstance->captureCanvas();
        }
        return TJS_S_OK;
    }

    void Player::draw(tTJSVariant target) {
        // Aligned to libkrkr2.so Player_draw_NCBWrapper @ 0x681900:
        // the wrapper receives one TJS argument by value and forwards a local
        // variant copy into Player_drawCompat @ 0x6D5FB8.
        drawCompat(&target);
    }

    // drawCompat — aligned to libkrkr2.so Player_drawCompat @ 0x6D5FB8 /
    // Player_drawD3D @ 0x6D5B90. This is the native helper below the NCB
    // wrapper; TJS result/numparams/objthis are intentionally not part of this
    // boundary.
    void Player::drawCompat(tTJSVariant *arg) {
        KRKR2_ZONE("motion.draw.dispatch");
        if(_drawing)
            return;
        detail::DrawingScope scope(_drawing);
        const auto motionPath = _runtime && _runtime->activeMotion
            ? _runtime->activeMotion->path
            : std::string{};
        iTJSDispatch2 *paramObj = (arg && arg->Type() == tvtObject)
            ? arg->AsObjectNoAddRef()
            : nullptr;
        if(!paramObj) {
            return;
        }

        krkr::event::AnimationFrameHint::Request();

        // Step 1: Check if param is D3DAdaptor (libkrkr2.so checks NIS with
        // D3DAdaptor classID). If so, set _d3dDrawMode and render immediately.
        {
            auto *d3dAdaptor =
                ncbInstanceAdaptor<D3DAdaptor>::GetNativeInstance(paramObj,
                                                                  false);
            if(d3dAdaptor) {
                _d3dDrawMode = true;
                renderToD3DAdaptor(d3dAdaptor);
                return;
            }
        }

        // Step 2: Check if param is SLA.
        // Aligned to libkrkr2.so Player_drawCompat (0x6D5FB8):
        // the native code only checks the SeparateLayerAdaptor class ID here.
        // It does not route plain Layer objects through the SLA backend just
        // because they resolve to an owner/target layer.
        {
            auto *sla =
                ncbInstanceAdaptor<SeparateLayerAdaptor>::GetNativeInstance(
                    paramObj, false);
            if(sla) {
                if(auto *agg = detail::motionDebugAggregate()) {
                    auto *native =
                        motion::internal::render_detail::resolveNativeLayer(
                            paramObj);
                    agg->note(
                        "route=sla",
                        fmt::format(
                            "target={} type={} size={}x{} internalAssign={} "
                            "items={}",
                            static_cast<const void *>(native),
                            native ? static_cast<int>(native->GetType()) : -1,
                            native ? static_cast<int>(native->GetWidth()) : -1,
                            native ? static_cast<int>(native->GetHeight()) : -1,
                            _needsInternalAssignImages ? 1 : 0,
                            _runtime ? static_cast<int>(
                                           _runtime->preparedRenderItems.size())
                                     : -1));
                }
                renderToSeparateLayerAdaptor(paramObj);
                return;
            }
        }

        // Step 3: ordinary render-list path. Android does not dispatch plain
        // Layer objects at the top of Player_drawCompat @ 0x6D5FB8; it builds
        // render items first, then branches on d3dDrawMode and only then hands
        // a copied target variant to Player_renderToCanvas_guess @ 0x6C7440.
        ensureMotionLoaded();
        if(!_runtime || !_runtime->activeMotion) {
            return;
        }

        const bool prepareOk = prepareRenderItems();
        if(!prepareOk) {
            // Shared capture has the same clearEnabled contract as explicit
            // capture. A pose with no drawable items must erase the last one.
            if(_d3dDrawMode && _runtime->preparedRenderItems.empty() &&
               renderViaSharedD3DAdaptor(paramObj))
                return;
            G_PluginLog.warn(
                "Player::drawCompat: prepareRenderItems returned empty for "
                "path={} nodes={}",
                motionPath, _runtime ? _runtime->nodes.size() : 0);
            return;
        }

        applyPreparedRenderItemTranslateOffsets();
        if(_d3dDrawMode) {
            const bool ok = renderViaSharedD3DAdaptor(paramObj);
            // G8：D3D 路径在「这一帧有遮罩项但没有模板能力」时会拒绝绘制
            // （见 renderItemsToD3DTexture），此时必须落到下面的
            // 普通路径（逐项真实图层合成，等价精确路径），不能就地返回——
            // 否则这一帧什么都不画。
            if(ok) {
                return;
            }
            G_PluginLog.warn(
                "drawCompat: shared D3D path declined (no stencil capability "
                "or geometry not taken over) for path={}, falling back to the "
                "ordinary render-list path",
                motionPath);
        }

        if(auto *agg = detail::motionDebugAggregate()) {
            auto *native =
                motion::internal::render_detail::resolveNativeLayer(paramObj);
            agg->note(
                "route=ordinary",
                fmt::format(
                    "target={} type={} size={}x{} internalAssign={} items={}",
                    static_cast<const void *>(native),
                    native ? static_cast<int>(native->GetType()) : -1,
                    native ? static_cast<int>(native->GetWidth()) : -1,
                    native ? static_cast<int>(native->GetHeight()) : -1,
                    _needsInternalAssignImages ? 1 : 0,
                    static_cast<int>(_runtime->preparedRenderItems.size())));
        }
        tTJSVariant targetCopy;
        targetCopy = *arg;
        if(renderToTargetCanvas(&targetCopy, true)) {
            updateTargetAfterDraw(arg);
        }
    }

} // namespace motion
