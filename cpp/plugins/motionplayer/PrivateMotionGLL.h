#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "tjs.h"

class tTJSNI_BaseLayer;
class iTVPTexture2D;

namespace motion {

    class SeparateLayerAdaptor;

    struct PrivateMotionGLLPackedPoint {
        float x = 0.0f;
        float y = 0.0f;
    };

    struct PrivateMotionGLLRenderItemInput {
        std::int32_t opacity = 0;
        std::uint8_t stencilMaskRef = 0;
        std::uint8_t stencilWriteRef = 0;
        std::int32_t blendMode = 0;
        std::int32_t geometryType = 0;
        std::int32_t meshDivX = 0;
        std::int32_t meshDivY = 0;
        std::array<std::uint32_t, 4> packedColors{};
        std::array<std::int32_t, 4> sourceRect{};
        iTVPTexture2D *sourceTexture = nullptr;
        std::vector<PrivateMotionGLLPackedPoint> points;
    };

    iTJSDispatch2 *ensurePrivateMotionGLL(SeparateLayerAdaptor &sla,
                                          const tTJSVariant &ownerVariant,
                                          const tTJSVariant &targetLayerVariant,
                                          iTJSDispatch2 *targetLayerObject,
                                          int canvasWidth, int canvasHeight);

    tTJSNI_BaseLayer *resolvePrivateMotionGLLNative(iTJSDispatch2 *object);

    void clearPrivateMotionGLLRenderQueue(iTJSDispatch2 *object);
    void appendPrivateMotionGLLRenderItem(
        iTJSDispatch2 *object, const PrivateMotionGLLRenderItemInput &item);
    std::size_t privateMotionGLLRenderQueueSize(iTJSDispatch2 *object);

} // namespace motion
