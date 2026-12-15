// layerExBTOA API compatibility; see docs/reference/plugins.md for provenance.
#include "LayerImpl.h"
#include "MsgIntf.h"
#include "ncbind.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>

#define NCB_MODULE_NAME TJS_W("layerExBTOA.dll")

namespace {
    tTJSNI_Layer *RequireLayer(iTJSDispatch2 *object, const tjs_char *name) {
        tTJSNI_Layer *layer = nullptr;
        if(!object ||
           TJS_FAILED(object->NativeInstanceSupport(
               TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
               reinterpret_cast<iTJSNativeInstance **>(&layer))) ||
           !layer || !layer->GetHasImage())
            TVPThrowExceptionMessage(TJS_W("%1 requires a Layer with an image"),
                                     ttstr(name));
        return layer;
    }

    // Clip rectangle clamped to the image bounds, in image coordinates.
    struct ClipRegion {
        tjs_int left = 0;
        tjs_int top = 0;
        tjs_int right = 0;
        tjs_int bottom = 0;

        bool Empty() const { return left >= right || top >= bottom; }
    };

    ClipRegion GetClipRegion(tTJSNI_Layer *layer) {
        const auto imageWidth = static_cast<tjs_int64>(layer->GetImageWidth());
        const auto imageHeight =
            static_cast<tjs_int64>(layer->GetImageHeight());
        const tjs_int64 clipLeft = layer->GetClipLeft();
        const tjs_int64 clipTop = layer->GetClipTop();
        ClipRegion region;
        region.left = static_cast<tjs_int>(std::max<tjs_int64>(0, clipLeft));
        region.top = static_cast<tjs_int>(std::max<tjs_int64>(0, clipTop));
        region.right = static_cast<tjs_int>(
            std::min<tjs_int64>(imageWidth, clipLeft + layer->GetClipWidth()));
        region.bottom = static_cast<tjs_int>(
            std::min<tjs_int64>(imageHeight, clipTop + layer->GetClipHeight()));
        return region;
    }

    // Upstream calls the script level update() method, which also flags the
    // layer for the onPaint event, so every ported method uses this helper.
    void UpdateImageRect(tTJSNI_Layer *layer, const ClipRegion &region) {
        layer->UpdateByScript(tTVPRect(region.left + layer->GetImageLeft(),
                                       region.top + layer->GetImageTop(),
                                       region.right + layer->GetImageLeft(),
                                       region.bottom + layer->GetImageTop()));
    }

    tjs_uint32 MultiplyAlpha(tjs_uint32 value, tjs_uint32 alpha) {
        const auto product = value * alpha;
        return (product + (product >> 7)) >> 8;
    }

    // Upstream CalcClipArea, widened to 64 bit so that rectangles far outside
    // either image cannot overflow the intermediate offsets.
    bool CalcClipArea(tjs_int64 &dx, tjs_int64 &dy, tjs_int64 dstWidth,
                      tjs_int64 dstHeight, tjs_int64 &sx, tjs_int64 &sy,
                      tjs_int64 srcWidth, tjs_int64 srcHeight, tjs_int64 &width,
                      tjs_int64 &height) {
        // source completely outside
        if(sx + width <= 0 || sy + height <= 0 || sx >= srcWidth ||
           sy >= srcHeight)
            return true;

        // cut the negative side of the source
        if(sx < 0) {
            width += sx;
            dx -= sx;
            sx = 0;
        }
        if(sy < 0) {
            height += sy;
            dy -= sy;
            sy = 0;
        }

        // cut the positive side of the source
        tjs_int64 cut;
        if((cut = sx + width - srcWidth) > 0)
            width -= cut;
        if((cut = sy + height - srcHeight) > 0)
            height -= cut;

        // destination completely outside
        if(dx + width <= 0 || dy + height <= 0 || dx >= dstWidth ||
           dy >= dstHeight)
            return true;

        // cut the negative side of the destination
        if(dx < 0) {
            width += dx;
            sx -= dx;
            dx = 0;
        }
        if(dy < 0) {
            height += dy;
            sy -= dy;
            dy = 0;
        }

        // cut the positive side of the destination
        if((cut = dx + width - dstWidth) > 0)
            width -= cut;
        if((cut = dy + height - dstHeight) > 0)
            height -= cut;

        return width <= 0 || height <= 0;
    }

