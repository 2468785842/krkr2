#pragma once

#include <algorithm>
#include <cstdint>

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
    struct WindowArea {
        int x = 0, y = 0, w = 0, h = 0;
    };

    // SDL 安全区是窗口逻辑坐标。按目标尺寸分别换算四边，向内取整，
    // 避免非整数 DPI 下覆盖一列/行系统 UI；无有效区域时沿用整个目标。
    inline WindowArea SafePixelArea(int ww, int wh, WindowArea area, int pw,
                                    int ph) {
        if(pw <= 0 || ph <= 0)
            return {};
        const WindowArea full{ 0, 0, pw, ph };
        if(ww <= 0 || wh <= 0 || area.w <= 0 || area.h <= 0)
            return full;
        const auto edge = [](std::int64_t value, int window, int pixels,
                             bool roundUp) {
            value = std::clamp<std::int64_t>(value, 0, window);
            return static_cast<int>(
                (value * pixels + (roundUp ? window - 1 : 0)) / window);
        };
        const int x = edge(area.x, ww, pw, true);
        const int y = edge(area.y, wh, ph, true);
        const int right = edge(std::int64_t(area.x) + area.w, ww, pw, false);
        const int bottom = edge(std::int64_t(area.y) + area.h, wh, ph, false);
        if(right <= x || bottom <= y)
            return full;
        return { x, y, right - x, bottom - y };
    }

    struct PresentationLayout {
        WindowArea safe;
        WindowArea box;
        float scale;
    };

    // 呈现和离屏截帧共用相同的整数视口；留边只在安全区内计算一次。
    inline PresentationLayout FitLayer(WindowArea safe, int layerWidth,
                                       int layerHeight) {
        if(safe.w <= 0 || safe.h <= 0 || layerWidth <= 0 || layerHeight <= 0)
            return {};
        const float scale = std::min(static_cast<float>(safe.w) / layerWidth,
                                     static_cast<float>(safe.h) / layerHeight);
        const int w = std::max(1, static_cast<int>(layerWidth * scale));
        const int h = std::max(1, static_cast<int>(layerHeight * scale));
        return { safe,
                 { safe.x + (safe.w - w) / 2, safe.y + (safe.h - h) / 2, w, h },
                 scale };
    }

    struct LayerMapping {
        float scaleX = 0.0f, scaleY = 0.0f;
        float offsetX = 0.0f; // 左右留边（逻辑坐标）
        float offsetY = 0.0f; // 上下留边（逻辑坐标）
    };

    // 由取整后的物理视口反推逻辑输入区域，保留左右不对称的留边；
    // SDL 事件和 IME 仍使用逻辑坐标，不需要在事件入口转换为像素。
    inline LayerMapping PresentedMapping(WindowArea box, int ww, int wh, int pw,
                                         int ph, int layerWidth,
                                         int layerHeight) {
        if(ww <= 0 || wh <= 0 || pw <= 0 || ph <= 0 || layerWidth <= 0 ||
           layerHeight <= 0)
            return {};
        const float sx = static_cast<float>(ww) / pw;
        const float sy = static_cast<float>(wh) / ph;
        return { box.w * sx / layerWidth, box.h * sy / layerHeight, box.x * sx,
                 box.y * sy };
    }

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
        if(windowWidth <= 0.0f || windowHeight <= 0.0f || layerWidth <= 0.0f ||
           layerHeight <= 0.0f)
            return mapping;
        mapping.scaleX = mapping.scaleY =
            std::min(windowWidth / layerWidth, windowHeight / layerHeight);
        mapping.offsetX = (windowWidth - layerWidth * mapping.scaleX) * 0.5f;
        mapping.offsetY = (windowHeight - layerHeight * mapping.scaleY) * 0.5f;
        return mapping;
    }

    // 窗口逻辑坐标 -> 图层坐标（输入的逆映射）。
    inline PointF MapWindowToLayer(LayerMapping mapping, float x, float y) {
        if(mapping.scaleX <= 0.0f || mapping.scaleY <= 0.0f)
            return PointF{};
        return PointF{ (x - mapping.offsetX) / mapping.scaleX,
                       (y - mapping.offsetY) / mapping.scaleY };
    }

    // 图层坐标 -> 窗口逻辑坐标（光标 warp / IME 区域用）。
    inline PointF MapLayerToWindow(LayerMapping mapping, float x, float y) {
        if(mapping.scaleX <= 0.0f || mapping.scaleY <= 0.0f)
            return PointF{};
        return PointF{ mapping.offsetX + x * mapping.scaleX,
                       mapping.offsetY + y * mapping.scaleY };
    }

    inline PointF MapWindowToLayer(float windowWidth, float windowHeight,
                                   float layerWidth, float layerHeight, float x,
                                   float y) {
        return MapWindowToLayer(ComputeLayerMapping(windowWidth, windowHeight,
                                                    layerWidth, layerHeight),
                                x, y);
    }

    inline PointF MapLayerToWindow(float windowWidth, float windowHeight,
                                   float layerWidth, float layerHeight, float x,
                                   float y) {
        return MapLayerToWindow(ComputeLayerMapping(windowWidth, windowHeight,
                                                    layerWidth, layerHeight),
                                x, y);
    }
} // namespace krkr::sdl
