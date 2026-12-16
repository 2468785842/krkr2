// PlayerRenderTargets.cpp — Layer/SLA/D3D render targets and post-draw update
#include <map>
// Split from PlayerRender.cpp for maintainability.
//
#include "PlayerRenderInternal.h"
#include "Krkr2Profile.h"
#include "MotionTraceWeb.h"
#include "PrivateMotionGLL.h"
#include "RenderManager.h"
#include "SourceCache.h"
#include "ncbind.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

// G8：本文件不再直接调用 GL。模板与混合都经渲染管理器
// （HasStencil / BeginStencil / SetStencilState / EndStencil、
// OperateTriangles），所以 GLES2/GL2 与 ogl 公共头的包含已删除。

using namespace motion::internal;
using namespace motion::internal::render_detail;

namespace motion {
    namespace {
        using PreparedRenderItem = detail::PlayerRuntime::PreparedRenderItem;

        // Temporary diagnostic (KRKR2_MOTION_DEBUG_RECT): paint a red square
        // into a layer's main image so a run can tell "composite broken" from
        // "render items empty".
        void paintDebugRectIfRequested(iTJSDispatch2 *layerObject) {
            const char *enabled = std::getenv("KRKR2_MOTION_DEBUG_RECT");
            if(!enabled || !*enabled) {
                return;
            }
            auto *layer = render_detail::resolveNativeLayer(layerObject);
            if(!layer) {
                if(auto *agg = detail::motionDebugAggregate()) {
                    agg->note("debugRect", "no native layer");
                }
                return;
            }
            const int w = std::min<tjs_int>(240, layer->GetWidth());
            const int h = std::min<tjs_int>(240, layer->GetHeight());
            void *pixels = nullptr;
            {
                // 只覆盖左上角 w×h，纯覆写不读旧像素。
                tTVPMainImageWriteScope writeScope(layer, tTVPRect(0, 0, w, h),
                                                   false);
                pixels = writeScope.Buffer;
                if(pixels) {
                    const auto pitch = layer->GetMainImagePixelBufferPitch();
                    for(int y = 0; y < h; ++y) {
                        auto *row = static_cast<unsigned char *>(pixels) +
                            static_cast<size_t>(y) * pitch;
                        for(int x = 0; x < w; ++x) {
                            row[x * 4 + 0] = 0;
                            row[x * 4 + 1] = 0;
                            row[x * 4 + 2] = 255;
                            row[x * 4 + 3] = 255;
                        }
                    }
                }
            }
            if(!pixels) {
                if(auto *agg = detail::motionDebugAggregate()) {
                    agg->note("debugRect",
                              fmt::format("no pixel buffer size={}x{}",
                                          layer->GetWidth(),
                                          layer->GetHeight()));
                }
                return;
            }
            layer->Update(false);
            if(auto *agg = detail::motionDebugAggregate()) {
                agg->note("debugRectPainted",
                          fmt::format("layer={} size={}x{}",
                                      static_cast<const void *>(layer),
                                      layer->GetWidth(), layer->GetHeight()));
            }
        }

        std::array<tTVPPointD, 6> makeTextureQuad(double w, double h) {
            return { {
                { 0.0, 0.0 },
                { w, 0.0 },
                { 0.0, h },
                { w, 0.0 },
                { 0.0, h },
                { w, h },
            } };
        }

        std::array<tTVPPointD, 6>
        makeAffineTargetQuad(const PreparedRenderItem &item, double xOffset,
                             double yOffset) {
            return { {
                { item.corners[0] + xOffset, item.corners[1] + yOffset },
                { item.corners[2] + xOffset, item.corners[3] + yOffset },
                { item.corners[6] + xOffset, item.corners[7] + yOffset },
                { item.corners[2] + xOffset, item.corners[3] + yOffset },
                { item.corners[6] + xOffset, item.corners[7] + yOffset },
                { item.corners[4] + xOffset, item.corners[5] + yOffset },
            } };
        }

        std::vector<tTVPPointD>
        tessellateBezierPatch(const std::vector<float> &controlPoints, int divx,
                              int divy, double xOffset, double yOffset) {
            std::vector<tTVPPointD> out;
            if(controlPoints.size() < 32u || divx < 2 || divy < 2) {
                return out;
            }
            const auto cubicBlend = [](double p0, double p1, double p2,
                                       double p3, double t) {
                const double mt = 1.0 - t;
                return mt * mt * mt * p0 + 3.0 * mt * mt * t * p1 +
                    3.0 * mt * t * t * p2 + t * t * t * p3;
            };
            const auto samplePatch = [&](double u, double v) {
                tTVPPointD curve[4];
                for(int row = 0; row < 4; ++row) {
                    const size_t base = static_cast<size_t>(row) * 8u;
                    curve[row].x = cubicBlend(
                        controlPoints[base + 0], controlPoints[base + 2],
                        controlPoints[base + 4], controlPoints[base + 6], u);
                    curve[row].y = cubicBlend(
                        controlPoints[base + 1], controlPoints[base + 3],
                        controlPoints[base + 5], controlPoints[base + 7], u);
                }
                return tTVPPointD{
                    cubicBlend(curve[0].x, curve[1].x, curve[2].x, curve[3].x,
                               v) +
                        xOffset,
                    cubicBlend(curve[0].y, curve[1].y, curve[2].y, curve[3].y,
                               v) +
                        yOffset,
                };
            };
            out.reserve(static_cast<size_t>(divx) * static_cast<size_t>(divy));
            for(int y = 0; y < divy; ++y) {
                const double v =
                    static_cast<double>(y) / static_cast<double>(divy - 1);
                for(int x = 0; x < divx; ++x) {
                    const double u =
                        static_cast<double>(x) / static_cast<double>(divx - 1);
                    out.push_back(samplePatch(u, v));
                }
            }
            return out;
        }

        std::vector<tTVPPointD>
        buildOffsetMeshPoints(const std::vector<float> &points, double xOffset,
                              double yOffset) {
            std::vector<tTVPPointD> out;
            out.reserve(points.size() / 2u);
            for(size_t i = 0; i + 1 < points.size(); i += 2) {
                out.push_back({ points[i] + xOffset, points[i + 1] + yOffset });
            }
            return out;
        }

        bool shouldQueuePrivateMotionGLLRenderItemLike_0x6DE738(
            const PreparedRenderItem &item, bool preview) {
            if((item.blendMode & 0xF) == 6 || item.skipFlag0 ||
               item.rawFlag16 || item.opacity == 0) {
                return false;
            }
            if(preview && !item.skipFlag1) {
                return false;
            }
            return !item.sourceKey.empty();
        }

        int privateMotionGLLOpacityLike_0x6DE738(const PreparedRenderItem &item,
                                                 bool preview) {
            int opacity = item.opacity;
            if(preview) {
                opacity = opacity >= 0 ? opacity / 2 : (opacity + 1) / 2;
            }
            return opacity;
        }

        void populatePrivateMotionGLLPointsLike_0x6DE738(
            const PreparedRenderItem &item,
            PrivateMotionGLLRenderItemInputLike_0x6DE738 &queueItem) {
            if(item.meshType == 0) {
                queueItem.points = {
                    { item.corners[0], item.corners[1] },
                    { item.corners[2], item.corners[3] },
                    { item.corners[6], item.corners[7] },
                };
                return;
            }

            queueItem.points.reserve(item.meshPoints.size() / 2u);
            for(size_t i = 0; i + 1 < item.meshPoints.size(); i += 2) {
                queueItem.points.push_back(
                    { item.meshPoints[i], item.meshPoints[i + 1] });
            }
        }

        unsigned int d3dPackedColorWithOpacity(const PreparedRenderItem &item,
                                               int opacity) {
            const auto base = item.packedColors[0];
            const auto rgb =
                base == 0xFF808080u ? 0x00FFFFFFu : (base & 0x00FFFFFFu);
            return rgb | (static_cast<unsigned int>(opacity) << 24u);
        }

        tTVPLayerType accurateSlaLayerTypeLike_0x6C9CA8(int rawBlendMode) {
            switch(rawBlendMode & 0x0F) {
                case 1:
                    return ltPsAdditive;
                case 2:
                case 5:
                    return ltPsSubtractive;
                case 3:
                    return ltPsMultiplicative;
                case 4:
                    return ltPsScreen;
                default:
                    return ltAlpha;
            }
        }

        // KRKR2_MOTION_SKIP_SRC=<comma separated source prefixes>: drop
        // matching items from the render list. Diagnostic switch for
        // attributing a patch to what it draws, e.g. "src/#custom" to disable
        // the custom parts. The environment is parsed once per process; the
        // per-prepare pass snapshots this object so the hot item loop never
        // calls getenv and pays a single precomputed `active` test when the
        // switch is off.
        struct SkipSourceEnv {
            std::vector<std::string> prefixes;
            bool active = false;

            bool matches(const std::string &sourceKey) const {
                for(const auto &prefix : prefixes) {
                    if(sourceKey.rfind(prefix, 0) == 0) {
                        return true;
                    }
                }
                return false;
            }
        };

        const SkipSourceEnv &skipSourceEnv() {
            static const SkipSourceEnv env = [] {
                SkipSourceEnv out;
                const char *raw = std::getenv("KRKR2_MOTION_SKIP_SRC");
                if(!raw) {
                    return out;
                }
                std::string list(raw);
                size_t start = 0;
                while(start <= list.size()) {
                    const size_t comma = list.find(',', start);
                    const std::string item = list.substr(
                        start,
                        comma == std::string::npos ? std::string::npos
                                                   : comma - start);
                    if(!item.empty()) {
                        out.prefixes.push_back(item);
                    }
                    if(comma == std::string::npos) {
                        break;
                    }
                    start = comma + 1;
                }
                out.active = !out.prefixes.empty();
                return out;
            }();
            return env;
        }

        bool
        shouldRenderAccurateSlaItemLike_0x6C9CA8(const PreparedRenderItem &item,
                                                 const SkipSourceEnv &skipEnv) {
            return (item.blendMode & 0xF) != 6 && !item.skipFlag0 &&
                !item.rawFlag16 && item.opacity != 0 &&
                !item.sourceKey.empty() &&
                !isStructuralSource(item.sourceKey) &&
                !(skipEnv.active && skipEnv.matches(item.sourceKey));
        }

