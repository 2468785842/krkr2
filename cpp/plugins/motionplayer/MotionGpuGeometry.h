#pragma once

#include "ComplexRect.h"
#include "MotionGpuSurface.h"
#include <array>
#include <vector>

namespace motion::gpu {
    // 顺序为左上、右上、左下、右下。D3D 和 GLL 已有四点，不能重算第四点。
    using Quad = std::array<tTVPPointD, 4>;
    SurfaceOp BlendOp(int blendMode, SurfaceOp normal);
    bool DrawQuad(iTVPTexture2D *target, iTVPTexture2D *source,
                  const tTVPRect &clip, const Quad &points,
                  const tTVPRect &sourceRect, SurfaceOp op, int opacity,
                  bool linear, bool holdAlpha = false);
    bool AffineCopy(tTJSNI_BaseLayer &layer, iTVPBaseBitmap &source,
                    const tTVPPointD *points, const tTVPRect &sourceRect,
                    bool linear, bool clear);
    bool MeshCopy(tTJSNI_BaseLayer &layer, iTVPBaseBitmap &source,
                  const std::vector<tTVPPointD> &points, int cols, int rows,
                  const tTVPRect &sourceRect, bool linear, bool clear);
    bool OperateMesh(tTJSNI_BaseLayer &layer, iTVPBaseBitmap &source,
                     const std::vector<tTVPPointD> &points, int cols, int rows,
                     const tTVPRect &sourceRect, int mode, int opacity,
                     bool linear);
} // namespace motion::gpu
