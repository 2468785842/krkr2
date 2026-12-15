// Layer.shrinkCopy / Layer.shrinkCopyFast
//
// Ported from krkrsdl3 plugins/shrinkCopy.cpp (commit c774f5e, original
// plugin by わたなべごう / wtnbgo, https://github.com/wtnbgo/shrinkCopy).
// The averaging algorithm is reproduced verbatim; only the layer buffer
// access (LayerIntf.h) and the module binding (ncbind, TJS_W) were adapted.
// Upstream is distributed under the Kirikiri Z license (kirikiri LICENSE),
// see docs/reference/plugins.md.
#include "LayerIntf.h"
#include "MsgIntf.h"
#include "ncbind.hpp"
#include "RenderManager.h"

#include <cstdlib>
#include <new>

#define NCB_MODULE_NAME TJS_W("shrinkCopy.dll")

namespace shrink_copy {

    typedef std::uint32_t PixelT;
    typedef std::uint8_t UnitT;
    typedef const UnitT *BufRefT;
    typedef UnitT *WrtRefT;
    typedef double real;
    typedef long GeometryT;
    typedef unsigned long AvgT;

    struct LayerImage {
        GeometryT width = 0, height = 0, pitch = 0;
        const UnitT *read = nullptr;
        UnitT *write = nullptr;
    };

    /**
     * Resolve the CPU pixel buffer of a layer. The image only lives in the
     * texture when a GPU render manager is active, so there is nothing a CPU
     * filter can read or write in that case (same policy as layerExRaster).
     */
    inline bool DescribeLayer(iTJSDispatch2 *dispatch, bool forWrite,
                              LayerImage &image) {
        if(!dispatch)
            return false;
        tTJSNI_Layer *layer = nullptr;
        if(TJS_FAILED(dispatch->NativeInstanceSupport(
               TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
               reinterpret_cast<iTJSNativeInstance **>(&layer))) ||
           !layer || !layer->GetHasImage())
            return false;
        image.width = static_cast<GeometryT>(layer->GetImageWidth());
        image.height = static_cast<GeometryT>(layer->GetImageHeight());
        image.pitch =
            static_cast<GeometryT>(layer->GetMainImagePixelBufferPitch());
        if(image.width <= 0 || image.height <= 0 || image.pitch == 0)
            return false;
        if(forWrite) {
            image.write =
                static_cast<UnitT *>(layer->GetMainImagePixelBufferForWrite());
            return image.write != nullptr;
        }
        image.read =
            static_cast<const UnitT *>(layer->GetMainImagePixelBuffer());
        return image.read != nullptr;
    }

    inline tTJSNI_Layer *ResolveImageLayer(iTJSDispatch2 *dispatch) {
        if(!dispatch)
            return nullptr;
        tTJSNI_Layer *layer = nullptr;
        if(TJS_FAILED(dispatch->NativeInstanceSupport(
               TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
               reinterpret_cast<iTJSNativeInstance **>(&layer))) ||
           !layer || !layer->GetHasImage())
            return nullptr;
        return layer;
    }

    inline bool MeasureLayer(tTJSNI_Layer *layer, LayerImage &image) {
        if(!layer)
            return false;
        image.width = static_cast<GeometryT>(layer->GetImageWidth());
        image.height = static_cast<GeometryT>(layer->GetImageHeight());
        image.pitch =
            static_cast<GeometryT>(layer->GetMainImagePixelBufferPitch());
        return image.width > 0 && image.height > 0 && image.pitch != 0;
    }

    inline GeometryT RtoL(real r) {
        return (r < 0) ? -(GeometryT)(-r) : (GeometryT)r;
    }

    struct AvgInfo {
        GeometryT offset, step;
        AvgT ta, tc, ba, bc, total;
    };
    struct Element {
        AvgT r, g, b, a;
    };
    struct MakeAvgWork {
        AvgT unit;
        real max, ratio, diff;
        GeometryT stop, ofmul;
    };