        bool shouldRenderAccurateSlaItemLike_0x6C9CA8(
            const PreparedRenderItem &item) {
            return shouldRenderAccurateSlaItemLike_0x6C9CA8(item,
                                                            skipSourceEnv());
        }

        bool computeAccurateSlaClipLike_0x6C9CA8(const PreparedRenderItem &item,
                                                 int canvasWidth,
                                                 int canvasHeight,
                                                 RenderClipRect &out) {
            float clipLeft = std::max(item.paintBox[0], 0.0f);
            float clipTop = std::max(item.paintBox[1], 0.0f);
            float clipRight =
                std::min(item.paintBox[2], static_cast<float>(canvasWidth));
            float clipBottom =
                std::min(item.paintBox[3], static_cast<float>(canvasHeight));

            if(item.hasViewport && item.viewport[2] >= item.viewport[0] &&
               item.viewport[3] >= item.viewport[1]) {
                clipLeft = std::max(
                    clipLeft, static_cast<float>(std::floor(item.viewport[0])));
                clipTop = std::max(
                    clipTop, static_cast<float>(std::floor(item.viewport[1])));
                clipRight = std::min(
                    clipRight, static_cast<float>(std::ceil(item.viewport[2])));
                clipBottom =
                    std::min(clipBottom,
                             static_cast<float>(std::ceil(item.viewport[3])));
            }

            if(!(clipLeft < clipRight && clipTop < clipBottom)) {
                if(auto *agg = detail::motionDebugAggregate()) {
                    agg->note("clipReject " + item.sourceKey.substr(0, 48),
                              fmt::format("paintBox=[{:.2f},{:.2f},{:.2f},"
                                          "{:.2f}] viewport={} "
                                          "[{:.2f},{:.2f},{:.2f},{:.2f}]",
                                          item.paintBox[0], item.paintBox[1],
                                          item.paintBox[2], item.paintBox[3],
                                          item.hasViewport ? 1 : 0,
                                          item.viewport[0], item.viewport[1],
                                          item.viewport[2], item.viewport[3]));
                }
                return false;
            }

            out.left = static_cast<int>(clipLeft);
            out.top = static_cast<int>(clipTop);
            out.right = static_cast<int>(clipRight);
            out.bottom = static_cast<int>(clipBottom);
            return out.left < out.right && out.top < out.bottom;
        }

        iTJSDispatch2 *
        resolveLayerWindowObjectLike_0x6CE19C(iTJSDispatch2 *targetLayerObject,
                                              tTJSVariant &ownerStorage) {
            ownerStorage.Clear();
            if(!targetLayerObject) {
                return nullptr;
            }
            if(TJS_FAILED(targetLayerObject->PropGet(0, TJS_W("window"),
                                                     nullptr, &ownerStorage,
                                                     targetLayerObject))) {
                return nullptr;
            }
            return ownerStorage.Type() == tvtObject
                ? ownerStorage.AsObjectNoAddRef()
                : nullptr;
        }

        bool setLayerSizeLike_0x6CE19C(iTJSDispatch2 *layerObject, int width,
                                       int height) {
            if(!layerObject || width <= 0 || height <= 0) {
                return false;
            }
            tTJSVariant widthArg(width);
            tTJSVariant heightArg(height);
            tTJSVariant *args[] = { &widthArg, &heightArg };
            return TJS_SUCCEEDED(layerObject->FuncCall(
                0, TJS_W("setSize"), nullptr, nullptr, 2, args, layerObject));
        }

        bool piledCopyLayerLike_0x6CE938(iTJSDispatch2 *destinationObject,
                                         iTJSDispatch2 *sourceObject, int width,
                                         int height) {
            auto *destination = resolveNativeLayer(destinationObject);
            auto *source = resolveNativeLayer(sourceObject);
            if(!destination || !source || width <= 0 || height <= 0) {
                return false;
            }
            const tTVPRect sourceRect(0, 0, width, height);
            destination->PiledCopy(0, 0, source, sourceRect);
            return true;
        }

        iTJSDispatch2 *ensureAccurateSlaStateLayerLike_0x6C6B48(
            tTJSVariant &slot, iTJSDispatch2 *layerTreeOwnerObject,
            iTJSDispatch2 *parentLayerObject, tTVPLayerType layerType) {
            if(!parentLayerObject && layerTreeOwnerObject) {
                parentLayerObject =
                    resolvePrimaryLayerObject(layerTreeOwnerObject);
            }

            iTJSDispatch2 *layerObject =
                slot.Type() == tvtObject ? slot.AsObjectNoAddRef() : nullptr;
            if(!layerObject) {
                if(!layerTreeOwnerObject) {
                    return nullptr;
                }
                layerObject =
                    createLayerObject(layerTreeOwnerObject, parentLayerObject);
                if(!layerObject) {
                    return nullptr;
                }
                slot = tTJSVariant(layerObject, layerObject);
                layerObject->Release();
                layerObject = slot.AsObjectNoAddRef();
            }

            auto *layer = resolveNativeLayer(layerObject);
            if(!layer) {
                return nullptr;
            }
            if(parentLayerObject) {
                if(auto *parentLayer = resolveNativeLayer(parentLayerObject);
                   parentLayer && layer->GetParent() != parentLayer) {
                    layer->SetParent(parentLayer);
                }
            }
            layer->SetType(layerType);
            layer->SetAbsoluteOrderMode(false);
            return layerObject;
        }

        // 现有方法名（全仓库没有 *_color* / *_AlphaTest 名字）。t8 给这些对象
        // 挂了 color / alpha_threshold 可选参数，能力按 EnumParameterID 查询。
        const char *blendMethodNameForD3DBlend(int blendLowNibble,
                                               bool alphaOpAdd) {
            switch(blendLowNibble) {
                case 1:
                    return "PsAddBlend";
                case 2:
                case 5:
                    return "PsSubBlend";
                case 3:
                    return "PsMulBlend";
                case 4:
                    return "PsScreenBlend";
                default:
                    // captureCanvas copies RGBA into a layer. AlphaBlend keeps
                    // the cleared target alpha at zero, hiding the drawn RGB.
                    return alphaOpAdd ? "AlphaBlend_a" : "AlphaBlend_d";
            }
        }

        iTVPRenderMethod *
        selectD3DRenderMethod(int blendLowNibble, unsigned int color,
                              bool alphaOpAdd, bool alphaTest, int opacity,
                              iTVPTexture2D *target, const tTVPRect &clipRect,
                              const tTVPPointD *quad4, iTVPTexture2D *source,
                              const tTVPRect &sourceRect) {
            // 与 PrivateMotionGLL 的 select* 共用同一份实现：按
            // color/alpha_threshold 的能力查询选方法，且先用 t42 的三角预判
            // WillTakeOverTriangles 判断这一笔会不会被接管；会回退的笔用软件
            // 方法对象（否则软件侧静默丢参数、计 blendColorDropped）。
            return selectMotionBlendMethod(
                TVPGetRenderManager(),
                blendMethodNameForD3DBlend(blendLowNibble, alphaOpAdd), color,
                alphaTest, opacity, target, clipRect, quad4, source,
                sourceRect);
        }

        bool markStencilMaskChainLike_0x6ADFBC(PreparedRenderItem *item,
                                               std::uint8_t ref) {
            if(!item) {
                return false;
            }
            bool hasDrawableMaskTarget = false;
            for(auto *ancestor = item; ancestor;
                ancestor = ancestor->parentItem) {
                ancestor->stencilMaskRef = ref;
                if(!ancestor->rawFlag16 && !ancestor->skipFlag0 &&
                   ancestor->opacity != 0) {
                    hasDrawableMaskTarget = true;
                }
                for(auto *child : ancestor->childItems) {
                    if(!child || child == ancestor) {
                        continue;
                    }
                    child->stencilMaskRef = ref;
                    if(!child->rawFlag16 && !child->skipFlag0 &&
                       child->opacity != 0) {
                        hasDrawableMaskTarget = true;
                    }
                }
            }
            return hasDrawableMaskTarget;
        }

        int
        assignStencilRefsLike_0x6ADFBC(std::vector<PreparedRenderItem> &items) {
            for(auto &item : items) {
                item.stencilMaskRef = 0;
                item.stencilWriteRef = 0;
            }

            int stencilCount = 0;
            for(auto &item : items) {
                if((item.blendMode & 0xF) == 6 || !item.drawFlag ||
                   item.rawFlag16 || item.opacity == 0 || !item.parentItem) {
                    continue;
                }
                if(stencilCount >= 255) {
                    break;
                }
                const auto ref = static_cast<std::uint8_t>(++stencilCount);
                item.stencilWriteRef = ref;
                if(!markStencilMaskChainLike_0x6ADFBC(item.parentItem, ref)) {
                    item.stencilWriteRef = 0;
                }
            }
            return stencilCount;
        }

        bool operateD3DAffine(iTVPRenderMethod *method, iTVPTexture2D *target,
                              const tTVPRect &targetRect,
                              const PreparedRenderItem &item,
                              iTVPTexture2D *sourceTexture) {
            auto dst = makeAffineTargetQuad(item, 0.5, 0.5);
            auto src = makeTextureQuad(sourceTexture->GetWidth(),
                                       sourceTexture->GetHeight());
            tRenderTexQuadArray::Element srcTex[] = {
                tRenderTexQuadArray::Element(sourceTexture, src.data())
            };
            TVPGetRenderManager()->OperateTriangles(
                method, 2, target, target, targetRect, dst.data(),
                tRenderTexQuadArray(srcTex));
            return true;
        }

