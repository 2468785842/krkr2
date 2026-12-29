// PlayerUpdateGeometry.cpp — updateLayers geometry, visibility, camera, and
// shape phases Split from PlayerUpdateLayers.cpp for maintainability.
//
#include "Krkr2Profile.h"
#include "FrameDiagnostics.h"
#include "PlayerUpdateLayersInternal.h"
#include "CameraOffset.h"
#include "CharacterProjection.h"
#include "SurfaceSampleBatch.h"
#include "EnvSwitch.h"
#include "imageops/ImageOps.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <system_error>
#include <type_traits>
#include <xxhash.h>

namespace motion {
    namespace {
        // One prefix per surface, shared by anchors, hit shapes and grids.
        // SurfaceEntry is value-initialized. All fields before opa affect
        // geometry. Verify the packed layout before hashing its object bytes.
        std::uint64_t appendSurfaceKey(std::uint64_t seed,
                                       const surface::SurfaceEntry &entry) {
            using Entry = surface::SurfaceEntry;
            static_assert(std::is_standard_layout_v<Entry>);
            constexpr size_t bytes = offsetof(Entry, opa);
            static_assert(bytes ==
                          sizeof(int) + 46 * sizeof(float) + sizeof(uint32_t) +
                              4 * sizeof(int32_t));
            return XXH64(&entry, bytes, seed);
        }

        // Zero breaks continuity on hidden, interactive or non-icon frames.
        // This is separate from the exact surface signature: a held grid
        // must never be tagged with the newly evaluated curve.
        std::uint64_t visualIconKey(const detail::MotionNode &node,
                                    const std::string &src) {
            if((node.nodeType != 0 && node.nodeType != 11) ||
               node.renderTreeFlag200 || node.forceVisible ||
               !node.accumulated.visible || !node.accumulated.active ||
               !node.accumulated.opacity || node.tjsLayerObject ||
               node.groundCorrection || (node.stencilType & ~1) != 0 ||
               node.stencilCompositeMaskReferenced ||
               !node.surfaceMaskRefs.empty() || node.parameterizeIndex >= 0 ||
               node.timelineParameterOverride || node.flags ||
               node.interpolatedCache.src != src)
                return 0;
            const double rect[] = { node.clipW, node.clipH, node.originX,
                                    node.originY };
            const auto frame =
                static_cast<std::uint64_t>(node.activeSlot().frameIndex);
            const auto key = XXH64(src.data(), src.size(), frame);
            return XXH64(rect, sizeof(rect), key);
        }

        bool holdVisualMesh(detail::MotionNode &node,
                            const std::vector<surface::SurfaceEntry> &chain) {
            if(!node.surfaceMeshCacheActive ||
               node.surfaceMeshCachePoints.empty())
                return false;
            std::array<float, 8> corners;
            surface::buildRectCorners(chain, corners);
            // A large movement or a non-finite coordinate requires the full
            // grid. This only bounds corner drift, not interior deformation.
            for(size_t i = 0; i < corners.size(); ++i) {
                if(!(std::abs(corners[i] - node.surfaceMeshCacheVertices[i]) <=
                     2.0f))
                    return false;
            }
            std::copy(corners.begin(), corners.end(), node.vertices);
            return true;
        }
    } // namespace

    void Player::updateLayersPhase3_CameraConstraint() {
        auto &nodes = _runtime->nodes;
        // --- sub_6BC000: Camera constraint (nodeType=9) ---
        // Aligned to 0x6BC000..0x6BC4EC. Only when !isEmoteMode.
        // 9 cases at 0x6BC1B0..0x6BC358 based on flipX/flipY + constraintType
        // (node+2376).
        if(!_runtime->isEmoteMode && nodes.size() >= 2 &&
           _runtime->mayHaveNodeType(9)) {
            double offsetX = 0, offsetY = 0, offsetZ = 0;
            // Track which axes have constraints and their types
            bool hasMinX = false, hasMaxX = false, hasTrackX = false;
            bool hasMinY = false, hasMaxY = false, hasTrackY = false;
            bool hasMinZ = false, hasMaxZ = false, hasTrackZ = false;
            double minX = 3.4e38, maxX = -3.4e38, trackX = 0;
            double minY = 3.4e38, maxY = -3.4e38, trackY = 0;
            double minZ = 3.4e38, maxZ = -3.4e38, trackZ = 0;

            for(size_t ci = 1; ci < nodes.size(); ++ci) {
                auto &cn = nodes[ci];
                if(cn.nodeType != 9 || cn.activeSlot().done ||
                   !cn.accumulated.active)
                    continue;

                // Target node: root (node 0). Full impl would look up dtgt.
                const auto &target = nodes[0];

                // Compute constraintType with flip adjustment
                // (0x6BC1B0..0x6BC1FC)
                int ctype = cn.cameraConstraintType;
                if(cn.accumulated.flipX) {
                    if(ctype == 0)
                        ctype = 2;
                    else if(ctype == 2)
                        ctype = 0;
                }
                if(cn.accumulated.flipY) {
                    if(ctype == 3)
                        ctype = 5;
                    else if(ctype == 5)
                        ctype = 3;
                }

                // 9 cases (0x6BC224..0x6BC358)
                switch(ctype) {
                    case 0: { // X min constraint
                        double d =
                            target.accumulated.posX - cn.accumulated.posX;
                        if(d < 0 && d < minX) {
                            minX = d;
                            hasMinX = true;
                        }
                        break;
                    }
                    case 1: { // X direct track
                        trackX = target.accumulated.posX - cn.accumulated.posX;
                        hasTrackX = true;
                        break;
                    }
                    case 2: { // X max constraint
                        double d =
                            target.accumulated.posX - cn.accumulated.posX;
                        if(d > 0 && d > maxX) {
                            maxX = d;
                            hasMaxX = true;
                        }
                        break;
                    }
                    case 3: { // Y min constraint
                        double d =
                            target.accumulated.posY - cn.accumulated.posY;
                        if(d < 0 && d < minY) {
                            minY = d;
                            hasMinY = true;
                        }
                        break;
                    }
                    case 4: { // Y direct track
                        trackY = target.accumulated.posY - cn.accumulated.posY;
                        hasTrackY = true;
                        break;
                    }
                    case 5: { // Y max constraint
                        double d =
                            target.accumulated.posY - cn.accumulated.posY;
                        if(d > 0 && d > maxY) {
                            maxY = d;
                            hasMaxY = true;
                        }
                        break;
                    }
                    case 6: { // Z min constraint
                        double d =
                            target.accumulated.posZ - cn.accumulated.posZ;
                        if(d < 0 && d < minZ) {
                            minZ = d;
                            hasMinZ = true;
                        }
                        break;
                    }
                    case 7: { // Z direct track
                        trackZ = target.accumulated.posZ - cn.accumulated.posZ;
                        hasTrackZ = true;
                        break;
                    }
                    case 8: { // Z max constraint
                        double d =
                            target.accumulated.posZ - cn.accumulated.posZ;
                        if(d > 0 && d > maxZ) {
                            maxZ = d;
                            hasMaxZ = true;
                        }
                        break;
                    }
                    default:
                        break;
                }
            }
            // Resolve final offset per axis (0x6BC398..0x6BC410)
            // Priority: track > max > min > 0
            if(hasTrackX)
                offsetX = trackX;
            else if(hasMaxX)
                offsetX = maxX;
            else if(hasMinX)
                offsetX = minX;
            if(hasTrackY)
                offsetY = trackY;
            else if(hasMaxY)
                offsetY = maxY;
            else if(hasMinY)
                offsetY = minY;
            if(hasTrackZ)
                offsetZ = trackZ;
            else if(hasMaxZ)
                offsetZ = maxZ;
            else if(hasMinZ)
                offsetZ = minZ;

            // Apply offset to all nodes (0x6BC450..0x6BC4BC)
            if(offsetX != 0 || offsetY != 0 || offsetZ != 0) {
                for(size_t ci = 1; ci < nodes.size(); ++ci) {
                    nodes[ci].accumulated.posX += offsetX;
                    nodes[ci].accumulated.posY += offsetY;
                    nodes[ci].accumulated.posZ += offsetZ;
                }
            }
        }
    }