    tjs_error ClipAlphaRect(tTJSVariant *, tjs_int count, tTJSVariant **args,
                            iTJSDispatch2 *object) {
        if(count < 7)
            return TJS_E_BADPARAMCOUNT;
        // Public coordinates are signed 32-bit; intermediates must not overflow
        // when a rectangle is far outside either image.
        const tjs_int64 dx = static_cast<tjs_int32>(args[0]->AsInteger());
        const tjs_int64 dy = static_cast<tjs_int32>(args[1]->AsInteger());
        const tjs_int64 sx = static_cast<tjs_int32>(args[3]->AsInteger());
        const tjs_int64 sy = static_cast<tjs_int32>(args[4]->AsInteger());
        const tjs_int64 width = static_cast<tjs_int32>(args[5]->AsInteger());
        const tjs_int64 height = static_cast<tjs_int32>(args[6]->AsInteger());
        if(width <= 0 || height <= 0)
            return TJS_E_INVALIDPARAM;
        const auto clear = count >= 8 && args[7]->Type() != tvtVoid
            ? args[7]->AsInteger()
            : -1;
        const bool hasClear = clear >= 0 && clear <= 255;
        auto *dest = RequireLayer(object, TJS_W("clipAlphaRect"));
        auto *src =
            RequireLayer(args[2]->AsObjectNoAddRef(), TJS_W("clipAlphaRect"));

        const tjs_int64 left = std::max<tjs_int64>(0, dest->GetClipLeft());
        const tjs_int64 top = std::max<tjs_int64>(0, dest->GetClipTop());
        const tjs_int64 right = std::min<tjs_int64>(
            dest->GetImageWidth(),
            static_cast<tjs_int64>(dest->GetClipLeft()) + dest->GetClipWidth());
        const tjs_int64 bottom = std::min<tjs_int64>(
            dest->GetImageHeight(),
            static_cast<tjs_int64>(dest->GetClipTop()) + dest->GetClipHeight());
        if(left >= right || top >= bottom)
            return TJS_S_OK;

        const auto x0 = std::max({ left, dx, dx - sx });
        const auto y0 = std::max({ top, dy, dy - sy });
        const auto x1 = std::min(
            { right, dx + width,
              dx + static_cast<tjs_int64>(src->GetImageWidth()) - sx });
        const auto y1 = std::min(
            { bottom, dy + height,
              dy + static_cast<tjs_int64>(src->GetImageHeight()) - sy });
        const bool overlaps = x0 < x1 && y0 < y1;
        if(!overlaps && !hasClear)
            return TJS_S_OK;

        // Snapshot the mask before requesting writable storage. This handles
        // overlapping self-copies and assignImages copy-on-write on both GPU
        // and software textures, without retaining an invalidated read pointer.
        std::vector<tjs_uint8> mask;
        if(overlaps) {
            mask.resize(static_cast<size_t>(x1 - x0) * (y1 - y0));
            const auto *pixels =
                static_cast<const tjs_uint8 *>(src->GetMainImagePixelBuffer());
            if(!pixels)
                TVPThrowExceptionMessage(
                    TJS_W("clipAlphaRect cannot read source image"));
            const auto pitch = src->GetMainImagePixelBufferPitch();
            size_t index = 0;
            for(auto y = y0; y < y1; ++y) {
                const auto *row = reinterpret_cast<const tjs_uint32 *>(
                    pixels + static_cast<ptrdiff_t>(sy + y - dy) * pitch);
                for(auto x = x0; x < x1; ++x)
                    mask[index++] = row[sx + x - dx] >> 24;
            }
        }

        tTVPMainImageWriteScope writeScope(
            dest,
            tTVPRect(0, 0, static_cast<tjs_int>(dest->GetImageWidth()),
                     static_cast<tjs_int>(dest->GetImageHeight())),
            true);
        auto *pixels = static_cast<tjs_uint8 *>(writeScope.Buffer);
        if(!pixels)
            TVPThrowExceptionMessage(
                TJS_W("clipAlphaRect cannot write destination image"));
        const auto pitch = dest->GetMainImagePixelBufferPitch();
        const bool additive = dest->GetType() == ltAddAlpha;
        const auto drawLeft = hasClear ? left : x0;
        const auto drawTop = hasClear ? top : y0;
        const auto drawRight = hasClear ? right : x1;
        const auto drawBottom = hasClear ? bottom : y1;
        for(auto y = drawTop; y < drawBottom; ++y) {
            auto *row = reinterpret_cast<tjs_uint32 *>(
                pixels + static_cast<ptrdiff_t>(y) * pitch);
            for(auto x = drawLeft; x < drawRight; ++x) {
                const bool inside =
                    overlaps && x >= x0 && x < x1 && y >= y0 && y < y1;
                const tjs_uint32 alpha = inside
                    ? mask[static_cast<size_t>(y - y0) * (x1 - x0) + x - x0]
                    : static_cast<tjs_uint32>(clear);
                const auto pixel = row[x];
                if(additive) {
                    // Premultiplied color must follow alpha, including clear.
                    tjs_uint32 value = 0;
                    for(int shift = 0; shift < 32; shift += 8)
                        value |= MultiplyAlpha((pixel >> shift) & 255, alpha)
                            << shift;
                    row[x] = value;
                } else {
                    const auto value =
                        inside ? MultiplyAlpha(pixel >> 24, alpha) : alpha;
                    row[x] = (pixel & 0xffffff) | (value << 24);
                }
            }
        }
        dest->Update(
            tTVPRect(static_cast<tjs_int>(drawLeft) + dest->GetImageLeft(),
                     static_cast<tjs_int>(drawTop) + dest->GetImageTop(),
                     static_cast<tjs_int>(drawRight) + dest->GetImageLeft(),
                     static_cast<tjs_int>(drawBottom) + dest->GetImageTop()));
        return TJS_S_OK;
    }

