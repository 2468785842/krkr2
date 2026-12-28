#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

#include "EmoteSurface.h"
#include "imageops/ImageOps.h"

TEST_CASE(
    "motion surface uses a three-corner affine fallback only for affine grids",
    "[motionplayer][surface]") {
    using motion::surface::canUseAffineCopy;
    std::vector<float> grid;
    for(int y = 0; y <= 2; ++y)
        for(int x = 0; x <= 2; ++x) {
            grid.push_back(50.f * x + 5.f * y);
            grid.push_back(50.f * y - 3.f * x);
        }
    REQUIRE(canUseAffineCopy(grid, 2));
    SECTION("a bilinear trapezoid needs its fourth corner") {
        for(int y = 0; y <= 2; ++y)
            for(int x = 0; x <= 2; ++x)
                grid[2 * (3 * y + x)] += 5.f * x * y;
        CHECK_FALSE(canUseAffineCopy(grid, 2));
    }
    SECTION("a subpixel corner residual still needs a flat interior") {
        for(int y = 0; y <= 2; ++y)
            for(int x = 0; x <= 2; ++x)
                grid[2 * (3 * y + x)] += 0.015f * x * y;
        CHECK(canUseAffineCopy(grid, 2));
        grid[8] += 0.03f;
        CHECK_FALSE(canUseAffineCopy(grid, 2));
    }
    SECTION("a curved interior can share all four corners") {
        grid[8] += 0.5f;
        CHECK_FALSE(canUseAffineCopy(grid, 2));
    }
    SECTION("incomplete or nonfinite inputs never select the shortcut") {
        grid[8] = std::numeric_limits<float>::quiet_NaN();
        CHECK_FALSE(canUseAffineCopy(grid, 2));
        grid.pop_back();
        CHECK_FALSE(canUseAffineCopy(grid, 2));
    }
}

namespace {
    using motion::surface::SurfaceEntry;
    using motion::surface::SurfacePoint;

    bool SameFloatBits(float a, float b) {
        std::uint32_t ab = 0, bb = 0;
        std::memcpy(&ab, &a, sizeof(ab));
        std::memcpy(&bb, &b, sizeof(bb));
        return ab == bb;
    }

