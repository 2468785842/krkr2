#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace krkr::sdl {
    // 超分只处理真正放大的窗口内容区；等尺寸/缩小走原线性呈现。
    inline bool SuperResolutionApplies(int sourceWidth, int sourceHeight,
                                       int targetWidth, int targetHeight) {
        return sourceWidth > 0 && sourceHeight > 0 &&
            targetWidth > sourceWidth && targetHeight > sourceHeight;
    }

    // 返回当前帧到下一帧之间的插值相位；时间越界时钳制到 [0, 1]。
    inline float FrameInterpolationPhase(double time, double currentPts,
                                         double nextPts) {
        if(!std::isfinite(time) || !std::isfinite(currentPts) ||
           !std::isfinite(nextPts) || nextPts <= currentPts)
            return 0.0f;
        const double phase = (time - currentPts) / (nextPts - currentPts);
        if(!(phase > 0.0))
            return 0.0f;
        if(phase >= 1.0)
            return 1.0f;
        return static_cast<float>(phase);
    }

    // 8x8 的低分辨率亮度签名：新增帧时只做少量采样，用于检测硬切并放弃
    // 插值，避免两段无关画面混合出鬼影。
    inline constexpr int kVideoLumaSignatureSize = 8;
    using VideoLumaSignature =
        std::array<float, kVideoLumaSignatureSize * kVideoLumaSignatureSize>;

    inline void BuildVideoLumaSignature(const std::uint8_t *y, int width,
                                        int height, int stride,
                                        VideoLumaSignature &out) {
        out.fill(0.0f);
        if(!y || width <= 0 || height <= 0 || stride < width)
            return;
        const auto sample = [&](int x, int yPos) {
            x = std::clamp(x, 0, width - 1);
            yPos = std::clamp(yPos, 0, height - 1);
            return static_cast<float>(
                y[static_cast<std::size_t>(yPos) * stride + x]);
        };
        for(int gy = 0; gy < kVideoLumaSignatureSize; ++gy) {
            for(int gx = 0; gx < kVideoLumaSignatureSize; ++gx) {
                const int cx =
                    (gx * 2 + 1) * width / (kVideoLumaSignatureSize * 2);
                const int cy =
                    (gy * 2 + 1) * height / (kVideoLumaSignatureSize * 2);
                float sum = 0.0f;
                for(int dy = -1; dy <= 1; ++dy)
                    for(int dx = -1; dx <= 1; ++dx)
                        sum += sample(cx + dx, cy + dy);
                out[static_cast<std::size_t>(gy * kVideoLumaSignatureSize +
                                             gx)] = sum / 9.0f;
            }
        }
    }

    inline bool IsVideoSceneCut(const VideoLumaSignature &a,
                                const VideoLumaSignature &b,
                                float threshold = 40.0f) {
        float total = 0.0f;
        for(std::size_t i = 0; i < a.size(); ++i)
            total += std::fabs(a[i] - b[i]);
        return total / static_cast<float>(a.size()) > threshold;
    }
} // namespace krkr::sdl
