//
// Camera-node offset math, aligned to retail emoteplayer.dll
// 0x1002B62B-0x1002B660.
//
// Retail computes the plane offset of a camera node (nodeType=5) against the
// root node as
//     dx = rootX - camX
//     dy = (rootY + rootZ * zf) - (camY + camZ * zf)
// with zf = player+0x268. The local code used to scale posY and leave posZ
// unscaled, which only agreed at zf = 1. These cases pin the retail form, the
// divergence at other coefficients, and the "z term applies exactly once"
// property the caller relies on when passing raw accumulated.posY.
//
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "CameraOffset.h"

using Catch::Approx;
using motion::detail::cameraOffsetDeltaX;
using motion::detail::cameraOffsetDeltaY;

namespace {
    constexpr double camX = 100.0, camY = 200.0, camZ = 300.0;
    constexpr double rootX = 10.0, rootY = 20.0, rootZ = 30.0;

    // Historical local form: coefficient on Y, none on Z. Kept here only to
    // pin where the old implementation diverged.
    double oldDeltaY(double zf) {
        return (rootY * zf + rootZ) - (camY * zf + camZ);
    }
} // namespace

TEST_CASE("camera offset dy follows retail for zf 0/1/1.8",
          "[motionplayer][camera]") {
    CHECK(cameraOffsetDeltaX(camX, rootX) == Approx(rootX - camX));
    CHECK(cameraOffsetDeltaY(camY, camZ, rootY, rootZ, 0.0) == Approx(-180.0));
    CHECK(cameraOffsetDeltaY(camY, camZ, rootY, rootZ, 1.0) == Approx(-450.0));
    CHECK(cameraOffsetDeltaY(camY, camZ, rootY, rootZ, 1.8) == Approx(-666.0));
}

TEST_CASE("camera offset dy diverges from the old Y-scaled form",
          "[motionplayer][camera]") {
    // zf = 1 is the only point where both forms agree, which is why the defect
    // stayed hidden while the non-D3D EmotePlayer ran at 1.0.
    CHECK(cameraOffsetDeltaY(camY, camZ, rootY, rootZ, 1.0) ==
          Approx(oldDeltaY(1.0)));
    CHECK(cameraOffsetDeltaY(camY, camZ, rootY, rootZ, 0.0) !=
          Approx(oldDeltaY(0.0)));
    CHECK(cameraOffsetDeltaY(camY, camZ, rootY, rootZ, 1.8) !=
          Approx(oldDeltaY(1.8)));
}

TEST_CASE("camera offset applies the coefficient to z only, exactly once",
          "[motionplayer][camera]") {
    constexpr double zf = 1.8;
    const double base = cameraOffsetDeltaY(camY, camZ, rootY, rootZ, zf);
    // Root z moves dy by exactly zf * delta.
    CHECK(cameraOffsetDeltaY(camY, camZ, rootY, rootZ + 10.0, zf) ==
          Approx(base + 18.0));
    // Root y moves dy by exactly delta: no coefficient on Y.
    CHECK(cameraOffsetDeltaY(camY, camZ, rootY + 10.0, rootZ, zf) ==
          Approx(base + 10.0));
    // Camera z shifts dy by -zf * delta.
    CHECK(cameraOffsetDeltaY(camY, camZ + 5.0, rootY, rootZ, zf) ==
          Approx(base - 9.0));
    // A Y that already contains posZ*zf would count the z term twice: the
    // caller therefore passes the raw accumulated.posY.
    const double pollutedRootY = rootY + rootZ * zf;
    CHECK(cameraOffsetDeltaY(camY, camZ, pollutedRootY, rootZ, zf) ==
          Approx(base + rootZ * zf));
}
