//
// Persistent per-node state for MotionPlayer rendering pipeline.
// Aligned to libkrkr2.so 2632-byte node structure in std::deque.
//
// PSB key → node offset mapping (from IDA decompilation of sub_6B3C78 at
// 0x6B3C78):
//   "label"            → node+0   (name)
//   "type"             → node+28  (nodeType)
//   "coordinate"       → node+24  (coordinateMode)
//   "inheritMask"      → node+40  (inheritFlags, bits 2-8, default 0x1FC)
//   "groundCorrection" → node+47  (bool)
//   "transformOrder"   → node+84..96 (4 ints, default [0,1,2,3])
//   "frameList"        → node+64  (PSB variant for keyframes)
//   "meshTransform"    → node+2000 (meshType)
//   "stencilType"      → node+52
//   parentIndex        → node+36  (set during tree walk)
//   node+344, node+880 → clip slot done flags (initialized to 1=done)
//
#pragma once
#include "../../core/common/MotionMesh.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "tjs.h" // tTJSVariant, iTJSDispatch2 for TJS↔Native bridge (node+1912, node+2296)

namespace PSB {
    class PSBDictionary;
    class PSBList;
} // namespace PSB

namespace motion {
    class Player;
}

namespace motion::detail {

    struct MotionParameterEntry;

    // sdl3 emotefile.h emoteframe::bp 的默认单位网格（4x4 控制点）。
    inline constexpr std::array<float, 32> kDefaultMeshControlPoints = {
        0.0f,      0.0f,      0.333333f, 0.0f,      0.666667f, 0.0f,
        1.0f,      0.0f,      0.0f,      0.333333f, 0.333333f, 0.333333f,
        0.666667f, 0.333333f, 1.0f,      0.333333f, 0.0f,      0.666667f,
        0.333333f, 0.666667f, 0.666667f, 0.666667f, 1.0f,      0.666667f,
        0.0f,      1.0f,      0.333333f, 1.0f,      0.666667f, 1.0f,
        1.0f,      1.0f
    };

    // Scalar defaults from one immutable PSB layer. Runtime bindings,
    // frame data and any state derived from the owning Player stay separate.
    struct MotionNodeDefaults {
        int nodeType = 0; // node+28
        int coordinateMode = 0; // node+24
        int inheritFlags = 0x1FC; // node+40. Player_updateLayers (0x6BB33C)
                                  // also tests byte(node+42)&0x40, i.e.
                                  // inheritMask bit 0x00400000.
        bool groundCorrection = false; // node+47
        int transformOrder[4] = { 0, 1, 2, 3 }; // node+84..96
        int meshType = 0; // "meshTransform" from PSB (node+2000)
        int meshFlags = 0; // "meshSyncChildMask" from PSB (node+2004)
        int meshDivision = 0; // "meshDivision" from PSB (node+2008)
        int objTriPriority = 0; // node+2136: "objTriPriority" for type==0
        // Aligned to libkrkr2.so Player_initNodeFields (0x6B3C78):
        // node+8 points to an entry selected from the player's 56-byte
        // parameter table using the PSB "parameterize" index.
        int parameterizeIndex = -1;
        // libkrkr2.so seeds node+52 from PSB "stencilType" in
        // Player_initNodeFields (0x6B3C78) and later runtime stages only read
        // the field; they do not rebuild it from frame state.
        int stencilTypeBase = 0; // raw PSB "stencilType"
        // Shape type for nodeType=1 (from PSB "shape" key, sub_6B3C78 case 1)
        int shapeType = 0; // node+32: 0=point, 1=circle, 2=rect, 3=quad

        int anchorType = 0; // node+2376: "anchor" from PSB
        // Camera constraint for nodeType=9 (sub_6BC000 at 0x6BC000)
        int cameraConstraintType = 0; // node+2376: "anchor" type