    tjs_error CopyRightBlueToLeftAlpha(tTJSVariant *, tjs_int, tTJSVariant **,
                                       iTJSDispatch2 *object) {
        auto *layer = RequireLayer(object, TJS_W("copyRightBlueToLeftAlpha"));
        tTVPMainImageWriteScope writeScope(
            layer,
            tTVPRect(0, 0, static_cast<tjs_int>(layer->GetImageWidth()),
                     static_cast<tjs_int>(layer->GetImageHeight())),
            true);
        auto *pixels = static_cast<tjs_uint8 *>(writeScope.Buffer);
        const auto pitch = layer->GetMainImagePixelBufferPitch();
        if(!pixels || pitch == 0)
            TVPThrowExceptionMessage(TJS_W(
                "copyRightBlueToLeftAlpha cannot access the layer image"));
        const auto width = static_cast<tjs_int>(layer->GetImageWidth());
        const auto height = static_cast<tjs_int>(layer->GetImageHeight());
        const tjs_int half = width / 2;
        if(half <= 0 || height <= 0)
            return TJS_S_OK;

        for(tjs_int y = 0; y < height; ++y) {
            const auto row = pixels + static_cast<ptrdiff_t>(y) * pitch;
            const auto *src = row + static_cast<ptrdiff_t>(half) * 4;
            auto *dest = row + 3;
            for(tjs_int x = 0; x < half; ++x)
                dest[x * 4] = src[x * 4];
        }

        UpdateImageRect(layer, ClipRegion{ 0, 0, half, height });
        return TJS_S_OK;
    }

