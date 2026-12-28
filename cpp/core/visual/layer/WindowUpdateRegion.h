#pragma once

#include "ComplexRect.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace krkr::visual {

    // 只在竖条合并后仍有多块、且完整绘制包围盒的额外面积有限时
    // 才值得使用临时目标。最终写回仍逐块进行。
    inline bool IsDenseWindowUpdate(const tTVPComplexRect &region,
                                    const tTVPRect &window) {
        if(region.GetCount() < 6 || region.GetCount() > 64 ||
           window.left != 0 || window.top != 0)
            return false;
        const auto &bounds = region.GetBound();
        if(!bounds.included_in(window))
            return false;
        const auto area = [](const tTVPRect &r) {
            return static_cast<std::uint64_t>(r.get_width()) * r.get_height();
        };
        std::uint64_t pixels = 0;
        auto it = region.GetIterator();
        while(it.Step())
            pixels += area(*it);
        return pixels * 4 >= area(bounds) * 3;
    }

    // 每个窗口更新矩形都会单独遍历图层树。动画的相邻部件反复更新后，
    // 同一片连续区域可能被切成许多小块。只改变分块，不能填平空隙。
    inline void CompactWindowUpdateRegion(tTVPComplexRect &region) {
        const auto count = region.GetCount();
        // 扫描每个竖条的开销至多为 O(n²)，超大离散区域沿用原分块。
        if(count < 2 || count > 512)
            return;

        std::vector<tTVPRect> rects;
        std::vector<tjs_int> edges;
        rects.reserve(count);
        edges.reserve(2 * count);
        auto it = region.GetIterator();
        while(it.Step()) {
            rects.push_back(*it);
            edges.push_back(it->left);
            edges.push_back(it->right);
        }
        std::sort(edges.begin(), edges.end());
        edges.erase(std::unique(edges.begin(), edges.end()), edges.end());

        // tTVPComplexRect 按 top、left 排列，竖条内的交集也按 top 排列。
        // 先纵向拼接，再将上下边完全相同的区间向右延伸。
        std::vector<tTVPRect> result;
        std::vector<size_t> previous, current;
        result.reserve(count);
        for(size_t x = 1; x < edges.size(); ++x) {
            const auto left = edges[x - 1], right = edges[x];
            size_t prev = 0;
            current.clear();
            auto emit = [&](const tTVPRect &span) {
                while(prev < previous.size() &&
                      result[previous[prev]].top < span.top)
                    ++prev;
                if(prev < previous.size()) {
                    auto &last = result[previous[prev]];
                    if(last.top == span.top && last.bottom == span.bottom) {
                        last.right = right;
                        current.push_back(previous[prev++]);
                        return;
                    }
                }
                current.push_back(result.size());
                result.push_back(span);
            };

            tTVPRect span(left, 0, right, 0);
            for(const auto &r : rects) {
                if(r.left >= right || r.right <= left)
                    continue;
                if(span.top == span.bottom || span.bottom != r.top) {
                    if(span.top != span.bottom)
                        emit(span);
                    span.top = r.top;
                }
                span.bottom = r.bottom;
            }
            if(span.top != span.bottom)
                emit(span);
            if(result.size() >= rects.size())
                return;
            previous.swap(current);
        }
        region.Clear();
        for(const auto &r : result)
            region.Or(r);
    }

} // namespace krkr::visual
