#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <random>
#include <vector>

#include "EmoteSurface.h"
#include "SurfaceSampleBatch.h"
#include "imageops/ImageOps.h"

TEST_CASE("batched surface samples preserve DFS paths anchors and corners",
          "[motionplayer][parallel][surface]") {
    using namespace motion::surface;
    SurfaceSampleBatch batch;
    std::vector<SurfaceEntry> chain;
    std::vector<std::array<float, 10>> expected;
    std::mt19937 random(1219);
    for(size_t i = 0; i < 500; ++i) {
        // Pop shared parents, skip clean nodes, and rebuild owner paths.
        size_t depth =
            chain.empty() || i % 47 == 0 ? 0 : random() % chain.size();
        chain.resize(depth);
        batch.trim(depth);
        do {
            auto &entry = chain.emplace_back();
            entry.type = chain.size() == 1 ? 3 : 1 + random() % 3;
            entry.width = 201;
            entry.height = 97;
            entry.originX = 99;
            entry.originY = 53;
            entry.currSx = 0.01f;
            entry.currSy = -0.0625f;
            entry.currZx = 1.5f;
            entry.currZy = 0.75f;
            entry.currCoordx = float(random() % 200) - 100.f;
            entry.currAngle = float(random() % 180) - 90.f;
            entry.currInheritMask = random() & 0x1F0;
            for(auto &p : entry.controlPts)
                p = float(random() % 128) / 128;
        } while(chain.size() < 2 || random() % 3 == 0);
        if(i % 7 == 0)
            continue;
        const bool anchor = i % 3 != 0;
        const bool rect = !anchor || i % 2;
        batch.add(i, chain, anchor, i + 9, rect);
        auto &out = expected.emplace_back();
        if(rect) {
            std::array<float, 8> corners{};
            buildRectCorners(chain, corners);
            std::copy(corners.begin(), corners.end(), out.begin() + 2);
        }
        if(anchor) {
            auto unit = chain;
            unit.front().currSx = unit.front().currSy = 0;
            unit.front().currZx = unit.front().currZy = 1;
            evaluateSurfaceChain(unit, 0.5f, 0.5f, out[0], out[1]);
        }
    }
    REQUIRE(batch.blocks() > 4);
    REQUIRE(batch.results().size() == expected.size());
    for(int repeat = 0; repeat < 4; ++repeat) {
        krkr::imageops::ForRanges(static_cast<int>(batch.blocks()), repeat + 1,
                                  [&](int first, int end) {
                                      for(int i = first; i < end; ++i)
                                          batch.evaluate(batch.blocks() - 1 -
                                                         i);
                                  });
        for(size_t i = 0; i < expected.size(); ++i) {
            const auto &result = batch.results()[i];
            REQUIRE(result.signature == result.node + 9);
            REQUIRE(std::memcmp(&result.x, expected[i].data(), sizeof(float)) ==
                    0);
            REQUIRE(std::memcmp(&result.y, expected[i].data() + 1,
                                sizeof(float)) == 0);
            REQUIRE(std::memcmp(result.corners.data(), expected[i].data() + 2,
                                8 * sizeof(float)) == 0);
        }
    }
}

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

TEST_CASE("nested patches preserve per-point masks across layout transforms",
          "[motionplayer][surface]") {
    // Adjacent patches need consecutive sums. Separated patches must use
    // the latest transformed points, including newly split offset points.
    const int root = GENERATE(1, 3);
    const int types[] = { root, 3, 1, 1, 3, 2, 1, 3, 3, 2 };
    const uint32_t masks[] = { 0u,    0x1F0u, 0x130u, 0x1E0u, 0x1F0u,
                               0x50u, 0x1F0u, 0x1C0u, 0x1F0u, 0xB0u };
    std::vector<SurfaceEntry> chain(std::size(types));
    for(size_t i = 0; i < chain.size(); ++i) {
        auto &entry = chain[i];
        entry.type = types[i];
        entry.currInheritMask = masks[i];
        entry.width = 160.0f;
        entry.height = 96.0f;
        entry.currAngle = 2.5f;
        entry.currZx = 0.97f;
        entry.currSy = 0.03f;
        entry.currCoordx = static_cast<float>(i) - 3.25f;
        entry.currCoordy = -1.75f;
        for(int p = 0; p < 16; ++p) {
            entry.controlPts[2 * p] = (p % 4) / 3.0f;
            entry.controlPts[2 * p + 1] = (p / 4) / 3.0f;
        }
        entry.controlPts[10] += 0.125f;
    }

    motion::surface::SurfaceChainEvaluator evaluator(chain);
    float us[16], vs[16], batch[32];
    for(int i = 0; i < 16; ++i) {
        us[i] = (i - 1) / 13.0f;
        vs[i] = (i % 5) / 4.0f;
    }
    evaluator.evaluateBatch<16>(us, vs, batch);
    for(int i = 0; i < 16; ++i) {
        CAPTURE(root, i);
        float rx, ry, x, y;
        referenceEvaluate(chain, us[i], vs[i], rx, ry);
        evaluator.evaluate(us[i], vs[i], x, y);
        CHECK(SameFloatBits(x, rx));
        CHECK(SameFloatBits(y, ry));
        CHECK(SameFloatBits(batch[2 * i], rx));
        CHECK(SameFloatBits(batch[2 * i + 1], ry));
    }
}

