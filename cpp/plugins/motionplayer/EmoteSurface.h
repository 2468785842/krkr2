// Surface-chain evaluator ported from krkrsdl3
// plugins/emoteplayer/emotegeometry.h. Keeps the exact sdl3 evaluation order
// (renderMethod stack, per-node inheritMask, Bezier control nets, layout/icon
// surface coordinate mapping). 2D affine matrices replace glm; output stays in
// the player's local pixel space (the caller keeps the raw trans.y, no NDC Y
// flip).
#pragma once
#include "../../core/common/MotionMesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>
#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

namespace motion::surface {

    // A bilinear grid may be a trapezoid. In addition to the original
    // per-sample residual, bound the fourth corner AffineCopy omits.
    // Each measured corner contributes one tolerance to TL + BR - TR - BL.
    inline bool canUseAffineCopy(const std::vector<float> &grid, int div) {
        if(div < 1)
            return false;
        const size_t side = static_cast<size_t>(div) + 1;
        if(grid.size() != 2ull * side * side)
            return false;
        constexpr double tolerance = 0.02;
        const auto *tl = grid.data();
        const auto *tr = tl + 2 * (side - 1);
        const auto *bl = tl + 2 * side * div;
        const auto *br = bl + 2 * (side - 1);
        for(size_t k = 0; k < 2; ++k) {
            const double closure = double(tl[k]) - tr[k] + br[k] - bl[k];
            if(!(std::abs(closure) <= 4 * tolerance))
                return false;
        }
        for(size_t y = 0; y < side; ++y) {
            const double v = double(y) / div;
            for(size_t x = 0; x < side; ++x) {
                const double u = double(x) / div;
                for(size_t k = 0; k < 2; ++k) {
                    const double top = tl[k] + (tr[k] - tl[k]) * u;
                    const double bottom = bl[k] + (br[k] - bl[k]) * u;
                    const double value = top + (bottom - top) * v;
                    if(!(std::abs(grid[2 * (y * side + x) + k] - value) <=
                         tolerance))
                        return false;
                }
            }
        }
        return true;
    }

    struct SurfaceEntry {
        int type =
            0; // 1: bp mesh, 2: icon/blank surface, 3: layout/motion transform
        std::array<float, 32> controlPts{};
        float width = 0.0f;
        float height = 0.0f;
        float originX = 0.0f;
        float originY = 0.0f;
        float currCoordx = 0.0f;
        float currCoordy = 0.0f;
        float currCoordz = 0.0f;
        float currAngle = 0.0f;
        float currZx = 1.0f;
        float currZy = 1.0f;
        float currSx = 0.0f;
        float currSy = 0.0f;
        float currOx = 0.0f;
        float currOy = 0.0f;
        uint32_t currInheritMask = 0x20007FCu;
        int32_t transformOrder[4] = { 0, 1, 2, 3 };
        float opa = 1.0f;
    };

    struct SurfacePoint {
        double x = 0.0;
        double y = 0.0;
        uint32_t inheritMask = 0x1F0u;
    };

    inline void evalBezierSurface(const float *cp, float u, float v,
                                  float &outX, float &outY) {
        const float su = 1.0f - u;
        const float sv = 1.0f - v;
        const float bu[4] = { su * su * su, 3.0f * su * su * u,
                              3.0f * su * u * u, u * u * u };
        const float bv[4] = { sv * sv * sv, 3.0f * sv * sv * v,
                              3.0f * sv * v * v, v * v * v };
        float rx = 0.0f;
        float ry = 0.0f;
        for(int row = 0; row < 4; ++row) {
            for(int col = 0; col < 4; ++col) {
                const int idx = (row * 4 + col) * 2;
                const float basis = bu[row] * bv[col];
                rx += cp[idx] * basis;
                ry += cp[idx + 1] * basis;
            }
        }
        outX = rx;
        outY = ry;
    }

#if defined(__SSE2__) || defined(_M_X64)
    // Each lane owns one vertex. Keep the scalar basis and summation order.
    inline void evalBezierFour(const float *cp, float *us, float *vs) {
        const auto basis = [](__m128 t, __m128 *b) {
            const auto s = _mm_sub_ps(_mm_set1_ps(1.0f), t);
            const auto threeS = _mm_mul_ps(_mm_set1_ps(3.0f), s);
            b[0] = _mm_mul_ps(_mm_mul_ps(s, s), s);
            b[1] = _mm_mul_ps(_mm_mul_ps(threeS, s), t);
            b[2] = _mm_mul_ps(_mm_mul_ps(threeS, t), t);
            b[3] = _mm_mul_ps(_mm_mul_ps(t, t), t);
        };
        __m128 bu[4], bv[4];
        basis(_mm_loadu_ps(us), bu);
        basis(_mm_loadu_ps(vs), bv);
        auto x = _mm_setzero_ps(), y = _mm_setzero_ps();
        for(auto u : bu) {
            for(auto v : bv) {
                const auto w = _mm_mul_ps(u, v);
                x = _mm_add_ps(x, _mm_mul_ps(_mm_set1_ps(cp[0]), w));
                y = _mm_add_ps(y, _mm_mul_ps(_mm_set1_ps(cp[1]), w));
                cp += 2;
            }
        }
        _mm_storeu_ps(us, x);
        _mm_storeu_ps(vs, y);
    }
#endif