        bool operateD3DMesh(iTVPRenderMethod *method, iTVPTexture2D *target,
                            const tTVPRect &targetRect,
                            const PreparedRenderItem &item,
                            iTVPTexture2D *sourceTexture,
                            const std::vector<tTVPPointD> &meshPoints) {
            if(item.meshDivX < 2 || item.meshDivY < 2 ||
               meshPoints.size() < static_cast<size_t>(item.meshDivX) *
                       static_cast<size_t>(item.meshDivY)) {
                return false;
            }

            const double srcW = sourceTexture->GetWidth();
            const double srcH = sourceTexture->GetHeight();
            for(int y = 0; y < item.meshDivY - 1; ++y) {
                const double v0 = static_cast<double>(y) /
                    static_cast<double>(item.meshDivY - 1);
                const double v1 = static_cast<double>(y + 1) /
                    static_cast<double>(item.meshDivY - 1);
                for(int x = 0; x < item.meshDivX - 1; ++x) {
                    const double u0 = static_cast<double>(x) /
                        static_cast<double>(item.meshDivX - 1);
                    const double u1 = static_cast<double>(x + 1) /
                        static_cast<double>(item.meshDivX - 1);
                    const auto &p0 = meshPoints[y * item.meshDivX + x];
                    const auto &p1 = meshPoints[y * item.meshDivX + x + 1];
                    const auto &p2 = meshPoints[(y + 1) * item.meshDivX + x];
                    const auto &p3 =
                        meshPoints[(y + 1) * item.meshDivX + x + 1];
                    std::array<tTVPPointD, 6> dst{ {
                        p0,
                        p1,
                        p2,
                        p1,
                        p2,
                        p3,
                    } };
                    std::array<tTVPPointD, 6> src{ {
                        { std::floor(srcW * u0), std::floor(srcH * v0) },
                        { std::ceil(srcW * u1), std::floor(srcH * v0) },
                        { std::floor(srcW * u0), std::ceil(srcH * v1) },
                        { std::ceil(srcW * u1), std::floor(srcH * v0) },
                        { std::floor(srcW * u0), std::ceil(srcH * v1) },
                        { std::ceil(srcW * u1), std::ceil(srcH * v1) },
                    } };
                    tRenderTexQuadArray::Element srcTex[] = {
                        tRenderTexQuadArray::Element(sourceTexture, src.data())
                    };
                    TVPGetRenderManager()->OperateTriangles(
                        method, 2, target, target, targetRect, dst.data(),
                        tRenderTexQuadArray(srcTex));
                }
            }
            return true;
        }

        bool
        shouldSkipD3DRenderItemLike_0x6ADFBC(const PreparedRenderItem &item,
                                             bool preview) {
            if((item.blendMode & 0xF) == 6) {
                return true;
            }
            if(item.skipFlag0 || item.rawFlag16) {
                return true;
            }
            return preview && item.skipFlag1;
        }
    } // namespace

    bool Player::renderViaSharedD3DAdaptor(iTJSDispatch2 *targetLayerObject) {
        if(!targetLayerObject) {
            return false;
        }

        auto *resolvedTarget = targetLayerObject;
        tTJSVariant wrapper(targetLayerObject, targetLayerObject);
        if(auto *resolved = tryResolveLayerDispatch(wrapper)) {
            resolvedTarget = resolved;
        }

        auto *targetLayer = resolveNativeLayer(resolvedTarget);
        if(!targetLayer) {
            return false;
        }

        auto *sharedAdaptor = ensureSharedD3DAdaptor(resolvedTarget);
        if(!sharedAdaptor) {
            return false;
        }

        if(!renderToD3DAdaptor(sharedAdaptor)) {
            return false;
        }

        if(sharedAdaptor->getWidth() > 0 && sharedAdaptor->getHeight() > 0) {
            targetLayer->SetSize(sharedAdaptor->getWidth(),
                                 sharedAdaptor->getHeight());
        }
        targetLayer->SetVisible(true);

        tTJSVariant targetVar(resolvedTarget, resolvedTarget);
        tTJSVariant *args[] = { &targetVar };
        if(TJS_FAILED(
               sharedAdaptor->captureCanvas(nullptr, 1, args, nullptr))) {
            return false;
        }

        targetLayer->Update(false);
        _runtime->lastCanvas = tTJSVariant(resolvedTarget, resolvedTarget);
        return true;
    }


    iTJSDispatch2 *Player::resolveSeparateLayerRenderTarget(
        SeparateLayerAdaptor *sla, int &canvasWidth, int &canvasHeight) {
        canvasWidth = 0;
        canvasHeight = 0;
        const auto motionPath = _runtime && _runtime->activeMotion
            ? _runtime->activeMotion->path
            : std::string{};
        auto traceResolveFailure = [&](const char *reason,
                                       const tTJSVariant &target,
                                       iTJSDispatch2 *targetLayerObject) {
            iTJSDispatch2 *targetObject = nullptr;
            iTJSDispatch2 *targetObjThis = nullptr;
            if(target.Type() == tvtObject && target.AsObjectNoAddRef()) {
                const auto closure = target.AsObjectClosureNoAddRef();
                targetObject = closure.Object;
                targetObjThis = closure.ObjThis;
            }
            detail::logoChainTraceLogf(
                motionPath, "sla.resolveTarget.fail", "0x6D5948",
                _clampedEvalTime,
                "reason={} targetType={} targetObject={} targetObjThis={} "
                "targetLayer={} canvas={}x{}",
                reason ? reason : "<unknown>", static_cast<int>(target.Type()),
                static_cast<const void *>(targetObject),
                static_cast<const void *>(targetObjThis),
                static_cast<const void *>(targetLayerObject), canvasWidth,
                canvasHeight);
        };
        if(!sla) {
            return nullptr;
        }

        const auto originalOwnerLayer = sla->getOwnerVariant();
        const auto originalTargetLayer = sla->getTargetLayer();

        // libkrkr2.so Player_ResolveSLATarget @ 0x6D5948 constructs
        // PrivateMotionGLL(owner, targetLayer) from SLA+0 and SLA+20, then
        // stores it in SLA+40. targetLayer remains the original SLA+20
        // variant; only this local variable is reduced like sub_A7A050.
        iTJSDispatch2 *targetLayerObject =
            tryResolveLayerDispatch(originalTargetLayer);
        if(!targetLayerObject) {
            traceResolveFailure("no-target-layer", originalTargetLayer,
                                targetLayerObject);
            return nullptr;
        }

        if(!queryLayerCanvasSize(targetLayerObject, canvasWidth,
                                 canvasHeight)) {
            traceResolveFailure("no-canvas-size", originalTargetLayer,
                                targetLayerObject);
            return nullptr;
        }

        iTJSDispatch2 *renderTarget = ensurePrivateMotionGLLLike_0x6D5948(
            *sla, originalOwnerLayer, originalTargetLayer, targetLayerObject,
            canvasWidth, canvasHeight);
        if(!renderTarget) {
            traceResolveFailure("ensure-private-target-failed",
                                originalTargetLayer, targetLayerObject);
            return nullptr;
        }

        return renderTarget;
    }

    bool Player::renderMotionFrameToTarget(iTJSDispatch2 *renderTargetObject,
                                           tjs_int canvasWidth,
                                           tjs_int canvasHeight,
                                           const char *traceFunc) {
        if(!renderTargetObject || canvasWidth <= 0 || canvasHeight <= 0) {
            return false;
        }
        auto *renderLayer =
            resolvePrivateMotionGLLNativeLike_0x6DE24C(renderTargetObject);
        if(!renderLayer) {
            return false;
        }

        clearPrivateMotionGLLRenderQueueLike_0x6DE738(renderTargetObject);
        const auto motionPath = _runtime && _runtime->activeMotion
            ? _runtime->activeMotion->path
            : std::string{};
        detail::logoChainTraceLogf(
            motionPath, "sla.renderMotionFrame", "0x6DE738", _clampedEvalTime,
            "target={} canvas={}x{} route={}",
            static_cast<const void *>(renderTargetObject), canvasWidth,
            canvasHeight, traceFunc ? traceFunc : "0x6DE738");

        // Player_ResolveSLATarget @ 0x6D5948 owns PrivateMotionGLL sizing;
        // Player_RenderMotionFrame @ 0x6DE738 only emits render commands.
        buildRenderCommands(canvasWidth, canvasHeight);
        if(_runtime && _runtime->sourceCacheNative) {
            for(const auto &item : _runtime->preparedRenderItems) {
                if(!shouldQueuePrivateMotionGLLRenderItemLike_0x6DE738(
                       item, _preview)) {
                    continue;
                }
                auto *sourceTexture =
                    _runtime->sourceCacheNative->loadRenderSourceTextureByName(
                        detail::widen(item.sourceKey), item.srcRef,
                        item.blendMode, item.packedColors);
                PrivateMotionGLLRenderItemInputLike_0x6DE738 queueItem;
                queueItem.opacity =
                    privateMotionGLLOpacityLike_0x6DE738(item, _preview);
                queueItem.stencilMaskRef = item.stencilMaskRef;
                queueItem.stencilWriteRef = item.stencilWriteRef;
                queueItem.blendMode = item.blendMode;
                queueItem.geometryType = item.meshType;
                queueItem.meshDivX = item.meshDivX;
                queueItem.meshDivY = item.meshDivY;
                queueItem.packedColors = item.packedColors;
                if(sourceTexture) {
                    queueItem.sourceRect = {
                        0,
                        0,
                        static_cast<std::int32_t>(sourceTexture->GetWidth()),
                        static_cast<std::int32_t>(sourceTexture->GetHeight()),
                    };
                    queueItem.sourceTexture = sourceTexture;
                }
                populatePrivateMotionGLLPointsLike_0x6DE738(item, queueItem);
                appendPrivateMotionGLLRenderItemLike_0x6DE738(
                    renderTargetObject, queueItem);
            }
            detail::logoChainTraceLogf(
                motionPath, "sla.renderMotionFrame.queue", "0x6DE738",
                _clampedEvalTime, "queuedItems={}",
                privateMotionGLLRenderQueueSizeLike_0x6DE738(
                    renderTargetObject));
        }
        // Player_DrawSLA @ 0x6D5658 calls Player_RenderMotionFrame @ 0x6DE738
        // only to populate the private +824 queue; Layer_UpdateRect @ 0x800F4C
        // later dispatches __Private_Motion_GLLayer::Draw_GPU @ 0x6DD56C.
        return true;
    }

