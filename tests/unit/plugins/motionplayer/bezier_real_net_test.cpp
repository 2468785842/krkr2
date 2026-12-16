//
// Bezier patch regression against a real control net.
//
// The control net below is one "bp" mesh from the E-mote sample shipped in
// tests/unit/data/emote (decompiled to JSON, 308 such nets). Expected samples were
// computed independently from the Bernstein definition, so this test pins the
// port's indexing and parameterization to real data rather than a synthetic
// identity grid.
//
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "BezierPatch.h"

namespace {
    // 16 control points x 2 floats, row-major (u = row, v = column).
    const float kRealBp[32] = {
        -0.001f, 0.0f,   0.331f, 0.0f,   0.664f, 0.0f,   0.999f, 0.0f,
        0.0f,    0.333f, 0.319f, 0.333f, 0.651f, 0.333f, 1.0f,   0.333f,
        0.009f,  0.667f, 0.342f, 0.667f, 0.675f, 0.667f, 1.009f, 0.667f,
        0.01f,   1.002f, 0.343f, 1.002f, 0.677f, 1.002f, 1.01f,  1.002f,
    };

    struct Sample {
        float u;
        float v;
        double x;
        double y;
    };

    const Sample kExpected[] = {
        { 0.0f, 0.0f, -0.001, 0.0 },
        { 1.0f, 0.0f, 0.01, 1.002 },
        { 0.0f, 1.0f, 0.999, 0.0 },
        { 1.0f, 1.0f, 1.01, 1.002 },
        { 0.5f, 0.5f, 0.5, 0.50025 },
        { 0.25f, 0.75f, 0.746941, 0.249938 },
    };
}

TEST_CASE("real control net samples as expected", "[motionplayer][bezier]") {
    for(const auto &expected : kExpected) {
        double x = 0.0;
        double y = 0.0;
        motion::detail::evalBezierPatch(kRealBp, expected.u, expected.v, x, y);
        INFO("u=" << expected.u << " v=" << expected.v);
        CHECK(x == Catch::Approx(expected.x).margin(1e-4));
        CHECK(y == Catch::Approx(expected.y).margin(1e-4));
    }
}

TEST_CASE("real control net tessellates into a grid mesh",
          "[motionplayer][bezier]") {
    std::vector<motion::detail::MeshVertex2D> vertices;
    std::vector<std::uint16_t> indices;
    motion::detail::buildBezierGridMesh(
        4, 4,
        [](double u, double v, double &x, double &y) {
            motion::detail::evalBezierPatch(kRealBp, static_cast<float>(u),
                                            static_cast<float>(v), x, y);
        },
        vertices, indices);

    REQUIRE(vertices.size() == 25u);
    REQUIRE(indices.size() == 4u * 4u * 6u);

    // Corners of the tessellated grid reproduce the patch corners.
    CHECK(vertices.front().x == Catch::Approx(-0.001).margin(1e-4));
    CHECK(vertices.front().y == Catch::Approx(0.0).margin(1e-4));
    CHECK(vertices[24].x == Catch::Approx(1.01).margin(1e-4));
    CHECK(vertices[24].y == Catch::Approx(1.002).margin(1e-4));

    for(auto index : indices) {
        CHECK(index < vertices.size());
    }
}

// --- mesh/bp extraction -----------------------------------------------------
#include "RuntimeSupport.h"

namespace {
    using MeshDictionary = PSB::PSBDictionary;
    using MeshList = PSB::PSBList;

    std::shared_ptr<PSB::PSBNumber> meshNumber(double value) {
        return std::make_shared<PSB::PSBNumber>(
            BitConverter::toByteArray(value), PSB::PSBNumberType::Double);
    }

    std::shared_ptr<MeshDictionary> layerWithMesh(
        std::initializer_list<double> bpValues) {
        auto bp = std::make_shared<MeshList>(bpValues.size());
        for(double value : bpValues) {
            bp->push_back(meshNumber(value));
        }
        auto mesh = std::make_shared<MeshDictionary>();
        mesh->emplace("bp", bp);

        auto layer = std::make_shared<MeshDictionary>();
        layer->emplace("mesh", mesh);
        return layer;
    }
}

TEST_CASE("mesh control net is read from a layer", "[motionplayer][bezier]") {
    auto layer = layerWithMesh({ -0.001, 0.0, 0.331, 0.0, 0.664, 0.0, 0.999, 0.0,
                                 0.0, 0.333, 0.319, 0.333, 0.651, 0.333, 1.0, 0.333,
                                 0.009, 0.667, 0.342, 0.667, 0.675, 0.667, 1.009, 0.667,
                                 0.01, 1.002, 0.343, 1.002, 0.677, 1.002, 1.01, 1.002 });

    std::array<float, 32> net{};
    REQUIRE(motion::detail::readMeshControlNet(layer, net));
    CHECK(net[0] == Catch::Approx(-0.001f));
    CHECK(net[3] == Catch::Approx(0.0f));
    CHECK(net[30] == Catch::Approx(1.01f));
    CHECK(net[31] == Catch::Approx(1.002f));

    // The extracted net samples like the real fixture.
    double x = 0.0;
    double y = 0.0;
    motion::detail::evalBezierPatch(net.data(), 0.5f, 0.5f, x, y);
    CHECK(x == Catch::Approx(0.5).margin(1e-4));
    CHECK(y == Catch::Approx(0.50025).margin(1e-4));
}

