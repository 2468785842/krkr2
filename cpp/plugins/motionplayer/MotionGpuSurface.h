#pragma once

#include <cstdint>

class iTVPBaseBitmap;
class iTVPTexture2D;
class tTJSNI_BaseLayer;
struct tTVPRect;

namespace motion::gpu {
    // 与 gpu_motion_surface.comp 的操作编号一致。
    enum class SurfaceOp {
        Copy,
        CopyColor,
        Alpha,
        AlphaOnAlpha,
        AlphaOnAddAlpha,
        PsAdd,
        PsSub,
        PsMul,
        PsScreen
    };

    // 纹理接口要求矩形已裁剪且目标已写时分离。成功时已标记 GPU 修改，
    // Layer 的修改标志与更新通知由调用方按各自语义处理。
    bool Composite(iTVPTexture2D *dst, iTVPTexture2D *src,
                   const tTVPRect &dstRect, const tTVPRect &srcRect,
                   SurfaceOp op, int opacity = 255, bool linear = false,
                   bool holdAlpha = false);
    bool Clear(iTVPTexture2D *dst, const tTVPRect &rect, uint32_t rgba,
               bool holdAlpha = false);
    bool ClearAlpha(iTVPTexture2D *dst, const tTVPRect &rect);
    bool Mask(iTVPTexture2D *dst, iTVPTexture2D *src, const tTVPRect &dstRect,
              const tTVPRect &srcRect, int threshold, int flags,
              int stencilType);

    // Layer 接口包含裁剪、写时分离与一次 Update。返回 false 时交给原接口。
    bool ClearLayer(tTJSNI_BaseLayer &layer, const tTVPRect &rect,
                    uint32_t color);
    bool ResolveSurfaceOp(const tTJSNI_BaseLayer &layer, int mode,
                          SurfaceOp &op);
    bool OperateRect(tTJSNI_BaseLayer &layer, int dx, int dy,
                     iTVPBaseBitmap &src, const tTVPRect &srcRect, int mode,
                     int opacity);
} // namespace motion::gpu