    bool Player::renderAccurateSlaLike_0x6C9CA8(
        SeparateLayerAdaptor *sla, iTJSDispatch2 *slaObject,
        iTJSDispatch2 *targetLayerObject, tjs_int canvasWidth,
        tjs_int canvasHeight) {
        if(!sla || !slaObject || !targetLayerObject || canvasWidth <= 0 ||
           canvasHeight <= 0 || !_runtime || !_runtime->activeMotion ||
           !_runtime->sourceCacheNative) {
            return false;
        }

        const auto motionPath = _runtime->activeMotion->path;

        buildRenderCommands(canvasWidth, canvasHeight);

        iTJSDispatch2 *layerTreeOwner = resolveMainWindowOwnerObject();
        if(!layerTreeOwner) {
            layerTreeOwner = targetLayerObject;
        }

        struct AccurateSlaStateScope {
            SeparateLayerAdaptor *sla = nullptr;
            explicit AccurateSlaStateScope(SeparateLayerAdaptor *value) :
                sla(value) {
                if(sla) {
                    sla->beginAccurateRenderPassLike_0x6C9CA8();
                }
            }
            ~AccurateSlaStateScope() {
                if(sla) {
                    sla->endAccurateRenderPassLike_0x6C9CA8();
                }
            }
        } stateScope(sla);

        struct AccurateSlaItemLayer {
            iTJSDispatch2 *object = nullptr;
            bool createdOrChanged = true;
        };

        auto ensureAccurateSlaItemLayer =
            [&](PreparedRenderItem &item,
                tTVPLayerType layerType) -> AccurateSlaItemLayer {
            const tjs_int stateLayerId = item.layerId;
            if(stateLayerId == 0) {
                return { ensureReusableLayerObject(
                             item.leafLayer, layerTreeOwner, targetLayerObject,
                             layerType, false),
                         true };
            }

            NativeSLAPayloadLike_0x6DCD0C payload;
            payload.type = static_cast<tjs_int>(layerType);
            payload.visible = true;
            payload.key = detail::widen(item.sourceKey);
            payload.flags = item.blendMode;
            payload.affine = { item.paintBox[0], item.paintBox[1],
                               item.paintBox[2], item.paintBox[3],
                               item.viewport[0], item.viewport[1],
                               item.viewport[2], item.viewport[3] };
            bool createdOrChanged = false;
            tTJSVariant layerVariant = sla->resolveRenderLayerNodeLike_0x6C6B48(
                static_cast<tjs_uint32>(stateLayerId), payload, slaObject,
                createdOrChanged);

            auto *layerObject = tryResolveLayerDispatch(layerVariant);
            if(!layerObject) {
                return {};
            }

            item.rawFlag20 = true;
            persistNativeRenderItemFieldLifetimeLike_0x6C4E28(item);
            item.leafLayer = layerVariant;
            return { layerObject, createdOrChanged };
        };

        if(std::getenv("KRKR2_MOTION_DEBUG_RECT")) {
            int withBox = 0, withSrc = 0, withIcon = 0;
            std::string firstIcon;
            for(const auto &item : _runtime->preparedRenderItems) {
                if(item.paintBox[2] > item.paintBox[0] &&
                   item.paintBox[3] > item.paintBox[1]) {
                    ++withBox;
                }
                if(!item.sourceKey.empty()) {
                    ++withSrc;
                }
                if(item.sourceKey.rfind("src/", 0) == 0) {
                    ++withIcon;
                    if(firstIcon.empty()) {
                        firstIcon = item.sourceKey;
                    }
                }
            }
            if(auto *agg = detail::motionDebugAggregate()) {
                agg->note(
                    "dam",
                    fmt::format("[{:.4f},{:.4f},{:.4f},{:.4f},{:.2f},{:.2f}]",
                                _runtime->drawAffineMatrix[0],
                                _runtime->drawAffineMatrix[1],
                                _runtime->drawAffineMatrix[2],
                                _runtime->drawAffineMatrix[3],
                                _runtime->drawAffineMatrix[4],
                                _runtime->drawAffineMatrix[5]));
                agg->note(
                    "scaleState",
                    fmt::format("state={} rootPos=({:.1f},{:.1f}) "
                                "rootScale=({:.3f},{:.3f})",
                                _emoteScaleState.value,
                                _runtime->nodes.empty()
                                    ? 0.0
                                    : _runtime->nodes[0].accumulated.posX,
                                _runtime->nodes.empty()
                                    ? 0.0
                                    : _runtime->nodes[0].accumulated.posY,
                                _runtime->nodes.empty()
                                    ? 0.0
                                    : _runtime->nodes[0].accumulated.scaleX,
                                _runtime->nodes.empty()
                                    ? 0.0
                                    : _runtime->nodes[0].accumulated.scaleY));
            }
            if(auto *agg = detail::motionDebugAggregate()) {
                agg->note(
                    "prepare",
                    fmt::format(
                        "path={} items={} withBox={} withSrc={} icons={} "
                        "firstIcon={}",
                        _runtime->activeMotion ? _runtime->activeMotion->path
                                               : "?",
                        static_cast<int>(_runtime->preparedRenderItems.size()),
                        withBox, withSrc, withIcon, firstIcon.substr(0, 48)));
            }
            static bool dumpedOnce = false;
            if(!dumpedOnce) {
                dumpedOnce = true;
                int index = 0;
                for(const auto &item : _runtime->preparedRenderItems) {
                    G_PluginLog.warn(
                        "motion debug: item[{}] node={} label={} src={} "
                        "opacity={} blend={} "
                        "skip0={} flag16={} paintBox=[{:.1f},{:.1f},{:.1f},"
                        "{:.1f}] viewport={} [{:.1f},{:.1f},{:.1f},{:.1f}] "
                        "renderable={}",
                        index++, item.nodeIndex,
                        item.nodeIndex >= 0 &&
                                static_cast<size_t>(item.nodeIndex) <
                                    _runtime->nodes.size()
                            ? _runtime->nodes[item.nodeIndex].layerName
                            : std::string("<none>"),
                        item.sourceKey.substr(0, 48),
                        static_cast<int>(item.opacity),
                        static_cast<int>(item.blendMode & 0xF),
                        item.skipFlag0 ? 1 : 0, item.rawFlag16 ? 1 : 0,
                        item.paintBox[0], item.paintBox[1], item.paintBox[2],
                        item.paintBox[3], item.hasViewport ? 1 : 0,
                        item.viewport[0], item.viewport[1], item.viewport[2],
                        item.viewport[3],
                        shouldRenderAccurateSlaItemLike_0x6C9CA8(item) ? 1 : 0);
                }
            }
            int structural = 0, image = 0;
            for(const auto &item : _runtime->preparedRenderItems) {
                const bool structuralItem =
                    item.sourceKey.rfind("blank/", 0) == 0 ||
                    item.sourceKey.rfind("motion/", 0) == 0 ||
                    item.sourceKey.rfind("src/blank/", 0) == 0 ||
                    item.sourceKey.rfind("layout", 0) == 0;
                if(structuralItem) {
                    ++structural;
                } else {
                    ++image;
                }
            }
            if(auto *agg = detail::motionDebugAggregate()) {
                agg->note(
                    "prepared",
                    fmt::format(
                        "total={} structural={} image={} topLevel={}",
                        static_cast<int>(_runtime->preparedRenderItems.size()),
                        structural, image,
                        static_cast<int>(
                            _runtime->preparedRenderItemsTopLevel.size())));
            }
        }
        int renderedItems = 0;
        int debugItems = 0, debugSkipClip = 0, debugSkipNoLayer = 0,
            debugSkipNoSource = 0, debugSkipCopy = 0;
        struct RenderedSlaLayer {
            iTJSDispatch2 *object = nullptr;
            RenderClipRect clip;
            int nodeIndex = 0;
        };
        std::map<std::pair<const void *, int>, RenderedSlaLayer>
            renderedSlaLayers;
        // Snapshot the diagnostic switch once for the whole prepare pass; the
        // per-item loop below must not re-evaluate the environment.
        const auto &skipSrcEnv = skipSourceEnv();
        for(auto *itemPtr : _runtime->preparedRenderItemsTopLevel) {
            if(!itemPtr) {
                continue;
            }
            if(!shouldRenderAccurateSlaItemLike_0x6C9CA8(*itemPtr,
                                                         skipSrcEnv)) {
                if(auto *agg = detail::motionDebugAggregate();
                   agg && itemPtr->sourceKey.rfind("src/face", 0) == 0) {
                    agg->note("reject " + itemPtr->sourceKey.substr(0, 48),
                              fmt::format(
                                  "opacity={} skip0={} flag16={} "
                                  "blend={}",
                                  static_cast<int>(itemPtr->opacity),
                                  itemPtr->skipFlag0 ? 1 : 0,
                                  itemPtr->rawFlag16 ? 1 : 0,
                                  static_cast<int>(itemPtr->blendMode & 0xF)));
                }
                continue;
            }
            auto &item = *itemPtr;
            ++debugItems;

            RenderClipRect clip;
            if(!computeAccurateSlaClipLike_0x6C9CA8(
                   item, static_cast<int>(canvasWidth),
                   static_cast<int>(canvasHeight), clip)) {
                ++debugSkipClip;
                continue;
            }

            const int clipWidth = clip.right - clip.left;
            const int clipHeight = clip.bottom - clip.top;
            const auto layerType =
                accurateSlaLayerTypeLike_0x6C9CA8(item.blendMode);
            const auto itemLayerResult =
                ensureAccurateSlaItemLayer(item, layerType);
            auto *itemLayerObject = itemLayerResult.object;
            auto *itemLayer = resolveNativeLayer(itemLayerObject);
            if(!itemLayerObject || !itemLayer) {
                ++debugSkipNoLayer;
                continue;
            }

            if(itemLayerResult.createdOrChanged) {
                tTJSVariant sourceObject =
                    _runtime->sourceCacheNative->loadRenderSourceByName(
                        detail::widen(item.sourceKey), item.srcRef,
                        item.blendMode, item.packedColors, layerTreeOwner,
                        targetLayerObject);
                if(sourceObject.Type() != tvtObject ||
                   !sourceObject.AsObjectNoAddRef()) {
                    ++debugSkipNoSource;
                    if(auto *agg = detail::motionDebugAggregate()) {
                        agg->note("sourceMiss " + item.sourceKey.substr(0, 64),
                                  fmt::format("layerId={}", item.layerId));
                    }
                    continue;
                }
                auto *sourceLayerObject = sourceObject.AsObjectNoAddRef();
                auto *sourceLayer = resolveNativeLayer(sourceLayerObject);
                auto *sourceImage =
                    sourceLayer ? sourceLayer->GetMainImage() : nullptr;
                if(!sourceImage || sourceImage->GetWidth() <= 0 ||
                   sourceImage->GetHeight() <= 0 ||
                   !setLayerSizeLike_0x6CE19C(itemLayerObject, clipWidth,
                                              clipHeight)) {
                    ++debugSkipNoSource;
                    continue;
                }

                const tTVPRect sourceRect(
                    0, 0, static_cast<tjs_int>(sourceImage->GetWidth()),
                    static_cast<tjs_int>(sourceImage->GetHeight()));
                const float offsetX = -0.5f - static_cast<float>(clip.left);
                const float offsetY = -0.5f - static_cast<float>(clip.top);
                bool copied = false;
                if(item.meshType == 0) {
                    const auto localPts = buildAffineTrianglePoints(
                        item.corners, offsetX, offsetY);
                    itemLayer->AffineCopy(localPts.data(), sourceImage,
                                          sourceRect, motionStretchType(),
                                          true);
                    copied = true;
                } else if(item.meshType == 1 && item.meshDivX >= 2 &&
                          item.meshDivY >= 2 && !item.meshPoints.empty()) {
                    auto localMeshPoints =
                        buildMeshPoints(item.meshPoints, offsetX, offsetY);
                    itemLayer->MeshCopy(localMeshPoints.data(), item.meshDivX,
                                        item.meshDivY, sourceImage, sourceRect,
                                        motionStretchType(), true);
                    copied = true;
                } else if(item.meshType == 2 && item.meshDivX >= 2 &&
                          item.meshDivY >= 2 && !item.meshPoints.empty()) {
                    auto localMeshPoints =
                        buildMeshPoints(item.meshPoints, offsetX, offsetY);
                    itemLayer->MeshCopy(localMeshPoints.data(), item.meshDivX,
                                        item.meshDivY, sourceImage, sourceRect,
                                        motionStretchType(), true);
                    copied = true;
                }
                if(!copied) {
                    ++debugSkipCopy;
                    if(auto *agg = detail::motionDebugAggregate()) {
                        agg->note(
                            "skipCopy " + item.sourceKey.substr(0, 48),
                            fmt::format(
                                "meshType={} meshDiv=({},{}) "
                                "meshPoints={} clip=[{},{},{},{}]",
                                item.meshType, item.meshDivX, item.meshDivY,
                                static_cast<int>(item.meshPoints.size()),
                                clip.left, clip.top, clip.right, clip.bottom));
                    }
                    continue;
                }
            }

            if(auto *agg = detail::motionDebugAggregate()) {
                agg->note("rendered " + item.sourceKey.substr(0, 56),
                          fmt::format("[{},{},{},{}]", clip.left, clip.top,
                                      clip.right, clip.bottom));
            }
            itemLayer->SetPosition(clip.left, clip.top);
            itemLayer->SetType(layerType);
            itemLayer->SetVisible(true);
            itemLayer->SetOpacity(std::clamp(item.opacity, 0, 255));
            renderedSlaLayers[{
                item.nativeLifetimeOwner != nullptr
                    ? static_cast<const void *>(item.nativeLifetimeOwner)
                    : static_cast<const void *>(_runtime.get()),
                item.nodeIndex }] = { itemLayerObject, clip, item.nodeIndex };
            ++renderedItems;

#if defined(KRKR2_WASMTIME_HEADLESS)
            detail::motionTraceRecordPostDrawLayerCandidate(
                this, itemLayerObject,
                "Player::renderAccurateSla_0x6C9CA8.item.afterCopy");
#endif
            detail::logoChainTraceLogf(
                motionPath, "sla.accurate.item", "0x6C9CA8", _clampedEvalTime,
                "nodeIndex={} layerId={} clip=[{},{},{},{}] meshType={} "
                "type={} opacity={} source={}",
                item.nodeIndex, item.layerId, clip.left, clip.top, clip.right,
                clip.bottom, item.meshType, static_cast<int>(layerType),
                item.opacity, item.sourceKey);
        }

        // sdl3 maskTarget/SetMask: icons whose render stack inherited a type12
        // stencilCompositeMaskLayerList are clipped by the union of the mask
        // layers (mask alpha < 128 discarded). Layers are already rendered in
        // their final local coordinates, so apply the mask on the candidate
        // image after all item layers exist.
        std::map<std::pair<const void *, int>, int> maskedItemCounts;
        for(auto &item : _runtime->preparedRenderItems) {
            if(item.sdl3MaskRefs.empty() || !item.hasOwnSource) {
                continue;
            }
            const void *ownerKey = item.nativeLifetimeOwner != nullptr
                ? static_cast<const void *>(item.nativeLifetimeOwner)
                : static_cast<const void *>(_runtime.get());
            const auto dstIt =
                renderedSlaLayers.find({ ownerKey, item.nodeIndex });
            if(dstIt == renderedSlaLayers.end() || !dstIt->second.object) {
                continue;
            }
            const auto &dst = dstIt->second;
            const int dstWidth = dst.clip.right - dst.clip.left;
            const int dstHeight = dst.clip.bottom - dst.clip.top;
            if(dstWidth <= 0 || dstHeight <= 0) {
                continue;
            }
            // sdl3 draws all referenced mask layers into one cleared mask
            // target (source-over alpha), then draws the icon with SetMask
            // (cutoff alpha < 0.5 = 128). Accumulate the already-rendered
            // mask layers into a temporary hidden layer, then cut once.
            bool hasMaskSource = false;
            iTJSDispatch2 *maskAccumObject = ensureReusableLayerObject(
                _runtime->sdl3MaskAccumLayer, layerTreeOwner, targetLayerObject,
                ltAlpha, false);
            auto *maskAccumLayer = resolveNativeLayer(maskAccumObject);
            if(maskAccumObject && maskAccumLayer &&
               prepareLayerForRender(maskAccumObject, dstWidth, dstHeight,
                                     0x00000000)) {
                maskAccumLayer->SetVisible(false);
                for(const auto &ref : item.sdl3MaskRefs) {
                    const auto maskIt = renderedSlaLayers.find(ref);
                    if(maskIt == renderedSlaLayers.end() ||
                       !maskIt->second.object) {
                        continue;
                    }
                    const auto &maskLayer = maskIt->second;
                    auto *maskSource = resolveNativeLayer(maskLayer.object);
                    auto *maskImage =
                        maskSource ? maskSource->GetMainImage() : nullptr;
                    if(!maskImage || maskImage->GetWidth() <= 0 ||
                       maskImage->GetHeight() <= 0) {
                        continue;
                    }
                    const tTVPRect maskRect(0, 0, maskImage->GetWidth(),
                                            maskImage->GetHeight());
                    maskAccumLayer->OperateRect(
                        maskLayer.clip.left - dst.clip.left,
                        maskLayer.clip.top - dst.clip.top, maskImage, maskRect,
                        omAlpha, 255);
                    hasMaskSource = true;
                }
            }
            if(maskAccumObject && maskAccumLayer && hasMaskSource) {
                applyMotionAlphaMaskLike_0x6AF104(
                    dst.object, 0, 0, maskAccumObject, 0, 0, dstWidth,
                    dstHeight, 128, 5, 4, motionPath, _clampedEvalTime,
                    dst.nodeIndex, item.nodeIndex);
                ++maskedItemCounts[{ ownerKey, item.nodeIndex }];
            }
        }
        if(auto *agg = detail::motionDebugAggregate()) {
            agg->note(
                "accurate",
                fmt::format("items={} rendered={} skipClip={} skipNoLayer={} "
                            "skipNoSource={} skipCopy={} masked={}",
                            debugItems, renderedItems, debugSkipClip,
                            debugSkipNoLayer, debugSkipNoSource, debugSkipCopy,
                            static_cast<int>(maskedItemCounts.size())));
        }
        detail::logoChainTraceLogf(
            motionPath, "sla.accurate.rendered", "0x6C9CA8", _clampedEvalTime,
            "targetLayer={} canvas={}x{} renderedItems={}",
            static_cast<const void *>(targetLayerObject), canvasWidth,
            canvasHeight, renderedItems);
        return true;
    }

