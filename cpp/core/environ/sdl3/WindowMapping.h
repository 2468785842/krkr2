#pragma once

#include <algorithm>

// 图层 ↔ 窗口的坐标映射（纯函数，便于单测）。
//
// 空间说明，两者不能混用：
//   * 窗口尺寸：SDL 的鼠标/触摸/键盘事件坐标是**逻辑坐标（points）**，
//     对应 SDL_GetWindowSize；输入映射必须用这一套。
//   * 物理像素：swapchain、离屏截帧目标、letterbox 渲染都用像素，
//     对应 SDL_GetWindowSizeInPixels。Retina 2x 屏上两者差一倍。
//
// 曾经在输入映射里误用像素尺寸：layer 1280x720、窗口逻辑 1280x692（物理
// 2560x1384）时算出 scale=1.922、offX=49.8、offY=0，点击视觉中心 (640,346)
// 被映射到 layer (307,180)（正确是 (640,360)），表现为"点按钮没反应"。

namespace krkr::sdl {
    struct LayerMapping {
        float scale = 1.0f; // 图层 -> 窗口的等比缩放
        float offsetX = 0.0f; // 左右留边（逻辑坐标）
        float offsetY = 0.0f; // 上下留边（逻辑坐标）
    };

    struct PointF {
        float x = 0.0f;
        float y = 0.0f;
    };

    // 与 SDL_LOGICAL_PRESENTATION_LETTERBOX 一致：等比缩放后居中。
    inline LayerMapping ComputeLayerMapping(float windowWidth,
                                            float windowHeight,
                                            float layerWidth,
                                            float layerHeight) {
        LayerMapping mapping;
        // 退化尺寸返回 scale=0，映射函数据此给出 (0,0)，避免除零。
        mapping.scale = 0.0f;
        if(windowWidth <= 0.0f || windowHeight <= 0.0f || layerWidth <= 0.0f ||
           layerHeight <= 0.0f)
            return mapping;
        mapping.scale =
            std::min(windowWidth / layerWidth, windowHeight / layerHeight);
        mapping.offsetX = (windowWidth - layerWidth * mapping.scale) * 0.5f;
        mapping.offsetY = (windowHeight - layerHeight * mapping.scale) * 0.5f;
        return mapping;
    }

    // 窗口逻辑坐标 -> 图层坐标（输入的逆映射）。
    inline PointF MapWindowToLayer(float windowWidth, float windowHeight,
                                   float layerWidth, float layerHeight, float x,
                                   float y) {
        const auto mapping = ComputeLayerMapping(windowWidth, windowHeight,
                                                 layerWidth, layerHeight);
        if(mapping.scale <= 0.0f)
            return PointF{};
        return PointF{ (x - mapping.offsetX) / mapping.scale,
                       (y - mapping.offsetY) / mapping.scale };
    }

    // 图层坐标 -> 窗口逻辑坐标（光标 warp / IME 区域用）。
    inline PointF MapLayerToWindow(float windowWidth, float windowHeight,
                                   float layerWidth, float layerHeight, float x,
                                   float y) {
        const auto mapping = ComputeLayerMapping(windowWidth, windowHeight,
                                                 layerWidth, layerHeight);
        if(mapping.scale <= 0.0f)
            return PointF{};
        return PointF{ mapping.offsetX + x * mapping.scale,
                       mapping.offsetY + y * mapping.scale };
    }
} // namespace krkr::sdl
