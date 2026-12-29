// D3DAdaptor.cpp — Motion.D3DAdaptor texture target implementation.
//
#include "D3DAdaptor.h"
#include "D3DEmoteModule.h"

#include <algorithm>
#include <cstring>
#include <memory>

#include "TVPLog.h"

#include "MsgIntf.h"
#include "PlayerRenderInternal.h"
#include "MotionGpuSurface.h"
#include "LayerBitmapIntf.h"
#include "RenderManager.h"

namespace motion {

    D3DAdaptor::~D3DAdaptor() { releaseTargetTexture(); }

    tjs_error D3DAdaptor::factory(D3DAdaptor **result, tjs_int numparams,
                                  tTJSVariant **param, iTJSDispatch2 *) {
        G_PluginLog.warn("D3DAdaptor::factory called, numparams={}", numparams);
        if(numparams < 5)
            return TJS_E_BADPARAMCOUNT;
        if(!result)
            return TJS_E_INVALIDPARAM;
        if(!param || !param[0])
            return TJS_E_INVALIDPARAM;

        iTJSDispatch2 *windowObject = param[0]->AsObjectNoAddRef();
        if(!windowObject ||
           windowObject->IsInstanceOf(0, nullptr, nullptr, TJS_W("Window"),
                                      windowObject) != TJS_S_TRUE) {
            TVPThrowExceptionMessage(TJS_W("must set Window object"));
        }

        auto obj = std::make_unique<D3DAdaptor>();
        obj->initialize(*param[0], static_cast<int>(param[1]->AsInteger()),
                        static_cast<int>(param[2]->AsInteger()),
                        static_cast<int>(param[3]->AsInteger()),
                        static_cast<int>(param[4]->AsInteger()));
        G_PluginLog.warn("D3DAdaptor::factory OK, w={} h={} center=({}, {})",
                         obj->_width, obj->_height, obj->_centerX,
                         obj->_centerY);
        *result = obj.release();
        return TJS_S_OK;
    }

    void D3DAdaptor::setSize(int w, int h) {
        if(_width == w && _height == h) {
            return;
        }
        _width = w;
        _height = h;
        releaseTargetTexture();
        ensureTargetTexture();
    }

    tjs_error D3DAdaptor::captureCanvas(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis) {
        (void)objthis;
        if(numparams < 1 || !param || !param[0])
            return TJS_E_BADPARAMCOUNT;

        if(param[0]->Type() != tvtObject)
            return TJS_E_INVALIDPARAM;
        iTJSDispatch2 *layerObj = param[0]->AsObjectNoAddRef();
        if(!layerObj)
            return TJS_E_INVALIDPARAM;

        tTJSNI_BaseLayer *layer = nullptr;
        if(TJS_FAILED(layerObj->NativeInstanceSupport(
               TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
               reinterpret_cast<iTJSNativeInstance **>(&layer))) ||
           !layer) {
            return TJS_E_INVALIDPARAM;
        }

        if(_width <= 0 || _height <= 0) {
            return TJS_S_OK;
        }

        if(!ensureTargetTexture())
            return TJS_E_FAIL;
        if(!layer->GetHasImage())
            layer->SetHasImage(true);
        layer->SetImageSize(static_cast<tjs_uint>(_width),
                            static_cast<tjs_uint>(_height));

        // 将捕获纹理复制到已写时分离的图层。脚本观察到的更新仍只有一次。
        if(_targetTexture) {
            const int copyWidth =
                std::min<int>(_width, _targetTexture->GetWidth());
            const int copyHeight =
                std::min<int>(_height, _targetTexture->GetHeight());
            tTVPBaseTexture *bitmap = layer->GetMainImage();
            if(copyWidth > 0 && copyHeight > 0 && bitmap) {
                const tTVPRect rc(0, 0, copyWidth, copyHeight);
                iTVPTexture2D *dstTexture =
                    bitmap->GetTextureForRender(false, &rc);
                if(dstTexture &&
                   dstTexture->GetFormat() == TVPTextureFormat::RGBA &&
                   _targetTexture->GetFormat() == TVPTextureFormat::RGBA) {
                    bool copied = gpu::Composite(dstTexture, _targetTexture, rc,
                                                 rc, gpu::SurfaceOp::Copy);
                    if(!copied) {
                        auto *mgr = TVPGetRenderManager();
                        if(auto *method = mgr->GetRenderMethod("Copy")) {
                            tRenderTexRectArray::Element srcTex[] = {
                                tRenderTexRectArray::Element(_targetTexture, rc)
                            };
                            mgr->OperateRect(method, dstTexture, nullptr, rc,
                                             tRenderTexRectArray(srcTex));
                            copied = true;
                        }
                    }
                    if(copied) {
                        layer->Update(false);
                        if(result)
                            *result = *param[0];
                        return TJS_S_OK;
                    }
                }
            }
        }

        auto *dst = reinterpret_cast<std::uint8_t *>(
            layer->GetMainImagePixelBufferForWrite());
        auto dstPitch = layer->GetMainImagePixelBufferPitch();
        if(!dst || dstPitch <= 0 ||
           !copyTargetTextureRowsForCapture(dst, dstPitch))
            return TJS_E_FAIL;

        // G8：捕获是"直写 CPU 像素"。顺序固定：
        //   capture → 纹理侧 CPU 权威（NotifyCpuDirectWrite 等价）→ Layer/合成
        //   缓存失效（Update(false)）。少任何一步呈现出来都是旧帧；三步各自
        //   计数，KRKR2_MOTION_TRACE_CPUDIRECT=1 时落一行供断言。
        motion::internal::render_detail::FinishLayerDirectWrite(
            layer, static_cast<const void *>(this));

        if(result)
            *result = *param[0];
        return TJS_S_OK;
    }