TEST_CASE("layout runs preserve signed zero and translation order",
          "[motionplayer][surface]") {
    const bool translated = GENERATE(false, true);
    CAPTURE(translated);
    std::vector<SurfaceEntry> chain(20);
    for(size_t i = 0; i < chain.size(); ++i) {
        chain[i].type = 3;
        // Tiny coordinates round away on the first translation. Folding the
        // whole run into a single zero offset would incorrectly retain them.
        const float dx = i < chain.size() / 2 ? -512.0f : 512.0f;
        chain[i].currCoordx = translated ? dx : -0.0f;
        chain[i].currCoordy = translated ? -dx : -0.0f;
    }
    const float us[] = { -0.0f, 0.0f, -0.0f, 1.0e-15f };
    const float vs[] = { 0.0f, -0.0f, -0.0f, -1.0e-15f };
    motion::surface::SurfaceChainEvaluator evaluator(chain);
    float batch[8];
    evaluator.evaluateBatch<4>(us, vs, batch);
    for(size_t i = 0; i < std::size(us); ++i) {
        CAPTURE(i);
        float x, y;
        referenceEvaluate(chain, us[i], vs[i], x, y);
        CHECK(SameFloatBits(batch[2 * i], x));
        CHECK(SameFloatBits(batch[2 * i + 1], y));
    }
}

TEST_CASE("identity shortcuts preserve non-finite matrix propagation",
          "[motionplayer][surface]") {
    std::vector<SurfaceEntry> chain(2);
    chain[0].type = chain[1].type = 3;
    const float inf = std::numeric_limits<float>::infinity();
    const float us[] = { inf, 0.25f, -inf, 0.5f };
    const float vs[] = { 0.0f, 0.5f, 0.75f, inf };
    motion::surface::SurfaceChainEvaluator evaluator(chain);
    float batch[8];
    evaluator.evaluateBatch<4>(us, vs, batch);
    for(size_t i = 0; i < std::size(us); ++i) {
        CAPTURE(i);
        float x, y;
        referenceEvaluate(chain, us[i], vs[i], x, y);
        if(std::isfinite(x) && std::isfinite(y)) {
            CHECK(SameFloatBits(batch[2 * i], x));
            CHECK(SameFloatBits(batch[2 * i + 1], y));
        } else {
            CHECK(std::isnan(batch[2 * i]));
            CHECK(std::isnan(batch[2 * i + 1]));
        }
    }
}

TEST_CASE(
    "surface translation batches keep partial masks and exceptional lanes",
    "[motionplayer][surface]") {
    std::vector<SurfaceEntry> chain(7);
    for(auto &stage : chain)
        stage.type = 3;
    chain[5].currInheritMask = 0x1D0u;
    chain[5].currCoordx = 1.125f;
    chain[4].currCoordy = -0.375f;
    chain[3].currInheritMask = 0x1E0u;
    chain[3].currCoordx = -0.875f;
    chain[2].currZx = 1.375f;
    chain[1].currAngle = 28.75f;
    chain[0].currCoordy = 1.25f;
    std::array<float, 16> u{}, v{};
    for(size_t i = 0; i < u.size(); ++i) {
        u[i] = static_cast<float>(i) / 15.0f;
        v[i] = 1.0f - u[i];
    }
    const int exceptional = GENERATE(-1, 0, 7, 14, 15);
    if(exceptional >= 0)
        v[exceptional] = std::numeric_limits<float>::infinity();
    float batch[32];
    motion::surface::SurfaceChainEvaluator(chain).evaluateBatch<16>(
        u.data(), v.data(), batch);
    for(size_t i = 0; i < u.size(); ++i) {
        CAPTURE(exceptional, i);
        float x, y;
        referenceEvaluate(chain, u[i], v[i], x, y);
        if(std::isnan(x))
            CHECK(std::isnan(batch[2 * i]));
        else
            CHECK(SameFloatBits(batch[2 * i], x));
        if(std::isnan(y))
            CHECK(std::isnan(batch[2 * i + 1]));
        else
            CHECK(SameFloatBits(batch[2 * i + 1], y));
    }
}