    void Player::updateLayersPhase3_VertexComputation() {
        auto &nodes = _runtime->nodes;
        const bool closureActive = _runtime->anchorClosureActive &&
            _runtime->anchorClosureMask.size() == nodes.size();
        // --- sub_6BC4F0: Vertex computation ---
        // Aligned to 0x6BC4F0. Full implementation matching decompilation.
        for(size_t vi = 1; vi < nodes.size(); ++vi) {
            if(closureActive && !_runtime->anchorClosureMask[vi]) {
                continue;
            }
            auto &vn = nodes[vi];
            const int parentIdx = vn.parentIndex >= 0 ? vn.parentIndex : 0;
            auto &parentNode = nodes[parentIdx];

            const bool wasSourceGeometryRefreshed = vn.sourceGeometryRefreshed;
            vn.sourceGeometryRefreshed = false;
            if(vn.hasSource && !wasSourceGeometryRefreshed) {
                refreshSourceGeometryFromSourceName(vn, _runtime->activeMotion,
                                                    vn.activeSlot().src);
            }

            // priorDraw flag from emoteEdit (0x6BC648..0x6BC6C4)
            // priorDraw from emoteEdit (0x6BC648..0x6BC6C4)
            if(vn.forceVisible && vn.emoteEditDict) {
                // sub_6636D4: read bool "priorDraw" from emoteEdit dict
                auto pdVal = (*vn.emoteEditDict)["priorDraw"];
                if(auto num = std::dynamic_pointer_cast<PSB::PSBNumber>(pdVal))
                    vn.priorDraw =
                        num->getValue<int>(); // keep raw int — bit flags
                                              // checked via (v12 & 5)
                else if(auto bl =
                            std::dynamic_pointer_cast<PSB::PSBBool>(pdVal))
                    vn.priorDraw = bl->value ? 1 : 0;
                else
                    vn.priorDraw = 0;
            } else {
                vn.priorDraw = 0; // 0x6BC67C
            }

            // Parent clip chain: node+1962/1963 flags (0x6BC6E4..0x6BC818)
            // node+1962 = has mesh data, node+1963 = mesh combine enabled
            // parentClipIndex propagated by sub_6BDCC0 carries the ancestor
            // chain Set mesh flags: hasMeshData when meshType!=0 and control
            // points exist; meshCombineEnabled when mesh is active for child
            // deformation. These flags gate the visibleAncestor conditional in
            // sub_6BE0C0 (label_18).
            vn.hasMeshData =
                (vn.meshType != 0 && !vn.meshControlPoints.empty());
            vn.meshCombineEnabled =
                (vn.hasMeshData && vn.meshType == 1 && (vn.meshFlags & 1) != 0);

            // Check visible (0x6BC700..0x6BC74C)
            if(!vn.accumulated.visible) {
                // Walk parent for mesh flag
                goto bc4f0_next;
            }

            // Propagate clip origin
            vn.clipOriginX = vn.interpolatedCache.ox;
            vn.clipOriginY = vn.interpolatedCache.oy;

            // nodeType 1/5 special position via parent mesh chain
            // (0x6BC828..0x6BC8D4) if ((1 << nodeType) & 0x22) != 0 → nodeType
            // 1 (shape) or 5 (camera)
            if(((1 << vn.nodeType) & 0x22) != 0) {
                double px = vn.accumulated.posX;
                double py = vn.accumulated.posY;
                // Walk parent clip chain, evaluate through each mesh
                // (0x6BC838..0x6BC8B0)
                int clipWalk = vn.parentClipIndex;
                while(clipWalk >= 0 &&
                      clipWalk < static_cast<int>(nodes.size())) {
                    auto &cn = nodes[clipWalk];
                    if(cn.meshBpControlPoints.size() >= 32) {
                        // Apply inverse matrix to get normalized coords
                        // (0x6BC858..0x6BC87C)
                        float tx = static_cast<float>(px) + cn.meshInvOffX;
                        float ty = static_cast<float>(py) + cn.meshInvOffY;
                        float ix = static_cast<float>(cn.meshInvM11 * tx +
                                                      cn.meshInvM12 * ty);
                        float iy = static_cast<float>(cn.meshInvM21 * tx +
                                                      cn.meshInvM22 * ty);
                        // Evaluate bezier patch at normalized coords
                        // (sub_69B1E8)
                        const float *mesh = cn.meshBpControlPoints.data();
                        const float su = 1.f - ix, sv = 1.f - iy;
                        const float bu[4] = { su * su * su, 3.f * su * su * ix,
                                              3.f * su * ix * ix,
                                              ix * ix * ix };
                        const float bv[4] = { sv * sv * sv, 3.f * sv * sv * iy,
                                              3.f * sv * iy * iy,
                                              iy * iy * iy };
                        float ox = 0, oy = 0;
                        for(int bi = 0; bi < 16; ++bi) {
                            float w = bv[bi >> 2] * bu[bi & 3];
                            ox += mesh[bi * 2] * w;
                            oy += mesh[bi * 2 + 1] * w;
                        }
                        px = ox;
                        py = oy;
                    }
                    clipWalk = cn.parentClipIndex;
                }
                vn.vertexPosX = px;
                vn.vertexPosY = py;
                vn.vertexPosZ = vn.accumulated.posZ;
            }

            // Non slot-done path: vertex computation (0x6BC8DC..0x6BD730)
            if(!vn.activeSlot().done) {
                // Second visibility bitmask check (0x6BCE2C..0x6BCE40)
                // Non-emote: 7233 = 0x1C41, Emote: 7241 = 0x1C49
                const int vbm = _runtime->isEmoteMode ? 7241 : 7233;
                const bool vertexEligible =
                    vn.forceVisible || ((vbm & (1 << vn.nodeType)) != 0);

                if(vertexEligible && vn.hasSource) {
                    const double m11 = vn.accumulated.m11,
                                 m12 = vn.accumulated.m12;
                    const double m21 = vn.accumulated.m21,
                                 m22 = vn.accumulated.m22;
                    const double posX = vn.accumulated.posX;
                    const double posY =
                        vn.accumulated.posY + vn.accumulated.posZ * _zFactor;

                    // Origin offset (0x6BCB58..0x6BCBA4)
                    const double totalOX = vn.originX + vn.clipOriginX;
                    const double totalOY = vn.originY + vn.clipOriginY;
                    const double orgX = posX - (m12 * totalOY + totalOX * m11);
                    const double orgY = posY - (totalOY * m22 + totalOX * m21);
                    vn.vertexPosX = orgX;
                    vn.vertexPosY = orgY;
                    vn.vertexPosZ = vn.accumulated.posZ;

                    // Save prev mesh (0x6BCB94..0x6BCBAC)
                    vn.meshControlPointsPrev = vn.meshBpControlPoints;

                    const double cw = vn.clipW;
                    const double ch = vn.clipH;

                    // Mesh vertex construction (0x6BCBBC..0x6BD060)
                    if(vn.meshType == 1 && !vn.meshControlPoints.empty() &&
                       cw > 0 && ch > 0) {
                        // meshType=1: Bezier patch mesh
                        // Compute inverse matrix for mesh (0x6BCBF8..0x6BCC38)
                        // Compute and store inverse matrix (0x6BCBF8..0x6BCC38)
                        // det = m11*cw * m22*ch - m12*ch * m21*cw
                        const double mw11 = m11 * cw, mw12 = m12 * ch;
                        const double mw21 = m21 * cw, mw22 = m22 * ch;
                        const double det = mw11 * mw22 - mw12 * mw21;
                        if(std::fabs(det) > 1e-10) {
                            // node+2096..2120: inverse of [mw11,mw12;mw21,mw22]
                            vn.meshInvM11 = mw22 / det; // 0x6BCC0C
                            vn.meshInvM12 = -(mw12 / det); // 0x6BCC20
                            vn.meshInvM21 = -(mw21 / det); // 0x6BCC34
                            vn.meshInvM22 = mw11 / det; // 0x6BCC14
                            // node+2128/2132: negated origin as float
                            // (0x6BCC04/0x6BCC38)
                            vn.meshInvOffX = -static_cast<float>(orgX);
                            vn.meshInvOffY = -static_cast<float>(orgY);
                        }

                        // Build grid via sub_6BAF68 (0x6BCF6C)
                        // Grid dimensions: divX = meshDivision * cw/(cw+ch) + 1
                        int divTotal = vn.meshDivision;
                        if(divTotal > 50)
                            divTotal = 50;
                        if(divTotal < 1)
                            divTotal = 4;
                        const int divX =
                            static_cast<int>(static_cast<double>(divTotal) *
                                             cw / (cw + ch)) +
                            1;
                        const int divY = divTotal - divX + 2;
                        const int numPts = divX * divY;
                        // Store grid dimensions (node+2012/2016, 0x6BCF5C)
                        vn.meshDivX = divX;
                        vn.meshDivY = divY;

                        // sdl3 evaluator: mesh.bp is a normalized 4x4 Bezier
                        // control net. Build the tessellated grid in normalized
                        // (u,v), evaluate the patch, then map the normalized
                        // result to world pixels. (旧的实现把 world 坐标当 u,v
                        // 送进 evalBP，控制点被三次幂放大到 1e20，mesh 渲染
                        // 直接产生 NaN 并被 GPU 拒绝。)
                        vn.meshControlPoints.resize(numPts * 2);
                        const bool hasBp = vn.meshBpControlPoints.size() >= 32;
                        auto evalBP = [](const float *mesh, float u, float v,
                                         float &outX, float &outY) {
                            const float su = 1.f - u, sv = 1.f - v;
                            const float bu[4] = { su * su * su,
                                                  3.f * su * su * u,
                                                  3.f * su * u * u, u * u * u };
                            const float bv[4] = { sv * sv * sv,
                                                  3.f * sv * sv * v,
                                                  3.f * sv * v * v, v * v * v };
                            outX = 0;
                            outY = 0;
                            for(int i = 0; i < 16; ++i) {
                                const float w = bv[i >> 2] * bu[i & 3];
                                outX += mesh[i * 2] * w;
                                outY += mesh[i * 2 + 1] * w;
                            }
                        };
                        for(int gy = 0; gy < divY; ++gy) {
                            const float v = divY > 1 ? static_cast<float>(gy) /
                                    static_cast<float>(divY - 1)
                                                     : 0.0f;
                            float *rowPtr =
                                &vn.meshControlPoints[gy * divX * 2];
                            for(int gx = 0; gx < divX; ++gx) {
                                const float u = divX > 1
                                    ? static_cast<float>(gx) /
                                        static_cast<float>(divX - 1)
                                    : 0.0f;
                                float bx = u;
                                float by = v;
                                if(hasBp) {
                                    evalBP(vn.meshBpControlPoints.data(), u, v,
                                           bx, by);
                                }
                                rowPtr[gx * 2] = static_cast<float>(
                                    orgX + (m11 * cw) * bx + (m12 * ch) * by);
                                rowPtr[gx * 2 + 1] = static_cast<float>(
                                    orgY + (m21 * cw) * bx + (m22 * ch) * by);
                            }
                        }

                        // Parent clip chain mesh cascade (0x6BD118..0x6BD380):
                        // map each world-space grid point through the parent
                        // patch chain. Parent's saved meshControlPointsPrev is
                        // its normalized bp (meshControlPoints already holds
                        // the parent's tessellated world grid).
                        int clipWalk = vn.parentClipIndex;
                        double cascadeOrgX = orgX, cascadeOrgY = orgY;
                        while(clipWalk >= 0 &&
                              clipWalk < static_cast<int>(nodes.size())) {
                            auto &cn = nodes[clipWalk];
                            if(cn.meshBpControlPoints.size() >= 32 &&
                               cn.clipW > 0.0 && cn.clipH > 0.0) {
                                const float *cmesh =
                                    cn.meshBpControlPoints.data();
                                const double pcw = cn.clipW;
                                const double pch = cn.clipH;
                                const double pm11 = cn.accumulated.m11;
                                const double pm12 = cn.accumulated.m12;
                                const double pm21 = cn.accumulated.m21;
                                const double pm22 = cn.accumulated.m22;
                                const double porgX = cn.vertexPosX;
                                const double porgY = cn.vertexPosY;
                                auto mapPoint = [&](double &x, double &y) {
                                    const double tx = x - porgX;
                                    const double ty = y - porgY;
                                    const double ix =
                                        cn.meshInvM11 * tx + cn.meshInvM12 * ty;
                                    const double iy =
                                        cn.meshInvM21 * tx + cn.meshInvM22 * ty;
                                    float ux = 0.0f, uy = 0.0f;
                                    evalBP(cmesh, static_cast<float>(ix),
                                           static_cast<float>(iy), ux, uy);
                                    x = porgX + pm11 * pcw * ux +
                                        pm12 * pch * uy;
                                    y = porgY + pm21 * pcw * ux +
                                        pm22 * pch * uy;
                                };
                                for(size_t mi = 0;
                                    mi < vn.meshControlPoints.size() / 2;
                                    ++mi) {
                                    double x = vn.meshControlPoints[mi * 2];
                                    double y = vn.meshControlPoints[mi * 2 + 1];
                                    mapPoint(x, y);
                                    vn.meshControlPoints[mi * 2] =
                                        static_cast<float>(x);
                                    vn.meshControlPoints[mi * 2 + 1] =
                                        static_cast<float>(y);
                                }
                                mapPoint(cascadeOrgX, cascadeOrgY);
                                _processedMeshVerticesNum +=
                                    static_cast<int>(
                                        vn.meshControlPoints.size() / 2) +
                                    1;
                            }
                            clipWalk = cn.parentClipIndex;
                        }
                        if(cascadeOrgX != orgX || cascadeOrgY != orgY) {
                            vn.vertexPosX = cascadeOrgX;
                            vn.vertexPosY = cascadeOrgY;
                        }
                    }

                    // 4-corner vertex output (0x6BCE44..0x6BCEC0)
                    {
                        const double fx = vn.vertexPosX;
                        const double fy = vn.vertexPosY;
                        vn.vertices[0] = static_cast<float>(fx);
                        vn.vertices[1] = static_cast<float>(fy);
                        vn.vertices[2] = static_cast<float>(fx + m11 * cw);
                        vn.vertices[3] = static_cast<float>(fy + m21 * cw);
                        vn.vertices[4] =
                            static_cast<float>(fx + m11 * cw + m12 * ch);
                        vn.vertices[5] =
                            static_cast<float>(fy + m21 * cw + m22 * ch);
                        vn.vertices[6] = static_cast<float>(fx + m12 * ch);
                        vn.vertices[7] = static_cast<float>(fy + m22 * ch);
                    }

                    // forceVisible TJS property writing (0x6BD38C..0x6BD72C)
                    // When node+1996 (forceVisible) is set, write node
                    // properties to a TJS dictionary for sub-motion evaluation.
                    // forceVisible TJS property writing (0x6BD38C..0x6BD72C)
                    // Write node properties to TJS dict for sub-motion
                    // evaluation.
                    if(vn.forceVisible && vn.tjsLayerObject) {
                        auto *tjsObj =
                            static_cast<iTJSDispatch2 *>(vn.tjsLayerObject);
                        try {
                            // "c" array: [posX, posY] (0x6BD480..0x6BD494)
                            tTJSVariant posXv(vn.vertexPosX);
                            tTJSVariant posYv(vn.vertexPosY);
                            // "mtx" array: [m11,m12,m21,m22]
                            // (0x6BD534..0x6BD570)
                            tTJSVariant m11v(m11), m12v(m12), m21v(m21),
                                m22v(m22);
                            // "width" (0x6BD590)
                            tTJSVariant wv(cw);
                            tjsObj->PropSet(TJS_MEMBERENSURE, TJS_W("width"),
                                            nullptr, &wv, tjsObj);
                            // "height" (0x6BD5B0)
                            tTJSVariant hv(ch);
                            tjsObj->PropSet(TJS_MEMBERENSURE, TJS_W("height"),
                                            nullptr, &hv, tjsObj);
                            // "originX" (0x6BD5E4)
                            tTJSVariant oxv(totalOX);
                            tjsObj->PropSet(TJS_MEMBERENSURE, TJS_W("originX"),
                                            nullptr, &oxv, tjsObj);
                            // "originY" (0x6BD618)
                            tTJSVariant oyv(totalOY);
                            tjsObj->PropSet(TJS_MEMBERENSURE, TJS_W("originY"),
                                            nullptr, &oyv, tjsObj);
                            // "flipX" (0x6BD638)
                            tTJSVariant fxv(
                                static_cast<tjs_int>(vn.accumulated.flipX));
                            tjsObj->PropSet(TJS_MEMBERENSURE, TJS_W("flipX"),
                                            nullptr, &fxv, tjsObj);
                            // "flipY" (0x6BD658)
                            tTJSVariant fyv(
                                static_cast<tjs_int>(vn.accumulated.flipY));
                            tjsObj->PropSet(TJS_MEMBERENSURE, TJS_W("flipY"),
                                            nullptr, &fyv, tjsObj);
                            // "zoomX" (0x6BD678)
                            tTJSVariant zxv(vn.accumulated.scaleX);
                            tjsObj->PropSet(TJS_MEMBERENSURE, TJS_W("zoomX"),
                                            nullptr, &zxv, tjsObj);
                            // "zoomY" (0x6BD698)
                            tTJSVariant zyv(vn.accumulated.scaleY);
                            tjsObj->PropSet(TJS_MEMBERENSURE, TJS_W("zoomY"),
                                            nullptr, &zyv, tjsObj);
                            // "slantX" (0x6BD6B8)
                            tTJSVariant sxv(vn.accumulated.slantX);
                            tjsObj->PropSet(TJS_MEMBERENSURE, TJS_W("slantX"),
                                            nullptr, &sxv, tjsObj);
                            // "angle" (0x6BD6D8)
                            tTJSVariant av(vn.accumulated.angle);
                            tjsObj->PropSet(TJS_MEMBERENSURE, TJS_W("angle"),
                                            nullptr, &av, tjsObj);
                        } catch(...) {
                        }
                    }
                }
            }
        bc4f0_next:;
        }

        // Delta position computation (0x6BBB74..0x6BBC54)
        // if playing (player+480): delta = 0; else: delta = currentPos -
        // prevPos
        {
            bool anyPlaying = std::any_of(
                _runtime->timelines.begin(), _runtime->timelines.end(),
                [](const auto &e) { return e.second.playing; });
            for(size_t di = 1; di < nodes.size(); ++di) {
                if(closureActive && !_runtime->anchorClosureMask[di]) {
                    continue;
                }
                auto &dn = nodes[di];
                if(anyPlaying) {
                    dn.deltaPosX = 0;
                    dn.deltaPosY = 0;
                    dn.deltaPosZ = 0;
                } else {
                    dn.deltaPosX = dn.accumulated.posX - dn.prevPosX;
                    dn.deltaPosY = dn.accumulated.posY - dn.prevPosY;
                    dn.deltaPosZ = dn.accumulated.posZ - dn.prevPosZ;
                }
            }
        }
    }

