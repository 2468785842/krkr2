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

namespace motion::sdl3 {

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

    inline void evaluateSurfaceChain(const std::vector<SurfaceEntry> &chain,
                                     float u, float v, float &outX,
                                     float &outY) {
        if(chain.empty()) {
            outX = 0.0f;
            outY = 0.0f;
            return;
        }
        std::vector<SurfacePoint> points;
        points.reserve(chain.size() + 1);
        uint32_t geometryMask = 0x1F0u;
        double transX = 0.0;
        double transY = 0.0;
        for(int i = static_cast<int>(chain.size()) - 1; i >= 0; --i) {
            const SurfaceEntry &surface = chain[static_cast<size_t>(i)];
            const bool innermost = i == static_cast<int>(chain.size()) - 1;
            if(innermost || surface.type == 1) {
                float bx = u;
                float by = v;
                if(surface.type != 3) {
                    const float lastU = innermost
                        ? u
                        : static_cast<float>(
                              (transY + surface.originY) /
                              (surface.height != 0.0f ? surface.height : 1.0f));
                    const float lastV = innermost
                        ? v
                        : static_cast<float>(
                              (transX + surface.originX) /
                              (surface.width != 0.0f ? surface.width : 1.0f));
                    if(surface.type == 1) {
                        evalBezierSurface(surface.controlPts.data(), lastU,
                                          lastV, bx, by);
                    } else {
                        bx = lastV;
                        by = lastU;
                    }
                    bx = bx * surface.width - surface.originX - surface.currOx;
                    by = by * surface.height - surface.originY - surface.currOy;
                }
                SurfacePoint point;
                point.x = static_cast<double>(bx) - transX;
                point.y = static_cast<double>(by) - transY;
                point.inheritMask = geometryMask;
                points.push_back(point);
            }
            transX = 0.0;
            transY = 0.0;
            uint32_t previousMask = 0;
            double mA = 1.0, mB = 0.0, mC = 0.0, mD = 1.0;
            for(auto &point : points) {
                const uint32_t mask =
                    (i == 0 || innermost) ? 0x1F0u : point.inheritMask;
                if(&point == &points.front() || mask != previousMask) {
                    buildMotionLinear(surface, mask, mA, mB, mC, mD);
                    previousMask = mask;
                }
                const double ox = mA * point.x + mB * point.y;
                const double oy = mC * point.x + mD * point.y;
                point.x = ox;
                point.y = oy;
                point.inheritMask &= surface.currInheritMask;
                transX += point.x;
                transY += point.y;
            }
            const double posX = surface.currCoordx;
            const double posY = surface.currCoordy;
            if(!points.empty() && points.back().inheritMask == 0x1F0u) {
                points.back().x += posX;
                points.back().y += posY;
            } else {
                points.push_back(SurfacePoint{ posX, posY, 0x1F0u });
            }
            transX += posX;
            transY += posY;
            geometryMask &= surface.currInheritMask;
        }
        outX = static_cast<float>(transX);
        outY = static_cast<float>(transY);
    }

    // sdl3 buildRectMesh corner UVs: {texX, texY} mapped to evaluator (u=texY,
    // v=texX). Our corner order is TL, TR, BR, BL.
    inline void buildRectCorners(const std::vector<SurfaceEntry> &chain,
                                 std::array<float, 8> &outCorners) {
        const float tex[4][2] = {
            { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f }
        };
        for(int ci = 0; ci < 4; ++ci) {
            float x = 0.0f, y = 0.0f;
            evaluateSurfaceChain(chain, tex[ci][1], tex[ci][0], x, y);
            outCorners[static_cast<size_t>(ci) * 2] = x;
            outCorners[static_cast<size_t>(ci) * 2 + 1] = y;
        }
    }

    // sdl3 buildSubdivMesh: (div+1)^2 vertices. Grid column gx maps to texture
    // x; row gy to texture y. Returns vertex count per axis = div+1.
    inline void buildSubdivMesh(const std::vector<SurfaceEntry> &chain, int div,
                                std::vector<float> &outPoints) {
        div = std::clamp(div, 1, 254);
        const int n = div + 1;
        outPoints.resize(static_cast<size_t>(n) * n * 2u);
        for(int gy = 0; gy <= div; ++gy) {
            const float ty = static_cast<float>(gy) / static_cast<float>(div);
            for(int gx = 0; gx <= div; ++gx) {
                const float tx =
                    static_cast<float>(gx) / static_cast<float>(div);
                float x = 0.0f, y = 0.0f;
                evaluateSurfaceChain(chain, ty, tx, x, y);
                const size_t o =
                    (static_cast<size_t>(gy) * n + static_cast<size_t>(gx)) *
                    2u;
                outPoints[o] = x;
                outPoints[o + 1] = y;
            }
        }
    }

} // namespace motion::sdl3
