#pragma once

// 文字合成的路由与可观测性。
//
// 文字绘制的每一次混合都已经走 iTVPRenderManager::OperateRect（见
// LayerBitmapImpl.cpp 的 InternalBlendText），因此"上 GPU"的实质是硬件管理器
// 是否接管 ApplyColorMap 族算子。这里只放与接管判定有关、可以在不链接渲染核心的
// 情况下单测的纯逻辑，避免把判定条件散落在 call site 里。

namespace krkr::render {
    // 多色字形（Layer.drawGlyph 的 numcolor > 256）在 tTVPCharacterData 里是
    // 每像素 4 字节的 RGBA 数据，而 ApplyColorMap/RemoveOpacity 族软件算子按
    // 8 位灰度读源扫描线（apply_color_map_func_c 的 const tjs_uint8 *src）。
    // 两者对源排布的要求不同，这类字形只能用软件合成，不能让灰度算子接管后
    // 声称结果相同。
    inline bool GlyphNeedsSoftwareCompose(bool fullColored) {
        return fullColored;
    }

    // 回退计数：既给 KRKR2_GPU_STATS 的日志用，也让"静默失效"变成可判定的事实。
    // 打印节奏是首次命中一条、之后每 step 次一条，避免逐字形刷屏。
    struct TextFallbackCounter {
        long long count = 0;
        long long printed = 0;

        // 记一次回退；返回本次是否需要打印。
        bool Bump(long long step = 100) {
            ++count;
            if(printed == 0 || count - printed >= step) {
                printed = count;
                return true;
            }
            return false;
        }
    };
} // namespace krkr::render