    void Player::updateLayersPhase3_Visibility() {
        auto &nodes = _runtime->nodes;
        // Visibility flags — aligned to sub_6BD8DC at 0x6BD8DC.
        // Root node (index 0) is always visible.
        if(!nodes.empty()) {
            nodes[0].drawFlag =
                nodes[0].accumulated.visible && nodes[0].hasSource;
        }
        // Visibility bitmask: which nodeTypes can render
        // Non-emote: 6145 = 0x1801 → nodeTypes 0, 11, 12
        // Emote:     6153 = 0x1809 → nodeTypes 0, 3, 11, 12
        // e-mote3 PSB type=0 仍走 motion 位掩码；有 variableLabels 时按 emote
        // 处理。
        const bool emoteLikeMotion = detail::isEmoteLikeMotion(*_runtime);
        const int visBitmask = emoteLikeMotion ? 6153 : 6145;
        for(size_t i = 1; i < nodes.size(); ++i) {
            auto &node = nodes[i];

            // Find visible ancestor (walk parent chain, 0x6BD9D8)
            int pIdx = node.parentIndex;
            if(pIdx >= 0 && pIdx < static_cast<int>(nodes.size())) {
                if(!nodes[pIdx].drawFlag) {
                    node.visibleAncestorIndex =
                        nodes[pIdx].visibleAncestorIndex;
                } else {
                    node.visibleAncestorIndex = pIdx;
                }
            }

            // Visibility logic — exact replica of sub_6BD8DC
            // (0x6BD958..0x6BDA00):
            //   if (slotDone) { v9 = 0; }
            //   else { v9 = stencilType; if (v9) { v9 = active; if (v9) {
            //     if (forceVisible || (bitmask & (1<<nodeType))) v9 =
            //     hasSource; } } }
            //   drawFlag = v9;
            //
            // 参考 sdl3 emotenode::progress（emotefile.cpp:1264-1271）：参数
            // 节点取不到 tick（索引越界）时 isNeedDraw=false，即使 stencilType
            // 非零也不画，避免用时间轴 tick 画出错误帧。
            if(node.parameterEntryMissing) {
                node.drawFlag = false;
            } else if(node.activeSlot().done) {
                node.drawFlag = false;
            } else if(node.stencilType == 0) {
                const bool emoteDrawableStencilZero = _runtime->activeMotion &&
                    !_runtime->activeMotion->variableLabels.empty() &&
                    node.hasSource;
                if(!emoteDrawableStencilZero) {
                    node.drawFlag = false;
                } else if(!node.accumulated.active) {
                    node.drawFlag = false;
                } else if(node.forceVisible ||
                          (visBitmask & (1 << node.nodeType)) != 0) {
                    node.drawFlag = node.hasSource;
                } else {
                    node.drawFlag = true;
                }
            } else if(!node.accumulated.active) {
                node.drawFlag = false;
            } else if(node.forceVisible ||
                      (visBitmask & (1 << node.nodeType)) != 0) {
                node.drawFlag = node.hasSource;
            } else {
                // Active node, not in renderable bitmask, not forceVisible:
                // v9 stays as active (non-zero) → drawFlag = true
                node.drawFlag = true;
            }
        }
    }

