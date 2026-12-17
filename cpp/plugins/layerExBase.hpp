#pragma once

#include "LayerImpl.h"
#include "MsgIntf.h"
#include "RenderManager.h"
#include "ScriptMgnIntf.h"

/**
 * プロパティのキャッシュ処理用
 */
struct ObjectCache {
    typedef iTJSDispatch2 *DispatchT;
    typedef tjs_char const *NameT;
    typedef tTVInteger IntegerT;
    typedef ttstr StringT;
    typedef tTJSVariant VariantT;

    ObjectCache(DispatchT obj, NameT name) : _obj(obj), _cache(0), _name(name) {

        tTJSVariant layer;
        TVPExecuteExpression(TJS_W("Layer"), &layer);
        tTJSVariant var;
        if(TJS_SUCCEEDED(layer.AsObjectNoAddRef()->PropGet(
               TJS_IGNOREPROP, name, nullptr, &var, layer.AsObjectNoAddRef())))
            _cache = var;
        else
            _Exception(TJS_W("FAILED: get property object :"));
    }

    ~ObjectCache() {
        if(_cache)
            _cache->Release();
    }

    inline VariantT GetValue() const {
        VariantT var;
        if(TJS_FAILED(_cache->PropGet(0, 0, 0, &var, _obj)))
            _Exception(TJS_W("FAILED: get property value :"));
        return var;
    }

    inline operator VariantT() const { return GetValue(); }

    inline operator IntegerT() const {
        return static_cast<IntegerT>(GetValue());
    }

    inline VariantT operator()(int numparams, VariantT **param) {
        VariantT var;
        if(TJS_FAILED(_cache->FuncCall(0, 0, 0, &var, numparams, param, _obj)))
            _Exception(TJS_W("FAILED: function call :"));
        return var;
    }

    inline void SetValue(int n) const {
        VariantT var = n;
        if(TJS_FAILED(_cache->PropSet(0, 0, 0, &var, _obj)))
            _Exception(TJS_W("FAILED: get property value :"));
    }

private:
    DispatchT _obj, _cache;
    NameT _name;

    void _Exception(NameT mes) const { TVPThrowExceptionMessage(mes, _name); }
};

/**
 * レイヤ拡張処理のベース
 */
struct layerExBase {
    typedef iTJSDispatch2 *DispatchT;
    typedef ObjectCache ObjectT;
    typedef unsigned char *BufferT;
    typedef unsigned char *BufferRT;
    typedef tjs_int PitchT;
    typedef tjs_int GeometryT;
    DispatchT _obj;

    /**
     * コンストラクタ
     */
    layerExBase(DispatchT obj) :
        _obj(obj), _pWidth(obj, TJS_W("imageWidth")),
        _pHeight(obj, TJS_W("imageHeight")),
        _pBuffer(obj, TJS_W("mainImageBufferForWrite")),
        _pPitch(obj, TJS_W("mainImageBufferPitch")),
        _pUpdate(obj, TJS_W("update")), _pClipLeft(obj, TJS_W("clipLeft")),
        _pClipTop(obj, TJS_W("clipTop")), _pClipWidth(obj, TJS_W("clipWidth")),
        _pClipHeight(obj, TJS_W("clipHeight")), _width(0), _height(0),
        _pitch(0), _buffer(nullptr), _clipLeft(0), _clipTop(0), _clipWidth(0),
        _clipHeight(0) {}

    /**
     * デストラクタ
     */
    virtual ~layerExBase() = default;

    /**
     * 再描画指定
     */
    virtual void redraw() {
        tTJSVariant vars[4] = { _pClipLeft, _pClipTop, _pClipWidth,
                                _pClipHeight };
        tTJSVariant *varsp[4] = { vars, vars + 1, vars + 2, vars + 3 };
        _pUpdate(4, varsp);
    }

    /**
     * 情報更新
     */
    virtual void reset() {
        _width = (GeometryT)_pWidth;
        _height = (GeometryT)_pHeight;
        _buffer = (BufferT)(ObjectCache::IntegerT)_pBuffer;
        _pitch = (PitchT)_pPitch;
        _clipLeft = (GeometryT)_pClipLeft;
        _clipTop = (GeometryT)_pClipTop;
        _clipWidth = (GeometryT)_pClipWidth;
        _clipHeight = (GeometryT)_pClipHeight;
    }

protected:
    ObjectT _pWidth, _pHeight, _pBuffer, _pPitch, _pUpdate;

    GeometryT _width, _height;
    BufferT _buffer;
    PitchT _pitch;

    // クリップ情報
    ObjectT _pClipLeft, _pClipTop, _pClipWidth, _pClipHeight;
    GeometryT _clipLeft, _clipTop, _clipWidth, _clipHeight;
};

struct layerExBase_GL {
    typedef iTJSDispatch2 *DispatchT;
    typedef tjs_int GeometryT;
    typedef tjs_int PitchT;
    typedef unsigned char *BufferT;
    //    typedef unsigned char *BufferRT;

    tTJSNI_Layer *_this;

    GeometryT _width, _height;
    BufferT _buffer;
    PitchT _pitch;

    // ･ｯ･・ﾃ･ﾗﾇ驤・
    GeometryT _clipLeft, _clipTop, _clipWidth, _clipHeight;
    DispatchT _obj;

    layerExBase_GL(DispatchT obj) : _obj(obj) {
        tjs_error hr;
        hr = obj->NativeInstanceSupport(TJS_NIS_GETINSTANCE,
                                        tTJSNC_Layer::ClassID,
                                        (iTJSNativeInstance **)&_this);
        if(TJS_FAILED(hr))
            TVPThrowExceptionMessage(TJS_W("Not Layer"));
        _buffer = nullptr;
        _pitch = 0;
        reset();
    }

    // レイヤ画素バッファを常時保持する必要がある派生だけ true（LayerExDraw の
    // blend2d コンテキスト）。LayerExMovie は GPU コピー、LayerExRaster は
    // メソッド内の staging スコープで取得するので、ここで毎回
    // GetMainImagePixelBufferForWrite を呼ぶと GPU 常駐レイヤを無駄に
    // 回読してしまう。
    virtual bool needsLayerBuffer() const { return false; }

    virtual void reset() {
        _width = (GeometryT)_this->GetWidth();
        _height = (GeometryT)_this->GetHeight();
        // 判据只用"CPU 像素缓冲能不能直接拿来做批量写"
        // （CanAccessLayerPixels()）：hardware 后端的 CPU 镜像是按需物化的权威
        // 副本，缓冲照样可写；不要再加"是不是某个渲染后端"的后端判据，否则
        // LayerExRaster/LayerExDraw 会在 GPU 后端下静默不画。见
        // archived/architecture/2026-12-09-issoftware-forwarding.md
        // 的 G7 记录。
        _pitch = (PitchT)_this->GetMainImagePixelBufferPitch();
        if(needsLayerBuffer() &&
           TVPGetRenderManager()->CanAccessLayerPixels()) {
            _buffer = (BufferT)_this->GetMainImagePixelBufferForWrite();
        } else {
            _buffer = nullptr;
        }
        _clipLeft = (GeometryT)_this->GetClipLeft();
        _clipTop = (GeometryT)_this->GetClipTop();
        _clipWidth = (GeometryT)_this->GetClipWidth();
        _clipHeight = (GeometryT)_this->GetClipHeight();
    }

    virtual void redraw() {
        tTVPRect rc(_clipLeft, _clipTop, _clipLeft + _clipWidth,
                    _clipTop + _clipHeight);
        _this->Update(rc);
    }
};