    /** A fully clipped shrink request ready to run against raw buffers. */
    struct ShrinkRequest {
        GeometryT sx, sy;
        GeometryT sw, sh;
        GeometryT dtx, dty;
        GeometryT dsx, dsy, dex, dey;
        const UnitT *src;
        GeometryT srcPitch;
        UnitT *dst;
        GeometryT dstPitch;
    };

    /**
     * Area-averaging shrink (Layer.shrinkCopy). The source rectangle (sx, sy,
     * sw, sh) is scaled down to (dx, dy, dw, dh) in destination coordinates.
     * Returns false when nothing is left after clipping; the GPU backend has
     * no CPU buffer and is reported through `problem` instead of silently
     * returning.
     */
    class ShrinkCopy {
    public:
        ShrinkCopy(iTJSDispatch2 *dstLayer, real dx, real dy, real dw, real dh,
                   iTJSDispatch2 *srcLayer, GeometryT sx, GeometryT sy,
                   GeometryT sw, GeometryT sh) :
            dstLayer(dstLayer), dst{ dx, dy, dw, dh }, srcLayer(srcLayer),
            rect{ sx, sy, sw, sh } {}

        enum Status { Clipped, Done, Invalid, NoCpuBuffer };

        Status run() {
            LayerImage srcImage, dstImage;
            if(!DescribeLayer(srcLayer, false, srcImage))
                return NoCpuBuffer;
            tTJSNI_Layer *dstHandle = ResolveImageLayer(dstLayer);
            if(!dstHandle || !MeasureLayer(dstHandle, dstImage) ||
               !srcImage.read)
                return NoCpuBuffer;
            src = ps = srcImage.read;
            siw = srcImage.width;
            sih = srcImage.height;
            spch = srcImage.pitch;
            diw = dstImage.width;
            dih = dstImage.height;
            dpch = dstImage.pitch;
            if(!clip())
                return Clipped;
            // 完全覆写目标矩形，不必先回读旧像素。
            const tTVPRect writeRect(dtx + dsx, dty + dsy, dtx + dex,
                                     dty + dey);
            tTVPMainImageWriteScope scope(dstHandle, writeRect, false);
            pd = static_cast<UnitT *>(scope.Buffer);
            if(!pd)
                return NoCpuBuffer;
            copy();
            return Done;
        }

        /**
         * Pure entry point over raw CPU buffers (used by the unit tests).
         * src.read / dst.write must be valid; pitch is in bytes.
         */
        Status run(const LayerImage &srcImage, const LayerImage &dstImage) {
            if(rect.sw <= 0 || rect.sh <= 0 || dst.dw <= 0 || dst.dh <= 0 ||
               rect.sw < (GeometryT)dst.dw || rect.sh < (GeometryT)dst.dh)
                return Invalid;

            src = ps = srcImage.read;
            siw = srcImage.width;
            sih = srcImage.height;
            spch = srcImage.pitch;
            pd = dstImage.write;
            diw = dstImage.width;
            dih = dstImage.height;
            dpch = dstImage.pitch;

            if(!clip())
                return Clipped;
            copy();
            return Done;
        }

    private:
        struct Rect {
            GeometryT sx, sy, sw, sh;
        };
        struct Dest {
            real dx, dy, dw, dh;
        };

        iTJSDispatch2 *dstLayer = nullptr;
        Dest dst;
        iTJSDispatch2 *srcLayer = nullptr;
        Rect rect;

        GeometryT dtx, dty, dtw, dth;
        GeometryT dsx, dsy, dex, dey;

        const UnitT *src = nullptr;
        const UnitT *ps = nullptr;
        GeometryT siw = 0, sih = 0, spch = 0;

        UnitT *pd = nullptr;
        GeometryT diw = 0, dih = 0, dpch = 0;