    tjs_error CopyBottomBlueToTopAlpha(tTJSVariant *, tjs_int, tTJSVariant **,
                                       iTJSDispatch2 *object) {
        auto *layer = RequireLayer(object, TJS_W("copyBottomBlueToTopAlpha"));
        tTVPMainImageWriteScope writeScope(
            layer,
            tTVPRect(0, 0, static_cast<tjs_int>(layer->GetImageWidth()),
                     static_cast<tjs_int>(layer->GetImageHeight())),
            true);
        auto *pixels = static_cast<tjs_uint8 *>(writeScope.Buffer);
        const auto pitch = layer->GetMainImagePixelBufferPitch();
        if(!pixels || pitch == 0)
            TVPThrowExceptionMessage(TJS_W(
                "copyBottomBlueToTopAlpha cannot access the layer image"));
        const auto width = static_cast<tjs_int>(layer->GetImageWidth());
        const auto height = static_cast<tjs_int>(layer->GetImageHeight());
        const tjs_int half = height / 2;
        if(half <= 0 || width <= 0)
            return TJS_S_OK;

        for(tjs_int y = 0; y < half; ++y) {
            const auto *src = pixels + static_cast<ptrdiff_t>(y + half) * pitch;
            auto *dest = pixels + static_cast<ptrdiff_t>(y) * pitch + 3;
            for(tjs_int x = 0; x < width; ++x)
                dest[x * 4] = src[x * 4];
        }

        UpdateImageRect(layer, ClipRegion{ 0, 0, width, half });
        return TJS_S_OK;
    }

    tjs_error FillAlpha(tTJSVariant *, tjs_int, tTJSVariant **,
                        iTJSDispatch2 *object) {
        auto *layer = RequireLayer(object, TJS_W("fillAlpha"));
        tTVPMainImageWriteScope writeScope(
            layer,
            tTVPRect(0, 0, static_cast<tjs_int>(layer->GetImageWidth()),
                     static_cast<tjs_int>(layer->GetImageHeight())),
            true);
        auto *pixels = static_cast<tjs_uint8 *>(writeScope.Buffer);
        const auto pitch = layer->GetMainImagePixelBufferPitch();
        if(!pixels || pitch == 0)
            TVPThrowExceptionMessage(
                TJS_W("fillAlpha cannot access the layer image"));
        const auto region = GetClipRegion(layer);
        if(region.Empty())
            return TJS_S_OK;

        for(tjs_int y = region.top; y < region.bottom; ++y) {
            auto *alpha = pixels + static_cast<ptrdiff_t>(y) * pitch +
                region.left * 4 + 3;
            for(tjs_int x = region.left; x < region.right; ++x, alpha += 4)
                *alpha = 0xff;
        }

        UpdateImageRect(layer, region);
        return TJS_S_OK;
    }