    bool Player::renderToD3DAdaptor(D3DAdaptor *adaptor) {
        if(!adaptor || adaptor->getWidth() <= 0 || adaptor->getHeight() <= 0) {
            return false;
        }
        // Guard against recursion: D3D capture can re-enter drawCompat.
        static bool s_inRenderToD3D = false;
        if(s_inRenderToD3D)
            return false;
        s_inRenderToD3D = true;
        struct Guard {
            ~Guard() { s_inRenderToD3D = false; }
        } guard;

        ensureMotionLoaded();
        if(!_runtime->activeMotion)
            return false;
        const auto motionPath = _runtime->activeMotion->path;
        detail::logoChainTraceLogf(
            motionPath, "draw.d3d", "0x6D5B90", _clampedEvalTime,
            "adaptorSize={}x{} route=D3DAdaptor_renderFromPlayer",
            adaptor->getWidth(), adaptor->getHeight());

        prepareRenderItems();
        applyPreparedRenderItemTranslateOffsets();
        return renderFromPlayerLike_0x6ADE24(adaptor);
    }

    bool Player::renderFromPlayerLike_0x6ADE24(D3DAdaptor *adaptor) {
        if(!adaptor || adaptor->getWidth() <= 0 || adaptor->getHeight() <= 0) {
            return false;
        }
        // libkrkr2.so D3DAdaptor_renderFromPlayer @ 0x6ADE24 gates the whole
        // GPU texture pipeline on adaptor+21 canvasCaptureEnabled.
        if(!adaptor->getCanvasCaptureEnabled()) {
            return true;
        }
        if(!adaptor->ensureTargetTexture()) {
            return false;
        }
        if(adaptor->getClearEnabled()) {
            adaptor->clearTargetTexture();
        }
        return renderItemsToD3DTextureLike_0x6ADFBC(adaptor);
    }