        bool clip() {
            real zx = dst.dw / (real)rect.sw;
            real zy = dst.dh / (real)rect.sh;
            real dcut;
            GeometryT scut;

            // source clipping
            if(rect.sx + rect.sw <= 0 || rect.sy + rect.sh <= 0 ||
               rect.sx >= siw || rect.sy >= sih)
                return false;

            if(rect.sx < 0) {
                rect.sw += rect.sx;
                dst.dw -= (dcut = zx * (real)(-rect.sx));
                rect.sx = 0;
                dst.dx += dcut;
            }
            if(rect.sy < 0) {
                rect.sh += rect.sy;
                dst.dh -= (dcut = zy * (real)(-rect.sy));
                rect.sy = 0;
                dst.dy += dcut;
            }
            if((scut = rect.sx + rect.sw - siw) > 0) {
                rect.sw -= scut;
                dst.dw -= zx * (real)(scut);
            }
            if((scut = rect.sy + rect.sh - sih) > 0) {
                rect.sh -= scut;
                dst.dh -= zy * (real)(scut);
            }

            // integer destination position
            dtx = RtoL(dst.dx);
            dty = RtoL(dst.dy);
            dtw = RtoL(dst.dx + dst.dw) - dtx;
            dth = RtoL(dst.dy + dst.dh) - dty;
            if((dst.dx + dst.dw) > (real)(dtx + dtw))
                dtw++;
            if((dst.dy + dst.dh) > (real)(dty + dth))
                dth++;

            // destination clipping
            if(dtx + dtw <= 0 || dty + dth <= 0 || dtx >= diw || dty >= dih)
                return false;

            dsx = (dtx < 0) ? -dtx : 0;
            dsy = (dty < 0) ? -dty : 0;
            dex = (dtx + dtw > diw) ? (diw - dtx) : dtw;
            dey = (dty + dth > dih) ? (dih - dty) : dth;

            return true;
        }

        void copy() {
            AvgInfo *horz = nullptr, *vert = nullptr;
            void *buf = allocAvgBuffer(horz, vert, dex - dsx, dey - dsy);
            if(!horz || !vert)
                return;

            AvgT hu = makeAvgTable(horz, true);
            AvgT vu = makeAvgTable(vert, false);
            AvgT unit = hu * vu;

            UnitT *p, *pl = pd + ((dtx + dsx) << 2) + ((dty + dsy) * dpch);
            const AvgInfo *vi = vert;
            for(GeometryT x, y = dsy; y < dey; y++, vi++, pl += dpch) {
                BufRefT rl = ps + vi->offset;
                const AvgInfo *hi = horz;
                for(p = pl, x = dsx; x < dex; x++, hi++, p += 4) {
                    Element sum = { 0, 0, 0, 0 };
                    BufRefT r = rl + hi->offset;
                    const int w = static_cast<int>(hi->step);
                    const int h = static_cast<int>(vi->step);
                    const int ox = w << 2;
                    const int oy = h * static_cast<int>(spch);
                    // The eight taps around the centre rectangle reach one
                    // pixel outside it. Upstream relied on the Layer image
                    // having slack before its first row/column; a raw buffer
                    // has none, so a tap that would fall before the first
                    // pixel or past the last row/column is clamped onto the
                    // edge pixel instead (the weight is kept, so the result
                    // at the image border matches upstream's where slack
                    // existed and never reads out of bounds).
                    const UnitT *firstRow = ps;
                    const UnitT *lastRow = ps + (sih - 1) * spch;
                    auto clampRow = [&](BufRefT q) {
                        return q < firstRow ? firstRow
                                            : (q > lastRow ? lastRow : q);
                    };
                    auto clampX = [&](BufRefT q, BufRefT row) {
                        return q < row
                            ? row
                            : (q > row + (siw - 1) * 4 ? row + (siw - 1) * 4
                                                       : q);
                    };
                    BufRefT above = clampRow(r - spch); // row above r
                    BufRefT below = clampRow(r + oy); // row below centre
                    BufRefT left =
                        clampX(r - 4, clampRow(r)); // pixel left of r
                    BufRefT right =
                        clampX(r + ox, clampRow(r)); // pixel right of centre
                    addPoint(sum, clampX(above - 4, above), hi->ta * vi->ta,
                             hi->tc * vi->tc); // top-left
                    addHorz(sum, above, w, hu * vi->ta, hu * vi->tc); //   top
                    addPoint(sum, clampX(above + (w << 2), above),
                             hi->ba * vi->ta, hi->bc * vi->tc); // top-right
                    addVert(sum, left, h, hi->ta * vu, hi->tc * vu); // left
                    addRect(sum, r, w, h, unit); // center
                    addVert(sum, right, h, hi->ba * vu, hi->bc * vu); // right
                    addPoint(sum, clampX(below - 4, below), hi->ta * vi->ba,
                             hi->tc * vi->bc); // bottom-left
                    addHorz(sum, below, w, hu * vi->ba,
                            hu * vi->bc); //   bottom
                    addPoint(sum, clampX(below + (w << 2), below),
                             hi->ba * vi->ba, hi->bc * vi->bc); // bottom-right
                    AvgT div = hi->total * vi->total;
                    p[0] = (UnitT)(sum.r / div);
                    p[1] = (UnitT)(sum.g / div);
                    p[2] = (UnitT)(sum.b / div);
                    p[3] = (UnitT)(sum.a / div);
                }
            }
            freeAvgBuffer(buf);
        }