    tjs_error D3DAdaptor::captureCanvasStatic(tTJSVariant *result,
                                              tjs_int numparams,
                                              tTJSVariant **param,
                                              D3DAdaptor *nativeInstance) {
        if(!nativeInstance)
            return TJS_E_NATIVECLASSCRASH;
        return nativeInstance->captureCanvas(result, numparams, param, nullptr);
    }

    iTJSDispatch2 *D3DAdaptor::getWindowObject() const {
        return _window.Type() == tvtObject ? _window.AsObjectNoAddRef()
                                           : nullptr;
    }

    bool D3DAdaptor::ensureTargetTexture() {
        if(_targetTexture) {
            return true;
        }
        if(!D3DEmoteModule::acceptsTextureSize(_width, _height))
            return false;
        // Mirrors D3DAdaptor_init @ 0x6ADB10: create adaptor+48 as an RGBA
        // render texture sized from constructor width/height.
        _targetTexture = TVPGetRenderManager()->CreateTexture2D(
            nullptr, 0, static_cast<unsigned int>(_width),
            static_cast<unsigned int>(_height), TVPTextureFormat::RGBA, 0);
        return _targetTexture != nullptr;
    }

    void D3DAdaptor::clearTargetTexture() {
        if(!_targetTexture || _width <= 0 || _height <= 0) {
            return;
        }

        const tTVPRect rc(0, 0, _width, _height);
        if(gpu::Clear(_targetTexture, rc, static_cast<uint32_t>(_clearColor)))
            return;
        auto *mgr = TVPGetRenderManager();
        auto *method = mgr->GetRenderMethod("FillARGB");
        if(!method) {
            return;
        }
        const int colorId = method->EnumParameterID("color");
        method->SetParameterColor4B(colorId,
                                    static_cast<unsigned int>(_clearColor));
        mgr->OperateRect(method, _targetTexture, nullptr, rc,
                         tRenderTexRectArray());
    }

    bool D3DAdaptor::copyTargetTextureRowsForCapture(std::uint8_t *dst,
                                                     tjs_int dstPitch) {
        if(!dst || dstPitch <= 0 || _width <= 0 || _height <= 0) {
            return false;
        }

        const std::uint8_t *srcBase = nullptr;
        tjs_int srcPitch = 0;
        int copyWidth = _width;
        int copyHeight = _height;

        // Aligned to libkrkr2.so D3DAdaptor_captureCanvas @ 0x6AD92C: the
        // primary path reads back adaptor+48 texture rows into the target
        // Layer.
        if(_targetTexture) {
            srcBase = static_cast<const std::uint8_t *>(
                _targetTexture->GetScanLineForRead(0));
            srcPitch = _targetTexture->GetPitch();
            copyWidth = std::min<int>(_width, _targetTexture->GetWidth());
            copyHeight = std::min<int>(_height, _targetTexture->GetHeight());
        }

        if(!srcBase || srcPitch <= 0) {
            return false;
        }

        if(copyWidth <= 0 || copyHeight <= 0 || copyWidth > dstPitch / 4 ||
           copyWidth > srcPitch / 4)
            return false;
        const int rowBytes = copyWidth * 4;
        for(int y = 0; y < copyHeight; ++y) {
            std::memcpy(dst + static_cast<size_t>(dstPitch) * y,
                        srcBase + static_cast<size_t>(srcPitch) * y,
                        static_cast<size_t>(rowBytes));
        }
        return true;
    }

    void D3DAdaptor::initialize(const tTJSVariant &window, int width,
                                int height, int centerX, int centerY) {
        releaseTargetTexture();
        _window = window;
        _width = width;
        _height = height;
        _centerX = centerX;
        _centerY = centerY;
        ensureTargetTexture();
    }

    void D3DAdaptor::releaseTargetTexture() {
        if(_targetTexture) {
            _targetTexture->Release();
            _targetTexture = nullptr;
        }
    }

} // namespace motion
