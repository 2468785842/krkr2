#pragma once

#include "ComplexRect.h"
#include <cmath>
#include <initializer_list>

namespace krkr::mesh {
    // Compare the authored triangle mesh against an evenly subsampled mesh
    // in target pixels. Both grids use the TR-BL diagonal. With an integer
    // stride the coarse triangles are unions of source triangles, so the
    // maximum displacement on each linear piece occurs at a source vertex.
    inline bool fitsMotionGrid(const tTVPPointD *points, int cols, int rows,
                               int stride) {
        constexpr double tolerance = 0.25;
        if(!points || cols < 5 || rows < 5 || cols > 255 || rows > 255 ||
           (stride != 2 && stride != 4) || cols - 1 < stride * 2 ||
           rows - 1 < stride * 2 || (cols - 1) % stride || (rows - 1) % stride)
            return false;
        const auto cross = [](tTVPPointD a, tTVPPointD b, tTVPPointD c) {
            return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        };
        const double orientation = cross(points[0], points[1], points[cols]);
        const auto sameWinding = [orientation](double area) {
            return std::isfinite(area) &&
                ((area > 0 && orientation > 0) ||
                 (area < 0 && orientation < 0));
        };
        const auto regular = [&](const tTVPPointD *p, int step) {
            const auto &a = p[0], &b = p[step], &c = p[step * cols],
                       &d = p[step * (cols + 1)];
            return sameWinding(cross(a, b, c)) && sameWinding(cross(b, d, c));
        };
        for(int y = 0; y + 1 < rows; ++y) {
            for(int x = 0; x + 1 < cols; ++x) {
                const auto *p = points + y * cols + x;
                if(!regular(p, 1))
                    return false;
                if(x % stride == 0 && y % stride == 0 && !regular(p, stride))
                    return false;
            }
        }
        for(int y = 0; y < rows; ++y) {
            for(int x = 0; x < cols; ++x) {
                const int i = x % stride, j = y % stride;
                if(i == 0 && j == 0)
                    continue;
                const auto *p = points + y * cols + x;
                // On the last row/column use the preceding coarse cell.
                const int dx = x == cols - 1 ? stride : i;
                const int dy = y == rows - 1 ? stride : j;
                const auto *base = p - dy * cols - dx;
                const auto &b = base[stride], &c = base[stride * cols];
                const bool upper = dx + dy <= stride;
                const auto &a = base[upper ? 0 : stride * (cols + 1)];
                const double u = double(upper ? dx : stride - dy) / stride;
                const double v = double(upper ? dy : stride - dx) / stride;
                const double ex =
                    a.x + (b.x - a.x) * u + (c.x - a.x) * v - p->x;
                const double ey =
                    a.y + (b.y - a.y) * u + (c.y - a.y) * v - p->y;
                if(!(ex * ex + ey * ey <= tolerance * tolerance))
                    return false;
            }
        }
        return true;
    }

    // Keep at least two cells per axis. Never mutate the full-resolution
    // positions used by bounds, masks, script queries and CPU fallback.
    inline int motionGridStride(const tTVPPointD *points, int cols, int rows) {
        for(int step : { 4, 2 }) {
            if(fitsMotionGrid(points, cols, rows, step))
                return step;
        }
        return 1;
    }
} // namespace krkr::mesh