        // Particle children themselves live in MotionNode::particleArrayVar.
        int particleType = 0; // node+2164: particle subtype
        int particleMaxNum = 0; // node+2168: max particle count
        // Binary: node+2192 is a SINGLE field used as both "accel ratio" (decay
        // factor in exponential velocity mode) and "camera damping" (copied to
        // child player). PSB key: "particleAccelRatio". See sub_6BF0DC.
        double particleAccelRatio = 0; // node+2192 — also used as cameraDamping
        bool particleInheritAngle = false; // node+2172
        int particleInheritVelocity = 0; // node+2176
        int particleFlyDirection = 0; // node+2180
        int particleApplyZoomToVelocity = 0; // node+2184
        bool particleDeleteOutside = false; // node+2188
        bool particleTriVolume =
            false; // node+2189: PSB "particleTriVolume", 3D particle flag
    };

    struct MotionNode : MotionNodeDefaults {
        // Identity (from PSB, set once during tree build)
        int index = 0;
        int parentIndex = -1; // node+36
        int layerId1 = 0; // node+16: first requireLayerId result
        int layerId2 = 0; // node+20: second requireLayerId result
        uint8_t flags =
            0; // node+44 (sub_6BE0C0 at 0x6BE37C, sub_6BF0DC at 0x6BF310)
        // TJS layer dispatch object for callbacks (sub_6BAA10
        // onGroundCorrection). In libkrkr2.so this is at *(node+0)+16 (the
        // layer's iTJSDispatch2*). Stored as void* to avoid iTJSDispatch2
        // header dependency here; cast to iTJSDispatch2* in Player.cpp where
        // tjs.h is included.
        void *tjsLayerObject = nullptr; // non-owning reference
        bool hasSource = false; // has any frame with non-empty src
        bool sourceGeometryRefreshed = false;
        std::string layerName; // "label" from PSB
        int meshDivX = 0; // node+2012: computed grid width
        int meshDivY = 0; // node+2016: computed grid height
        MotionParameterEntry *parameterEntry = nullptr;
        // 参考 sdl3 emotenode::progress（emotefile.cpp:1264-1271）：
        // getTickByIdx 返回 -1（索引越界）时该节点 isNeedDraw=false。
        // 移植里没有可用的参数项就等价于“参数取不到 tick”，节点必须隐藏，
        // 否则会拿时间轴 tick 画出错误帧。
        bool parameterEntryMissing = false;
        // Mesh inverse matrix for sub_69AE74 child deformation
        // (node+2096..2132)
        double meshInvM11 = 0, meshInvM12 = 0; // node+2096, node+2104
        double meshInvM21 = 0, meshInvM22 = 0; // node+2112, node+2120
        float meshInvOffX = 0, meshInvOffY = 0; // node+2128, node+2132
        // Computed mesh flags (sub_6BC4F0 at 0x6BC6E4..0x6BC818)
        bool hasMeshData = false; // node+1962: has active mesh data
        bool stencilCompositeMaskReferenced =
            false; // node+1961: post-build mask-layer reference
        bool meshCombineEnabled =
            false; // node+1963: mesh combines with children
        int stencilType = 0; // runtime node+52, init-time owned
        int currentFrameType = 0; // current frameList type (0/2/3), for trace
        bool hasLastActivePayload = false;
        int lastActiveFrameIndex = -1;
        std::string lastActiveSrc;
        int lastActiveMotionFlags = 0;
        std::string lastActiveMotionDtgt;