    tjs_error CopyAlphaToProvince(tTJSVariant *, tjs_int count,
                                  tTJSVariant **args, iTJSDispatch2 *object) {
        const auto threshold = count > 0 && args[0]->Type() != tvtVoid
            ? static_cast<tjs_int32>(args[0]->AsInteger())
            : -1;
        const auto matched = count > 1 && args[1]->Type() != tvtVoid
            ? static_cast<tjs_int32>(args[1]->AsInteger())
            : 1;
        const auto otherwise = count > 2 && args[2]->Type() != tvtVoid
            ? static_cast<tjs_int32>(args[2]->AsInteger())
            : 0;

        auto *layer = RequireLayer(object, TJS_W("copyAlphaToProvince"));
        const auto *pixels =
            static_cast<const tjs_uint8 *>(layer->GetMainImagePixelBuffer());
        const auto pitch = layer->GetMainImagePixelBufferPitch();
        if(!pixels || pitch == 0)
            TVPThrowExceptionMessage(
                TJS_W("copyAlphaToProvince cannot read the layer image"));
        auto *province = static_cast<tjs_uint8 *>(
            layer->GetProvinceImagePixelBufferForWrite());
        const auto provincePitch = layer->GetProvinceImagePixelBufferPitch();
        if(!province || provincePitch == 0)
            TVPThrowExceptionMessage(
                TJS_W("copyAlphaToProvince cannot write the province image"));

        const auto region = GetClipRegion(layer);
        if(region.Empty())
            return TJS_S_OK;

        // threshold < 0 copies the alpha plane, 0..255 maps the alpha plane
        // through the matched / otherwise values, >= 256 fills otherwise.
        int mode = 0;
        if(threshold >= 0 && threshold < 256) {
            const bool enableMatched = matched >= 0 && matched < 256;
            const bool enableOtherwise = otherwise >= 0 && otherwise < 256;
            if(!enableMatched && !enableOtherwise)
                return TJS_S_OK;
            mode = (enableMatched && enableOtherwise) ? 1
                : enableMatched                       ? 3
                                                      : 4;
        } else if(threshold >= 256) {
            if(otherwise < 0 || otherwise >= 256)
                return TJS_S_OK;
            mode = 2;
        }
        const auto th = static_cast<unsigned char>(threshold);
        const auto on = static_cast<unsigned char>(matched);
        const auto off = static_cast<unsigned char>(otherwise);

        for(tjs_int y = region.top; y < region.bottom; ++y) {
            auto *dest = province + static_cast<ptrdiff_t>(y) * provincePitch +
                region.left;
            const auto *src = pixels + static_cast<ptrdiff_t>(y) * pitch +
                region.left * 4 + 3;
            const auto width = region.right - region.left;
            switch(mode) {
                case 0:
                    for(tjs_int x = 0; x < width; ++x, src += 4)
                        *dest++ = *src;
                    break;
                case 1:
                    for(tjs_int x = 0; x < width; ++x, src += 4)
                        *dest++ = *src >= th ? on : off;
                    break;
                case 2:
                    for(tjs_int x = 0; x < width; ++x, src += 4)
                        *dest++ = off;
                    break;
                case 3:
                    for(tjs_int x = 0; x < width; ++x, src += 4, ++dest)
                        if(*src >= th)
                            *dest = on;
                    break;
                default:
                    for(tjs_int x = 0; x < width; ++x, src += 4, ++dest)
                        if(*src < th)
                            *dest = off;
                    break;
            }
        }

        UpdateImageRect(layer, region);
        return TJS_S_OK;
    }

    tjs_error OverwrapRect(tTJSVariant *, tjs_int count, tTJSVariant **args,
                           iTJSDispatch2 *object) {
        if(count < 7)
            return TJS_E_BADPARAMCOUNT;
        const tjs_int64 dx = static_cast<tjs_int32>(args[0]->AsInteger());
        const tjs_int64 dy = static_cast<tjs_int32>(args[1]->AsInteger());
        tjs_int64 sx = static_cast<tjs_int32>(args[3]->AsInteger());
        tjs_int64 sy = static_cast<tjs_int32>(args[4]->AsInteger());
        tjs_int64 width = static_cast<tjs_int32>(args[5]->AsInteger());
        tjs_int64 height = static_cast<tjs_int32>(args[6]->AsInteger());
        tjs_int threshold = 1;
        if(count >= 8 && args[7]->Type() != tvtVoid) {
            const auto value = static_cast<tjs_int32>(args[7]->AsInteger());
            if(value >= 0 && value < 256)
                threshold = value;
        }
        if(width <= 0 || height <= 0)
            return TJS_E_INVALIDPARAM;

        auto *dest = RequireLayer(object, TJS_W("overwrapRect"));
        auto *src =
            RequireLayer(args[2]->AsObjectNoAddRef(), TJS_W("overwrapRect"));

        tTVPMainImageWriteScope writeScope(
            dest,
            tTVPRect(0, 0, static_cast<tjs_int>(dest->GetImageWidth()),
                     static_cast<tjs_int>(dest->GetImageHeight())),
            true);
        auto *destPixels = static_cast<tjs_uint8 *>(writeScope.Buffer);
        const auto destPitch = dest->GetMainImagePixelBufferPitch();
        const auto *srcPixels =
            static_cast<const tjs_uint8 *>(src->GetMainImagePixelBuffer());
        const auto srcPitch = src->GetMainImagePixelBufferPitch();
        if(!destPixels || destPitch == 0 || !srcPixels || srcPitch == 0)
            TVPThrowExceptionMessage(
                TJS_W("overwrapRect cannot access the layer images"));

        // The destination area is the clip region, as in the upstream plugin.
        const auto region = GetClipRegion(dest);
        if(region.Empty())
            return TJS_S_OK;
        tjs_int64 destX = dx - region.left;
        tjs_int64 destY = dy - region.top;
        if(CalcClipArea(destX, destY, region.right - region.left,
                        region.bottom - region.top, sx, sy,
                        static_cast<tjs_int64>(src->GetImageWidth()),
                        static_cast<tjs_int64>(src->GetImageHeight()), width,
                        height))
            return TJS_S_OK;

        for(tjs_int64 y = 0; y < height; ++y) {
            auto *destRow = destPixels +
                static_cast<ptrdiff_t>(destY + y) * destPitch +
                static_cast<ptrdiff_t>(destX) * 4;
            const auto *srcRow = srcPixels +
                static_cast<ptrdiff_t>(sy + y) * srcPitch +
                static_cast<ptrdiff_t>(sx) * 4;
            for(tjs_int64 x = 0; x < width; ++x, destRow += 4, srcRow += 4)
                if(srcRow[3] >= threshold)
                    *reinterpret_cast<tjs_uint32 *>(destRow) =
                        *reinterpret_cast<const tjs_uint32 *>(srcRow);
        }
        // The upstream plugin does not request a redraw here.
        return TJS_S_OK;
    }