        AvgT makeAvgTable(AvgInfo *tbl, bool isHorz) {
            MakeAvgWork work;
            GeometryT pos, end;
            if(isHorz) {
                pos = dsx;
                end = dex - 1;
                work.max = (real)rect.sw;
                work.ratio = work.max / dst.dw;
                work.diff = dst.dx - (real)dtx;
                work.stop = rect.sx;
                work.ofmul = 4;
            } else {
                pos = dsy;
                end = dey - 1;
                work.max = (real)rect.sh;
                work.ratio = work.max / dst.dh;
                work.diff = dst.dy - (real)dty;
                work.stop = rect.sy;
                work.ofmul = spch;
            }
            work.unit = 256; // resolution of one dot
            if(work.ratio <= 1.0 / 16) {
                // overflow is possible at 1/16 or below; shrink the unit
                work.unit /= (int)((2.0 / 16.0) / work.ratio);
                if(work.unit <= 0)
                    work.unit = 1;
            }
            if(pos == end) {
                setAvgInfoEdge(work, tbl, pos);
            } else {
                setAvgInfoEdge(work, tbl++, pos++);
                while(pos < end)
                    setAvgInfo(work, tbl++, pos++);
                setAvgInfoEdge(work, tbl++, pos++);
            }
            return work.unit;
        }
        // AvgInfo for interior cells: ta == tc, ba == bc
        inline void setAvgInfo(const MakeAvgWork &wk, AvgInfo *tbl,
                               GeometryT pos) {
            AvgT const unit = wk.unit;
            real r1, r2;
            r1 = ((real)pos - wk.diff) * (r2 = wk.ratio);
            r2 += r1;
            GeometryT t1 = RtoL(r1), t2 = RtoL(r2);
            tbl->offset = (wk.stop + t1 + 1) * wk.ofmul;
            tbl->total =
                ((tbl->ta = tbl->tc = (unit - RtoL((r1 - (real)t1) * unit))) +
                 (tbl->ba = tbl->bc = (RtoL((r2 - (real)t2) * unit))) +
                 (tbl->step = t2 - t1 - 1) * unit);
        }
        // AvgInfo for edge cells: ta != tc, ba != bc
        inline void setAvgInfoEdge(const MakeAvgWork &wk, AvgInfo *tbl,
                                   GeometryT pos) {
            AvgT const unit = wk.unit;
            real r1, r2, f1, f2;
            r1 = ((real)pos - wk.diff) * (r2 = wk.ratio);
            r2 += r1;
            if((f1 = r1) < 0)
                f1 = 0;
            if((f2 = r2) > wk.max)
                f2 = wk.max;
            GeometryT t1 = RtoL(r1), t2 = RtoL(r2);
            GeometryT u1 = RtoL(f1), u2 = RtoL(f2);
            tbl->offset = (wk.stop + u1 + 1) * wk.ofmul;
            tbl->total = ((tbl->tc = (unit - RtoL((r1 - (real)t1) * unit))) +
                          (tbl->bc = (RtoL((r2 - (real)t2) * unit))) +
                          (t2 - t1 - 1) * unit);
            /**/ tbl->ta = (unit - RtoL((f1 - (real)u1) * unit));
            /**/ tbl->ba = (RtoL((f2 - (real)u2) * unit));
            /**/ tbl->step = u2 - u1 - 1;
        }