        // Mesh control points (node+2024..2032 in libkrkr2.so).
        // For meshType=1: 16 × 2 floats (Bezier patch 4×4 control grid) = 32
        // floats. For meshType=2: (divX+1)*(divY+1)*2 floats (grid mesh). Built
        // by sub_6BC4F0 vertex computation.
        std::vector<float>
            meshControlPoints; // node+2024: 32 bp 或 tessellated world grid
        std::vector<float> meshControlPointsPrev; // node+2048 (previous frame)
        // 持久化归一化 bp（每帧 geometry 会把 meshControlPoints 改成
        // 世界坐标网格；下一帧 Phase2 的网格变形/骨骼链仍需要原始 32 点 bp）。
        std::vector<float> meshBpControlPoints;
        // 精确 sdl3 曲面链求值结果（emote 节点每帧由
        // updateEmoteSurfaceGeometry 填充，绘制/物理锚点共用）。
        bool surfaceMeshActive = false;
        // On a held tick vertices still contain the live script corners.
        bool visualMeshHeld = false;
        bool surfaceGeometryValid = false;
        std::vector<std::string> stencilCompositeMaskLayerList;
        // sdl3 maskTarget 语义：本节点祖先 type12 引用的蒙版节点
        // (runtime 指针, nodeIndex)。每帧由 updateEmoteSurfaceGeometry 重算。
        std::vector<std::pair<const void *, int>> surfaceMaskRefs;
        // sdl3 shape/icon 命中网格（local pixel 坐标；shape 节点由
        // updateEmoteSurfaceGeometry 生成，图标复用
        // meshControlPoints/vertices）。
        bool surfaceShapeValid = false;
        int surfaceShapeType = 2;
        std::vector<float> surfaceShapePoints;
        std::vector<std::uint32_t> surfaceShapeIndices;
        bool surfaceShapeCacheValid = false;
        std::uint64_t surfaceShapeCacheSignature = 0;
        double surfaceAnchorX = 0.0;
        double surfaceAnchorY = 0.0;
        std::uint64_t surfaceAnchorSignature = 0;
        // Last owned-icon surface mesh result. Later phases overwrite
        // meshControlPoints/vertices each frame, so the cache owns a copy and
        // restores it on an exact hit or an explicit visual hold. Neither
        // case changes the signature of the last computed grid.
        std::uint64_t visualMeshKey = 0;
        std::shared_ptr<const krkr::mesh::Surface> gpuSurface;
        bool surfaceMeshCacheValid = false;
        std::uint64_t surfaceMeshCacheSignature = 0;
        int surfaceMeshCacheDivision = -1;
        bool surfaceMeshCacheActive = false;
        int surfaceMeshCacheDivX = 0;
        int surfaceMeshCacheDivY = 0;
        std::array<float, 8> surfaceMeshCacheVertices{};
        std::vector<float> surfaceMeshCachePoints;
        // Parsed "blank/w:h:ox:oy" surface rectangle, cached by source text.
        // Frame interpolation can rewrite the active source, so equality of
        // the original string is the invalidation key.
        mutable std::string surfaceBlankRectKey;
        mutable bool surfaceBlankRectValid = false;
        mutable bool surfaceBlankRectCached = false;
        mutable float surfaceBlankRectWidth = 0.0f;
        mutable float surfaceBlankRectHeight = 0.0f;
        mutable float surfaceBlankRectOriginX = 0.0f;
        mutable float surfaceBlankRectOriginY = 0.0f;

        // emoteEdit PSB dict reference (node+1980, sub_6B3C78 at 0x6B3D48)
        std::shared_ptr<const PSB::PSBDictionary> emoteEditDict;

        // Prior draw flag (node+48, from PSB emoteEdit "priorDraw")
        // Raw int, not bool — binary checks bit flags (v12 & 5) in sub_6BE0C0.
        int priorDraw = 0;

        // ========== Dual Clip Slot Architecture ==========
        // Aligned to libkrkr2.so's two 536-byte clip slots per node:
        //   slot0 @ node+320, slot1 @ node+856, activeSlotIndex @ node+1392.
        // When a new motion is played, data is written to the inactive slot,
        // then activeSlotIndex ^= 1 flips. The old slot is preserved for
        // crossfade blending.
        //
        // CurveData is a lightweight bezier curve container compatible with
        // the evaluateBezierCurve() template (requires .x, .y, .empty()).
        // BezierCurve/ControlPointCurve types are defined in PlayerInternal.h
        // which MotionNode.h cannot include, so we use this standalone type.
        struct CurveData {
            std::vector<double> x, y;
            bool empty() const { return x.empty(); }
        };
        struct ControlPointData {
            std::vector<double> x, y, t;
            bool empty() const { return t.empty(); }
        };

        struct ClipSlot {
            // Visibility (slot+24, slot+25)
            bool done = true;
            bool crossfading =
                false; // slot+25: currently blending with other slot
            bool hasEasing = false; // slot+544: has easing curve for crossfade
            int frameIndex = -1; // cached frameList index for this slot
            int frameType =
                0; // frame["type"]: 0 invisible, 2 static, 3 interpolate