TEST_CASE("layers without a usable net are rejected", "[motionplayer][bezier]") {
    std::array<float, 32> net{};

    CHECK_FALSE(motion::detail::readMeshControlNet(nullptr, net));

    auto plain = std::make_shared<MeshDictionary>();
    CHECK_FALSE(motion::detail::readMeshControlNet(plain, net));

    // Wrong length (hair bones also use "bp", with two points).
    auto shortNet = layerWithMesh({ 0.0, 64.0, 0.0, 112.0 });
    CHECK_FALSE(motion::detail::readMeshControlNet(shortNet, net));

    // Non-numeric entry.
    auto bp = std::make_shared<MeshList>(32);
    for(int i = 0; i < 32; ++i) {
        if(i == 5) {
            bp->push_back(std::make_shared<PSB::PSBString>("x"));
        } else {
            bp->push_back(meshNumber(0.0));
        }
    }
    auto mesh = std::make_shared<MeshDictionary>();
    mesh->emplace("bp", bp);
    auto layer = std::make_shared<MeshDictionary>();
    layer->emplace("mesh", mesh);
    CHECK_FALSE(motion::detail::readMeshControlNet(layer, net));
}

TEST_CASE("type-1 surface maps samples into local pixel space",
          "[motionplayer][bezier]") {
    // Same real net, mapped the way emotegeometry.h:174-189 does for a
    // type-1 surface: sample the patch, then scale by the layer size and
    // subtract the sprite origin.
    const double width = 256.0;
    const double height = 256.0;
    const double originX = 10.0;
    const double originY = 20.0;

    struct Expectation {
        double u;
        double v;
        double x;
        double y;
    };
    const Expectation expectations[] = {
        { 0.0, 0.0, -10.2560, -20.0000 },
        { 1.0, 0.0, -7.4400, 236.5120 },
        { 0.0, 1.0, 245.7440, -20.0000 },
        { 1.0, 1.0, 248.5600, 236.5120 },
        { 0.5, 0.5, 118.0000, 108.0640 },
    };

    for(const auto &expectation : expectations) {
        double x = 0.0;
        double y = 0.0;
        motion::detail::sampleDeformedMeshVertex(
            kRealBp, width, height, originX, originY, 0.0, 0.0, expectation.u,
            expectation.v, x, y);
        INFO("u=" << expectation.u << " v=" << expectation.v);
        CHECK(x == Catch::Approx(expectation.x).margin(1e-3));
        CHECK(y == Catch::Approx(expectation.y).margin(1e-3));
    }
}

TEST_CASE("deformed grid follows the control net", "[motionplayer][bezier]") {
    std::vector<float> grid;
    motion::detail::buildDeformedGrid(kRealBp, 256.0, 256.0, 10.0, 20.0, 0.0,
                                      0.0, 3, 3, grid);
    REQUIRE(grid.size() == 3u * 3u * 2u);

    // Corners and centre must match the single-sample mapping.
    double x = 0.0;
    double y = 0.0;
    motion::detail::sampleDeformedMeshVertex(kRealBp, 256.0, 256.0, 10.0, 20.0,
                                             0.0, 0.0, 0.0, 0.0, x, y);
    CHECK(grid[0] == Catch::Approx(x).margin(1e-3));
    CHECK(grid[1] == Catch::Approx(y).margin(1e-3));

    motion::detail::sampleDeformedMeshVertex(kRealBp, 256.0, 256.0, 10.0, 20.0,
                                             0.0, 0.0, 1.0, 1.0, x, y);
    CHECK(grid[16] == Catch::Approx(x).margin(1e-3));
    CHECK(grid[17] == Catch::Approx(y).margin(1e-3));

    motion::detail::sampleDeformedMeshVertex(kRealBp, 256.0, 256.0, 10.0, 20.0,
                                             0.0, 0.0, 0.5, 0.5, x, y);
    CHECK(grid[8] == Catch::Approx(x).margin(1e-3));
    CHECK(grid[9] == Catch::Approx(y).margin(1e-3));

    // The net is not an affine rect, so the middle row must not be a plain
    // linear interpolation of the top and bottom rows.
    const double middle = grid[8];
    const double linear = 0.5 * (grid[0] + grid[16]);
    CHECK(std::abs(middle - linear) > 1e-3);

    std::vector<float> empty;
    motion::detail::buildDeformedGrid(kRealBp, 256.0, 256.0, 10.0, 20.0, 0.0,
                                      0.0, 0, 3, empty);
    CHECK(empty.empty());
}