        // w entries for the horizontal table followed by h entries for
        // the vertical one. (Upstream allocated w * h, which under-allocates
        // when both are 1 and the two tables then overwrite each other.)
        void *allocAvgBuffer(AvgInfo *&hi, AvgInfo *&vi, GeometryT w,
                             GeometryT h) {
            void *ret =
                std::malloc(sizeof(AvgInfo) * static_cast<size_t>(w + h));
            hi = static_cast<AvgInfo *>(ret);
            vi = hi + w;
            return ret;
        }
        void freeAvgBuffer(void *buf) {
            if(buf)
                std::free(buf);
        }

        inline void addRect(Element &sum, BufRefT p, int w, int h, AvgT mul) {
            if(mul)
                for(; h > 0; h--, p += spch) {
                    const PixelT *r = reinterpret_cast<const PixelT *>(p);
                    for(int n = w; n > 0; n--, r++) {
                        PixelT col = *r;
                        sum.r += (col & 0xFF) * mul;
                        sum.g += ((col >> 8) & 0xFF) * mul;
                        sum.b += ((col >> 16) & 0xFF) * mul;
                        sum.a += (col >> 24) * mul;
                    }
                }
        }
        inline void addVert(Element &sum, BufRefT p, int h, AvgT mul1,
                            AvgT mul2) {
            if(mul1)
                for(; h > 0; h--, p += spch) {
                    PixelT col = *reinterpret_cast<const PixelT *>(p);
                    sum.r += (col & 0xFF) * mul2;
                    sum.g += ((col >> 8) & 0xFF) * mul2;
                    sum.b += ((col >> 16) & 0xFF) * mul2;
                    sum.a += (col >> 24) * mul1;
                }
        }
        inline void addHorz(Element &sum, BufRefT p, int w, AvgT mul1,
                            AvgT mul2) {
            if(mul1)
                for(const PixelT *r = reinterpret_cast<const PixelT *>(p);
                    w > 0; w--, r++) {
                    PixelT col = *r;
                    sum.r += (col & 0xFF) * mul2;
                    sum.g += ((col >> 8) & 0xFF) * mul2;
                    sum.b += ((col >> 16) & 0xFF) * mul2;
                    sum.a += (col >> 24) * mul1;
                }
        }
        inline void addPoint(Element &sum, BufRefT p, AvgT mul1, AvgT mul2) {
            if(mul1) {
                PixelT col = *reinterpret_cast<const PixelT *>(p);
                sum.r += (col & 0xFF) * mul2;
                sum.g += ((col >> 8) & 0xFF) * mul2;
                sum.b += ((col >> 16) & 0xFF) * mul2;
                sum.a += (col >> 24) * mul1;
            }
        }
    };

    /**
     * Integer-step shrink (Layer.shrinkCopyFast). The destination layer is
     * resized to ceil(src/step); alpha is forced to 255 exactly as upstream.
     */
    class LimitedShrink {
    public:
        LimitedShrink(iTJSDispatch2 *dstLayer, iTJSDispatch2 *srcLayer,
                      GeometryT stepx, GeometryT stepy) :
            dstLayer(dstLayer), srcLayer(srcLayer), stepx(stepx), stepy(stepy) {
            if(!stepy)
                this->stepy = stepx;
        }