            // Frame mesh bp (sdl3 emoteframe::hasbp/bp): per-frame
            // interpolation of 4x4 Bezier control points for body/face
            // deformation. Frames without bp carry the neutral default grid.
            std::array<float, 32> meshControlPoints = kDefaultMeshControlPoints;
            bool hasMeshControlPoints = false;

            // Source (slot+36)
            std::string src;
            std::vector<std::string> srcList;

            // Position (slot+96..112)
            double x = 0, y = 0, z = 0;
            double ox = 0, oy = 0;

            // Transform
            double width = 0, height = 0;
            double opacity = 1.0;
            double angle = 0.0;
            double scaleX = 1.0, scaleY = 1.0;
            double slantX = 0.0, slantY = 0.0;
            bool flipX = false, flipY = false;
            int blendMode = 16;
            std::array<std::uint32_t, 4> packedColors{ 0xFF808080u, 0xFF808080u,
                                                       0xFF808080u,
                                                       0xFF808080u };

            // Easing curves (slot+168, +208, +228, +248, +268, +296)
            CurveData ccc, acc, zcc, scc, occ, cc;
            ControlPointData cp;
            bool hasCpRotation = false;

            // Time (slot+328)
            double clipStartTime = 0.0;

            // Motion sub-object (mask 0x80000)
            int motionDt = 0, motionFlags = 0;
            double motionDofst = 0.0;
            bool motionDocmpl = false;
            double motionTimeOffset = 0.0;
            std::string motionDtgt;

            // Particle sub-object (mask 0x100000)
            int prtTrigger = 0;
            double prtFmin = 10.0, prtF = 10.0;
            double prtVmin = 0.0, prtV = 0.0;
            double prtAmin = 0.0, prtA = 0.0;
            double prtZmin = 1.0, prtZ = 1.0;
            double prtRange = 0.0;

            // TransformOrder
            bool hasTransformOrder = false;
            int transformOrder[4] = { 0, 1, 2, 3 };
            std::string action;
            bool hasSync = false;
        };

        ClipSlot slots[2];
        int activeSlotIndex = 0; // node+1392
        ClipSlot &activeSlot() { return slots[activeSlotIndex]; }
        const ClipSlot &activeSlot() const { return slots[activeSlotIndex]; }
        ClipSlot &otherSlot() { return slots[activeSlotIndex ^ 1]; }
        const ClipSlot &otherSlot() const { return slots[activeSlotIndex ^ 1]; }
        // Player_evaluateTimeline (0x699AE4) caches the last slot blend ratio
        // and can replace currentTime with a node parameter entry value.
        double timelineEvalRatio = 0.0;
        bool hasTimelineEvalRatio = false;
        // The sample belongs to the selected pair, never to its parent pose.
        bool sampled = false;
        double sampleTime = 0.0;
        bool timelineParameterOverride = false;
        double timelineParameterValue = 0.0;

        // PSB reference (for evaluateLayerContent calls)
        std::shared_ptr<const PSB::PSBDictionary> psbNode;
        // Only the frame list and slot interval are fixed by this layer.
        // The blend ratio still depends on the requested tick.
        struct SelectionWindow {
            std::shared_ptr<const PSB::PSBDictionary> layer;
            std::shared_ptr<PSB::PSBList> frames;
            const void *rootLayers = nullptr;
            int count = 0;
            int type = 0;
            double begin = 0;
            double end = 0;
            int current = -1;
            int next = -1;
        } selectionWindow;

        // Per-node post-interpolation mirror for render/debug consumers.
        // The binary phase2 logic consumes node+1584..+1660 instead; this
        // local copy mirrors the current evaluated frame state without owning
        // the persistent setter/camera override semantics.
        struct LocalState {
            bool visible = true;
            bool active = true;
            bool dirty = false;
            bool flipX = false;
            bool flipY = false;
            double posX = 0.0;
            double posY = 0.0;
            double posZ = 0.0;
            double angle = 0.0;
            double scaleX = 1.0;
            double scaleY = 1.0;
            double slantX = 0.0;
            double slantY = 0.0;
            int opacity = 255;
            int blendMode = 16;
        } localState;

