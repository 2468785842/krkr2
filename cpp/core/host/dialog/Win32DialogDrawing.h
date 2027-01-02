#pragma once

#include "Win32DialogBackend.h"

#include <algorithm>
#include <cmath>

namespace krkr::dialog {
    // Shared by the native and TGUI hosts. The surface only contains the
    // drawing layer; the host supplies the control background and caption.
    inline DialogImage RasterizeDrawing(const DialogDrawItem &item, int width,
                                        int height) {
        constexpr int maxPixels = 4 * 1024 * 1024;
        if(item.commands.empty() || width <= 0 || height <= 0 ||
           width > maxPixels / height)
            return {};
        DialogImage out{ width, height, {} };
        out.rgba.resize(std::size_t(width) * height * 4);
        const auto row = [&](int y) {
            return out.rgba.data() + std::size_t(y) * width * 4;
        };
        const auto paint = [&](int left, int top, int right, int bottom,
                               int rgb) {
            left = std::max(left, 0);
            right = std::min(right, width);
            bottom = std::min(bottom, height);
            if(rgb < 0 || left >= right)
                return;
            for(int y = std::max(0, top); y < bottom; ++y) {
                auto *pixel = row(y) + left * 4;
                for(int x = left; x < right; ++x, pixel += 4) {
                    pixel[0] = std::uint8_t(rgb >> 16);
                    pixel[1] = std::uint8_t(rgb >> 8);
                    pixel[2] = std::uint8_t(rgb);
                    pixel[3] = 255;
                }
            }
        };
        for(const auto &cmd : item.commands) {
            using Kind = DialogDrawCommand::Kind;
            const int stroke = std::clamp(cmd.stroke, 1, 64);
            // Bound the input before arithmetic, even for calls from native
            // code.
            const auto coordinate = [](int v) {
                return std::clamp(v, -131072, 131072);
            };
            int x1 = coordinate(cmd.x1), y1 = coordinate(cmd.y1);
            int x2 = coordinate(cmd.x2), y2 = coordinate(cmd.y2);
            if(cmd.kind == Kind::Line) {
                if(cmd.color < 0)
                    continue;
                // Sample the major axis once per pixel. Clipping the iteration
                // range preserves the original slope and both end caps.
                const bool steep = std::abs(y2 - y1) > std::abs(x2 - x1);
                if(steep) {
                    std::swap(x1, y1);
                    std::swap(x2, y2);
                }
                if(x2 < x1) {
                    std::swap(x1, x2);
                    std::swap(y1, y2);
                }
                const int before = stroke / 2, after = stroke - before;
                const int end = std::min(x2 + after, steep ? height : width);
                for(int x = std::max(0, x1 - before); x < end; ++x) {
                    const double t = double(std::clamp(x, x1, x2) - x1) /
                        std::max(1, x2 - x1);
                    const int y = int(std::floor(y1 + (y2 - y1) * t + 0.5));
                    if(steep)
                        paint(y - before, x, y + after, x + 1, cmd.color);
                    else
                        paint(x, y - before, x + 1, y + after, cmd.color);
                }
                continue;
            }
            if(x2 <= x1 || y2 <= y1)
                continue;
            if(cmd.kind == Kind::Rect) {
                paint(x1, y1, x2, y2, cmd.fill);
                if(cmd.color < 0)
                    continue;
                paint(x1, y1, x2, std::min(y2, y1 + stroke), cmd.color);
                paint(x1, std::max(y1, y2 - stroke), x2, y2, cmd.color);
                paint(x1, y1, std::min(x2, x1 + stroke), y2, cmd.color);
                paint(std::max(x1, x2 - stroke), y1, x2, y2, cmd.color);
                continue;
            }
            if(!cmd.image)
                continue;
            const auto &image = *cmd.image;
            if(image.width <= 0 || image.height <= 0 ||
               image.width > maxPixels / image.height ||
               image.rgba.size() != std::size_t(image.width) * image.height * 4)
                continue;
            // Nearest-neighbor scaling uses the unclipped destination as
            // origin. Source-over keeps the output in straight RGBA.
            for(int y = std::max(0, y1); y < std::min(height, y2); ++y) {
                const auto sy = std::int64_t(y - y1) * image.height / (y2 - y1);
                for(int x = std::max(0, x1); x < std::min(width, x2); ++x) {
                    const auto sx =
                        std::int64_t(x - x1) * image.width / (x2 - x1);
                    const auto *src =
                        image.rgba.data() + (sy * image.width + sx) * 4;
                    if(!src[3])
                        continue;
                    auto *dst = row(y) + x * 4;
                    const unsigned front = src[3] * 255u;
                    const unsigned back = dst[3] * (255u - src[3]);
                    const unsigned sum = front + back;
                    for(int i = 0; i < 3; ++i)
                        dst[i] = std::uint8_t(
                            (src[i] * front + dst[i] * back + sum / 2) / sum);
                    dst[3] = std::uint8_t((sum + 127) / 255);
                }
            }
        }
        return out;
    }
} // namespace krkr::dialog