TEST_CASE("nested patches reuse only unchanged accumulated surface points",
          "[motionplayer][surface]") {
    std::vector<SurfaceEntry> chain(12);
    for(auto &entry : chain) {
        entry.type = 1;
        entry.width = 127.5f;
        entry.height = 84.75f;
        entry.originX = 34.0f;
        entry.originY = 17.5f;
        for(int i = 0; i < 16; ++i) {
            entry.controlPts[2 * i] = (i % 4) / 3.0f;
            entry.controlPts[2 * i + 1] = (i / 4) / 3.0f;
        }
        entry.controlPts[10] += 0.006f;
    }
    // Several consecutive patches prepend contributions to a shared sum.
    // Exercise a displacement, a split and an intervening linear transform.
    chain[8].currCoordx = -13.125f;
    chain[6].currInheritMask = 0x1D0u;
    chain[5].type = 3;
    chain[5].currCoordy = 2.25f;
    chain[4].currZx = 0.875f;
    chain[4].currAngle = 5.0f;
    std::vector<float> grid;
    motion::surface::buildSubdivMesh(chain, 10, grid);
    REQUIRE(grid.size() == 242);
    for(int i = 0; i < 121; ++i) {
        CAPTURE(i);
        float x, y;
        referenceEvaluate(chain, (i / 11) / 10.0f, (i % 11) / 10.0f, x, y);
        CHECK(SameFloatBits(grid[2 * i], x));
        CHECK(SameFloatBits(grid[2 * i + 1], y));
    }
}

TEST_CASE("patch pairs consume layout offsets before evaluating the outer grid",
          "[motionplayer][surface]") {
    const int layouts = GENERATE(0, 1, 2, 3, 9);
    std::vector<SurfaceEntry> chain(layouts + 2);
    for(auto *patch : { &chain.front(), &chain.back() }) {
        patch->type = 1;
        patch->width = 128.0f;
        patch->height = 64.0f;
        for(int p = 0; p < 16; ++p) {
            patch->controlPts[2 * p] = (p % 4) / 3.0f;
            patch->controlPts[2 * p + 1] = (p / 4) / 3.0f;
        }
        patch->controlPts[10] += 0.125f;
    }
    for(int i = 1; i <= layouts; ++i) {
        chain[i].type = 3;
        chain[i].currCoordx = 0.125f * i;
        chain[i].currCoordy = -0.375f;
    }
    // The outer patch uses 1 as the divisor for a zero dimension.
    if(layouts == 1)
        chain.front().width = 0.0f;
    if(layouts == 3)
        chain.front().height = -0.0f;
    if(layouts == 9) {
        // Two splits leave the geometry and each offset inheriting a
        // different subset of the later scale and rotation.
        chain[8].currInheritMask = 0x1D0u;
        chain[6].currInheritMask = 0x1E0u;
        chain[4].currZx = 1.125f;
        chain[4].currAngle = 6.25f;
    }
    // 25 vertices span a full batch, two four-lane tails and a scalar.
    std::vector<float> grid;
    motion::surface::buildSubdivMesh(chain, 4, grid);
    REQUIRE(grid.size() == 50);
    for(int i = 0; i < 25; ++i) {
        CAPTURE(layouts, i);
        float x, y;
        referenceEvaluate(chain, (i / 5) / 4.0f, (i % 5) / 4.0f, x, y);
        CHECK(SameFloatBits(grid[2 * i], x));
        CHECK(SameFloatBits(grid[2 * i + 1], y));
    }
}