    tjs_error FillByProvince(tTJSVariant *, tjs_int count, tTJSVariant **args,
                             iTJSDispatch2 *object) {
        if(count < 2)
            return TJS_E_BADPARAMCOUNT;
        const auto index = static_cast<tjs_uint8>(args[0]->AsInteger());
        const auto color = static_cast<tjs_uint32>(args[1]->AsInteger());

        auto *layer = RequireLayer(object, TJS_W("fillByProvince"));
        tTVPMainImageWriteScope writeScope(
            layer,
            tTVPRect(0, 0, static_cast<tjs_int>(layer->GetImageWidth()),
                     static_cast<tjs_int>(layer->GetImageHeight())),
            true);
        auto *pixels = static_cast<tjs_uint8 *>(writeScope.Buffer);
        const auto pitch = layer->GetMainImagePixelBufferPitch();
        const auto *province = static_cast<const tjs_uint8 *>(
            layer->GetProvinceImagePixelBuffer());
        const auto provincePitch = layer->GetProvinceImagePixelBufferPitch();
        if(!pixels || pitch == 0 || !province || provincePitch == 0)
            TVPThrowExceptionMessage(
                TJS_W("fillByProvince requires layer and province images"));

        const auto region = GetClipRegion(layer);
        if(region.Empty())
            return TJS_S_OK;

        for(tjs_int y = region.top; y < region.bottom; ++y) {
            auto *dest =
                pixels + static_cast<ptrdiff_t>(y) * pitch + region.left * 4;
            const auto *src = province +
                static_cast<ptrdiff_t>(y) * provincePitch + region.left;
            for(tjs_int x = region.left; x < region.right;
                ++x, dest += 4, ++src)
                if(*src == index)
                    *reinterpret_cast<tjs_uint32 *>(dest) = color;
        }

        UpdateImageRect(layer, region);
        return TJS_S_OK;
    }