    bool Player::renderItemsToD3DTextureLike_0x6ADFBC(D3DAdaptor *adaptor) {
        if(!adaptor || !_runtime || !_runtime->activeMotion ||
           !_runtime->sourceCacheNative) {
            return false;
        }
        auto *targetTexture = adaptor->targetTexture();
        if(!targetTexture) {
            return false;
        }

        const int width = adaptor->getWidth();
        const int height = adaptor->getHeight();
        const tTVPRect targetRect(0, 0, width, height);
        buildRenderCommands(width, height);

        int stencilRefs = 0;
        if(!_preview) {
            // Mirrors 0x6ADFBC's non-preview prepass: clear item+22/+23,
            // assign stencil refs, then operate on the freshly clipped items.
            stencilRefs =
                assignStencilRefsLike_0x6ADFBC(_runtime->preparedRenderItems);
        }
        const bool stencilEnabled = stencilRefs > 0;
        auto *renderManager = TVPGetRenderManager();
        const bool stencilCapability = MotionStencilCapability(renderManager);
        motionStencilTraceLog("d3d", stencilRefs,
                              stencilCapability ? "stencil" : "accurate",
                              stencilCapability, static_cast<unsigned>(width),
                              static_cast<unsigned>(height));
        if(stencilEnabled && !stencilCapability) {
            // 没有模板能力：这一帧不能走"忽略模板"的 GPU 路径（会画出本该被
            // 遮罩的像素）。返回 false 让调用方回退精确路径。
            return false;
        }
        BeginMotionStencilFrame(targetTexture, stencilEnabled);
        struct StencilGuard {
            iTVPRenderManager *manager;
            bool enabled;
            ~StencilGuard() { EndMotionStencilFrame(manager, enabled); }
        } stencilGuard{ renderManager, stencilEnabled };

        const auto motionPath = _runtime->activeMotion->path;
        detail::logoChainTraceLogf(motionPath, "draw.d3d.renderItemsToTexture",
                                   "0x6ADFBC", _clampedEvalTime,
                                   "target={} targetRect=[0,0,{},{}] items={} "
                                   "preview={} stencilRefs={}",
                                   static_cast<const void *>(targetTexture),
                                   width, height,
                                   _runtime->preparedRenderItems.size(),
                                   _preview ? 1 : 0, stencilRefs);

        for(auto &item : _runtime->preparedRenderItems) {
            if(shouldSkipD3DRenderItemLike_0x6ADFBC(item, _preview)) {
                continue;
            }

            int opacity = item.opacity;
            if(_preview) {
                opacity = opacity >= 0 ? opacity / 2 : (opacity + 1) / 2;
            }
            opacity = std::clamp(opacity, 0, 255);
            if(opacity <= 0 && item.stencilMaskRef == 0) {
                continue;
            }
            if(item.sourceKey.empty()) {
                continue;
            }

            auto *sourceTexture =
                _runtime->sourceCacheNative->loadRenderSourceTextureByName(
                    detail::widen(item.sourceKey), item.srcRef, item.blendMode,
                    item.packedColors);
            if(!sourceTexture || sourceTexture->GetWidth() <= 0 ||
               sourceTexture->GetHeight() <= 0) {
                continue;
            }

            ApplyMotionStencilState(
                renderManager,
                MotionStencilRefs{ item.stencilMaskRef, item.stencilWriteRef },
                stencilEnabled);
            // 源矩形取整张源纹理：与 operateD3D{Affine,Mesh} 里
            // makeTextureQuad(GetWidth(), GetHeight()) 的 UV 口径一致。
            // 目标矩形取**这一项自己的 AABB 尺寸**（放在原点：接管预判只看形状/
            // 缩放关系，不看绝对位置）——之前误传整张目标纹理，于是 1:1 的项被
            // 描述成"120x80 放大到 640x480"，预判和真实绘制对不上。
            const tTVPRect sourceRect(
                0, 0, static_cast<int>(sourceTexture->GetWidth()),
                static_cast<int>(sourceTexture->GetHeight()));
            // 三角预判的 4 个角点（LT/RT/LB/RB）：顺序与
            // makeAffineTargetQuad 的 p0/p1/p2/p3 一致；网格项的形状在
            // operateD3DMesh 里逐格生成，这里传 nullptr（保守：不请求
            // colour）。
            std::array<tTVPPointD, 4> probeQuad{};
            const tTVPPointD *probeQuadPtr = nullptr;
            if(item.meshType == 0) {
                const auto dst = makeAffineTargetQuad(item, 0.5, 0.5);
                probeQuad = { { dst[0], dst[1], dst[2], dst[5] } };
                probeQuadPtr = probeQuad.data();
            }
            if(const char *trace = std::getenv("KRKR2_MOTION_TRACE_BLEND");
               trace && *trace && *trace != '0') {
                std::fprintf(
                    stderr,
                    "[motion-blend] item paintBox=[%.1f,%.1f,%.1f,%.1f] "
                    "mesh=%d shape=%s src=%dx%d\n",
                    item.paintBox[0], item.paintBox[1], item.paintBox[2],
                    item.paintBox[3], item.meshType,
                    probeQuadPtr ? "affine" : "unknown", sourceRect.get_width(),
                    sourceRect.get_height());
            }
            auto *method = selectD3DRenderMethod(
                item.blendMode & 0xF, d3dPackedColorWithOpacity(item, opacity),
                adaptor->getAlphaOpAdd(), item.stencilMaskRef != 0, opacity,
                targetTexture, targetRect, probeQuadPtr, sourceTexture,
                sourceRect);
            if(!method) {
                continue;
            }

            if(item.meshType == 0) {
                operateD3DAffine(method, targetTexture, targetRect, item,
                                 sourceTexture);
            } else if(item.meshType == 1) {
                const auto meshPoints =
                    buildOffsetMeshPoints(item.meshPoints, 0.5, 0.5);
                operateD3DMesh(method, targetTexture, targetRect, item,
                               sourceTexture, meshPoints);
            } else if(item.meshType == 2) {
                const auto meshPoints =
                    buildOffsetMeshPoints(item.meshPoints, 0.5, 0.5);
                operateD3DMesh(method, targetTexture, targetRect, item,
                               sourceTexture, meshPoints);
            }
            // 颜色/阈值是方法对象级状态（按名字缓存），画完立刻复位。
            ResetMotionBlendMethod(renderManager, method);
        }

        return true;
    }

    bool
    Player::renderToCanvasLike_0x6C7440(tTJSVariant *target,
                                        bool willCallUpdateLayerAfterDraw) {
        KRKR2_ZONE("motion.draw.canvas");
        if(!target) {
            return false;
        }

        ensureMotionLoaded();
        if(!_runtime || !_runtime->activeMotion) {
            return false;
        }
        const auto motionPath = _runtime->activeMotion->path;

        iTJSDispatch2 *resolvedLayerObject = tryResolveLayerDispatch(*target);
        if(!resolvedLayerObject && target->Type() == tvtObject) {
            resolvedLayerObject = target->AsObjectNoAddRef();
        }
        if(!resolvedLayerObject) {
            detail::logoChainTraceCheck(
                motionPath, "draw.renderToCanvas", "0x6C7440", _clampedEvalTime,
                "target variant should resolve to a Layer object",
                "target did not resolve", false,
                "Player_renderToCanvas_guess could not resolve target variant");
            return false;
        }

        int canvasWidth = 0;
        int canvasHeight = 0;
        if(!queryLayerCanvasSize(resolvedLayerObject, canvasWidth,
                                 canvasHeight) &&
           _runtime->activeMotion) {
            canvasWidth = static_cast<int>(_runtime->activeMotion->width);
            canvasHeight = static_cast<int>(_runtime->activeMotion->height);
        }
        if(canvasWidth <= 0 || canvasHeight <= 0) {
            return false;
        }

        const bool useInternalRenderLayer =
            _needsInternalAssignImages && willCallUpdateLayerAfterDraw;
        detail::logoChainTraceLogf(
            motionPath, "draw.renderToCanvas", "0x6C7440", _clampedEvalTime,
            "targetLayerCanvas={}x{} willCallUpdateLayerAfterDraw={} "
            "needsInternalAssignImages={} useInternalRenderLayer={}",
            canvasWidth, canvasHeight, willCallUpdateLayerAfterDraw ? 1 : 0,
            _needsInternalAssignImages ? 1 : 0, useInternalRenderLayer ? 1 : 0);

        iTJSDispatch2 *renderLayerObject = resolvedLayerObject;
        if(useInternalRenderLayer) {
            renderLayerObject = ensureReusableLayerObject(
                _runtime->internalRenderLayer, resolveMainWindowOwnerObject(),
                resolvedLayerObject, static_cast<tTVPLayerType>(ltAlpha),
                false);
        }
        if(renderLayerObject != resolvedLayerObject) {
            if(!prepareLayerForRender(renderLayerObject, canvasWidth,
                                      canvasHeight, 0x00000000)) {
                return false;
            }
        } else if(auto *targetLayer = resolveNativeLayer(resolvedLayerObject)) {
            if(targetLayer->GetWidth() != canvasWidth ||
               targetLayer->GetHeight() != canvasHeight) {
                targetLayer->SetSize(canvasWidth, canvasHeight);
            }
        } else {
            return false;
        }

        buildRenderCommands(canvasWidth, canvasHeight);
        if(!executeLayerRenderCommands(renderLayerObject, true)) {
            return false;
        }

        // Temporary diagnostic: paint a red square straight into the render
        // layer's main image. Visible on screen => the composite path works and
        // the missing pixels come from the render items themselves.
        paintDebugRectIfRequested(renderLayerObject);

        _runtime->lastCanvas =
            tTJSVariant(resolvedLayerObject, resolvedLayerObject);
        detail::logoChainTraceSummary(
            motionPath, "renderToCanvasLike_0x6C7440", _clampedEvalTime,
            useInternalRenderLayer ? "internalRenderLayer=1"
                                   : "internalRenderLayer=0");
        return true;
    }