        // TJS setter / camera velocity override block.
        // Aligned to libkrkr2.so node+1584..+1660: delta block consumed by
        // Player_updateLayers phase2 (0x6BB630..0x6BB700). Written by root
        // TJS setters (setX/setY/setFlipX @ 0x6CD028/0x6CD048/0x6CD068) and
        // camera velocity @ 0x6BB378..0x6BB3DC.
        struct DeltaState {
            bool dirty = true; // node+1584
            bool activeOverride = true; // node+1585
            bool visibleOverride = true; // node+1586
            bool flipX = false; // node+1587
            bool flipY = false; // node+1588
            double posX = 0.0; // node+1592
            double posY = 0.0; // node+1600
            double posZ = 0.0; // node+1608
            double angle = 0.0; // node+1616
            double scaleX = 1.0; // node+1624
            double scaleY = 1.0; // node+1632
            double slantX = 0.0; // node+1640
            double slantY = 0.0; // node+1648
            int opacity = 255; // node+1656
        } delta;

        // Working/evaluated state (built during updateLayers inheritance loop)
        // Aligned to libkrkr2.so node+0x5E0..0x628 block written by
        // Player_evaluateTimeline (0x699AE4) and further composed by
        // Player_updateLayers (0x6BB33C).
        struct AccumulatedState {
            bool visible = true;
            bool active = true;
            bool dirty = true; // node+1504
            bool flipX = false;
            bool flipY = false;
            double posX = 0.0;
            double posY = 0.0;
            double posZ = 0.0;
            double angle = 0.0;
            double scaleX = 1.0;
            double scaleY = 1.0;
            double slantX = 0.0;
            double slantY = 0.0;
            int opacity = 255; // 0-255 integer, matching libkrkr2.so int math
            int blendMode =
                16; // node+1656: accumulated blend mode (default 0x10)
            // 2x2 matrix (local × parent accumulated)
            double m11 = 1.0;
            double m12 = 0.0;
            double m21 = 0.0;
            double m22 = 1.0;
        } accumulated;

        // Previous position (for delta computation in post-loop)
        double prevPosX = 0.0;
        double prevPosY = 0.0;
        double prevPosZ = 0.0;

        // Path B visibility flag (node+1960), written by sub_6BD8DC @
        // 0x6BD958. Consumed by: the visibleAncestor chain walk in the
        // same sub_6BD8DC pass (PlayerUpdateLayerEval.cpp), copied to
        // PreparedRenderItem::drawFlag (item+19) in sub_6C2334's item
        // build, and exposed to TJS via the layerVisible getter
        // (PlayerLayerQuery.cpp). NOT read by Player_calcBounds — that
        // function gates on nodeType mask + renderTreeFlag200 instead
        // (see PlayerRenderItems.cpp comment). NOT the Path A main
        // render gate either.
        bool drawFlag = false;

        // node+1944 in libkrkr2.so sub_6C2334 — set to 1 when a node
        // enters the Path A render list (mainList), cleared at the top
        // of the outer loop. Mirrors a real native field for parity but
        // currently has no port consumer; kept for the Phase 4
        // motion_playback differential oracle.
        bool drawnThisFrame = false;

        int forceVisible = 0; // node+1996
        int visibleAncestorIndex = -1; // replaces pointer at node+1952

        // Child Player for nodeType=3 (Motion).
        // Aligned to libkrkr2.so node+1912: tTJSVariant holding
        // iTJSDispatch2-wrapped Player object, created by sub_6B3C78 case 3 via
        // sub_6F1794 (NCB CreateAdaptor). Use getChildPlayer() helper to
        // extract native Player*.
        tTJSVariant childPlayerVar;

        // Particle children for nodeType=4 (Particle).
        // Aligned to libkrkr2.so node+2296: tTJSVariant holding TJS Array of
        // iTJSDispatch2-wrapped Player objects, created by sub_6B3C78 case 4
        // via sub_704CB8 (TJSCreateArrayObject). Use
        // getParticleCount()/getParticleChild(i)/addParticleChild()/eraseParticleChild()
        // helpers for Array operations matching sub_56C694/sub_6C1678.
        tTJSVariant particleArrayVar;

        // Shape AABB for nodeType=7 (sub_6BDCC0 at 0x6BDCC0)
        float shapeAABB[4] = {}; // node+2144: minX, minY, maxX, maxY

