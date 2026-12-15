// Layer.stretchCopyAA; ported from krkrsdl3 plugins/LayerExAreaAverage.cpp, see
// docs/reference/plugins.md for provenance.
#include "LayerImpl.h"
#include "MsgIntf.h"
#include "ncbind.hpp"

#define NCB_MODULE_NAME TJS_W("layerExAreaAverage.dll")

namespace {
    typedef tjs_int fixdot;
    constexpr int DotBase = 12;
    constexpr fixdot DotOne = 1 << DotBase;

    fixdot ToFixdot(tjs_int value) { return value << DotBase; }
    fixdot ToFixdot(tjs_real value) {
        return static_cast<fixdot>(value * static_cast<tjs_real>(DotOne));
    }
    tjs_int ToInt(tjs_int64 value) {
        return static_cast<tjs_int>(value >> DotBase);
    }
    fixdot MulFixdot(fixdot a, fixdot b) {
        return static_cast<fixdot>((static_cast<tjs_int64>(a) * b) >> DotBase);
    }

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

    /**
     * 面積平均による縮小コピー
     */
    tjs_error StretchCopyAA(tTJSVariant *, tjs_int count, tTJSVariant **args,
                            iTJSDispatch2 *object) {
        if(count < 9)
            return TJS_E_BADPARAMCOUNT;

        // 転送先レイヤーの情報を取得
        auto *dest = RequireLayer(object,
                                  TJS_W("stretchCopyAA requires a target "
                                        "Layer with an image"));

        // 転送元レイヤーの情報を取得
        auto *src = RequireLayer(
            args[4]->AsObjectNoAddRef(),
            TJS_W("stretchCopyAA requires a source Layer with an image"));

        const auto destImageWidth =
            static_cast<tjs_int64>(dest->GetImageWidth());
        const auto destImageHeight =
            static_cast<tjs_int64>(dest->GetImageHeight());
        const auto srcImageWidth = static_cast<tjs_int64>(src->GetImageWidth());
        const auto srcImageHeight =
            static_cast<tjs_int64>(src->GetImageHeight());

        // 転送先の位置、サイズを取得
        tjs_int64 dLeft = static_cast<tjs_int32>(args[0]->AsInteger());
        tjs_int64 dTop = static_cast<tjs_int32>(args[1]->AsInteger());
        tjs_int64 dWidth = static_cast<tjs_int32>(args[2]->AsInteger());
        tjs_int64 dHeight = static_cast<tjs_int32>(args[3]->AsInteger());

        // 転送元の位置、サイズを取得
        tjs_int64 sLeft = static_cast<tjs_int32>(args[5]->AsInteger());
        tjs_int64 sTop = static_cast<tjs_int32>(args[6]->AsInteger());
        tjs_int64 sWidth = static_cast<tjs_int32>(args[7]->AsInteger());
        tjs_int64 sHeight = static_cast<tjs_int32>(args[8]->AsInteger());

        if(dWidth <= 0 || dHeight <= 0 || sWidth <= 0 || sHeight <= 0)
            return TJS_S_OK;

        // 拡大処理は行なえません
        if(dWidth > sWidth || dHeight > sHeight)
            TVPThrowExceptionMessage(
                TJS_W("stretchCopyAA cannot enlarge the source image"));

        // 負の座標は転送元の読み出しが画像外に出るため受け付けない
        if(dLeft < 0 || dTop < 0 || sLeft < 0 || sTop < 0)
            return TJS_E_INVALIDPARAM;
        if(dLeft >= destImageWidth || dTop >= destImageHeight ||
           sLeft >= srcImageWidth || sTop >= srcImageHeight)
            return TJS_S_OK;

        // クリッピング
        if(dLeft + dWidth > destImageWidth) {
            const auto available = destImageWidth - dLeft;
            sWidth = static_cast<tjs_int64>(static_cast<tjs_real>(sWidth) *
                                            (static_cast<tjs_real>(available) /
                                             static_cast<tjs_real>(dWidth)));
            dWidth = available;
        }
        if(dWidth <= 0 || sWidth <= 0)
            return TJS_S_OK;
        if(sLeft + sWidth > srcImageWidth) {
            const auto available = srcImageWidth - sLeft;
            dWidth = static_cast<tjs_int64>(static_cast<tjs_real>(dWidth) *
                                            (static_cast<tjs_real>(available) /
                                             static_cast<tjs_real>(sWidth)));
            sWidth = available;
        }
        if(dWidth <= 0 || sWidth <= 0)
            return TJS_S_OK;
        if(dTop + dHeight > destImageHeight) {
            const auto available = destImageHeight - dTop;
            sHeight = static_cast<tjs_int64>(static_cast<tjs_real>(sHeight) *
                                             (static_cast<tjs_real>(available) /
                                              static_cast<tjs_real>(dHeight)));
            dHeight = available;
        }
        if(dHeight <= 0 || sHeight <= 0)
            return TJS_S_OK;
        if(sTop + sHeight > srcImageHeight) {
            const auto available = srcImageHeight - sTop;
            dHeight = static_cast<tjs_int64>(static_cast<tjs_real>(dHeight) *
                                             (static_cast<tjs_real>(available) /
                                              static_cast<tjs_real>(sHeight)));
            sHeight = available;
        }
        if(dWidth <= 0 || dHeight <= 0 || sWidth <= 0 || sHeight <= 0)
            return TJS_S_OK;

        // 読み書きする矩形だけを staging する：ソースは実際に読む範囲、
        // デスティネーションは書き込む範囲。totalAreaA==0 で continue する
        // ことがあるのでデスティネーションは既存内容を残す（materialize）。
        const tTVPRect srcReadRect(static_cast<tjs_int>(sLeft),
                                   static_cast<tjs_int>(sTop),
                                   static_cast<tjs_int>(sLeft + sWidth),
                                   static_cast<tjs_int>(sTop + sHeight));
        const auto *srcPixels = static_cast<const tjs_uint8 *>(
            src->GetMainImagePixelBufferRect(srcReadRect));
        const auto srcPitch = src->GetMainImagePixelBufferPitch();
        if(!srcPixels || srcPitch == 0)
            TVPThrowExceptionMessage(
                TJS_W("stretchCopyAA cannot read the source image"));
        const tTVPRect destWriteRect(static_cast<tjs_int>(dLeft),
                                     static_cast<tjs_int>(dTop),
                                     static_cast<tjs_int>(dLeft + dWidth),
                                     static_cast<tjs_int>(dTop + dHeight));
        tTVPMainImageWriteScope destScope(dest, destWriteRect, true);
        auto *destPixels = static_cast<tjs_uint8 *>(destScope.Buffer);
        const auto destPitch = dest->GetMainImagePixelBufferPitch();
        if(!destPixels || destPitch == 0)
            TVPThrowExceptionMessage(
                TJS_W("stretchCopyAA cannot write the target image"));

        const fixdot sl = ToFixdot(static_cast<tjs_int>(sLeft));
        const fixdot st = ToFixdot(static_cast<tjs_int>(sTop));
        const fixdot rw = ToFixdot(static_cast<tjs_real>(sWidth) /
                                   static_cast<tjs_real>(dWidth));
        const fixdot rh = ToFixdot(static_cast<tjs_real>(sHeight) /
                                   static_cast<tjs_real>(dHeight));

        for(tjs_int64 y = 0; y < dHeight; ++y) {
            auto *outPixel =
                reinterpret_cast<tjs_uint32 *>(
                    destPixels + static_cast<ptrdiff_t>(y + dTop) * destPitch) +
                dLeft;
            for(tjs_int64 x = 0; x < dWidth; ++x) {
                // 縮小後画像の(x, y)座標に対応する領域
                const tjs_int64 x1 = sl + static_cast<tjs_int64>(x) * rw;
                const tjs_int64 y1 = st + static_cast<tjs_int64>(y) * rh;
                const tjs_int64 x2 = x1 + rw;
                const tjs_int64 y2 = y1 + rh;

                // 整数領域に割り当て
                const auto sx = ToInt(x1);
                const auto sy = ToInt(y1);
                auto ex = ToInt(x2 + DotOne - 1);
                auto ey = ToInt(y2 + DotOne - 1);
                if(ex >= srcImageWidth)
                    ex = static_cast<tjs_int>(srcImageWidth) - 1;
                if(ey >= srcImageHeight)
                    ey = static_cast<tjs_int>(srcImageHeight) - 1;

                tjs_int64 totalAreaA = 0, a = 0;
                tjs_int64 totalAreaRgb = 0, r = 0, g = 0, b = 0;
                tjs_int64 totalAreaTRgb = 0, tr = 0, tg = 0, tb = 0;
                for(tjs_int ay = sy; ay < ey; ++ay) {
                    const auto *inPixel =
                        reinterpret_cast<const tjs_uint32 *>(
                            srcPixels + static_cast<ptrdiff_t>(ay) * srcPitch) +
                        sx;

                    fixdot e1 = ToFixdot(ay);
                    fixdot e2 = ToFixdot(ay + 1);
                    if(e1 < y1)
                        e1 = static_cast<fixdot>(y1); // 上端
                    if(e2 > y2)
                        e2 = static_cast<fixdot>(y2); // 下端
                    const fixdot ah = e2 - e1;
                    for(tjs_int ax = sx; ax < ex; ++ax, ++inPixel) {
                        e1 = ToFixdot(ax);
                        e2 = ToFixdot(ax + 1);
                        if(e1 < x1)
                            e1 = static_cast<fixdot>(x1); // 左端
                        if(e2 > x2)
                            e2 = static_cast<fixdot>(x2); // 右端
                        const fixdot aw = e2 - e1;
                        fixdot area = MulFixdot(aw, ah);
                        totalAreaA += area;
                        const tjs_uint32 alpha = (*inPixel >> 24) & 0xff;
                        a += static_cast<tjs_int64>(alpha) * area;
                        if(alpha > 0) {
                            // α値が低いピクセルは、色への影響を小さくする
                            area = static_cast<fixdot>(
                                (static_cast<tjs_int64>(area) * alpha) >> 8);
                            r += static_cast<tjs_int64>((*inPixel >> 16) &
                                                        0xff) *
                                area;
                            g +=
                                static_cast<tjs_int64>((*inPixel >> 8) & 0xff) *
                                area;
                            b += static_cast<tjs_int64>(*inPixel & 0xff) * area;
                            totalAreaRgb += area;
                        } else {
                            tr += static_cast<tjs_int64>((*inPixel >> 16) &
                                                         0xff) *
                                area;
                            tg +=
                                static_cast<tjs_int64>((*inPixel >> 8) & 0xff) *
                                area;
                            tb +=
                                static_cast<tjs_int64>(*inPixel & 0xff) * area;
                            totalAreaTRgb += area;
                        }
                    }
                }

                if(totalAreaA == 0)
                    continue;

                // 平均値を計算し、設定
                a /= totalAreaA;
                if(totalAreaRgb == 0) {
                    totalAreaRgb = totalAreaTRgb;
                    r = tr;
                    g = tg;
                    b = tb;
                }
                if(totalAreaRgb == 0) {
                    r = g = b = 0;
                } else {
                    r /= totalAreaRgb;
                    g /= totalAreaRgb;
                    b /= totalAreaRgb;
                }
                *outPixel = ((static_cast<tjs_uint32>(a) & 0xff) << 24) |
                    ((static_cast<tjs_uint32>(r) & 0xff) << 16) |
                    ((static_cast<tjs_uint32>(g) & 0xff) << 8) |
                    (static_cast<tjs_uint32>(b) & 0xff);
                ++outPixel;
            }
        }

        // 領域を更新させる
        dest->UpdateByScript(tTVPRect(
            static_cast<tjs_int>(dLeft) + dest->GetImageLeft(),
            static_cast<tjs_int>(dTop) + dest->GetImageTop(),
            static_cast<tjs_int>(dLeft + dWidth) + dest->GetImageLeft(),
            static_cast<tjs_int>(dTop + dHeight) + dest->GetImageTop()));
        return TJS_S_OK;
    }
} // namespace

NCB_ATTACH_FUNCTION(stretchCopyAA, Layer, StretchCopyAA);