    bool Player::renderToLayer(iTJSDispatch2 *layerObject, bool skipUpdate) {
        if(!layerObject) {
            return false;
        }

        ensureMotionLoaded();
        if(!_runtime || !_runtime->activeMotion) {
            return false;
        }
        const auto motionPath = _runtime->activeMotion->path;

        tTJSVariant target(layerObject, layerObject);
        iTJSDispatch2 *resolvedLayerObject = layerObject;
        if(auto *resolved = tryResolveLayerDispatch(target)) {
            resolvedLayerObject = resolved;
        }

        int canvasWidth = 0;
        int canvasHeight = 0;
        if(!queryLayerCanvasSize(resolvedLayerObject, canvasWidth,
                                 canvasHeight) &&
           _runtime->activeMotion) {
            canvasWidth = static_cast<int>(_runtime->activeMotion->width);
            canvasHeight = static_cast<int>(_runtime->activeMotion->height);
        }
        if(canvasWidth <= 0 || canvasHeight <= 0) {
            return false;
        }
        detail::logoChainTraceLogf(
            motionPath, "draw.layer", "0x6C7440/0x6CE7D8", _clampedEvalTime,
            "targetLayerCanvas={}x{} skipUpdate={} "
            "needsInternalAssignImages={}",
            canvasWidth, canvasHeight, skipUpdate ? 1 : 0,
            _needsInternalAssignImages ? 1 : 0);

        prepareRenderItems();
        applyPreparedRenderItemTranslateOffsets();

        const bool needsInternalAssignBeforeRender =
            _needsInternalAssignImages && !skipUpdate;
        if(!renderToCanvasLike_0x6C7440(&target, !skipUpdate)) {
            return false;
        }

        if(!skipUpdate) {
            if(needsInternalAssignBeforeRender) {
                updateLayerAfterDrawLike_0x6CE7D8(&target);
            } else if(auto *layer = resolveNativeLayer(resolvedLayerObject)) {
                if(detail::logoSnapshotMarkEnabledForPath(motionPath) &&
                   motionPath.find("m2logo.mtn") != std::string::npos &&
                   _clampedEvalTime >= 30.0 && _clampedEvalTime <= 50.0) {
                    std::fprintf(stderr,
                                 "SNAPLAYER phase=beforeUpdate frame=%.3f %s\n",
                                 _clampedEvalTime,
                                 summarizeLayerChildren(layer).c_str());
                }
                layer->Update(false);
                detail::logoChainTraceLogf(
                    motionPath, "post.layer", "0x6CE7D8", _clampedEvalTime,
                    "targetLayer.Update(false) size={}x{}", layer->GetWidth(),
                    layer->GetHeight());
                if(detail::logoSnapshotMarkEnabledForPath(motionPath) &&
                   motionPath.find("m2logo.mtn") != std::string::npos &&
                   _clampedEvalTime >= 30.0 && _clampedEvalTime <= 50.0) {
                    std::fprintf(stderr,
                                 "SNAPLAYER phase=afterUpdate frame=%.3f %s\n",
                                 _clampedEvalTime,
                                 summarizeLayerChildren(layer).c_str());
                }
            }
        }

        detail::logoChainTraceSummary(
            motionPath, "renderToLayer", _clampedEvalTime,
            skipUpdate ? "skipUpdate=1" : "skipUpdate=0");
        return true;
    }

    bool Player::renderToSeparateLayerAdaptor(iTJSDispatch2 *slaObject) {
        KRKR2_ZONE("motion.draw.sla");
        if(!slaObject || !_runtime) {
            return false;
        }

        SeparateLayerAdaptor *sla =
            ncbInstanceAdaptor<SeparateLayerAdaptor>::GetNativeInstance(
                slaObject, false);
        if(!sla) {
            return false;
        }
        iTJSDispatch2 *ownerLayer =
            tryResolveLayerDispatch(sla->getOwnerVariant());

        ensureMotionLoaded();
        if(!_runtime->activeMotion) {
            return false;
        }
        const auto motionPath = _runtime->activeMotion->path;

        int canvasWidth = 0;
        int canvasHeight = 0;
        const bool accurateSla = isAccurateSlaRenderEnabled();
        iTJSDispatch2 *targetLayerObject =
            tryResolveLayerDispatch(sla->getTargetLayer());
        iTJSDispatch2 *renderTarget = nullptr;
        if(accurateSla) {
            if(targetLayerObject) {
                queryLayerCanvasSize(targetLayerObject, canvasWidth,
                                     canvasHeight);
                renderTarget = targetLayerObject;
            }
        } else {
            renderTarget = resolveSeparateLayerRenderTarget(sla, canvasWidth,
                                                            canvasHeight);
            if(!targetLayerObject) {
                targetLayerObject =
                    tryResolveLayerDispatch(sla->getTargetLayer());
            }
        }
        if(!renderTarget) {
            detail::logoChainTraceSummary(
                motionPath, "renderToSeparateLayerAdaptor", _clampedEvalTime,
                "fail=resolveSeparateLayerRenderTarget");
            return false;
        }
        detail::logoChainTraceLogf(
            motionPath, "draw.sla", "0x6D5658", _clampedEvalTime,
            "ownerLayer={} targetCanvas={}x{} accurate={} route={}",
            static_cast<const void *>(ownerLayer), canvasWidth, canvasHeight,
            accurateSla ? 1 : 0,
            accurateSla ? "0x6C9CA8 -> 0x6CE938"
                        : "Player_RenderMotionFrame -> Layer_UpdateRect");
        detail::logoChainTraceLogf(
            motionPath, "sla.resolveTarget", "0x6D5948", _clampedEvalTime,
            "targetLayer={} privateTarget={} absolute={} canvas={}x{} "
            "targetName={} targetType={} targetFace={} targetChildren={} "
            "targetParent={} targetParentType={} "
            "privateType={} privateFace={} privateParent={} "
            "privateParentType={}",
            static_cast<const void *>(targetLayerObject),
            static_cast<const void *>(renderTarget), sla->getAbsolute(),
            canvasWidth, canvasHeight,
            resolveNativeLayer(targetLayerObject)
                ? resolveNativeLayer(targetLayerObject)->GetName().AsU8String()
                : std::string("<not-layer>"),
            resolveNativeLayer(targetLayerObject)
                ? static_cast<int>(
                      resolveNativeLayer(targetLayerObject)->GetType())
                : -1,
            resolveNativeLayer(targetLayerObject)
                ? static_cast<int>(
                      resolveNativeLayer(targetLayerObject)->GetFace())
                : -1,
            resolveNativeLayer(targetLayerObject)
                ? static_cast<int>(
                      resolveNativeLayer(targetLayerObject)->GetCount())
                : -1,
            resolveNativeLayer(targetLayerObject)
                ? static_cast<const void *>(
                      resolveNativeLayer(targetLayerObject)->GetParent())
                : nullptr,
            resolveNativeLayer(targetLayerObject) &&
                    resolveNativeLayer(targetLayerObject)->GetParent()
                ? static_cast<int>(resolveNativeLayer(targetLayerObject)
                                       ->GetParent()
                                       ->GetType())
                : -1,
            resolvePrivateMotionGLLNativeLike_0x6DE24C(renderTarget)
                ? static_cast<int>(
                      resolvePrivateMotionGLLNativeLike_0x6DE24C(renderTarget)
                          ->GetType())
                : -1,
            resolvePrivateMotionGLLNativeLike_0x6DE24C(renderTarget)
                ? static_cast<int>(
                      resolvePrivateMotionGLLNativeLike_0x6DE24C(renderTarget)
                          ->GetFace())
                : -1,
            resolvePrivateMotionGLLNativeLike_0x6DE24C(renderTarget)
                ? static_cast<const void *>(
                      resolvePrivateMotionGLLNativeLike_0x6DE24C(renderTarget)
                          ->GetParent())
                : nullptr,
            resolvePrivateMotionGLLNativeLike_0x6DE24C(renderTarget) &&
                    resolvePrivateMotionGLLNativeLike_0x6DE24C(renderTarget)
                        ->GetParent()
                ? static_cast<int>(
                      resolvePrivateMotionGLLNativeLike_0x6DE24C(renderTarget)
                          ->GetParent()
                          ->GetType())
                : -1);

        prepareRenderItems();
        applyPreparedRenderItemTranslateOffsets();

        // G8：带遮罩项的帧在本机没有模板能力时整帧走下面的精确路径（真实子图层
        // + 图层类型做遮罩）。这里按 D3D 路径同一套规则先分配一次模板 ref，并落
        // 一行 [motion-stencil] 记录 refs 与路由决定——精确路径本身用真实图层
        // 裁剪、不依赖这些字段，但迁移前后要靠这条线对拍遮罩形态。
        {
            int stencilRefs = 0;
            if(!_preview) {
                stencilRefs = assignStencilRefsLike_0x6ADFBC(
                    _runtime->preparedRenderItems);
            }
            const bool stencilCapability =
                MotionStencilCapability(TVPGetRenderManager());
            motionStencilTraceLog(
                "sla", stencilRefs, accurateSla ? "accurate" : "stencil",
                stencilCapability, static_cast<unsigned>(canvasWidth),
                static_cast<unsigned>(canvasHeight));
        }

#if defined(KRKR2_WASMTIME_HEADLESS)
        struct AccurateSlaRenderTraceScope {
            Player *player = nullptr;
            iTJSDispatch2 *target = nullptr;
            bool active = false;
            AccurateSlaRenderTraceScope(Player *p, iTJSDispatch2 *t,
                                        bool enabled) :
                player(p), target(t), active(enabled) {
                if(active) {
                    detail::motionTraceBeginAccurateSlaRender(player, target);
                }
            }
            ~AccurateSlaRenderTraceScope() {
                if(active) {
                    detail::motionTraceEndAccurateSlaRender(player, target);
                }
            }
        } accurateSlaRenderTrace{ this, renderTarget, accurateSla };
#endif

        if(accurateSla) {
#if defined(KRKR2_WASMTIME_HEADLESS)
            detail::MotionTraceRenderExecuteScope renderTrace(
                this, targetLayerObject, false);
#endif
            if(!renderAccurateSlaLike_0x6C9CA8(sla, slaObject,
                                               targetLayerObject, canvasWidth,
                                               canvasHeight)) {
                detail::logoChainTraceSummary(
                    motionPath, "renderToSeparateLayerAdaptor",
                    _clampedEvalTime, "fail=renderAccurateSlaLike_0x6C9CA8");
                return false;
            }
            detail::logoChainTraceLogf(
                motionPath, "sla.accurate.begin", "0x6C9CA8", _clampedEvalTime,
                "target={} canvas={}x{}",
                static_cast<const void *>(targetLayerObject), canvasWidth,
                canvasHeight);
            updateAccurateSLAAfterDraw(targetLayerObject);
            detail::logoChainTraceLogf(
                motionPath, "sla.accurate.end", "0x6CE938", _clampedEvalTime,
                "target={}", static_cast<const void *>(targetLayerObject));
#if defined(KRKR2_WASMTIME_HEADLESS)
            renderTrace.setResult(true);
#endif
        } else if(!renderMotionFrameToTarget(renderTarget, canvasWidth,
                                             canvasHeight, "0x6DE738")) {
            detail::logoChainTraceSummary(
                motionPath, "renderToSeparateLayerAdaptor", _clampedEvalTime,
                "fail=renderMotionFrameToTarget");
            return false;
        } else if(auto *renderLayer =
                      resolvePrivateMotionGLLNativeLike_0x6DE24C(
                          renderTarget)) {
            renderLayer->Update(false);
            detail::logoChainTraceLogf(
                motionPath, "sla.updateRect", "0x800F4C", _clampedEvalTime,
                "renderTarget.Update(false) size={}x{} ownerLayer={}",
                renderLayer->GetWidth(), renderLayer->GetHeight(),
                static_cast<const void *>(ownerLayer));
        } else {
            detail::logoChainTraceCheck(
                motionPath, "sla.updateRect", "0x800F4C", _clampedEvalTime,
                "renderTarget should expose a native layer for Update(false)",
                "renderTarget native layer missing", false,
                "Player_RenderMotionFrame finished but SLA target lacked a "
                "native layer");
        }

        iTJSDispatch2 *lastCanvasObject =
            ownerLayer ? ownerLayer : renderTarget;
        if(auto *agg = detail::motionDebugAggregate()) {
            auto *targetNativeLayer = resolveNativeLayer(targetLayerObject);
            agg->note(
                "sla",
                fmt::format(
                    "accurate={} canvas={}x{} renderTarget={} hasImage={}",
                    accurateSla ? 1 : 0, canvasWidth, canvasHeight,
                    static_cast<const void *>(renderTarget),
                    targetNativeLayer
                        ? (targetNativeLayer->GetHasImage() ? 1 : 0)
                        : -1));
        }
        paintDebugRectIfRequested(renderTarget);
        if(std::getenv("KRKR2_MOTION_DEBUG_RECT")) {
            auto *targetNative = resolveNativeLayer(targetLayerObject);
            auto *privateNative = render_detail::resolveNativeLayer(
                sla->getPrivateRenderTargetObject());
            int childCount =
                targetNative ? static_cast<int>(targetNative->GetCount()) : -1;
            std::string childList;
            for(int i = 0; i < childCount; ++i) {
                auto *child = targetNative->GetChildren(i);
                childList += " ";
                childList +=
                    fmt::format("{}", static_cast<const void *>(child));
            }
            if(auto *agg = detail::motionDebugAggregate()) {
                agg->note(
                    "slaTargets",
                    fmt::format(
                        "targetObj={} targetNative={} privateObj={} "
                        "privateNative={} privateParent={} privateSize={}x{} "
                        "targetChildren={}{}",
                        static_cast<const void *>(targetLayerObject),
                        static_cast<const void *>(targetNative),
                        static_cast<const void *>(
                            sla->getPrivateRenderTargetObject()),
                        static_cast<const void *>(privateNative),
                        privateNative ? static_cast<const void *>(
                                            privateNative->GetParent())
                                      : nullptr,
                        privateNative
                            ? static_cast<int>(privateNative->GetWidth())
                            : -1,
                        privateNative
                            ? static_cast<int>(privateNative->GetHeight())
                            : -1,
                        childCount, childList));
            }
        }
        _runtime->lastCanvas = tTJSVariant(lastCanvasObject, lastCanvasObject);
        detail::logoChainTraceSummary(
            motionPath, "renderToSeparateLayerAdaptor", _clampedEvalTime,
            accurateSla ? "accurate=1" : "accurate=0");
        return true;
    }