    // Original per-sample implementation kept as the bit-exact oracle for the
    // cached evaluator. buildMotionLinear/evalBezierSurface are the shared
    // arithmetic; only the repeated matrix trigger and scratch lifetime change.
    void referenceEvaluate(const std::vector<SurfaceEntry> &chain, float u,
                           float v, float &outX, float &outY) {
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
                        motion::surface::evalBezierSurface(
                            surface.controlPts.data(), lastU, lastV, bx, by);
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
                    motion::surface::buildMotionLinear(surface, mask, mA, mB,
                                                       mC, mD);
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

    SurfaceEntry randomEntry(std::mt19937 &rng, int depth, bool partial) {
        std::uniform_real_distribution<float> real(-2.0f, 2.0f);
        std::uniform_int_distribution<int> typeDist(1, 3);
        std::uniform_int_distribution<int> bitDist(0, 1);
        SurfaceEntry entry;
        entry.type = typeDist(rng);
        for(float &point : entry.controlPts)
            point = real(rng) * 32.0f;
        entry.width = 32.0f + std::fabs(real(rng)) * 80.0f;
        entry.height = 32.0f + std::fabs(real(rng)) * 80.0f;
        entry.originX = real(rng) * 16.0f;
        entry.originY = real(rng) * 16.0f;
        entry.currCoordx = real(rng) * 40.0f;
        entry.currCoordy = real(rng) * 40.0f;
        entry.currCoordz = real(rng) * 8.0f;
        entry.currAngle = (depth % 2 == 0) ? real(rng) * 30.0f : 0.0f;
        entry.currZx = 0.75f + std::fabs(real(rng)) * 0.5f;
        entry.currZy = 0.75f + std::fabs(real(rng)) * 0.5f;
        entry.currSx = real(rng) * 0.2f;
        entry.currSy = real(rng) * 0.2f;
        entry.currOx = real(rng) * 4.0f;
        entry.currOy = real(rng) * 4.0f;
        uint32_t mask = 0x20007FCu;
        if(depth > 0) {
            mask = partial ? 0u : 0x1F0u;
            for(int bit = 4; bit <= 8; ++bit)
                if(bitDist(rng))
                    mask |= 1u << bit;
        }
        entry.currInheritMask = mask;
        for(int i = 0; i < 4; ++i)
            entry.transformOrder[i] = i;
        if(depth % 3 == 1) {
            entry.transformOrder[0] = 3;
            entry.transformOrder[1] = 1;
            entry.transformOrder[2] = 0;
            entry.transformOrder[3] = 2;
        }
        entry.opa = 0.5f + std::fabs(real(rng)) * 0.25f;
        return entry;
    }
} // namespace

TEST_CASE("cached surface evaluator matches the per-sample oracle",
          "[motionplayer][surface]") {
    const bool partial = GENERATE(false, true);
    CAPTURE(partial);
    std::mt19937 rng(0x5D13u);
    for(int depth = 1; depth <= 12; ++depth) {
        std::vector<SurfaceEntry> chain;
        for(int i = 0; i < depth; ++i)
            chain.push_back(randomEntry(rng, i, partial));
        motion::surface::SurfaceChainEvaluator evaluator(chain);
        for(int gy = 0; gy <= 8; ++gy) {
            for(int gx = 0; gx <= 8; ++gx) {
                const float u = static_cast<float>(gy) / 8.0f;
                const float v = static_cast<float>(gx) / 8.0f;
                float rx = 0.0f, ry = 0.0f;
                float ex = 0.0f, ey = 0.0f;
                float fx = 0.0f, fy = 0.0f;
                referenceEvaluate(chain, u, v, rx, ry);
                evaluator.evaluate(u, v, ex, ey);
                motion::surface::evaluateSurfaceChain(chain, u, v, fx, fy);
                INFO("depth=" << depth << " u=" << u << " v=" << v);
                CHECK(SameFloatBits(ex, rx));
                CHECK(SameFloatBits(ey, ry));
                CHECK(SameFloatBits(fx, rx));
                CHECK(SameFloatBits(fy, ry));
            }
        }
    }
}

TEST_CASE("cached subdiv and corner meshes stay bit-exact",
          "[motionplayer][surface]") {
    const bool partial = GENERATE(false, true);
    CAPTURE(partial);
    std::mt19937 rng(0xC0FFEEu);
    for(int depth = 1; depth <= 8; ++depth) {
        std::vector<SurfaceEntry> chain;
        for(int i = 0; i < depth; ++i)
            chain.push_back(randomEntry(rng, i, partial));
        for(int div : { 1, 2, 3, 4, 5, 6, 8, 15, 16 }) {
            std::vector<float> got;
            motion::surface::buildSubdivMesh(chain, div, got);
            const int n = div + 1;
            REQUIRE(got.size() == static_cast<size_t>(n * n * 2));
            size_t o = 0;
            for(int gy = 0; gy <= div; ++gy) {
                for(int gx = 0; gx <= div; ++gx) {
                    float rx = 0.0f, ry = 0.0f;
                    referenceEvaluate(
                        chain, static_cast<float>(gy) / static_cast<float>(div),
                        static_cast<float>(gx) / static_cast<float>(div), rx,
                        ry);
                    INFO("depth=" << depth << " div=" << div << " gx=" << gx
                                  << " gy=" << gy);
                    CHECK(SameFloatBits(got[o], rx));
                    CHECK(SameFloatBits(got[o + 1], ry));
                    o += 2;
                }
            }
        }
        std::array<float, 8> corners{};
        motion::surface::buildRectCorners(chain, corners);
        const float uv[4][2] = {
            { 0.0f, 0.0f }, { 0.0f, 1.0f }, { 1.0f, 1.0f }, { 1.0f, 0.0f }
        };
        for(int i = 0; i < 4; ++i) {
            float rx = 0.0f, ry = 0.0f;
            referenceEvaluate(chain, uv[i][0], uv[i][1], rx, ry);
            CHECK(SameFloatBits(corners[static_cast<size_t>(i) * 2], rx));
            CHECK(SameFloatBits(corners[static_cast<size_t>(i) * 2 + 1], ry));
        }
    }
}

TEST_CASE(
    "independent motion grids match serial output across range boundaries",
    "[motionplayer][surface]") {
    std::mt19937 rng(42);
    constexpr int count = 17;
    std::vector<std::vector<SurfaceEntry>> inputs(count);
    std::vector<std::vector<float>> expected(count), actual(count);
    for(int i = 0; i < count; ++i) {
        for(int depth = 0; depth <= i % 7; ++depth)
            inputs[i].push_back(randomEntry(rng, depth, i % 2 != 0));
        motion::surface::buildSubdivMesh(inputs[i], 3 + i, expected[i]);
    }
    for(int limit : { 1, 2, 4 }) {
        for(auto &points : actual)
            points.clear();
        krkr::imageops::ForRanges(count, limit, [&](int begin, int end) {
            for(int i = begin; i < end; ++i)
                motion::surface::buildSubdivMesh(inputs[i], 3 + i, actual[i]);
        });
        for(int i = 0; i < count; ++i) {
            REQUIRE(actual[i].size() == expected[i].size());
            CHECK(std::memcmp(actual[i].data(), expected[i].data(),
                              actual[i].size() * sizeof(float)) == 0);
        }
    }
}