    // buildMotionLinear: apply angle/zoom/slant in transformOrder via
    // left-multiplication, filtered by inheritMask bits
    // 0x10/0x20/0x40/0x80/0x100.
    inline void buildMotionLinear(const SurfaceEntry &m, uint32_t inheritMask,
                                  double &a, double &b, double &c, double &d) {
        const float angle = (inheritMask & 0x10u) ? m.currAngle : 0.0f;
        const float zoomX = (inheritMask & 0x20u) ? m.currZx : 1.0f;
        const float zoomY = (inheritMask & 0x40u) ? m.currZy : 1.0f;
        const float slantX = (inheritMask & 0x80u) ? m.currSx : 0.0f;
        const float slantY = (inheritMask & 0x100u) ? m.currSy : 0.0f;
        a = 1.0;
        b = 0.0;
        c = 0.0;
        d = 1.0;
        for(int step = 0; step < 4; ++step) {
            const int op = m.transformOrder[step];
            if(op == 1 && angle != 0.0f) {
                const double rad =
                    static_cast<double>(angle) * 3.14159265358979323846 / 180.0;
                const double cs = std::cos(rad);
                const double sn = std::sin(rad);
                const double na = cs * a - sn * c;
                const double nb = cs * b - sn * d;
                const double nc = sn * a + cs * c;
                const double nd = sn * b + cs * d;
                a = na;
                b = nb;
                c = nc;
                d = nd;
            } else if(op == 2 && (zoomX != 1.0f || zoomY != 1.0f)) {
                a *= zoomX;
                b *= zoomX;
                c *= zoomY;
                d *= zoomY;
            } else if(op == 3 && (slantX != 0.0f || slantY != 0.0f)) {
                const double na = a + static_cast<double>(slantX) * c;
                const double nb = b + static_cast<double>(slantX) * d;
                const double nc = c + static_cast<double>(slantY) * a;
                const double nd = d + static_cast<double>(slantY) * b;
                a = na;
                b = nb;
                c = nc;
                d = nd;
            }
        }
    }

    struct SurfaceLinearMatrix {
        double a = 1.0;
        double b = 0.0;
        double c = 0.0;
        double d = 1.0;
    };

    // Evaluates many (u,v) samples against the same renderMethod chain. The
    // per-surface linear transforms depend only on the surface and inherit
    // mask, not on the grid coordinate: cache them across vertices and reuse
    // the points scratch across calls. One evaluator must finish before the
    // next one starts on the same thread (the scratch is intentionally shared
    // to keep steady-state mesh building allocation-free).
    class SurfaceChainEvaluator {
    public:
        explicit SurfaceChainEvaluator(const std::vector<SurfaceEntry> &chain) :
            chain_(chain.data()), count_(chain.size()) {
            auto &caches = Caches();
            // 深浅链交替时保留已分配的矩阵，仅清除本次会访问的有效位。
            if(caches.size() < count_)
                caches.resize(count_);
            for(size_t i = 0; i < count_; ++i)
                caches.data()[i].ready = 0;
        }

        void evaluate(float u, float v, float &outX, float &outY) const {
            float result[2];
            evaluateBatch<1>(&u, &v, result);
            outX = result[0];
            outY = result[1];
        }

