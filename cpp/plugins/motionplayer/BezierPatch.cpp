//
// Bicubic Bezier patch evaluation — see BezierPatch.h for provenance.
//
#include "BezierPatch.h"

namespace motion::detail {

    void bezierBasis(float t, float out[4]) {
        const float oneMinusT = 1.0f - t;
        out[0] = oneMinusT * oneMinusT * oneMinusT;
        out[1] = 3.0f * t * oneMinusT * oneMinusT;
        out[2] = 3.0f * t * t * oneMinusT;
        out[3] = t * t * t;
    }

    void evalBezierPatch(const float controlPts[32], float u, float v,
                         double &outX, double &outY) {
        float bu[4];
        float bv[4];
        bezierBasis(u, bu);
        bezierBasis(v, bv);

        float x = 0.0f;
        float y = 0.0f;
        for(int row = 0; row < 4; ++row) {
            for(int col = 0; col < 4; ++col) {
                const int index = (row * 4 + col) * 2;
                const float basis = bu[row] * bv[col];
                x += controlPts[index] * basis;
                y += controlPts[index + 1] * basis;
            }
        }
        outX = x;
        outY = y;
    }

    void buildBezierGridMesh(
        int divX, int divY,
        const std::function<void(double, double, double &, double &)> &sample,
        std::vector<MeshVertex2D> &outVertices,
        std::vector<std::uint16_t> &outIndices) {
        outVertices.clear();
        outIndices.clear();
        if(divX <= 0 || divY <= 0 || !sample) {
            return;
        }

        outVertices.reserve(static_cast<size_t>(divX + 1) * (divY + 1));
        for(int gy = 0; gy <= divY; ++gy) {
            const double v =
                static_cast<double>(gy) / static_cast<double>(divY);
            for(int gx = 0; gx <= divX; ++gx) {
                const double u =
                    static_cast<double>(gx) / static_cast<double>(divX);
                MeshVertex2D vertex;
                sample(u, v, vertex.x, vertex.y);
                vertex.texV = v;
                vertex.texU = u;
                outVertices.push_back(vertex);
            }
        }

        outIndices.reserve(static_cast<size_t>(divX) * divY * 6);
        for(int gy = 0; gy < divY; ++gy) {
            for(int gx = 0; gx < divX; ++gx) {
                const auto i0 =
                    static_cast<std::uint16_t>(gy * (divX + 1) + gx);
                const auto i1 = static_cast<std::uint16_t>(i0 + 1);
                const auto i2 =
                    static_cast<std::uint16_t>((gy + 1) * (divX + 1) + gx);
                const auto i3 = static_cast<std::uint16_t>(i2 + 1);
                outIndices.push_back(i0);
                outIndices.push_back(i1);
                outIndices.push_back(i2);
                outIndices.push_back(i1);
                outIndices.push_back(i3);
                outIndices.push_back(i2);
            }
        }
    }

    void sampleDeformedMeshVertex(const float controlPts[32], double width,
                                  double height, double originX, double originY,
                                  double currOffsetX, double currOffsetY,
                                  double u, double v, double &outX,
                                  double &outY) {
        double bx = 0.0;
        double by = 0.0;
        evalBezierPatch(controlPts, static_cast<float>(u),
                        static_cast<float>(v), bx, by);
        outX = bx * width - originX - currOffsetX;
        outY = by * height - originY - currOffsetY;
    }

    void buildDeformedGrid(const float controlPts[32], double width,
                           double height, double originX, double originY,
                           double currOffsetX, double currOffsetY, int divX,
                           int divY, std::vector<float> &out) {
        out.clear();
        if(divX <= 0 || divY <= 0 || !controlPts) {
            return;
        }
        out.resize(static_cast<size_t>(divX) * divY * 2);
        for(int gy = 0; gy < divY; ++gy) {
            const double v =
                divY > 1 ? static_cast<double>(gy) / (divY - 1) : 0.0;
            for(int gx = 0; gx < divX; ++gx) {
                const double u =
                    divX > 1 ? static_cast<double>(gx) / (divX - 1) : 0.0;
                double x = 0.0;
                double y = 0.0;
                sampleDeformedMeshVertex(controlPts, width, height, originX,
                                         originY, currOffsetX, currOffsetY, u,
                                         v, x, y);
                const size_t index = (static_cast<size_t>(gy) * divX + gx) * 2;
                out[index] = static_cast<float>(x);
                out[index + 1] = static_cast<float>(y);
            }
        }
    }

    void buildBezierRectMesh(
        const std::function<void(double, double, double &, double &)> &sample,
        std::vector<MeshVertex2D> &outVertices,
        std::vector<std::uint16_t> &outIndices) {
        outVertices.clear();
        outIndices.clear();
        if(!sample) {
            return;
        }

        static const double cornerUv[4][2] = {
            { 0.0, 0.0 }, { 1.0, 0.0 }, { 0.0, 1.0 }, { 1.0, 1.0 }
        };
        outVertices.reserve(4);
        for(const auto &uv : cornerUv) {
            MeshVertex2D vertex;
            sample(uv[0], uv[1], vertex.x, vertex.y);
            vertex.texV = uv[1];
            vertex.texU = uv[0];
            outVertices.push_back(vertex);
        }

        outIndices = { 0, 1, 2, 1, 3, 2 };
    }

} // namespace motion::detail