        // Shape geometry for nodeType=1 (sub_6BDE94 at 0x6BDE94)
        int shapeGeomType = 0; // node+1664: stored shape type
        double shapeVertices[16] = {}; // node+1672..1784: shape geometry

        // Vertex-computed position (sub_6BC4F0 at 0x6BC4F0)
        double vertexPosX = 0.0; // node+152
        double vertexPosY = 0.0; // node+160
        double vertexPosZ = 0.0; // node+168

        // Vertex output (sub_6BC4F0)
        float vertices[8] = {}; // node+1856..1884: 4 corners x 2 floats

        // Bounding box output (Player_calcBounds, 0x6C3D04)
        float bounds[4] = { 1.0f, 1.0f, -1.0f, -1.0f }; // node+1888..1900

        // Origin offsets (from PSB source icon, sub_6BC4F0)
        double originX = 0.0; // node+248
        double originY = 0.0; // node+256
        double clipW = 0.0; // node+232
        double clipH = 0.0; // node+240

        // Anchor node data for nodeType=10 (sub_6C0528 at 0x6C0528)
        double anchorDamping = 1.0; // node+2432: damping factor
        double anchorOpaScale = 1.0; // node+2440: opacity damping scale
        // Anchor color channel scales (4 channels × gamma factor,
        // node+2448..2504)
        double anchorColorScale[16] = { 1, 1, 1, 1, 1, 1, 1, 1,
                                        1, 1, 1, 1, 1, 1, 1, 1 };

        // Previous frame matrix for change detection (node+2320..2336)
        double prevM11 = 1.0, prevM21 = 0.0;
        double prevM12 = 0.0, prevM22 = 1.0;
        double prevParticleAngle = 0.0; // node+2352
        double emitterTimerAccum = 0.0; // node+2360: frequency timer
        bool particleEmitterFlagActive = false; // v8[135].u8[0]

        // Particle emitter state for nodeType=6 (sub_6BEDD0 at 0x6BEDD0)
        bool emitterActive = false; // node+2380
        double emitterTimer = 0.0; // node+2392
        std::string emitterDtgt; // resolved dtgt path (node+2384 stores ttstr)
        bool emitterOffsetActive = false; // node+2400
        double emitterOffsetX = 0.0; // node+2408
        double emitterOffsetY = 0.0; // node+2416
        double emitterOffsetZ = 0.0; // node+2424

        // Delta position (post-loop: accumulated - prev, node+176/184/192)
        double deltaPosX = 0.0;
        double deltaPosY = 0.0;
        double deltaPosZ = 0.0;

        // Clip origin offsets (from clip slot+376/384, used by sub_6BC4F0)
        double clipOriginX = 0.0; // node+248 local
        double clipOriginY = 0.0; // node+256 local

        // Parent clip region index (replaces node+1936 pointer)
        int parentClipIndex = -1;

        // node+200 / node+201 are consumed by sub_6BC4F0 and sub_6C2334.
        // Current-turn evidence:
        // - node+200 is zero-initialized by sub_699390 via STRB [node,#0xC8]
        // - node+200 is later written by sub_6C0528 (anchor path) via STRB
        // [node,#0xC8]
        // - node+201 is read by sub_6C2334 via LDRB [node,#0xC9]
        // - current ctor/deque/build-node review found no standalone init
        // writer
        //   for node+201 inside the motionplayer node lifecycle
        bool renderTreeFlag200 = false; // node+200 / 0xC8
        // node+201 / 0xC9. Read by 0x6BC4F0 and copied into item+16 by
        // 0x6C2334. There is no standalone init writer on the current reachable
        // motionplayer node ctor/build paths; the byte behaves as a
        // default-zero state that propagates through the native copy chain via
        // 0x6F468C
        // (`*(_WORD *)(dst + 200) = *(_WORD *)(src + 200)`).
        bool renderTreeFlag201 = false;
        bool anchorEnabled = false;

        // Color bytes for anchor damping (node+100..115: 4 sets of RGBA)
        uint8_t colorBytes[16] = { 0x80, 0x80, 0x80, 0xFF, 0x80, 0x80,
                                   0x80, 0xFF, 0x80, 0x80, 0x80, 0xFF,
                                   0x80, 0x80, 0x80, 0xFF };