        // All samples in a batch follow the same mask and point-stack changes.
        // Keep the scalar accumulation order inside each independent lane.
        template <size_t N>
        void evaluateBatch(const float *us, const float *vs,
                           float *dest) const {
            if(count_ == 0) {
                std::fill_n(dest, 2 * N, 0.0f);
                return;
            }
            struct Batch {
                std::array<double, N> x, y;
                uint32_t inheritMask;
            };
            thread_local std::vector<Batch> storage;
            if(storage.size() < count_ * 2 + 1)
                storage.resize(count_ * 2 + 1);
            auto *points = storage.data();
            auto *caches = Caches().data();
            size_t pointCount = 0;
            uint32_t geometryMask = 0x1F0u;
            std::array<double, N> transX{}, transY{};
            for(int i = static_cast<int>(count_) - 1; i >= 0; --i) {
                const SurfaceEntry &surface = chain_[static_cast<size_t>(i)];
                const bool innermost = i == static_cast<int>(count_) - 1;
                if(innermost || surface.type == 1) {
                    auto &point = points[pointCount++];
                    point.inheritMask = geometryMask;
                    std::array<float, N> xs, ys;
                    for(size_t lane = 0; lane < N; ++lane) {
                        xs[lane] = innermost
                            ? us[lane]
                            : static_cast<float>(
                                  (transY[lane] + surface.originY) /
                                  (surface.height != 0.0f ? surface.height
                                                          : 1.0f));
                        ys[lane] = innermost
                            ? vs[lane]
                            : static_cast<float>(
                                  (transX[lane] + surface.originX) /
                                  (surface.width != 0.0f ? surface.width
                                                         : 1.0f));
                    }
                    if(surface.type == 1) {
#if defined(__SSE2__) || defined(_M_X64)
                        if constexpr(N % 4 == 0) {
                            for(size_t k = 0; k < N; k += 4)
                                evalBezierFour(surface.controlPts.data(),
                                               xs.data() + k, ys.data() + k);
                        } else
#endif
                        {
                            for(size_t lane = 0; lane < N; ++lane)
                                evalBezierSurface(surface.controlPts.data(),
                                                  xs[lane], ys[lane], xs[lane],
                                                  ys[lane]);
                        }
                    } else if(surface.type != 3) {
                        xs.swap(ys);
                    }
                    for(size_t lane = 0; lane < N; ++lane) {
                        float bx = xs[lane], by = ys[lane];
                        if(surface.type != 3) {
                            bx = bx * surface.width - surface.originX -
                                surface.currOx;
                            by = by * surface.height - surface.originY -
                                surface.currOy;
                        }

                        point.x[lane] = static_cast<double>(bx) - transX[lane];
                        point.y[lane] = static_cast<double>(by) - transY[lane];
                    }
                }
                transX.fill(0.0);
                transY.fill(0.0);
                uint32_t previousMask = 0;
                const SurfaceLinearMatrix *matrix = nullptr;
                for(size_t pi = 0; pi < pointCount; ++pi) {
                    auto &point = points[pi];
                    const uint32_t mask =
                        (i == 0 || innermost) ? 0x1F0u : point.inheritMask;
                    if(pi == 0 || mask != previousMask) {
                        matrix = &linearFor(caches[i], surface, mask);
                        previousMask = mask;
                    }
                    for(size_t lane = 0; lane < N; ++lane) {
                        const double x = point.x[lane], y = point.y[lane];
                        const double ox = matrix->a * x + matrix->b * y;
                        const double oy = matrix->c * x + matrix->d * y;
                        point.x[lane] = ox;
                        point.y[lane] = oy;
                        transX[lane] += ox;
                        transY[lane] += oy;
                    }
                    point.inheritMask &= surface.currInheritMask;
                }
                const double posX = surface.currCoordx;
                const double posY = surface.currCoordy;
                auto &last = points[pointCount - 1];
                if(last.inheritMask == 0x1F0u) {
                    for(size_t lane = 0; lane < N; ++lane) {
                        last.x[lane] += posX;
                        last.y[lane] += posY;
                    }
                } else {
                    auto &offset = points[pointCount++];
                    offset.x.fill(posX);
                    offset.y.fill(posY);
                    offset.inheritMask = 0x1F0u;
                }
                for(size_t lane = 0; lane < N; ++lane) {
                    transX[lane] += posX;
                    transY[lane] += posY;
                }
                geometryMask &= surface.currInheritMask;
            }
            for(size_t lane = 0; lane < N; ++lane) {
                dest[2 * lane] = static_cast<float>(transX[lane]);
                dest[2 * lane + 1] = static_cast<float>(transY[lane]);
            }
        }

    private:
        struct MatrixCache {
            SurfaceLinearMatrix matrices[32];
            uint32_t ready = 0;
        };

        static std::vector<MatrixCache> &Caches() {
            thread_local std::vector<MatrixCache> caches;
            return caches;
        }

        static const SurfaceLinearMatrix &linearFor(MatrixCache &cache,
                                                    const SurfaceEntry &surface,
                                                    uint32_t mask) {
            const uint32_t key = (mask >> 4) & 0x1Fu;
            const uint32_t bit = 1u << key;
            if((cache.ready & bit) == 0) {
                auto &matrix = cache.matrices[key];
                buildMotionLinear(surface, key << 4, matrix.a, matrix.b,
                                  matrix.c, matrix.d);
                cache.ready |= bit;
            }
            return cache.matrices[key];
        }

