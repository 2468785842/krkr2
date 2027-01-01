#pragma once

#include "Win32DialogBackend.h"

#include <climits>
#include <cstring>
#include <utility>

namespace krkr::dialog {

    // Layer scanlines have the same RGBA byte order as the PNG writer and
    // the SDL host. A native DIB needs a swap only at the Win32 boundary.
    template <class Bitmap>
    bool CopyDialogImage(const Bitmap &source, bool opaque, DialogImage &out) {
        const auto w = source.GetWidth();
        const auto h = source.GetHeight();
        const auto bpp = source.GetBPP();
        if(!w || !h || w > INT_MAX || h > INT_MAX || (bpp != 32 && bpp != 8) ||
           w > out.rgba.max_size() / 4 / h)
            return false;
        const std::size_t rowBytes = static_cast<std::size_t>(w) * 4;
        const std::int64_t pitch = source.GetPitchBytes();
        if(static_cast<std::size_t>(pitch < 0 ? -pitch : pitch) <
           (bpp == 32 ? rowBytes : w))
            return false;

        DialogImage image;
        image.width = static_cast<int>(w);
        image.height = static_cast<int>(h);
        image.rgba.resize(rowBytes * h);
        for(unsigned y = 0; y < h; ++y) {
            const auto *src =
                static_cast<const std::uint8_t *>(source.GetScanLine(y));
            if(!src)
                return false;
            auto *dst = image.rgba.data() + y * rowBytes;
            if(bpp == 32) {
                std::memcpy(dst, src, rowBytes);
                if(opaque) {
                    for(std::size_t i = 3; i < rowBytes; i += 4)
                        dst[i] = 255;
                }
            } else {
                for(unsigned x = 0; x < w; ++x, dst += 4) {
                    dst[0] = dst[1] = dst[2] = src[x];
                    dst[3] = 255;
                }
            }
        }
        out = std::move(image);
        return true;
    }

} // namespace krkr::dialog