    void Player::updateLayersPhase3_CameraNode() {
        auto &nodes = _runtime->nodes;
        // Camera node processing — aligned to sub_6BDA28 (0x6BDA28).
        // Find first nodeType=5 (camera) that is active, compute cameraOffset.
        _hasCamera = false;
        if(!_runtime->mayHaveNodeType(5))
            return;
        for(size_t i = 1; i < nodes.size(); ++i) {
            const auto &camNode = nodes[i];
            if(camNode.nodeType != 5 || !camNode.accumulated.active)
                continue;
            _hasCamera = true;

            // Compute delta from root node position
            const auto &rootAcc = nodes[0].accumulated;
            const double dx = detail::cameraOffsetDeltaX(
                camNode.accumulated.posX, rootAcc.posX);
            const double dy = detail::cameraOffsetDeltaY(
                camNode.accumulated.posY, camNode.accumulated.posZ,
                rootAcc.posY, rootAcc.posZ, _zFactor);

            // Transform by drawAffineMatrix (player+808..832)
            const auto &dam = _runtime->drawAffineMatrix;
            _cameraOffsetX = static_cast<float>(
                static_cast<int>(dam[0] * dx + dam[2] * dy + 0.5));
            _cameraOffsetY = static_cast<float>(
                static_cast<int>(dam[1] * dx + dam[3] * dy + 0.5));

            // Camera-to-target angle (0x6BDC04..0x6BDCB0)
            // When stereovisionActive (a1+1094): compute camera angle for 3D
            // effect.
            if(_stereovisionActive) {
                // Store camera/target positions (a1+72..112)
                _cameraPosX = camNode.accumulated.posX;
                _cameraPosY = camNode.accumulated.posY;
                _cameraPosZ = camNode.accumulated.posZ;
                // Look up target node via clip slot action path
                // For now, target defaults to previous positions
                // Compute angle: atan2(camPosZ - targetZ, camPosX - targetX)
                double angleRad =
                    std::atan2(camNode.accumulated.posZ - _cameraTargetZ,
                               camNode.accumulated.posX - _cameraTargetX);
                double angleDeg = angleRad * -57.2957795 + 90.0;
                while(angleDeg < 0.0)
                    angleDeg += 360.0;
                while(angleDeg >= 360.0)
                    angleDeg -= 360.0;
                _cameraAngle = angleDeg; // a1+472
                _cameraTargetX = _cameraPosX;
                _cameraTargetY = _cameraPosY;
                _cameraTargetZ = _cameraPosZ;
            }
            break; // only first camera node
        }
    }

    void Player::updateLayersPhase3_ShapeAABB() {
        auto &nodes = _runtime->nodes;
        // --- sub_6BDCC0: Shape AABB computation (nodeType=7) ---
        // Aligned to 0x6BDCC0. For nodeType=7 active nodes, compute AABB
        // from 2x2 matrix × 16-unit extent, origin offset, parent clip
        // clamping.
        for(size_t si = 1; si < nodes.size(); ++si) {
            auto &sn = nodes[si];
            // Propagate parent clip region (node+1936)
            if(sn.parentIndex >= 0 &&
               sn.parentIndex < static_cast<int>(nodes.size())) {
                sn.parentClipIndex = nodes[sn.parentIndex].parentClipIndex;
            }
            if(sn.nodeType != 7 || !sn.accumulated.active)
                continue;

            const double m11 = sn.accumulated.m11, m12 = sn.accumulated.m12;
            const double m21 = sn.accumulated.m21, m22 = sn.accumulated.m22;
            const double px = sn.accumulated.posX, py = sn.accumulated.posY;
            const double pzs = sn.accumulated.posZ * _zFactor + py;
            const double ox = sn.clipOriginX, oy = sn.clipOriginY;
            const double oox = ox * m11 + oy * m12;
            const double ooy = ox * m21 + oy * m22;
            // Extent = matrix × 16
            const double ex1 = m11 * 16.0, ex2 = m12 * 16.0;
            const double ey1 = m21 * 16.0, ey2 = m22 * 16.0;
            double xMin = px - ex1 - ex2 - oox;
            double xMax = px + ex1 + ex2 - oox;
            double yMin = pzs - ey1 - ey2 - ooy;
            double yMax = pzs + ey1 + ey2 - ooy;
            if(xMin > xMax)
                std::swap(xMin, xMax);
            if(yMin > yMax)
                std::swap(yMin, yMax);
            sn.shapeAABB[0] = static_cast<float>(xMin);
            sn.shapeAABB[1] = static_cast<float>(yMin);
            sn.shapeAABB[2] = static_cast<float>(xMax);
            sn.shapeAABB[3] = static_cast<float>(yMax);
            // Clamp to parent clip (0x6BDE40..0x6BDE80)
            if(sn.parentClipIndex >= 0 &&
               sn.parentClipIndex < static_cast<int>(nodes.size())) {
                const auto &pc = nodes[sn.parentClipIndex];
                if(pc.shapeAABB[0] > sn.shapeAABB[0])
                    sn.shapeAABB[0] = pc.shapeAABB[0];
                if(pc.shapeAABB[1] > sn.shapeAABB[1])
                    sn.shapeAABB[1] = pc.shapeAABB[1];
                if(pc.shapeAABB[2] < sn.shapeAABB[2])
                    sn.shapeAABB[2] = pc.shapeAABB[2];
                if(pc.shapeAABB[3] < sn.shapeAABB[3])
                    sn.shapeAABB[3] = pc.shapeAABB[3];
            }
            sn.parentClipIndex = static_cast<int>(si);
        }
    }