        enum Status { Done, Invalid, NoCpuBuffer, ResizeFailed };

        Status run() {
            tTJSNI_Layer *srcHandle = ResolveImageLayer(srcLayer);
            tTJSNI_Layer *dstHandle = ResolveImageLayer(dstLayer);
            LayerImage srcImage;
            if(stepx <= 0 || stepy <= 0 || !srcHandle || !dstHandle ||
               !MeasureLayer(srcHandle, srcImage))
                return Invalid;
            ps = static_cast<const UnitT *>(
                srcHandle->GetMainImagePixelBuffer());
            if(!ps)
                return NoCpuBuffer;
            siw = srcImage.width;
            sih = srcImage.height;
            spch = srcImage.pitch;

            if(!resize(dstHandle))
                return ResizeFailed;
            // shrinkCopyFast 先 setImageSize 再写满整个目标，纯覆写不读旧内容。
            tTVPMainImageWriteScope scope(dstHandle, tTVPRect(0, 0, diw, dih),
                                          false);
            pd = static_cast<UnitT *>(scope.Buffer);
            if(!pd)
                return NoCpuBuffer;
            copy();
            return Done;
        }

        GeometryT resultWidth() const { return (siw + stepx - 1) / stepx; }
        GeometryT resultHeight() const { return (sih + stepy - 1) / stepy; }

    private:
        iTJSDispatch2 *dstLayer;
        iTJSDispatch2 *srcLayer;
        GeometryT stepx, stepy, xdiv = 0, xrem = 0;

        const UnitT *ps = nullptr;
        GeometryT siw = 0, sih = 0, spch = 0;

        UnitT *pd = nullptr;
        GeometryT diw = 0, dih = 0, dpch = 0;

        bool resize(tTJSNI_Layer *dstHandle) {
            tTJSVariant nw(static_cast<tjs_int>(resultWidth()));
            tTJSVariant nh(static_cast<tjs_int>(resultHeight()));
            tTJSVariant *param[] = { &nw, &nh };
            if(TJS_FAILED(dstLayer->FuncCall(0, TJS_W("setImageSize"), 0,
                                             nullptr, 2, param, dstLayer)))
                return false;
            LayerImage dstImage;
            if(!MeasureLayer(dstHandle, dstImage))
                return false;
            diw = dstImage.width;
            dih = dstImage.height;
            dpch = dstImage.pitch;
            return diw > 0 && dih > 0 && dpch > 0;
        }

        void copy() {
            xdiv = siw / stepx;
            xrem = siw - xdiv * stepx;
            if(stepy <= 1) {
                for(GeometryT y = 0; y < sih; y++, pd += dpch, ps += spch)
                    shrinkLineX(pd, ps);
            } else {
                GeometryT bpch = diw * 4;
                UnitT *buf = new UnitT[bpch * stepy];
                try {
                    GeometryT div = sih / stepy;
                    for(GeometryT len = div; len > 0; len--, pd += dpch) {
                        for(GeometryT sub = stepy, ofs = 0; sub > 0;
                            sub--, ofs += bpch, ps += spch)
                            shrinkLineX(buf + ofs, ps);
                        shrinkLineY(pd, buf, bpch, stepy);
                    }
                    div *= stepy;
                    if(div < sih) {
                        GeometryT yrem = sih - div;
                        for(GeometryT sub = yrem, ofs = 0; sub > 0;
                            sub--, ofs += bpch, ps += spch)
                            shrinkLineX(buf + ofs, ps);
                        shrinkLineY(pd, buf, bpch, yrem);
                    }
                } catch(...) {
                    delete[] buf;
                    throw;
                }
                delete[] buf;
            }
        }

