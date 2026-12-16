//
// Bezier patch evaluation tests.
//
// Ported from emotegeometry.h:49-72 in the reference implementation. A mesh
// with meshTransform=1 samples a 4x4 control net; these cases pin the basis
// functions, the corner identity and the parameterization on a planar net.
//
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "BezierPatch.h"

using motion::detail::bezierBasis;
using motion::detail::evalBezierPatch;

namespace {
    // Control net on the plane z = 0 with control point (row, col) at
    // (row, col): a Bezier patch reproduces a plane exactly. The reference
    // indexes the first basis by row (u) and the second by col (v), so the
    // sampled point is x = 3u, y = 3v.
    void makePlanarNet(float controlPts[32]) {
        for(int row = 0; row < 4; ++row) {
            for(int col = 0; col < 4; ++col) {
                const int index = (row * 4 + col) * 2;
                controlPts[index] = static_cast<float>(row);
                controlPts[index + 1] = static_cast<float>(col);
            }
        }
    }
}

TEST_CASE("bezier basis partitions unity", "[motionplayer][bezier]") {
    for(float t : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f }) {
        float b[4];
        bezierBasis(t, b);
        CHECK(b[0] + b[1] + b[2] + b[3] == Catch::Approx(1.0f));
        CHECK(b[0] >= 0.0f);
        CHECK(b[3] >= 0.0f);
    }
    float b[4];
    bezierBasis(0.0f, b);
    CHECK(b[0] == Catch::Approx(1.0f));
    bezierBasis(1.0f, b);
    CHECK(b[3] == Catch::Approx(1.0f));
}

TEST_CASE("patch corners reproduce the control net corners",
          "[motionplayer][bezier]") {
    float cps[32];
    makePlanarNet(cps);

    double x = 0.0, y = 0.0;
    evalBezierPatch(cps, 0.0f, 0.0f, x, y);
    CHECK(x == Catch::Approx(0.0));
    CHECK(y == Catch::Approx(0.0));

    evalBezierPatch(cps, 1.0f, 0.0f, x, y);
    CHECK(x == Catch::Approx(3.0));
    CHECK(y == Catch::Approx(0.0));

    evalBezierPatch(cps, 0.0f, 1.0f, x, y);
    CHECK(x == Catch::Approx(0.0));
    CHECK(y == Catch::Approx(3.0));

    evalBezierPatch(cps, 1.0f, 1.0f, x, y);
    CHECK(x == Catch::Approx(3.0));
    CHECK(y == Catch::Approx(3.0));
}

TEST_CASE("planar control net samples linearly in u and v",
          "[motionplayer][bezier]") {
    float cps[32];
    makePlanarNet(cps);

    for(float u : { 0.25f, 0.5f, 0.75f }) {
        for(float v : { 0.25f, 0.5f, 0.75f }) {
            double x = 0.0, y = 0.0;
            evalBezierPatch(cps, u, v, x, y);
            CHECK(x == Catch::Approx(3.0 * u).margin(1e-5));
            CHECK(y == Catch::Approx(3.0 * v).margin(1e-5));
        }
    }
}

TEST_CASE("patch midpoint follows the control net centre",
          "[motionplayer][bezier]") {
    float cps[32];
    makePlanarNet(cps);
    // Move the four interior control points to offset the surface centre.
    cps[(1 * 4 + 1) * 2] = 10.0f;
    cps[(1 * 4 + 2) * 2] = 10.0f;
    cps[(2 * 4 + 1) * 2] = 10.0f;
    cps[(2 * 4 + 2) * 2] = 10.0f;

    double x = 0.0, y = 0.0;
    evalBezierPatch(cps, 0.5f, 0.5f, x, y);
    // The interior points carry 3/8 * 3/8 of the centre weight. Each moves from
    // its planar value (row) to 10, so the surface centre shifts by
    // sum(weight * (10 - row)) over the four interior points.
    const double w = 0.375 * 0.375;
    const double expected =
        1.5 + w * ((10.0 - 1.0) + (10.0 - 1.0) + (10.0 - 2.0) + (10.0 - 2.0));
    CHECK(x == Catch::Approx(expected).margin(1e-5));
}

TEST_CASE("grid mesh tessellates the unit square in reference order",
          "[motionplayer][bezier]") {
    std::vector<motion::detail::MeshVertex2D> verts;
    std::vector<std::uint16_t> indices;
    motion::detail::buildBezierGridMesh(
        2, 3, [](double u, double v, double &x, double &y) { x = u; y = v; },
        verts, indices);

    REQUIRE(verts.size() == 3u * 4u);
    REQUIRE(indices.size() == 2u * 3u * 6u);

    // Row-major: v outer, u inner; texture coordinates are stored (v, u).
    CHECK(verts[0].x == Catch::Approx(0.0));
    CHECK(verts[0].y == Catch::Approx(0.0));
    CHECK(verts[1].x == Catch::Approx(0.5));
    CHECK(verts[3].y == Catch::Approx(1.0 / 3.0));
    CHECK(verts[0].texU == Catch::Approx(0.0));
    CHECK(verts[3].texV == Catch::Approx(1.0 / 3.0));

    // First quad: 0-1-2 and 1-3-2 where 2 is the next row's first vertex.
    CHECK(indices[0] == 0);
    CHECK(indices[1] == 1);
    CHECK(indices[2] == 3);
    CHECK(indices[3] == 1);
    CHECK(indices[4] == 4);
    CHECK(indices[5] == 3);

    for(auto index : indices) {
        CHECK(index < verts.size());
    }
}

TEST_CASE("rect mesh is two triangles over the sampled corners",
          "[motionplayer][bezier]") {
    std::vector<motion::detail::MeshVertex2D> verts;
    std::vector<std::uint16_t> indices;
    motion::detail::buildBezierRectMesh(
        [](double u, double v, double &x, double &y) {
            x = 10.0 * u;
            y = 20.0 * v;
        },
        verts, indices);

    REQUIRE(verts.size() == 4);
    CHECK(verts[1].x == Catch::Approx(10.0));
    CHECK(verts[2].y == Catch::Approx(20.0));
    CHECK(indices == std::vector<std::uint16_t>{ 0, 1, 2, 1, 3, 2 });
}

TEST_CASE("grid mesh rejects empty subdivision", "[motionplayer][bezier]") {
    std::vector<motion::detail::MeshVertex2D> verts;
    std::vector<std::uint16_t> indices;
    motion::detail::buildBezierGridMesh(
        0, 4, [](double u, double v, double &x, double &y) { x = u; y = v; },
        verts, indices);
    CHECK(verts.empty());
    CHECK(indices.empty());
}
