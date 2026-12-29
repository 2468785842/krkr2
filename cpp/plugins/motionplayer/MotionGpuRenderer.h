#pragma once

#include "SdlGpu.h"

namespace motion::gpu {
    using krkr::sdl::gpu::Device;
    using krkr::sdl::gpu::HybridTexture;
    using krkr::sdl::gpu::Texture;

    inline constexpr int MaxGridPoints = 512;
    // 密集折叠网格在顶点阶段计算 UV 时可能跨越采样边界。
    // 更长的轴保留计算着色器的逐点输出，两个入口使用同一条件。
    inline constexpr bool FitsDirectGrid(int cols, int rows) {
        return cols >= 2 && rows >= 2 && cols <= 24 && rows <= 24 &&
            cols * rows <= MaxGridPoints;
    }

    SDL_GPUTexture *GetBlendTable(Device &device);
    bool CanDrawGrid(Device &device);
    bool CanBatch(Device &device);

    bool DrawGrid(Device &device, Texture &dst, Texture &src,
                  const tTVPPointD *points, int cols, int rows, bool linear,
                  uint32_t clear);
    bool DeferGrid(HybridTexture &dst, HybridTexture &src,
                   const tTVPPointD *points, int cols, int rows, bool linear,
                   uint32_t clear);
    bool CutMask(Device &device, Texture &dst, Texture &src, int dstX, int dstY,
                 int srcX, int srcY, int width, int height);
    bool CutMask(iTVPTexture2D *dst, iTVPTexture2D *src,
                 const tTVPRect &dstRect, const tTVPRect &srcRect);
} // namespace motion::gpu