    bool Player::updateLayerAfterDrawLike_0x6CE7D8(tTJSVariant *target) {
#if defined(KRKR2_WASMTIME_HEADLESS)
        iTJSDispatch2 *rawProbeLayerObject =
            target ? tryResolveLayerDispatch(*target) : nullptr;
        if(!rawProbeLayerObject && target && target->Type() == tvtObject) {
            rawProbeLayerObject = target->AsObjectNoAddRef();
        }
        detail::motionTraceRenderImageCheckpoint(
            this, rawProbeLayerObject, "updateLayerAfterDraw_pre",
            "Player::updateLayerAfterDraw_0x6CE7D8.enter.after-target-resolve");
        detail::motionTraceLayerRawProbe(this, rawProbeLayerObject,
                                         "updateLayerAfterDraw_0x6CE7D8.enter");
        struct UpdateLayerAfterDrawTraceLeave {
            Player *player;
            iTJSDispatch2 *layerObject;
            ~UpdateLayerAfterDrawTraceLeave() {
                detail::motionTraceRenderImageCheckpoint(
                    player, layerObject, "updateLayerAfterDraw_post",
                    "Player::updateLayerAfterDraw_0x6CE7D8.leave.before-"
                    "return");
                detail::motionTraceLayerRawProbe(
                    player, layerObject, "updateLayerAfterDraw_0x6CE7D8.leave");
            }
        } updateLayerAfterDrawTraceLeave{ this, rawProbeLayerObject };
#endif
        if(!_needsInternalAssignImages) {
            return true;
        }
        const auto motionPath = _runtime && _runtime->activeMotion
            ? _runtime->activeMotion->path
            : std::string{};

        _needsInternalAssignImages = false;
        if(!target || !_runtime) {
            return false;
        }

        iTJSDispatch2 *renderLayerObject =
            _runtime->internalRenderLayer.Type() == tvtObject
            ? _runtime->internalRenderLayer.AsObjectNoAddRef()
            : nullptr;
        if(!renderLayerObject) {
            return false;
        }

        try {
            tTJSVariant targetVar;
            targetVar = *target;
            tTJSVariant *args[] = { &targetVar };
            const bool ok = TJS_SUCCEEDED(renderLayerObject->FuncCall(
                0, TJS_W("assignImages"), nullptr, nullptr, 1, args,
                renderLayerObject));
#if defined(KRKR2_WASMTIME_HEADLESS)
            if(ok) {
                detail::motionTraceRecordPostDrawLayerCandidate(
                    this, renderLayerObject,
                    "Player::updateLayerAfterDraw_0x6CE7D8.afterAssignImages");
            }
#endif
            detail::logoChainTraceCheck(
                motionPath, "post.assignImages", "0x6CE7D8", _clampedEvalTime,
                "internal render layer assignImages(original target variant)",
                ok ? "assignImages(target)" : "assignImages(failed)", ok,
                "sub_6CE7D8 failed to assign internal render layer to target");
            return ok;
        } catch(...) {
            detail::logoChainTraceCheck(
                motionPath, "post.assignImages", "0x6CE7D8", _clampedEvalTime,
                "internal render layer assignImages(original target variant)",
                "assignImages(threw)", false,
                "sub_6CE7D8 threw while assigning internal render layer");
            return false;
        }
    }

    bool Player::updateLayerAfterDraw(iTJSDispatch2 *targetLayerObject) {
        if(!targetLayerObject) {
            return !_needsInternalAssignImages;
        }
        tTJSVariant target(targetLayerObject, targetLayerObject);
        return updateLayerAfterDrawLike_0x6CE7D8(&target);
    }

    bool Player::updateAccurateSLAAfterDraw(iTJSDispatch2 *targetLayerObject) {
        if(!targetLayerObject) {
            return false;
        }
        const auto motionPath = _runtime && _runtime->activeMotion
            ? _runtime->activeMotion->path
            : std::string{};

        if(!_needsInternalAssignImages) {
            detail::logoChainTraceLogf(motionPath, "post.sla.accurate",
                                       "0x6CE938", _clampedEvalTime,
                                       "needsInternalAssignImages=0");
            return true;
        }

        int canvasWidth = 0;
        int canvasHeight = 0;
        if(!queryLayerCanvasSize(targetLayerObject, canvasWidth,
                                 canvasHeight)) {
            detail::logoChainTraceCheck(
                motionPath, "post.sla.accurate", "0x6CE938", _clampedEvalTime,
                "target layer width/height should be readable before piledCopy",
                "target-size=0", false,
                "sub_6CE938 failed to query target Layer width/height");
            return false;
        }

        tTJSVariant ownerStorage;
        iTJSDispatch2 *layerTreeOwner = resolveLayerWindowObjectLike_0x6CE19C(
            targetLayerObject, ownerStorage);
        if(!layerTreeOwner) {
            layerTreeOwner = resolveMainWindowOwnerObject();
        }

        iTJSDispatch2 *internalLayerObject = ensureReusableLayerObject(
            _runtime->internalRenderLayer, layerTreeOwner, targetLayerObject,
            static_cast<tTVPLayerType>(ltAlpha), false);
        if(!internalLayerObject ||
           !setLayerSizeLike_0x6CE19C(internalLayerObject, canvasWidth,
                                      canvasHeight)) {
            detail::logoChainTraceCheck(
                motionPath, "post.sla.accurate", "0x6CE19C/0x6CE938",
                _clampedEvalTime,
                "player+696 internal Layer should exist and match target size",
                "internal-layer-setup-failed", false,
                "sub_6CE19C failed to create/size the internal render layer");
            return false;
        }

        try {
            const bool ok = piledCopyLayerLike_0x6CE938(
                internalLayerObject, targetLayerObject, canvasWidth,
                canvasHeight);
            detail::logoChainTraceCheck(
                motionPath, "post.sla.accurate", "0x6CE938", _clampedEvalTime,
                fmt::format("internalLayer.piledCopy(0,0,target,0,0,{},{})",
                            canvasWidth, canvasHeight),
                ok ? "piledCopy" : "piledCopy-failed", ok,
                "sub_6CE938 accurate SLA post-copy diverged");
            return ok;
        } catch(...) {
            detail::logoChainTraceCheck(
                motionPath, "post.sla.accurate", "0x6CE938", _clampedEvalTime,
                "internalLayer.piledCopy should not throw", "piledCopy-threw",
                false, "sub_6CE938 threw while copying target into player+696");
            return false;
        }
    }

} // namespace motion