        static inline void ShrinkLine(UnitT *&w, BufRefT &r, GeometryT len,
                                      GeometryT shrink, GeometryT step,
                                      GeometryT tstep) {
            switch(shrink) {
                case 1:
                    for(; len > 0; len--, r += step) {
                        *w++ = r[0];
                        *w++ = r[1];
                        *w++ = r[2];
                        *w++ = 255;
                    }
                    break;
                case 2:
                case 3:
                case 4:
                    /* 専用処理を書く */
                default:
                    for(PixelT sr, sg, sb; len > 0; len--, r += step) {
                        sr = sg = sb = 0;
                        BufRefT tr = r;
                        for(GeometryT sub = shrink; sub > 0;
                            sub--, tr += tstep) {
                            sr += (PixelT)tr[0];
                            sg += (PixelT)tr[1];
                            sb += (PixelT)tr[2];
                        }
                        *w++ = (UnitT)(sr / shrink);
                        *w++ = (UnitT)(sg / shrink);
                        *w++ = (UnitT)(sb / shrink);
                        *w++ = 255;
                    }
            }
        }

        void shrinkLineX(UnitT *w, BufRefT r) {
            ShrinkLine(w, r, xdiv, stepx, stepx * 4, 4);
            if(xrem > 0)
                ShrinkLine(w, r, 1, xrem, 0, 4);
        }
        inline void shrinkLineY(UnitT *w, BufRefT r, GeometryT pch,
                                GeometryT shrink) {
            ShrinkLine(w, r, diw, shrink, 4, pch);
        }
    };

} // namespace shrink_copy

// ----------------------------------- TJS bindings

static tjs_error LayerShrinkCopy(tTJSVariant *result, tjs_int numparams,
                                 tTJSVariant **param, iTJSDispatch2 *dst) {
    (void)result;
    if(numparams < 9)
        return TJS_E_BADPARAMCOUNT;
    shrink_copy::ShrinkCopy inst(dst, param[0]->AsReal(), param[1]->AsReal(),
                                 param[2]->AsReal(), param[3]->AsReal(),
                                 param[4]->AsObjectNoAddRef(),
                                 static_cast<long>(param[5]->AsInteger()),
                                 static_cast<long>(param[6]->AsInteger()),
                                 static_cast<long>(param[7]->AsInteger()),
                                 static_cast<long>(param[8]->AsInteger()));
    switch(inst.run()) {
        case shrink_copy::ShrinkCopy::Invalid:
            return TJS_E_INVALIDPARAM;
        case shrink_copy::ShrinkCopy::NoCpuBuffer:
            // The GPU backend keeps the layer image in a texture only.
            TVPThrowExceptionMessage(
                TJS_W("shrinkCopy requires a software render manager "
                      "(layer image is not in CPU memory)"));
            break;
        default:
            break;
    }
    // A fully clipped request silently does nothing, as upstream does.
    return TJS_S_OK;
}

static tjs_error LayerShrinkCopyFast(tTJSVariant *result, tjs_int numparams,
                                     tTJSVariant **param, iTJSDispatch2 *dst) {
    (void)result;
    if(numparams < 2)
        return TJS_E_BADPARAMCOUNT;
    shrink_copy::LimitedShrink inst(
        dst, param[0]->AsObjectNoAddRef(),
        static_cast<long>(param[1]->AsInteger()),
        (numparams >= 3) ? static_cast<long>(param[2]->AsInteger()) : 0);
    switch(inst.run()) {
        case shrink_copy::LimitedShrink::Done:
            return TJS_S_OK;
        case shrink_copy::LimitedShrink::NoCpuBuffer:
            // The GPU backend keeps the layer image in a texture only.
            TVPThrowExceptionMessage(
                TJS_W("shrinkCopyFast requires a software render manager "
                      "(layer image is not in CPU memory)"));
            break;
        case shrink_copy::LimitedShrink::ResizeFailed:
            return TJS_E_FAIL;
        default:
            return TJS_E_INVALIDPARAM;
    }
    return TJS_S_OK;
}

NCB_ATTACH_FUNCTION(shrinkCopy, Layer, LayerShrinkCopy);
NCB_ATTACH_FUNCTION(shrinkCopyFast, Layer, LayerShrinkCopyFast);