    void Player::updateLayersPhase3_ShapeGeometry() {
        if(!_runtime->mayHaveNodeType(1))
            return;
        auto &nodes = _runtime->nodes;
        // --- sub_6BDE94: Shape geometry computation (nodeType=1) ---
        // Aligned to 0x6BDE94. For nodeType=1 nodes with active slot,
        // compute shape vertices based on shapeType
        // (0=point,1=circle,2=rect,3=quad).
        for(size_t si = 1; si < nodes.size(); ++si) {
            auto &sn = nodes[si];
            if(sn.nodeType != 1 || sn.activeSlot().done)
                continue;
            sn.shapeGeomType = sn.shapeType;
            switch(sn.shapeType) {
                case 0: // point (0x6BDF40)
                    sn.shapeVertices[0] = sn.vertexPosX;
                    sn.shapeVertices[1] = sn.vertexPosY;
                    break;
                case 1: { // circle (0x6BDF50)
                    sn.shapeVertices[0] = sn.vertexPosX;
                    sn.shapeVertices[1] = sn.vertexPosY;
                    sn.shapeVertices[2] = sn.accumulated.scaleX * 16.0 * 0.5;
                    break;
                }
                case 2: { // rect (0x6BDF70)
                    const double hw = sn.accumulated.scaleX * 16.0 * 0.5;
                    const double hh = sn.accumulated.scaleY * 16.0 * 0.5;
                    sn.shapeVertices[3] = sn.vertexPosX - hw;
                    sn.shapeVertices[4] = sn.vertexPosY - hh;
                    sn.shapeVertices[5] = sn.vertexPosX + hw;
                    sn.shapeVertices[6] = sn.vertexPosY + hh;
                    break;
                }
                case 3: { // quad (0x6BDFA8)
                    const double m11 = sn.accumulated.m11,
                                 m12 = sn.accumulated.m12;
                    const double m21 = sn.accumulated.m21,
                                 m22 = sn.accumulated.m22;
                    const double ox = sn.clipOriginX, oy = sn.clipOriginY;
                    const double oox = ox * m11 + oy * m12;
                    const double ooy = ox * m21 + oy * m22;
                    const double px = sn.vertexPosX, py = sn.vertexPosY;
                    const double ax = m11 * -8.0, bx = m12 * -8.0;
                    const double cx = m11 * 8.0, dx = m12 * 8.0;
                    const double ay = m21 * -8.0, by = m22 * -8.0;
                    const double cy = m21 * 8.0, dy = m22 * 8.0;
                    sn.shapeVertices[7] = px + ax + bx - oox;
                    sn.shapeVertices[8] = py + ay + by - ooy;
                    sn.shapeVertices[9] = px + cx + bx - oox;
                    sn.shapeVertices[10] = py + cy + by - ooy;
                    sn.shapeVertices[11] = px + cx + dx - oox;
                    sn.shapeVertices[12] = py + cy + dy - ooy;
                    sn.shapeVertices[13] = px + ax + dx - oox;
                    sn.shapeVertices[14] = py + ay + dy - ooy;
                    break;
                }
                default:
                    break;
            }
        }
    }

