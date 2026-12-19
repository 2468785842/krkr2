// Surface-chain evaluator ported from krkrsdl3
// plugins/emoteplayer/emotegeometry.h. Keeps the exact sdl3 evaluation order
// (renderMethod stack, per-node inheritMask, Bezier control nets, layout/icon
// surface coordinate mapping). 2D affine matrices replace glm; output stays in
// the player's local pixel space (the caller keeps the raw trans.y, no NDC Y
// flip).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace motion::surface {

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
            auto &storage = Points();
            const size_t pointCapacity = count_ * 2 + 1;
            if(storage.size() < pointCapacity)
                storage.resize(pointCapacity);
        }

        void evaluate(float u, float v, float &outX, float &outY) const {
            if(count_ == 0) {
                outX = 0.0f;
                outY = 0.0f;
                return;
            }
            auto *caches = Caches().data();
            SurfacePoint *points = Points().data();
            size_t pointCount = 0;
            uint32_t geometryMask = 0x1F0u;
            double transX = 0.0;
            double transY = 0.0;
            for(int i = static_cast<int>(count_) - 1; i >= 0; --i) {
                const SurfaceEntry &surface = chain_[static_cast<size_t>(i)];
                const bool innermost = i == static_cast<int>(count_) - 1;
                if(innermost || surface.type == 1) {
                    float bx = u;
                    float by = v;
                    if(surface.type != 3) {
                        const float lastU = innermost
                            ? u
                            : static_cast<float>((transY + surface.originY) /
                                                 (surface.height != 0.0f
                                                      ? surface.height
                                                      : 1.0f));
                        const float lastV = innermost
                            ? v
                            : static_cast<float>((transX + surface.originX) /
                                                 (surface.width != 0.0f
                                                      ? surface.width
                                                      : 1.0f));
                        if(surface.type == 1) {
                            evalBezierSurface(surface.controlPts.data(), lastU,
                                              lastV, bx, by);
                        } else {
                            bx = lastV;
                            by = lastU;
                        }
                        bx = bx * surface.width - surface.originX -
                            surface.currOx;
                        by = by * surface.height - surface.originY -
                            surface.currOy;
                    }
                    SurfacePoint point;
                    point.x = static_cast<double>(bx) - transX;
                    point.y = static_cast<double>(by) - transY;
                    point.inheritMask = geometryMask;
                    points[pointCount++] = point;
                }
                transX = 0.0;
                transY = 0.0;
                uint32_t previousMask = 0;
                const SurfaceLinearMatrix *matrix = nullptr;
                for(size_t pi = 0; pi < pointCount; ++pi) {
                    SurfacePoint &point = points[pi];
                    const uint32_t mask =
                        (i == 0 || innermost) ? 0x1F0u : point.inheritMask;
                    if(pi == 0 || mask != previousMask) {
                        matrix = &linearFor(caches[i], surface, mask);
                        previousMask = mask;
                    }
                    const double ox = matrix->a * point.x + matrix->b * point.y;
                    const double oy = matrix->c * point.x + matrix->d * point.y;
                    point.x = ox;
                    point.y = oy;
                    point.inheritMask &= surface.currInheritMask;
                    transX += point.x;
                    transY += point.y;
                }
                const double posX = surface.currCoordx;
                const double posY = surface.currCoordy;
                if(pointCount != 0 &&
                   points[pointCount - 1].inheritMask == 0x1F0u) {
                    points[pointCount - 1].x += posX;
                    points[pointCount - 1].y += posY;
                } else {
                    points[pointCount++] = SurfacePoint{ posX, posY, 0x1F0u };
                }
                transX += posX;
                transY += posY;
                geometryMask &= surface.currInheritMask;
            }
            outX = static_cast<float>(transX);
            outY = static_cast<float>(transY);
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

        static std::vector<SurfacePoint> &Points() {
            thread_local std::vector<SurfacePoint> points;
            return points;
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
        for(int gy = 0; gy <= div; ++gy) {
            const float ty = static_cast<float>(gy) / static_cast<float>(div);
            for(int gx = 0; gx <= div; ++gx) {
                const float tx =
                    static_cast<float>(gx) / static_cast<float>(div);
                evaluator.evaluate(ty, tx, dest[0], dest[1]);
                dest += 2;
            }
        }
    }

} // namespace motion::surface