        const SurfaceEntry *chain_;
        size_t count_;
    };

    inline void evaluateSurfaceChain(const std::vector<SurfaceEntry> &chain,
                                     float u, float v, float &outX,
                                     float &outY) {
        SurfaceChainEvaluator(chain).evaluate(u, v, outX, outY);
    }

    // sdl3 buildRectMesh corner UVs: {texX, texY} mapped to evaluator (u=texY,
    // v=texX). Our corner order is TL, TR, BR, BL.
    inline void buildRectCorners(const std::vector<SurfaceEntry> &chain,
                                 std::array<float, 8> &outCorners) {
        SurfaceChainEvaluator evaluator(chain);
        const float tex[4][2] = {
            { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f }
        };
        for(int ci = 0; ci < 4; ++ci) {
            float x = 0.0f, y = 0.0f;
            evaluator.evaluate(tex[ci][1], tex[ci][0], x, y);
            outCorners[static_cast<size_t>(ci) * 2] = x;
            outCorners[static_cast<size_t>(ci) * 2 + 1] = y;
        }
    }

    // sdl3 buildSubdivMesh: (div+1)^2 vertices. Grid column gx maps to texture
    // x; row gy to texture y. Returns vertex count per axis = div+1.
    inline void buildSubdivMesh(const std::vector<SurfaceEntry> &chain, int div,
                                std::vector<float> &outPoints) {
        SurfaceChainEvaluator evaluator(chain);
        div = std::clamp(div, 1, 254);
        const int n = div + 1;
        outPoints.resize(static_cast<size_t>(n) * n * 2u);
        float *dest = outPoints.data();
        std::array<float, 255> uv;
        for(int i = 0; i < n; ++i)
            uv[i] = static_cast<float>(i) / static_cast<float>(div);
        // Carry partial batches across rows, preserving row-major output.
        constexpr int batchSize = 16;
        float us[batchSize], vs[batchSize];
        int used = 0;
        for(int gy = 0; gy < n; ++gy) {
            for(int gx = 0; gx < n; ++gx) {
                us[used] = uv[gy];
                vs[used++] = uv[gx];
                if(used == batchSize) {
                    evaluator.evaluateBatch<batchSize>(us, vs, dest);
                    dest += 2 * batchSize;
                    used = 0;
                }
            }
        }
        int k = 0;
        for(; k + 4 <= used; k += 4) {
            evaluator.evaluateBatch<4>(us + k, vs + k, dest);
            dest += 8;
        }
        // A square has remainder zero or one modulo four.
        if(k < used)
            evaluator.evaluate(us[k], vs[k], dest[0], dest[1]);
    }

    // Encode the mask-dependent matrices once per chain. Each GPU lane then
    // evaluates one sample with the same point-stack order as evaluateBatch.
    inline std::shared_ptr<const krkr::mesh::Surface>
    compileSurface(const std::vector<SurfaceEntry> &chain) {
        using krkr::mesh::Surface;
        if(chain.empty() || chain.size() > Surface::maxDepth)
            return {};
        auto result = std::make_shared<Surface>();
        result->depth = static_cast<int>(chain.size());
        auto &out = result->stages;
        std::array<uint32_t, Surface::maxDepth * 2> masks{};
        size_t count = 0;
        uint32_t geometry = 0x1F0u;
        for(size_t i = chain.size(); i-- > 0;) {
            const auto &m = chain[i];
            const bool inner = i + 1 == chain.size();
            const bool push = inner || m.type == 1;
            if(push)
                masks[count++] = geometry;
            // Header, optional 4x4 patch, then one linear matrix per live
            // point.
            out.insert(out.end(),
                       { double(m.type), double(count), double(push), m.width,
                         m.height, m.originX, m.originY, m.currOx, m.currOy,
                         m.currCoordx, m.currCoordy });
            if(m.type == 1)
                out.insert(out.end(), m.controlPts.begin(), m.controlPts.end());
            for(size_t j = 0; j < count; ++j) {
                double a, b, c, d;
                buildMotionLinear(m, inner || i == 0 ? 0x1F0u : masks[j], a, b,
                                  c, d);
                out.insert(out.end(), { a, b, c, d });
                masks[j] &= m.currInheritMask;
            }
            bool split = masks[count - 1] != 0x1F0u;
            out.push_back(split);
            if(split)
                masks[count++] = 0x1F0u;
            geometry &= m.currInheritMask;
        }
        return result;
    }

} // namespace motion::surface