        // Particle trigger type (from interpolatedCache, used by sub_6BEDD0)
        int prtTrigger = 0;

        // Per-frame interpolated data cached from evaluateLayerContent.
        // These are the fields needed by buildRenderListFromNodes that
        // come from FrameContentState (which lives in Player.cpp's
        // anonymous namespace and can't be referenced here).
        struct InterpolatedCache {
            std::string src;
            std::vector<std::string>
                srcList; // node+2200: particle motion path array
            double width = 0.0;
            double height = 0.0;
            double opacity = 1.0; // 0.0-1.0 as from PSB
            double angle = 0.0;
            double scaleX = 1.0;
            double scaleY = 1.0;
            double slantX = 0.0;
            double slantY = 0.0;
            bool flipX = false;
            bool flipY = false;
            double x = 0.0;
            double y = 0.0;
            double z = 0.0;
            double ox = 0.0;
            double oy = 0.0;
            int blendMode = 16;
            std::array<std::uint32_t, 4> packedColors{ 0xFF808080u, 0xFF808080u,
                                                       0xFF808080u,
                                                       0xFF808080u };
            bool hasTransformOrder = false;
            int transformOrder[4] = { 0, 1, 2, 3 };
            std::string action;
            bool hasSync = false;
            // Motion sub-object data from FrameContentState (mask 0x80000)
            int motionDt =
                0; // angleMode:
                   // 0=none,1=direct,2=atan2-delta,3=interpolated,4=target
            int motionFlags = 0; // play flags from PSB "flags"
            double motionDofst = 0.0; // angle value for case 1
            bool motionDocmpl = false;
            double motionTimeOffset = 0.0;
            double clipStartTime = 0.0; // slot+328: frame start time in clip
            std::string motionDtgt; // target node name for angleMode=4
            // Particle data from FrameContentState (mask 0x100000)
            int prtTrigger = 0;
            double prtFmin = 10.0;
            double prtF = 10.0;
            double prtVmin = 0.0;
            double prtV = 0.0;
            double prtAmin = 0.0;
            double prtA = 0.0;
            double prtZmin = 1.0;
            double prtZ = 1.0;
            double prtRange = 0.0;
            // Position easing curve (slot+168=ccc in sub_69A4D4 context)
            // and rotation control points (slot+268="cp").
            // Used by sub_6C1540 / sub_6BE0C0 case 3 for position derivative.
            std::vector<double> ccc_x,
                ccc_y; // ccc curve for t easing in sub_69A4D4
            std::vector<double> cp_x, cp_y; // cp main bezier points
            std::vector<double> cp_t; // cp time knots
            bool hasCpRotation = false; // slot+284 type != 0
        } interpolatedCache;

        // === TJS↔Native bridge helpers ===
        // These are implemented in MotionNodeBridge.cpp to avoid circular
        // dependency (MotionNode.h cannot include Player.h or ncbind.hpp).

        // nodeType=3: Get native Player* from childPlayerVar (node+1912).
        // Aligned to sub_6BE0C0 NativeInstanceSupport pattern.
        // Returns nullptr if childPlayerVar is void/invalid.
        Player *getChildPlayer() const;

        // nodeType=4: Get particle count from TJS Array (node+2296).
        // Aligned to sub_56C694: Array.count.
        int getParticleCount() const;

        // nodeType=4: Get native Player* for particle child at index.
        // Aligned to sub_6C1678: Array[i] + NativeInstanceSupport.
        Player *getParticleChild(int index) const;

        // nodeType=4: Get iTJSDispatch2* for particle child at index.
        // Returns the TJS dispatch object (for passing to sub_6B29C0 etc).
        iTJSDispatch2 *getParticleChildDispatch(int index) const;

        // nodeType=4: Add a TJS-wrapped Player to the particle Array.
        // Aligned to TJS Array.add.
        void addParticleChild(const tTJSVariant &playerVar);

        // nodeType=4: Erase particle child at index from TJS Array.
        // Aligned to TJS Array.erase(index).
        void eraseParticleChild(int index);
    };

} // namespace motion::detail
