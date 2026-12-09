//
// Camera-node offset math, aligned to retail emoteplayer.dll.
//
// Retail (0x1002B62B-0x1002B660) reads the camera node (nodeType=5) and the
// root node and computes:
//   dx = rootX - camX                         (0x1002B650..0x1002B658)
//   dy = (rootY + rootZ * zf) - (camY + camZ * zf)
//                                             (0x1002B62B..0x1002B64E)
// where zf is player+0x268. Both operands are the raw *accumulated* node
// fields (node+0x4D8/0x4E0/0x4E8). They are never pre-mixed with posZ*zf:
// PlayerUpdateGeometry.cpp:271-272 only builds a local `posY` for the vertex
// pass and does not write accumulated.posY, so passing accumulated.posY here
// adds the z term exactly once. Feeding an already z-adjusted Y would count it
// twice.
//
#pragma once

namespace motion::detail {
    inline double cameraOffsetDeltaX(double camX, double rootX) {
        return rootX - camX;
    }

    inline double cameraOffsetDeltaY(double camY, double camZ, double rootY,
                                     double rootZ, double zf) {
        return (rootY + rootZ * zf) - (camY + camZ * zf);
    }
} // namespace motion::detail