TEST_CASE("grid batches preserve layout sums before intervening patches",
          "[motionplayer][surface]") {
    std::vector<SurfaceEntry> chain(27);
    for(auto &entry : chain) {
        entry.type = 3;
        entry.currCoordy = -0.0f;
    }
    for(int index : { 0, 9, 19 }) {
        auto &p = chain[index];
        p.type = 1;
        p.width = 61.5f;
        p.height = 23.25f;
        p.originX = 7.125f;
        p.originY = 3.375f;
        for(int i = 0; i < 16; ++i) {
            p.controlPts[2 * i] = (i % 4) / 3.0f;
            p.controlPts[2 * i + 1] = (i / 4) / 3.0f;
        }
        p.controlPts[10] += 0.0625f;
    }
    chain[23].currCoordx = 3.75f;
    chain[17].currInheritMask = 0x1D0u;
    chain[14].currCoordy = 1.5f;
    chain[13].currZx = 1.0625f;
    chain[7].currAngle = 9.25f;
    chain[4].currCoordx = -1.125f;
    // Reuse the same worker's scratch after a layout is changed and the
    // chain shortened. Each pass includes full batches and a scalar tail.
    for(int pass = 0; pass < 3; ++pass) {
        if(pass == 1) {
            chain[22].currCoordy = 2.625f;
            chain[4].currCoordx = 0;
        }
        if(pass == 2)
            chain.resize(20);
        std::vector<float> grid;
        motion::surface::buildSubdivMesh(chain, 8, grid);
        REQUIRE(grid.size() == 162);
        for(int i = 0; i < 81; ++i) {
            CAPTURE(pass, i);
            float x, y;
            referenceEvaluate(chain, (i / 9) / 8.0f, (i % 9) / 8.0f, x, y);
            CHECK(SameFloatBits(grid[2 * i], x));
            CHECK(SameFloatBits(grid[2 * i + 1], y));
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

TEST_CASE("ellipse hit vertices match the original center and perimeter",
          "[motionplayer][surface]") {
    std::mt19937 rng(0xC0DEu);
    std::vector<SurfaceEntry> chain;
    std::vector<float> points;
    for(int depth = 0; depth < 6; ++depth) {
        auto entry = randomEntry(rng, depth, true);
        entry.type = depth % 3 + 1;
        for(float &v : entry.controlPts)
            v = 0.5f + v / 128.0f;
        chain.push_back(entry);
        motion::surface::buildEllipse(chain, points);
        REQUIRE(points.size() == 2 * 65);
        for(int i = 0; i <= 64; ++i) {
            CAPTURE(depth, i);
            float u = 0.5f, v = 0.5f;
            if(i > 0) {
                const double angle = (i - 1) * 6.28318530718 / 64;
                u = static_cast<float>(0.5 + 0.5 * std::sin(angle));
                v = static_cast<float>(0.5 + 0.5 * std::cos(angle));
            }
            float x, y;
            referenceEvaluate(chain, u, v, x, y);
            CHECK(SameFloatBits(points[2 * i], x));
            CHECK(SameFloatBits(points[2 * i + 1], y));
        }
    }
}

TEST_CASE("split motion grid samples retain serial vertex bits",
          "[motionplayer][surface]") {
    using motion::surface::SurfaceChainEvaluator;
    std::mt19937 rng(34);
    std::vector<SurfaceEntry> input;
    for(int i = 0; i < 9; ++i)
        input.push_back(randomEntry(rng, i, true));
    for(int div : { 19, 20, 21, 24, 35, 254 }) {
        const int count = (div + 1) * (div + 1);
        std::vector<float> serial;
        SurfaceChainEvaluator(input).buildSubdivMesh(div, serial);
        REQUIRE(serial.size() == 2u * count);
        for(int parts : { 2, 3, 4 }) {
            std::vector<float> parallel(serial.size(), -1.0f);
            krkr::imageops::ForRanges(parts, parts, [&](int begin, int end) {
                for(int part = begin; part < end; ++part) {
                    const int first = count * part / parts / 16 * 16;
                    const int last = part + 1 == parts
                        ? count
                        : count * (part + 1) / parts / 16 * 16;
                    SurfaceChainEvaluator(input).sampleGrid(div, first, last,
                                                            parallel.data());
                }
            });
            CHECK(std::memcmp(parallel.data(), serial.data(),
                              serial.size() * sizeof(float)) == 0);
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
    using Program = std::shared_ptr<const krkr::mesh::Surface>;
    std::vector<Program> cold(count), afterGrid(count);
    for(int i = 0; i < count; ++i) {
        for(int depth = 0; depth <= i % 7; ++depth)
            inputs[i].push_back(randomEntry(rng, depth, i % 2 != 0));
        cold[i] = motion::surface::compileSurface(inputs[i]);
        motion::surface::buildSubdivMesh(inputs[i], 3 + i, expected[i]);
    }
    for(int limit : { 1, 2, 4 }) {
        for(auto &points : actual)
            points.clear();
        krkr::imageops::ForRanges(count, limit, [&](int begin, int end) {
            for(int i = begin; i < end; ++i) {
                motion::surface::SurfaceChainEvaluator evaluator(inputs[i]);
                evaluator.buildSubdivMesh(3 + i, actual[i]);
                afterGrid[i] = evaluator.compileSurface();
            }
        });
        for(int i = 0; i < count; ++i) {
            REQUIRE(actual[i].size() == expected[i].size());
            CHECK(std::memcmp(actual[i].data(), expected[i].data(),
                              actual[i].size() * sizeof(float)) == 0);
            REQUIRE(cold[i]);
            REQUIRE(afterGrid[i]);
            CHECK(afterGrid[i]->depth == cold[i]->depth);
            REQUIRE(afterGrid[i]->stages.size() == cold[i]->stages.size());
            CHECK(std::memcmp(afterGrid[i]->stages.data(),
                              cold[i]->stages.data(),
                              cold[i]->stages.size() * sizeof(double)) == 0);
        }
    }
}
