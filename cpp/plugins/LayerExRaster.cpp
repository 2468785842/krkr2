// Layer.copyRaster; ported from krkrsdl3 plugins/LayerExRaster.cpp, see
// docs/reference/plugins.md for provenance.
#include "layerExBase.hpp"

#include "LayerImpl.h"
#include "MsgIntf.h"
#include "ncbind.hpp"

#include <algorithm>
#include <cmath>

#define NCB_MODULE_NAME TJS_W("layerExRaster.dll")

namespace {
    constexpr double Pi = 3.14159265358979323846;

    tTJSNI_Layer *RequireLayer(iTJSDispatch2 *dispatch,
                               const tjs_char *message) {
        tTJSNI_Layer *layer = nullptr;
        if(!dispatch ||
           TJS_FAILED(dispatch->NativeInstanceSupport(
               TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
               reinterpret_cast<iTJSNativeInstance **>(&layer))) ||
           !layer || !layer->GetHasImage())
            TVPThrowExceptionMessage(message);
        return layer;
    }
} // namespace

/*
 * 走査線ごとに水平方向へ正弦波で変位させながらコピーする
 */
struct layerExRaster : public layerExBase_GL {
public:
    explicit layerExRaster(DispatchT obj) : layerExBase_GL(obj) {}

    void copyRaster(tTJSVariant layer, int maxh, int lines, int cycle,
                    tjs_int64 time);
};

void layerExRaster::copyRaster(tTJSVariant layer, int maxh, int lines,
                               int cycle, tjs_int64 time) {
    auto *src =
        RequireLayer(layer.AsObjectNoAddRef(),
                     TJS_W("copyRaster requires a source Layer with an image"));
    const auto *srcPixels =
        static_cast<const tjs_uint8 *>(src->GetMainImagePixelBuffer());
    const auto srcPitch = src->GetMainImagePixelBufferPitch();
    if(!srcPixels || srcPitch == 0)
        TVPThrowExceptionMessage(
            TJS_W("copyRaster cannot read the source image"));
    if(lines <= 0 || cycle <= 0)
        TVPThrowExceptionMessage(
            TJS_W("copyRaster requires positive lines and cycle"));

    const auto width = static_cast<tjs_int>(src->GetImageWidth());
    const auto height = static_cast<tjs_int>(src->GetImageHeight());
    if(static_cast<tjs_int>(_this->GetImageWidth()) != width ||
       static_cast<tjs_int>(_this->GetImageHeight()) != height)
        return;
    if(width <= 0 || height <= 0)
        return;

    // 行ごとに dest の一部だけを上書きする（残した画素は保持）。dest は
    // CPU 上で読み書きするので、この操作の間だけ staging スコープを開く。
    tTVPRect destRect(0, 0, width, height);
    tTVPMainImageWriteScope destScope(_this, destRect, true);
    auto *destBase = static_cast<tjs_uint8 *>(destScope.Buffer);
    const auto destPitch = _this->GetMainImagePixelBufferPitch();
    if(!destBase || destPitch == 0)
        TVPThrowExceptionMessage(
            TJS_W("copyRaster cannot write the layer image"));

    const double omega = 2.0 * Pi / static_cast<double>(lines);
    const double amplitude = static_cast<double>(maxh);
    const double limit = static_cast<double>(width);
    double rad = -omega * static_cast<double>(time) /
        static_cast<double>(cycle) * (static_cast<double>(height) / 2.0);

    for(tjs_int n = 0; n < height; ++n, rad += omega) {
        // Rows are only shifted inside the image, so the copy below never
        // leaves the row; upstream would read or write out of bounds when
        // the amplitude exceeds the width.
        const auto offset = std::sin(rad) * amplitude;
        const auto shift =
            static_cast<tjs_int>(std::max(-limit, std::min(limit, offset)));
        const auto *srcRow = reinterpret_cast<const tjs_uint32 *>(
            srcPixels + static_cast<ptrdiff_t>(n) * srcPitch);
        auto *destRow = reinterpret_cast<tjs_uint32 *>(
            destBase + static_cast<ptrdiff_t>(n) * destPitch);
        if(shift >= 0) {
            destRow += shift;
            const auto count = width - shift;
            for(tjs_int i = 0; i < count; ++i)
                *destRow++ = *srcRow++;
        } else {
            srcRow -= shift;
            const auto count = width + shift;
            for(tjs_int i = 0; i < count; ++i)
                *destRow++ = *srcRow++;
        }
    }
}

// ----------------------------------- クラスの登録

NCB_GET_INSTANCE_HOOK(layerExRaster){
    // インスタンスゲッタ
    NCB_INSTANCE_GETTER(objthis){ ClassT *obj = GetNativeInstance(objthis);
if(!obj) {
    obj = new ClassT(objthis);
    SetNativeInstance(objthis, obj);
}
obj->reset();
return obj;
}

// デストラクタ（実際のメソッドが呼ばれた後に呼ばれる）
~NCB_GET_INSTANCE_HOOK_CLASS() {}
}
;

// フックつきアタッチ
NCB_ATTACH_CLASS_WITH_HOOK(layerExRaster, Layer) { NCB_METHOD(copyRaster); }
