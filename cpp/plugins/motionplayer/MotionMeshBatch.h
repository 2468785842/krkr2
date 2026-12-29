#pragma once

#include "EnvSwitch.h"
#include "FrameDiagnostics.h"
#include "MotionGpuGeometry.h"
#include "RenderManager.h"

#include <array>
#include <cmath>
#include <vector>

namespace motion::internal::render_detail {
    inline bool meshBatchEnabled() {
        static const bool enabled =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_MESH_BATCH", true);
        return enabled;
    }

    struct MeshCell {
        tTVPPointD tl, tr, bl, br;
        double left, top, right, bottom;

        // Only the axis-aligned dispatch in TryRectTriangles is local to the
        // rectangle. A general warp samples and overwrites the whole clip.
        bool oneToOne(const tTVPRect &clip) const {
            return tl.y == tr.y && bl.y == br.y && tl.x == bl.x &&
                tr.x == br.x && tl.x >= clip.left && tl.y >= clip.top &&
                br.x <= clip.right && br.y <= clip.bottom && br.x > tl.x &&
                br.y > tl.y && br.x - tl.x == right - left &&
                br.y - tl.y == bottom - top &&
                std::trunc(br.x) - std::trunc(tl.x) == right - left &&
                std::trunc(br.y) - std::trunc(tl.y) == bottom - top;
        }

        // Call only for two compatible 1:1 rectangles, in draw order.
        bool merge(const MeshCell &next) {
            if(right == next.left && top == next.top && bottom == next.bottom &&
               tr.x == next.tl.x && tr.y == next.tl.y && br.y == next.bl.y) {
                tr = next.tr;
                br = next.br;
                right = next.right;
                return true;
            }
            if(bottom == next.top && left == next.left && right == next.right &&
               bl.y == next.tl.y && bl.x == next.tl.x && br.x == next.tr.x) {
                bl = next.bl;
                br = next.br;
                bottom = next.bottom;
                return true;
            }
            return false;
        }
    };

    // One instance per target, texture and method state. A clipped, scaled or
    // warped cell always flushes pending work before its original draw.
    struct MotionMeshBatch {
        MeshCell pending{};
        bool havePending = false;
        unsigned merged = 0;

        template <typename Emit>
        void flush(const Emit &emit) {
            if(havePending) {
                emit(pending);
                havePending = false;
            }
        }

        template <typename Emit>
        bool append(const std::vector<tTVPPointD> &points, int cols, int rows,
                    const tTVPRect &src, const tTVPRect &clip, bool allow,
                    const Emit &emit) {
            if(cols < 2 || rows < 2 ||
               points.size() / static_cast<size_t>(cols) <
                   static_cast<size_t>(rows)) {
                flush(emit);
                return false;
            }
            const double width = src.get_width(), height = src.get_height();
            for(int y = 0; y < rows - 1; ++y) {
                const double v0 = static_cast<double>(y) / (rows - 1);
                const double v1 = static_cast<double>(y + 1) / (rows - 1);
                for(int x = 0; x < cols - 1; ++x) {
                    const double u0 = static_cast<double>(x) / (cols - 1);
                    const double u1 = static_cast<double>(x + 1) / (cols - 1);
                    const size_t i = static_cast<size_t>(y) * cols + x;
                    MeshCell cell{ points[i],
                                   points[i + 1],
                                   points[i + cols],
                                   points[i + cols + 1],
                                   src.left + std::floor(width * u0),
                                   src.top + std::floor(height * v0),
                                   src.left + std::ceil(width * u1),
                                   src.top + std::ceil(height * v1) };
                    if(!allow || !cell.oneToOne(clip)) {
                        flush(emit);
                        emit(cell);
                    } else if(havePending && pending.merge(cell)) {
                        ++merged;
                    } else {
                        flush(emit);
                        pending = cell;
                        havePending = true;
                    }
                }
            }
            return true;
        }
    };

    template <typename Fallback>
    struct MotionMeshDraw {
        iTVPTexture2D *target;
        iTVPTexture2D *source;
        const tTVPRect &clip;
        gpu::SurfaceOp op;
        int opacity;
        bool linear;
        const Fallback &fallback;

        bool canMerge(const tTVPRect &src) const {
            return meshBatchEnabled() && target != source && src.left >= 0 &&
                src.top >= 0 &&
                src.right <= static_cast<int>(source->GetWidth()) &&
                src.bottom <= static_cast<int>(source->GetHeight()) &&
                clip.left >= 0 && clip.top >= 0 &&
                clip.right <= static_cast<int>(target->GetWidth()) &&
                clip.bottom <= static_cast<int>(target->GetHeight());
        }
        void operator()(const MeshCell &q) const {
            quad(
                { q.tl, q.tr, q.bl, q.br },
                tTVPRect(int(q.left), int(q.top), int(q.right), int(q.bottom)));
        }
        bool quad(const gpu::Quad &p, const tTVPRect &rect) const {
            if(gpu::DrawQuad(target, source, clip, p, rect, op, opacity,
                             linear))
                return true;
            // 模板等暂未接管的状态才创建引擎方法。按单元回退，防止重复合成。
            auto *method = fallback();
            if(!method)
                return false;
            const tTVPPointD dst[] = { p[0], p[1], p[2], p[1], p[2], p[3] };
            const double l = rect.left, t = rect.top, r = rect.right,
                         b = rect.bottom;
            const tTVPPointD uv[] = { { l, t }, { r, t }, { l, b },
                                      { r, t }, { l, b }, { r, b } };
            tRenderTexQuadArray::Element src[] = { tRenderTexQuadArray::Element(
                source, uv) };
            TVPGetRenderManager()->OperateTriangles(
                method, 2, target, target, clip, dst, tRenderTexQuadArray(src));
            return true;
        }
    };
} // namespace motion::internal::render_detail