    // Exact krkrsdl3 emote surface-chain geometry. Replaces libkrkr2's
    // accumulated/sub_69AE74 approximation for emote icons: every icon's
    // corners/mesh are evaluated from its complete ancestor renderMethod stack
    // (layout/blank/Bezier bp surfaces, including parent nodes of child
    // motions), and the same stack center supplies the physics anchor.
    void Player::updateEmoteSurfaceGeometry(detail::VisualUpdate visual) {
        KRKR2_ZONE("motion.geometry");
        krkr::frame_stats::Timer geometryTimer(
            &krkr::frame_stats::Counters::geometry);
        const auto recordGrid = [](const auto &points) {
            if(auto *stats = krkr::frame_stats::current) {
                ++stats->grids;
                stats->vertices += static_cast<unsigned>(points.size() / 2);
            }
        };
        auto &nodes = _runtime->nodes;
        if(nodes.empty() || !detail::isEmoteLikeMotion(*_runtime)) {
            return;
        }

        const bool finalPass =
            _runtime->activeEvaluationPass == detail::EvaluationPass::Final;
        if(finalPass)
            _runtime->hasHeldVisualMesh = false;

        // computeAnchorClosure records every matching label (including
        // duplicates) in node order. Skip the full scan only for the same
        // live rule set and indexed tree. Camera-only passes stay complete.
        const auto &anchors = _runtime->physicsAnchorCache;
        const bool indexedAnchors = _physicsAnchorPass &&
            _runtime->activeAnchorRules == _physicsAnchorPass &&
            _runtime->anchorClosureActive && _runtime->hasNodeIndex() &&
            anchors.valid && anchors.closureReady &&
            anchors.labels == _physicsAnchorPass->anchorBaseLayers();
        if(indexedAnchors && anchors.closureNodes.empty())
            return;

        auto makeRootEntry = [](const detail::MotionNode &root) {
            surface::SurfaceEntry e;
            const auto &ic = root.interpolatedCache;
            e.type = 3;
            e.currCoordx = static_cast<float>(ic.x);
            e.currCoordy = static_cast<float>(ic.y);
            e.currCoordz = static_cast<float>(ic.z);
            e.currAngle = static_cast<float>(ic.angle);
            e.currZx = static_cast<float>(ic.scaleX);
            e.currZy = static_cast<float>(ic.scaleY);
            e.currSx = static_cast<float>(ic.slantX);
            e.currSy = static_cast<float>(ic.slantY);
            e.currOx = 0.0f;
            e.currOy = 0.0f;
            e.currInheritMask = 0x20007FCu;
            for(int t = 0; t < 4; ++t) {
                e.transformOrder[t] = root.transformOrder[t];
            }
            e.opa = static_cast<float>(ic.opacity);
            return e;
        };

        auto makeNodeEntry = [&nodes](const detail::MotionNode &node,
                                      const surface::SurfaceEntry *limitEntry) {
            surface::SurfaceEntry e;
            const auto &ic = node.interpolatedCache;
            const bool hasBp = node.meshBpControlPoints.size() >= 32;
            const std::string &activeSrc = node.activeSlot().src;
            const std::string &src = activeSrc.empty() ? ic.src : activeSrc;
            // libkrkr2-derived frame parsing gates "src" on nodeType, so
            // layout nodes can arrive with empty src; PSB nodeType 2 is the
            // layout container tier. Empty/motion/layout/clip/type12 all map
            // to sdl3 isLayout (surface type 3).
            const bool isShape = node.nodeType == 1 ||
                src.rfind("shape/", 0) == 0 || src.rfind("src/shape/", 0) == 0;
            const bool isLayout = !isShape &&
                (node.nodeType == 12 || node.nodeType == 3 ||
                 node.nodeType == 2 || src.empty() || src == "layout" ||
                 src == "clip" || src.rfind("motion/", 0) == 0);
            if(hasBp) {
                e.type = 1;
                for(size_t b = 0; b < 32; ++b) {
                    e.controlPts[b] = node.meshBpControlPoints[b];
                }
            } else {
                e.type = isLayout ? 3 : 2;
            }
            if(isShape) {
                const bool point = src.find("shape/point") != std::string::npos;
                e.width = point ? 2.0f : 16.0f;
                e.height = point ? 2.0f : 16.0f;
                e.originX = e.width * 0.5f;
                e.originY = e.height * 0.5f;
            } else {
                e.width = static_cast<float>(node.clipW);
                e.height = static_cast<float>(node.clipH);
                e.originX = static_cast<float>(node.originX);
                e.originY = static_cast<float>(node.originY);
            }
            // sdl3 checkDrawStatus parses "blank/w:h:ox:oy" (also under
            // "src/blank/") as the surface rectangle. Our resource lookup
            // returns zero for blank sources, which makes a type2/type1
            // ancestor surface collapse every descendant's local geometry.
            const size_t blankSlash = src.find("blank/");
            if(blankSlash != std::string::npos) {
                if(!node.surfaceBlankRectValid ||
                   node.surfaceBlankRectKey != src) {
                    node.surfaceBlankRectKey = src;
                    node.surfaceBlankRectValid = true;
                    node.surfaceBlankRectCached = false;
                    const std::string spec = src.substr(blankSlash + 6);
                    double values[4] = { 0.0, 0.0, 0.0, 0.0 };
                    size_t start = 0;
                    int count = 0;
                    while(count < 4 && start <= spec.size()) {
                        const size_t colon = spec.find(':', start);
                        const std::string tok = spec.substr(
                            start,
                            colon == std::string::npos ? std::string::npos
                                                       : colon - start);
                        try {
                            values[count] = std::stod(tok);
                        } catch(...) {
                            break;
                        }
                        ++count;
                        if(colon == std::string::npos) {
                            break;
                        }
                        start = colon + 1;
                    }
                    if(count == 4) {
                        node.surfaceBlankRectWidth =
                            static_cast<float>(values[0]);
                        node.surfaceBlankRectHeight =
                            static_cast<float>(values[1]);
                        node.surfaceBlankRectOriginX =
                            static_cast<float>(values[2]);
                        node.surfaceBlankRectOriginY =
                            static_cast<float>(values[3]);
                        node.surfaceBlankRectCached = true;
                    }
                }
                if(node.surfaceBlankRectCached) {
                    e.width = node.surfaceBlankRectWidth;
                    e.height = node.surfaceBlankRectHeight;
                    e.originX = node.surfaceBlankRectOriginX;
                    e.originY = node.surfaceBlankRectOriginY;
                }
            }
            if(e.type == 1 && (e.width <= 0.0f || e.height <= 0.0f) &&
               limitEntry != nullptr) {
                e.width = limitEntry->width;
                e.height = limitEntry->height;
                e.originX = limitEntry->originX;
                e.originY = limitEntry->originY;
            }
            e.currCoordx = static_cast<float>(ic.x);
            e.currCoordy = static_cast<float>(ic.y);
            e.currCoordz = static_cast<float>(ic.z);
            e.currAngle = static_cast<float>(ic.angle);
            e.currZx = static_cast<float>(ic.scaleX);
            e.currZy = static_cast<float>(ic.scaleY);
            e.currSx = static_cast<float>(ic.slantX);
            e.currSy = static_cast<float>(ic.slantY);
            e.currOx = static_cast<float>(ic.ox);
            e.currOy = static_cast<float>(ic.oy);
            e.currInheritMask = static_cast<uint32_t>(node.inheritFlags);
            for(int t = 0; t < 4; ++t) {
                e.transformOrder[t] = ic.hasTransformOrder
                    ? ic.transformOrder[t]
                    : node.transformOrder[t];
            }
            e.opa = static_cast<float>(ic.opacity);
            return e;
        };

        // Build the ancestor stack for one node, crossing child Player
        // boundaries: a child Player's synthetic root is skipped and its
        // owner motion node in the parent Player supplies the parent chain.
        std::weak_ptr<detail::PlayerRuntime> geometryRoot;
        auto appendAncestors =
            [&](auto &&self, const Player *player, int index,
                std::vector<surface::SurfaceEntry> &chain,
                std::vector<std::pair<const Player *, int>> &infos) -> void {
            if(!player || !player->_runtime) {
                return;
            }
            const auto &playerNodes = player->_runtime->nodes;
            if(index <= 0) {
                if(const auto *parent = player->parentPlayer()) {
                    int ownerIndex = -1;
                    const auto &parentNodes = parent->_runtime->nodes;
                    if(parent->_runtime->hasNodeIndex()) {
                        for(int slot : parent->_runtime->motionSubNodeIndices) {
                            if(parentNodes[slot].getChildPlayer() == player) {
                                ownerIndex = slot;
                                break;
                            }
                        }
                    } else {
                        for(size_t pi = 1; pi < parentNodes.size(); ++pi) {
                            if(parentNodes[pi].getChildPlayer() == player) {
                                ownerIndex = static_cast<int>(pi);
                                break;
                            }
                        }
                    }
                    if(ownerIndex > 0) {
                        self(self, parent, ownerIndex, chain, infos);
                        return;
                    }
                }
                if(!playerNodes.empty()) {
                    geometryRoot = player->_runtime;
                    chain.push_back(makeRootEntry(playerNodes[0]));
                }
                return;
            }
            if(index >= static_cast<int>(playerNodes.size())) {
                return;
            }
            const auto &node = playerNodes[static_cast<size_t>(index)];
            int parentIndex = node.parentIndex;
            if(parentIndex < 0 ||
               parentIndex >= static_cast<int>(playerNodes.size())) {
                parentIndex = 0;
            }
            self(self, player, parentIndex, chain, infos);
            const surface::SurfaceEntry *limit =
                chain.empty() ? nullptr : &chain.back();
            chain.push_back(makeNodeEntry(node, limit));
            infos.emplace_back(player, index);
        };

        struct MeshResult {
            bool affine;
            std::shared_ptr<const krkr::mesh::Surface> gpuSurface;
        };
        // Only encode the immutable program here. Device calls and node
        // writes remain on the caller, even for a parallel grid build.
        const auto buildMesh = [](const auto &chain, int div, auto &points,
                                  bool reuseShape) {
            surface::SurfaceChainEvaluator evaluator(chain);
            if(!reuseShape)
                evaluator.buildSubdivMesh(div, points);
            MeshResult result{ surface::canUseAffineCopy(points, div), {} };
            if(!result.affine &&
               krkr::mesh::activeDevices.load(std::memory_order_relaxed))
                result.gpuSurface = evaluator.compileSurface();
            return result;
        };
        const auto finishMesh = [](detail::MotionNode &node, int div,
                                   std::uint64_t signature, MeshResult result) {
            node.meshDivX = div + 1;
            node.meshDivY = div + 1;
            node.surfaceMeshActive = true;
            const int n = div + 1;
            auto grid = [&](int gx, int gy) {
                const size_t o =
                    (static_cast<size_t>(gy) * n + static_cast<size_t>(gx)) *
                    2u;
                return std::pair<float, float>{ node.meshControlPoints[o],
                                                node.meshControlPoints[o + 1] };
            };
            const auto tl = grid(0, 0);
            const auto tr = grid(div, 0);
            const auto br = grid(div, div);
            const auto bl = grid(0, div);
            node.vertices[0] = tl.first;
            node.vertices[1] = tl.second;
            node.vertices[2] = tr.first;
            node.vertices[3] = tr.second;
            node.vertices[4] = br.first;
            node.vertices[5] = br.second;
            node.vertices[6] = bl.first;
            node.vertices[7] = bl.second;
            if(result.affine) {
                node.meshControlPoints.clear();
                node.meshDivX = 0;
                node.meshDivY = 0;
                node.surfaceMeshActive = false;
            }
            node.gpuSurface = std::move(result.gpuSurface);
            node.surfaceMeshCacheValid = true;
            node.surfaceMeshCacheSignature = signature;
            node.surfaceMeshCacheDivision = div;
            node.surfaceMeshCacheActive = node.surfaceMeshActive;
            node.surfaceMeshCacheDivX = node.meshDivX;
            node.surfaceMeshCacheDivY = node.meshDivY;
            std::copy(std::begin(node.vertices), std::end(node.vertices),
                      node.surfaceMeshCacheVertices.begin());
            if(node.surfaceMeshActive) {
                node.surfaceMeshCachePoints = node.meshControlPoints;
            } else {
                node.surfaceMeshCachePoints.clear();
            }
        };
        // Freeze numeric inputs only. Neither ancestor construction nor shape
        // selection reads the anchor, corner or grid outputs of another node.
        using ProjectionCache = detail::CharacterProjectionCache;
        struct GridJob {
            size_t index;
            int division;
            std::uint64_t signature;
            std::vector<surface::SurfaceEntry> inputs;
            std::vector<float> points;
            bool shape = false;
            MeshResult result{};
            bool split = false;
            ProjectionCache::Slot *projection = nullptr;
        };
        static const bool parallelEnabled =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_PARALLEL_GRID", true);
        const bool collect = parallelEnabled && nodes.size() >= 12 &&
            !_physicsAnchorPass && krkr::imageops::GetThreadCount() > 1;
        static const bool parallelSurfaces =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_PARALLEL_SURFACES", true);
        constexpr size_t parallelGridCount = 4;
        bool collectSamples = false;
        surface::SurfaceSampleBatch samples;
        std::vector<GridJob> jobs;
        std::vector<surface::SurfaceEntry> chain;
        // 不同节点共用的祖先在本遍中不会改变。每条路径只为新压入的
        // 节点解析遮罩和计算几何签名。遮罩引用保持首次出现的顺序。
        struct Prefix {
            std::uint64_t key;
            size_t maskCount;
            bool curved;
        };
        std::vector<Prefix> prefixes;
        prefixes.reserve(16);
        decltype(detail::MotionNode::surfaceMaskRefs) pathMasks;
        const auto appendMasks = [&](const Player *owner, int ownerIndex) {
            if(!owner || !owner->_runtime || ownerIndex <= 0 ||
               ownerIndex >= static_cast<int>(owner->_runtime->nodes.size())) {
                return;
            }
            const auto &marker =
                owner->_runtime->nodes[static_cast<size_t>(ownerIndex)];
            if(marker.nodeType != 12 ||
               marker.stencilCompositeMaskLayerList.empty()) {
                return;
            }
            for(const auto &maskLabel : marker.stencilCompositeMaskLayerList) {
                const auto it = owner->_runtime->nodeLabelMap.find(maskLabel);
                if(it == owner->_runtime->nodeLabelMap.end() ||
                   it->second <= 0 ||
                   it->second >=
                       static_cast<int>(owner->_runtime->nodes.size())) {
                    continue;
                }
                const auto &maskNode =
                    owner->_runtime->nodes[static_cast<size_t>(it->second)];
                const std::string &maskActive = maskNode.activeSlot().src;
                const std::string &maskSrc = maskActive.empty()
                    ? maskNode.interpolatedCache.src
                    : maskActive;
                if(maskSrc.empty() || isStructuralSource(maskSrc)) {
                    continue;
                }
                const auto ref = std::make_pair(
                    static_cast<const void *>(owner->_runtime.get()),
                    it->second);
                if(std::find(pathMasks.begin(), pathMasks.end(), ref) ==
                   pathMasks.end()) {
                    pathMasks.push_back(ref);
                }
            }
        };
        const auto surfaceKey = [&](int div, int shape) {
            auto key = prefixes.back().key;
            for(auto field : { chain.size(), static_cast<size_t>(div),
                               static_cast<size_t>(shape) }) {
                key ^= static_cast<std::uint64_t>(field);
                key *= 1099511628211ull;
            }
            return key;
        };
        std::vector<std::pair<const Player *, int>> infos;
        chain.reserve(16);
        infos.reserve(16);
        const bool closureActive = _runtime->anchorClosureActive &&
            _runtime->anchorClosureMask.size() == nodes.size();
        const size_t visitCount =
            indexedAnchors ? anchors.closureNodes.size() : nodes.size() - 1;
        for(size_t i = 0; i < visitCount; ++i) {
            const size_t ni = indexedAnchors
                ? static_cast<size_t>(anchors.closureNodes[i])
                : i + 1;
            if(closureActive && !_runtime->anchorClosureMask[ni]) {
                continue;
            }
            auto &node = nodes[ni];
            // The pre-physics pass only needs the surface centers requested
            // by the integrators. Reuse the already rendered mesh/shape data
            // for every other node until the final pass of this tick.
            if(_physicsAnchorPass && !indexedAnchors &&
               !_physicsAnchorPass->needsAnchor(node.layerName)) {
                continue;
            }
            const auto previousKey = node.visualMeshKey;
            if(finalPass && previousKey) {
                node.visualMeshKey = 0;
                node.visualMeshHeld = false;
            }
            node.surfaceMaskRefs.clear();
            if(node.activeSlot().done && !node.hasSource) {
                node.surfaceGeometryValid = false;
                continue;
            }
            // Piggyback on a guaranteed grid dispatch. Waking workers just
            // for these scalar samples costs more than a small player saves.
            if(!collectSamples && parallelSurfaces &&
               jobs.size() >= parallelGridCount && nodes.size() - ni >= 64) {
                collectSamples = true;
                samples.reserve(nodes.size() - ni);
            }
            // The surface inputs stay fixed during this pass. Retain the
            // root and the path up to a shared parent, including any owner
            // chain across Player boundaries. Skipped nodes can leave a gap:
            // rebuild the path normally if the parent is not on the stack.
            while(!infos.empty() && infos.back().first == this &&
                  infos.back().second != node.parentIndex) {
                infos.pop_back();
                chain.pop_back();
                if(prefixes.size() > chain.size())
                    prefixes.pop_back();
            }
            const bool parentReady = node.parentIndex == 0 ||
                (!infos.empty() && infos.back().first == this &&
                 infos.back().second == node.parentIndex);
            if(collectSamples)
                samples.trim(parentReady ? chain.size() : 0);
            if(parentReady && !chain.empty()) {
                chain.push_back(makeNodeEntry(node, &chain.back()));
                infos.emplace_back(this, static_cast<int>(ni));
            } else {
                chain.clear();
                prefixes.clear();
                infos.clear();
                appendAncestors(appendAncestors, this, static_cast<int>(ni),
                                chain, infos);
            }
            if(chain.empty()) {
                node.surfaceGeometryValid = false;
                continue;
            }
            // 回到共同祖先时，同时恢复它的有序遮罩列表和贝塞尔标记。
            // 跨播放器的根节点没有对应的 infos 元素。
            pathMasks.resize(prefixes.empty() ? 0 : prefixes.back().maskCount);
            const auto rootEntries = chain.size() - infos.size();
            while(prefixes.size() < chain.size()) {
                const size_t pos = prefixes.size();
                if(pos >= rootEntries) {
                    const auto &[owner, index] = infos[pos - rootEntries];
                    appendMasks(owner, index);
                }
                const auto seed = prefixes.empty() ? 14695981039346656037ull
                                                   : prefixes.back().key;
                const bool curved = chain[pos].type == 1 ||
                    (!prefixes.empty() && prefixes.back().curved);
                prefixes.push_back({ appendSurfaceKey(seed, chain[pos]),
                                     pathMasks.size(), curved });
            }
            node.surfaceMaskRefs = pathMasks;

            // Include every owner across Player boundaries. A clean local
            // sample alone says nothing about its physics anchor in world
            // space.
            static const bool cacheAnchors =
                krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_NODE_CACHE", true);
            const auto anchorKey = cacheAnchors ? surfaceKey(-1, 0) : 0;
            const bool reuseAnchor = cacheAnchors &&
                node.surfaceGeometryValid &&
                node.surfaceAnchorSignature == anchorKey;
            if(reuseAnchor) {
                if(auto *stats = krkr::frame_stats::current)
                    ++stats->reusedAnchors;
            } else if(!collectSamples) {
                float x, y;
                surface::sampleAnchor(chain, x, y);
                node.surfaceAnchorX = x;
                node.surfaceAnchorY = y;
                node.surfaceGeometryValid = true;
                node.surfaceAnchorSignature = anchorKey;
            }
            if(_physicsAnchorPass) {
                continue;
            }

            const std::string &activeSrc = node.activeSlot().src;
            const std::string &src =
                activeSrc.empty() ? node.interpolatedCache.src : activeSrc;
            const bool ownIcon = node.hasSource && !node.activeSlot().done &&
                !src.empty() && !isStructuralSource(src);
            if(node.hasSource && !isStructuralSource(src)) {
                node.drawFlag = ownIcon;
            }
            const bool isSurfaceShape = node.nodeType == 1 ||
                src.rfind("shape/", 0) == 0 || src.rfind("src/shape/", 0) == 0;
            int shapeGridDiv = 0;
            bool deferredShape = false;
            if(isSurfaceShape) {
                // 三种拓扑的索引数互异，只有切换拓扑时才需要重建索引。
                auto &indices = node.surfaceShapeIndices;
                if(src.rfind("shape/point", 0) != std::string::npos ||
                   src.rfind("src/shape/point", 0) != std::string::npos) {
                    node.surfaceShapeType = 0;
                } else if(src.find("shape/circle") != std::string::npos) {
                    node.surfaceShapeType = 1;
                } else if(src.find("shape/quad") != std::string::npos) {
                    node.surfaceShapeType = 3;
                } else {
                    node.surfaceShapeType = 2;
                }
                const bool hasBp =
                    node.surfaceShapeType >= 2 && prefixes.back().curved;
                const int gridDiv = hasBp ? 8 : 0;
                const std::uint64_t signature =
                    surfaceKey(gridDiv, node.surfaceShapeType);
                if(node.surfaceShapeCacheValid &&
                   node.surfaceShapeCacheSignature == signature) {
                    shapeGridDiv = gridDiv;
                } else {
                    node.surfaceShapeValid = false;
                    node.surfaceShapePoints.clear();
                    if(node.surfaceShapeType == 0 ||
                       node.surfaceShapeType == 1) {
                        surface::buildEllipse(chain, node.surfaceShapePoints);
                        constexpr int segments = surface::ellipseSegments;
                        if(indices.size() != segments * 3) {
                            indices.resize(segments * 3);
                            for(int si = 0; si < segments; ++si) {
                                indices[3 * si] = 0;
                                indices[3 * si + 1] = si + 1;
                                indices[3 * si + 2] = (si + 1) % segments + 1;
                            }
                        }
                    } else if(hasBp) {
                        if(collect && !ownIcon) {
                            jobs.push_back(
                                { ni, 8, signature, chain, {}, true });
                            deferredShape = true;
                        } else {
                            surface::buildSubdivMesh(chain, 8,
                                                     node.surfaceShapePoints);
                            recordGrid(node.surfaceShapePoints);
                        }
                        shapeGridDiv = 8;
                        if(indices.size() != 8 * 8 * 6) {
                            indices.clear();
                            indices.reserve(8 * 8 * 6);
                            const int n = 9;
                            for(int gy = 0; gy < 8; ++gy) {
                                for(int gx = 0; gx < 8; ++gx) {
                                    const std::uint32_t i0 =
                                        static_cast<std::uint32_t>(gy * n + gx);
                                    const std::uint32_t i1 = i0 + 1u;
                                    const std::uint32_t i2 =
                                        static_cast<std::uint32_t>(
                                            (gy + 1) * n + gx);
                                    const std::uint32_t i3 = i2 + 1u;
                                    indices.insert(indices.end(),
                                                   { i0, i1, i2, i1, i3, i2 });
                                }
                            }
                        }
                    } else {
                        std::array<float, 8> corners{};
                        surface::buildRectCorners(chain, corners);
                        node.surfaceShapePoints.assign(corners.begin(),
                                                       corners.end());
                        if(indices.size() != 6)
                            indices = { 0u, 1u, 2u, 0u, 2u, 3u };
                    }
                    node.surfaceShapeCacheValid = !deferredShape;
                    node.surfaceShapeCacheSignature = signature;
                }
                node.surfaceShapeValid = !deferredShape;
            }
            const bool containsMesh = ownIcon && prefixes.back().curved;
            const bool rectangle = ownIcon && !containsMesh;
            if(collectSamples && (!reuseAnchor || rectangle))
                samples.add(ni, chain, !reuseAnchor, anchorKey, rectangle);
            if(!ownIcon)
                continue;
            if(containsMesh) {
                int div = node.meshDivision;
                if(div < 2) {
                    div = 8;
                }
                if(div > 254) {
                    div = 254;
                }
                const std::uint64_t signature = surfaceKey(div, 0);
                const bool cached = node.surfaceMeshCacheValid &&
                    node.surfaceMeshCacheDivision == div;
                const bool exact =
                    cached && node.surfaceMeshCacheSignature == signature;
                if(finalPass && visual != detail::VisualUpdate::Exact &&
                   !isSurfaceShape) {
                    node.visualMeshKey = visualIconKey(node, src);
                    if(visual == detail::VisualUpdate::Hold && cached &&
                       !exact && previousKey &&
                       node.visualMeshKey == previousKey &&
                       holdVisualMesh(node, chain)) {
                        node.visualMeshHeld = true;
                        _runtime->hasHeldVisualMesh = true;
                        if(auto *stats = krkr::frame_stats::current)
                            ++stats->visualMeshReuses;
                    }
                }
                if(exact || (finalPass && node.visualMeshHeld)) {
                    if(exact) {
                        if(auto *stats = krkr::frame_stats::current)
                            ++stats->meshHits;
                        std::copy(node.surfaceMeshCacheVertices.begin(),
                                  node.surfaceMeshCacheVertices.end(),
                                  node.vertices);
                    }
                    node.meshDivX = node.surfaceMeshCacheDivX;
                    node.meshDivY = node.surfaceMeshCacheDivY;
                    node.surfaceMeshActive = node.surfaceMeshCacheActive;
                    if(node.surfaceMeshCacheActive) {
                        node.meshControlPoints = node.surfaceMeshCachePoints;
                    } else {
                        node.meshControlPoints.clear();
                    }
                } else {
                    const bool reuseShape = shapeGridDiv == div;
                    if(reuseShape)
                        node.meshControlPoints = node.surfaceShapePoints;
                    else if(collect) {
                        jobs.push_back({ ni, div, signature, chain, {} });
                        continue;
                    }
                    auto result = buildMesh(chain, div, node.meshControlPoints,
                                            reuseShape);
                    if(!reuseShape)
                        recordGrid(node.meshControlPoints);
                    finishMesh(node, div, signature, std::move(result));
                }
            } else if(!collectSamples) {
                std::array<float, 8> corners{};
                surface::buildRectCorners(chain, corners);
                std::copy(corners.begin(), corners.end(), node.vertices);
                node.meshControlPoints.clear();
                node.meshDivX = 0;
                node.meshDivY = 0;
                node.surfaceMeshActive = false;
            }
        }
        if(jobs.empty())
            return;
        const auto target = [&](const GridJob &job) -> std::vector<float> & {
            auto &node = nodes[job.index];
            return job.shape ? node.surfaceShapePoints : node.meshControlPoints;
        };
        for(auto &job : jobs)
            job.points.swap(target(job));
        const auto count = static_cast<int>(jobs.size());
        ProjectionCache::Matrix projectionMatrix{};
        const auto evaluate = [&](GridJob &job) {
            if(job.shape)
                surface::buildSubdivMesh(job.inputs, job.division, job.points);
            else {
                job.result =
                    buildMesh(job.inputs, job.division, job.points, false);
                if(job.projection && !job.result.affine)
                    job.projection->projectGrid(projectionMatrix, job.points);
            }
        };
        // Avoid serializing several small child meshes behind a single
        // large patch. Freeze every buffer before handing out disjoint spans.
        struct Task {
            int index, first, end;
            size_t cost;
            bool sampleBlock = false;
        };
        const auto vertices = [](const GridJob &job) {
            return (job.division + 1) * (job.division + 1);
        };
        // Tiny batches lose more to worker wakeup than they can overlap.
        constexpr int splitThreshold = 384;
        const auto largeGrid = [&](const GridJob &job) {
            return vertices(job) >= splitThreshold;
        };
        if(jobs.size() < parallelGridCount &&
           std::none_of(jobs.begin(), jobs.end(), largeGrid)) {
            for(auto &job : jobs)
                evaluate(job);
        } else {
            // 仅借用已有工作队列。子播放器绘制时使用根播放器矩阵，在
            // 主线程冻结其当前值。脚本在 progress 后仍可换矩阵或修改网格。
            static const bool projectGrids =
                krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_GRID_PROJECTION",
                                            true) &&
                krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_PROJECTION_CACHE",
                                            true) &&
                krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_PARALLEL_CHARACTERS",
                                            true);
            ProjectionCache::Character *character = nullptr;
            const auto root = geometryRoot.lock();
            if(projectGrids && root && root->characterProjections &&
               _runtime->activeEvaluationPass ==
                   detail::EvaluationPass::Final) {
                character = root->characterProjections->gridCharacter(_runtime);
                if(character)
                    projectionMatrix = root->drawAffineMatrix;
            }
            std::vector<Task> tasks;
            tasks.reserve(count + 3 + samples.blocks());
            for(size_t i = 0; i < samples.blocks(); ++i)
                tasks.push_back(
                    { static_cast<int>(i), 0, 0, samples.cost(i), true });
            for(int i = 0; i < count; ++i) {
                auto &job = jobs[i];
                const int size = vertices(job);
                const int parts = largeGrid(job) && count <= 4
                    ? std::min(4, 2 * size / splitThreshold)
                    : 1;
                job.split = parts > 1;
                if(job.split)
                    job.points.resize(2u * size);
                else if(character && !job.shape)
                    // 每个节点只有一个图像网格任务，分片网格留给绘制时统一投影。
                    job.projection = character->gridSlot(job.index, size);
                int first = 0;
                for(int p = 1; p <= parts; ++p) {
                    const int end =
                        p == parts ? size : (size * p / parts / 16) * 16;
                    tasks.push_back(
                        { i, first, end, job.inputs.size() * (end - first) });
                    first = end;
                }
            }
            std::sort(
                tasks.begin(), tasks.end(),
                [](const Task &a, const Task &b) { return a.cost > b.cost; });
            // Keep roughly two tasks per participant, including the caller.
            std::atomic<size_t> next{ 0 };
            const int workers =
                std::clamp(static_cast<int>(tasks.size() + 1) / 2, 2, 4);
            const auto dispatch = [&](int, int) {
                for(;;) {
                    const auto i = next.fetch_add(1, std::memory_order_relaxed);
                    if(i >= tasks.size())
                        break;
                    const auto &task = tasks[i];
                    if(task.sampleBlock) {
                        samples.evaluate(task.index);
                        continue;
                    }
                    auto &job = jobs[task.index];
                    if(job.split)
                        surface::SurfaceChainEvaluator(job.inputs)
                            .sampleGrid(job.division, task.first, task.end,
                                        job.points.data());
                    else
                        evaluate(job);
                }
            };
            try {
                krkr::imageops::ForRanges(workers, workers, dispatch);
                if(auto *stats = krkr::frame_stats::current;
                   stats && samples.blocks()) {
                    ++stats->parallelSurfaceBatches;
                    stats->parallelSurfaceNodes +=
                        static_cast<unsigned>(samples.results().size());
                }
            } catch(const std::system_error &) {
                // ForRanges joins all submitted work before throwing. Replay
                // only numeric jobs and commit once, in the usual order.
                next.store(0, std::memory_order_relaxed);
                dispatch(0, 1);
            }
        }
        for(const auto &sample : samples.results()) {
            auto &node = nodes[sample.node];
            if(sample.anchor) {
                node.surfaceAnchorX = sample.x;
                node.surfaceAnchorY = sample.y;
                node.surfaceGeometryValid = true;
                node.surfaceAnchorSignature = sample.signature;
            }
            if(sample.rectangle) {
                std::copy(sample.corners.begin(), sample.corners.end(),
                          node.vertices);
                node.meshControlPoints.clear();
                node.meshDivX = 0;
                node.meshDivY = 0;
                node.surfaceMeshActive = false;
            }
        }
        for(auto &job : jobs) {
            if(job.split && !job.shape)
                job.result =
                    buildMesh(job.inputs, job.division, job.points, true);
            auto &node = nodes[job.index];
            auto &output = target(job);
            output.swap(job.points);
            recordGrid(output);
            if(job.shape) {
                node.surfaceShapeCacheValid = true;
                node.surfaceShapeValid = true;
            } else
                finishMesh(node, job.division, job.signature,
                           std::move(job.result));
        }
    }

} // namespace motion