    tjs_error FillToProvince(tTJSVariant *result, tjs_int count,
                             tTJSVariant **args, iTJSDispatch2 *object) {
        if(count < 2)
            return TJS_E_BADPARAMCOUNT;
        // Upstream tests "rcolor < 0" on an unsigned value, so its all-match
        // branch is unreachable; only the per-pixel color comparison remains.
        const auto color =
            static_cast<tjs_uint32>(args[0]->AsInteger()) & 0xffffff;
        const auto index = static_cast<tjs_uint8>(args[1]->AsInteger());
        const auto threshold = count > 2 && args[2]->Type() != tvtVoid
            ? static_cast<tjs_int32>(args[2]->AsInteger())
            : 64;

        auto *layer = RequireLayer(object, TJS_W("fillToProvince"));
        const auto *pixels =
            static_cast<const tjs_uint8 *>(layer->GetMainImagePixelBuffer());
        const auto pitch = layer->GetMainImagePixelBufferPitch();
        if(!pixels || pitch == 0)
            TVPThrowExceptionMessage(
                TJS_W("fillToProvince cannot read the layer image"));
        auto *province = static_cast<tjs_uint8 *>(
            layer->GetProvinceImagePixelBufferForWrite());
        const auto provincePitch = layer->GetProvinceImagePixelBufferPitch();
        if(!province || provincePitch == 0)
            TVPThrowExceptionMessage(
                TJS_W("fillToProvince cannot write the province image"));

        const auto region = GetClipRegion(layer);
        if(region.Empty())
            return TJS_S_OK;

        tjs_int minX = -1;
        tjs_int minY = -1;
        tjs_int maxX = -1;
        tjs_int maxY = -1;
        for(tjs_int y = region.top; y < region.bottom; ++y) {
            const auto *src = reinterpret_cast<const tjs_uint32 *>(
                pixels + static_cast<ptrdiff_t>(y) * pitch + region.left * 4);
            auto *dest = province + static_cast<ptrdiff_t>(y) * provincePitch +
                region.left;
            for(tjs_int x = region.left; x < region.right; ++x, ++dest, ++src) {
                if((*src & 0xffffff) != color ||
                   static_cast<tjs_int32>(*src >> 24) < threshold)
                    continue;
                *dest = index;
                if(minX < 0 || minX > x)
                    minX = x;
                if(minY < 0 || minY > y)
                    minY = y;
                if(maxX < 0 || maxX < x)
                    maxX = x;
                if(maxY < 0 || maxY < y)
                    maxY = y;
            }
        }

        if(result) {
            result->Clear();
            if(minX >= 0) {
                iTJSDispatch2 *array = TJSCreateArrayObject();
                if(array) {
                    tTJSVariant value;
                    value = static_cast<tjs_int64>(minX);
                    array->PropSetByNum(TJS_MEMBERENSURE, 0, &value, array);
                    value = static_cast<tjs_int64>(minY);
                    array->PropSetByNum(TJS_MEMBERENSURE, 1, &value, array);
                    value = static_cast<tjs_int64>(maxX - minX + 1);
                    array->PropSetByNum(TJS_MEMBERENSURE, 2, &value, array);
                    value = static_cast<tjs_int64>(maxY - minY + 1);
                    array->PropSetByNum(TJS_MEMBERENSURE, 3, &value, array);
                    tTJSVariant arrayValue(array, array);
                    array->Release();
                    *result = arrayValue;
                }
            }
        }

        UpdateImageRect(layer, region);
        return TJS_S_OK;
    }
} // namespace

NCB_ATTACH_FUNCTION(copyRightBlueToLeftAlpha, Layer, CopyRightBlueToLeftAlpha);
NCB_ATTACH_FUNCTION(copyBottomBlueToTopAlpha, Layer, CopyBottomBlueToTopAlpha);
NCB_ATTACH_FUNCTION(fillAlpha, Layer, FillAlpha);
NCB_ATTACH_FUNCTION(copyAlphaToProvince, Layer, CopyAlphaToProvince);
NCB_ATTACH_FUNCTION(clipAlphaRect, Layer, ClipAlphaRect);
NCB_ATTACH_FUNCTION(overwrapRect, Layer, OverwrapRect);
NCB_ATTACH_FUNCTION(fillByProvince, Layer, FillByProvince);
NCB_ATTACH_FUNCTION(fillToProvince, Layer, FillToProvince);
