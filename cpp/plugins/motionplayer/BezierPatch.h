//
// Bicubic Bezier patch evaluation for motion meshes.
//
// Ported from the reference (out/upstream/krkrsdl3/plugins/emoteplayer/
// emotegeometry.h:49-72). A motion mesh with meshTransform=1 carries 16 control
// points per patch; the runtime samples the patch to build the drawn mesh.
//
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

namespace motion::detail {

    // Cubic Bernstein basis B0..B3.
    void bezierBasis(float t, float out[4]);

    // Samples one bicubic patch.
    // controlPts holds 16 control points × 2 floats (x, y), row-major, matching
    // the PSB "bp" frame layout.
    void evalBezierPatch(const float controlPts[32], float u, float v,
                         double &outX, double &outY);

    struct MeshVertex2D {
        double x = 0.0;
        double y = 0.0;
        // Texture coordinates, stored (v, u) as the reference does.
        double texV = 0.0;
        double texU = 0.0;
    };

    // Tessellates a surface into (divX + 1) × (divY + 1) vertices and two
    // triangles per quad. `sample` maps (u, v) to a point — the Bezier patch
    // sampler for meshTransform meshes, or the affine rect for plain layers.
    // Mirrors the reference grid/index order (emotegeometry.h:240-281).
    void buildBezierGridMesh(
        int divX, int divY,
        const std::function<void(double u, double v, double &x, double &y)>
            &sample,
        std::vector<MeshVertex2D> &outVertices,
        std::vector<std::uint16_t> &outIndices);

    // Two triangles covering the unit square (emotegeometry.h:283-307).
    void buildBezierRectMesh(
        const std::function<void(double u, double v, double &x, double &y)>
            &sample,
        std::vector<MeshVertex2D> &outVertices,
        std::vector<std::uint16_t> &outIndices);

    // Maps one tessellated (u, v) through a type-1 surface's control net and
    // into its local pixel space. Mirrors the reference evaluator's
    // emoteSurfaceEvaluator::evaluate step for surface.type == 1
    // (emotegeometry.h:174-189).
    void sampleDeformedMeshVertex(const float controlPts[32], double width,
                                  double height, double originX, double originY,
                                  double currOffsetX, double currOffsetY,
                                  double u, double v, double &outX,
                                  double &outY);

    // Fills a divX × divY control grid (row-major, interleaved x/y, matching
    // the geometry pass layout) from a PSB net.
    void buildDeformedGrid(const float controlPts[32], double width,
                           double height, double originX, double originY,
                           double currOffsetX, double currOffsetY, int divX,
                           int divY, std::vector<float> &out);

} // namespace motion::detail
