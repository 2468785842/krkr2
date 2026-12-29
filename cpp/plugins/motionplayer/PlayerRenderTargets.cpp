// PlayerRenderTargets.cpp — Layer/SLA/D3D render targets and post-draw update
#include <map>
// Split from PlayerRender.cpp for maintainability.
//
#include "PlayerRenderInternal.h"
#include "FrameDiagnostics.h"
#include "EnvSwitch.h"
#include "Krkr2Profile.h"
#include "MotionMesh.h"
#include "MotionMeshBatch.h"
#include "PrivateMotionGLL.h"
#include "RenderManager.h"
#include "RenderItemCache.h"
#include "SourceCache.h"
#include "SdlGpu.h"
#include "ncbind.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>
#include <vector>

// G8：本文件不再直接调用 GL。模板与混合都经渲染管理器
// （HasStencil / BeginStencil / SetStencilState / EndStencil、
// OperateTriangles），所以 GLES2/GL2 与 ogl 公共头的包含已删除。

using namespace motion::internal;
using namespace motion::internal::render_detail;

namespace motion {
    namespace {
        using PreparedRenderItem = detail::PlayerRuntime::PreparedRenderItem;

        // SLA 保留脚本可读写的图层。直接把已投影的整图网格送入宿主的
        // SDL_GPU 批次，在任何可能观察图层的后续调用之前发布结果。
        bool drawSlaGrid(tTJSNI_BaseLayer &layer, iTVPBaseBitmap &source,
                         const std::vector<tTVPPointD> &points, int cols,
                         int rows) {
            using namespace krkr::sdl::gpu;
            static const bool batch =
                krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_BATCH", false);
            static const bool enabled =
                krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_SLA_GRID", batch) &&
                !krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_ADAPTIVE_LOD",
                                             false) &&
                !krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_PARTIAL_UPLOAD",
                                             false);
            if(!enabled || cols < 2 || rows < 2 ||
               cols > Device::MaxMotionGridPoints / rows ||
               points.size() != static_cast<size_t>(cols * rows))
                return false;
            auto *target = layer.GetFullMeshTarget(&source);
            if(!target)
                return false;
            auto *src = dynamic_cast<HybridTexture *>(source.GetTexture());
            auto *original =
                dynamic_cast<HybridTexture *>(target->GetTexture());
            if(!src || !original || src == original ||
               src->GetFormat() != TVPTextureFormat::RGBA ||
               original->GetFormat() != TVPTextureFormat::RGBA ||
               src->GetWidth() != source.GetWidth() ||
               src->GetHeight() != source.GetHeight() ||
               original->GetWidth() != target->GetWidth() ||
               original->GetHeight() != target->GetHeight())
                return false;
            auto *device = src->OwnerDevice();
            if(!device || device != original->OwnerDevice() ||
               !device->CanDrawMotionGrid())
                return false;
            // GetTextureForRender 处理脚本持有的位图和复制缓存的写时分离。
            auto *dst = dynamic_cast<HybridTexture *>(
                target->GetTextureForRender(false, &layer.GetClip()));
            if(!dst || device != dst->OwnerDevice())
                return false;
            const bool linear = motionStretchType() != stNearest;
            const auto clear = layer.GetNeutralColor();
            if(!batch ||
               !dst->DeferMotionGrid(*src, points.data(), cols, rows, linear,
                                     clear)) {
                if(!dst->EnsureGpuAllocated() || !src->EnsureGpu() ||
                   !device->DrawMotionGrid(*dst->Gpu(), *src->Gpu(),
                                           points.data(), cols, rows, linear,
                                           clear))
                    return false;
                dst->MarkGpuModified();
            }
            layer.NotifyMeshDraw(true);
            if(auto *stats = krkr::frame_stats::current) {
                ++stats->meshCombinedClears;
                ++stats->slaDirectGrids;
            }
            return true;
        }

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

        bool
        shouldQueuePrivateMotionGLLRenderItem(const PreparedRenderItem &item,
                                              bool preview) {
            if((item.blendMode & 0xF) == 6 || item.skipFlag0 ||
               item.rawFlag16 || item.opacity == 0) {
                return false;
            }
            if(preview && item.skipFlag1) {
                return false;
            }
            return !item.sourceKey.empty();
        }

        int privateMotionGLLOpacity(const PreparedRenderItem &item,
                                    bool preview) {
            int opacity = item.opacity;
            if(preview) {
                opacity = opacity >= 0 ? opacity / 2 : (opacity + 1) / 2;
            }
            return opacity;
        }

        void populatePrivateMotionGLLPoints(
            const PreparedRenderItem &item,
            PrivateMotionGLLRenderItemInput &queueItem) {
            if(item.meshType == 0) {
                queueItem.points = {
                    { item.corners[0], item.corners[1] },
                    { item.corners[2], item.corners[3] },
                    { item.corners[6], item.corners[7] },
                };
                return;
            }

            queueItem.points.reserve(item.worldPoints().size() / 2u);
            for(size_t i = 0; i + 1 < item.worldPoints().size(); i += 2) {
                queueItem.points.push_back(
                    { item.worldPoints()[i], item.worldPoints()[i + 1] });
            }
        }

        tTVPLayerType accurateSlaLayerType(int rawBlendMode) {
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

        bool shouldRenderAccurateSlaItem(const PreparedRenderItem &item,
                                         const SkipSourceEnv &skipEnv) {
            return (item.blendMode & 0xF) != 6 && !item.skipFlag0 &&
                !item.rawFlag16 && item.opacity != 0 &&
                !item.sourceKey.empty() &&
                !isStructuralSource(item.sourceKey) &&
                !(skipEnv.active && skipEnv.matches(item.sourceKey));
        }

        bool shouldRenderAccurateSlaItem(const PreparedRenderItem &item) {
            return shouldRenderAccurateSlaItem(item, skipSourceEnv());
        }

        bool computeAccurateSlaClip(const PreparedRenderItem &item,
                                    int canvasWidth, int canvasHeight,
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
        resolveLayerWindowObject(iTJSDispatch2 *targetLayerObject,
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

        bool setLayerSize(iTJSDispatch2 *layerObject, int width, int height) {
            if(!layerObject || width <= 0 || height <= 0) {
                return false;
            }
            tTJSVariant widthArg(width);
            tTJSVariant heightArg(height);
            tTJSVariant *args[] = { &widthArg, &heightArg };
            return TJS_SUCCEEDED(layerObject->FuncCall(
                0, TJS_W("setSize"), nullptr, nullptr, 2, args, layerObject));
        }

        bool piledCopyLayer(iTJSDispatch2 *destinationObject,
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

        iTJSDispatch2 *ensureAccurateSlaStateLayer(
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

        bool markStencilMaskChain(PreparedRenderItem *item, std::uint8_t ref) {
            if(!item) {
                return false;
            }
            bool hasDrawableMaskTarget = false;
            int depth = 0;
            for(auto *ancestor = item; ancestor && depth++ < 256;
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

        int assignStencilRefs(std::vector<PreparedRenderItem> &items) {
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
                if(!markStencilMaskChain(item.parentItem, ref)) {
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
            const tTVPRect src(0, 0,
                               static_cast<int>(sourceTexture->GetWidth()),
                               static_cast<int>(sourceTexture->GetHeight()));
            const MotionMeshDraw draw{ method, target, sourceTexture,
                                       targetRect };
            MotionMeshBatch batch;
            const bool canMerge = !item.stencilMaskRef &&
                !item.stencilWriteRef && draw.canMerge(src);
            const bool valid =
                batch.append(meshPoints, item.meshDivX, item.meshDivY, src,
                             targetRect, canMerge, draw);
            batch.flush(draw);
            if(auto *stats = krkr::frame_stats::current)
                stats->mergedMeshCells += batch.merged;
            return valid;
        }

        bool shouldSkipD3DRenderItem(const PreparedRenderItem &item,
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

        if(!ensureSharedD3DAdaptor(_sharedD3DAdaptor)) {
            return false;
        }
        // Keep the target alive across callbacks which clear the player.
        auto sharedAdaptor = _sharedD3DAdaptor;
        if(!sharedAdaptor || !sharedAdaptor->getCanvasCaptureEnabled()) {
            return false;
        }

        if(!renderToD3DAdaptor(sharedAdaptor.get(), true)) {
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

        _runtime->lastCanvas = tTJSVariant(resolvedTarget, resolvedTarget);
        return true;
    }

    iTJSDispatch2 *Player::resolveSeparateLayerRenderTarget(
        SeparateLayerAdaptor *sla, int &canvasWidth, int &canvasHeight) {
        canvasWidth = 0;
        canvasHeight = 0;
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
            return nullptr;
        }

        if(!queryLayerCanvasSize(targetLayerObject, canvasWidth,
                                 canvasHeight)) {
            return nullptr;
        }

        iTJSDispatch2 *renderTarget = ensurePrivateMotionGLL(
            *sla, originalOwnerLayer, originalTargetLayer, targetLayerObject,
            canvasWidth, canvasHeight);
        if(!renderTarget) {
            return nullptr;
        }

        return renderTarget;
    }

    bool Player::renderMotionFrameToTarget(iTJSDispatch2 *renderTargetObject,
                                           tjs_int canvasWidth,
                                           tjs_int canvasHeight) {
        if(!renderTargetObject || canvasWidth <= 0 || canvasHeight <= 0) {
            return false;
        }
        auto *renderLayer = resolvePrivateMotionGLLNative(renderTargetObject);
        if(!renderLayer) {
            return false;
        }

        clearPrivateMotionGLLRenderQueue(renderTargetObject);

        // Player_ResolveSLATarget @ 0x6D5948 owns PrivateMotionGLL sizing;
        // Player_RenderMotionFrame @ 0x6DE738 only emits render commands.
        buildRenderCommands(canvasWidth, canvasHeight, false);
        if(_runtime && _runtime->sourceCacheNative) {
            for(const auto &item : _runtime->preparedRenderItems) {
                if(!shouldQueuePrivateMotionGLLRenderItem(item, _preview)) {
                    continue;
                }
                auto *sourceTexture =
                    _runtime->sourceCacheNative->loadRenderSourceTextureByName(
                        detail::widen(item.sourceKey), item.srcRef,
                        item.blendMode, item.packedColors);
                if(!sourceTexture)
                    continue;
                PrivateMotionGLLRenderItemInput queueItem;
                queueItem.opacity = privateMotionGLLOpacity(item, _preview);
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
                populatePrivateMotionGLLPoints(item, queueItem);
                appendPrivateMotionGLLRenderItem(renderTargetObject, queueItem);
            }
        }
        // Player_DrawSLA @ 0x6D5658 calls Player_RenderMotionFrame @ 0x6DE738
        // only to populate the private +824 queue; Layer_UpdateRect @ 0x800F4C
        // later dispatches __Private_Motion_GLLayer::Draw_GPU @ 0x6DD56C.
        return true;
    }

    bool Player::renderAccurateSla(SeparateLayerAdaptor *sla,
                                   iTJSDispatch2 *slaObject,
                                   iTJSDispatch2 *targetLayerObject,
                                   tjs_int canvasWidth, tjs_int canvasHeight) {
        if(!sla || !slaObject || !targetLayerObject || canvasWidth <= 0 ||
           canvasHeight <= 0 || !_runtime || !_runtime->activeMotion ||
           !_runtime->sourceCacheNative) {
            return false;
        }

        using namespace krkr::frame_stats;
        {
            Timer timer(&Counters::slaCommands);
            KRKR2_ZONE("motion.draw.sla.commands");
            buildRenderCommands(canvasWidth, canvasHeight, false);
        }

        iTJSDispatch2 *layerTreeOwner = resolveMainWindowOwnerObject();
        if(!layerTreeOwner) {
            layerTreeOwner = targetLayerObject;
        }

        struct AccurateSlaStateScope {
            SeparateLayerAdaptor *sla = nullptr;
            ~AccurateSlaStateScope() {
                if(sla) {
                    sla->endAccurateRenderPass();
                }
            }
        } stateScope{ sla };
        // The adaptor can recycle the same Layer for different players.
        // Pixel revisions are only authoritative across our own passes.
        if(sla && !sla->beginAccurateRenderPass(_runtime)) {
            _accurateSlaCopyCache.clear();
            _stableMaskGroups.reset();
        }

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

            NativeSLAPayload payload;
            payload.type = static_cast<tjs_int>(layerType);
            payload.visible = true;
            payload.key = detail::widen(item.sourceKey);
            payload.flags = item.blendMode;
            payload.affine = { item.paintBox[0], item.paintBox[1],
                               item.paintBox[2], item.paintBox[3],
                               item.viewport[0], item.viewport[1],
                               item.viewport[2], item.viewport[3] };
            bool createdOrChanged = false;
            tTJSVariant layerVariant = sla->resolveRenderLayerNode(
                static_cast<tjs_uint32>(stateLayerId), payload, slaObject,
                createdOrChanged);

            auto *layerObject = tryResolveLayerDispatch(layerVariant);
            if(!layerObject) {
                return {};
            }

            item.rawFlag20 = true;
            if(const auto owner = item.nativeOwner.lock())
                owner
                    ->renderItemNativeFieldLifetimeByNode
                        [item.nativeLifetimeKey]
                    .rawFlag20 = true;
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
                        shouldRenderAccurateSlaItem(item) ? 1 : 0);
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
        const std::uint64_t copyPass = ++_accurateSlaCopyPass;
        static const bool copyCacheEnabled =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_SLA_CACHE", true);
        static const bool maskCacheEnabled =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_SLA_MASK_CACHE", true);
        static const bool directMaskEnabled =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_SLA_DIRECT_MASK", true);
        // A forward reference reads the clean image before its own mask pass.
        // Reject baked pixels at copy time, before the first reader sees them.
        if(copyCacheEnabled && !_accurateSlaCopyCache.empty() &&
           _runtime->sourceCacheNative)
            _runtime->sourceCacheNative->refreshLayerRevisions();

        using LayerKey = std::pair<const void *, int>;
        auto layerKey = [&](const auto &item) -> LayerKey {
            return { item.nativeLifetimeOwner != nullptr
                         ? static_cast<const void *>(item.nativeLifetimeOwner)
                         : static_cast<const void *>(_runtime.get()),
                     item.nodeIndex };
        };
        std::set<LayerKey> maskInputs;
        const bool hasMasks = _runtime->preparedHasSurfaceMasks;
        if(hasMasks && copyCacheEnabled && maskCacheEnabled) {
            for(const auto &item : _runtime->preparedRenderItems) {
                if(item.hasOwnSource) {
                    for(const auto &ref : item.surfaceMaskRefs)
                        maskInputs.insert(ref);
                }
            }
        }
        struct RenderedSlaLayer {
            iTJSDispatch2 *object = nullptr;
            RenderClipRect clip;
        };
        std::map<std::pair<const void *, int>, RenderedSlaLayer>
            renderedSlaLayers;
        // 顶层循环与遮罩阶段的底图恢复共用同一条复制路径：取源、
        // 必要时 setSize、AffineCopy/MeshCopy，并刷新复制缓存条目。
        // Keep one staging vector per draw, swapping with the persistent
        // geometry only after a successful copy. No cache pointer crosses
        // a layer callback.
        std::vector<tTVPPointD> localPoints;
        auto copySlaItemLayerNow =
            [&](PreparedRenderItem &item, iTJSDispatch2 *itemLayerObject,
                tTJSNI_BaseLayer *itemLayer, const RenderClipRect &clip,
                int clipWidth, int clipHeight) -> bool {
            const int stretchType = static_cast<int>(motionStretchType());
            const float offsetX = -0.5f - static_cast<float>(clip.left);
            const float offsetY = -0.5f - static_cast<float>(clip.top);
            const bool meshGeometryValid =
                (item.meshType == 1 || item.meshType == 2) &&
                item.meshDivX >= 2 && item.meshDivY >= 2 &&
                !item.worldPoints().empty();
            if(auto existing = _accurateSlaCopyCache.find(itemLayerObject);
               existing != _accurateSlaCopyCache.end()) {
                existing->second.valid = false;
                existing->second.pixels.reset();
            }
            if(!copyCacheEnabled)
                _accurateSlaCopyCache.erase(itemLayerObject);
            Timer copyTimer(&Counters::slaCopy);
            tTJSVariant sourceObject;
            {
                Timer fetchTimer(&Counters::slaFetch);
                sourceObject =
                    _runtime->sourceCacheNative->loadRenderSourceByName(
                        detail::widen(item.sourceKey), item.srcRef,
                        item.blendMode, item.packedColors, layerTreeOwner,
                        targetLayerObject);
            }
            if(sourceObject.Type() != tvtObject ||
               !sourceObject.AsObjectNoAddRef()) {
                ++debugSkipNoSource;
                if(auto *agg = detail::motionDebugAggregate()) {
                    agg->note("sourceMiss " + item.sourceKey.substr(0, 64),
                              fmt::format("layerId={}", item.layerId));
                }
                return false;
            }
            auto *sourceLayerObject = sourceObject.AsObjectNoAddRef();
            auto *sourceLayer = resolveNativeLayer(sourceLayerObject);
            auto *sourceImage =
                sourceLayer ? sourceLayer->GetMainImage() : nullptr;
            if(!sourceImage || sourceImage->GetWidth() <= 0 ||
               sourceImage->GetHeight() <= 0) {
                ++debugSkipNoSource;
                return false;
            }
            // 尺寸未变时 Layer.setSize 的本地语义已是空操作；跳过 TJS
            // 调用，避免每个未复用项再付一次 dispatch 开销。
            if(static_cast<int>(itemLayer->GetWidth()) != clipWidth ||
               static_cast<int>(itemLayer->GetHeight()) != clipHeight) {
                Timer resizeTimer(&Counters::slaResize);
                if(!setLayerSize(itemLayerObject, clipWidth, clipHeight)) {
                    ++debugSkipNoSource;
                    return false;
                }
            }

            const tTVPRect sourceRect(
                0, 0, static_cast<tjs_int>(sourceImage->GetWidth()),
                static_cast<tjs_int>(sourceImage->GetHeight()));
            bool copied = false;
            if(item.meshType == 0) {
                std::array<tTVPPointD, 3> localPts;
                {
                    Timer meshTimer(&Counters::slaMeshBuild);
                    localPts = buildAffineTrianglePoints(item.corners, offsetX,
                                                         offsetY);
                }
                if(copyCacheEnabled)
                    localPoints.assign(localPts.begin(), localPts.end());
                {
                    Timer copyCallTimer(&Counters::slaCopyCall);
                    itemLayer->AffineCopy(localPts.data(), sourceImage,
                                          sourceRect, motionStretchType(),
                                          true);
                }
                if(auto *stats = current)
                    ++stats->slaAffineItems;
                copied = true;
            } else if(meshGeometryValid) {
                {
                    Timer meshTimer(&Counters::slaMeshBuild);
                    fillMeshPoints(localPoints, item.worldPoints(), offsetX,
                                   offsetY);
                }
                {
                    Timer copyCallTimer(&Counters::slaCopyCall);
                    Timer meshCallTimer(&Counters::slaMeshCall);
                    if(!drawSlaGrid(*itemLayer, *sourceImage, localPoints,
                                    item.meshDivX, item.meshDivY)) {
                        // 点已包含裁剪偏移，回退路径只需标记可选的网格降采样。
                        static const krkr::mesh::Projection directGrid{};
                        krkr::mesh::DrawScope scope(localPoints.data(),
                                                    directGrid, 0, 0);
                        itemLayer->MeshCopy(
                            localPoints.data(), item.meshDivX, item.meshDivY,
                            sourceImage, sourceRect, motionStretchType(), true);
                    }
                }
                if(auto *stats = current)
                    ++stats->slaMeshItems;
                copied = true;
            }
            if(!copied) {
                ++debugSkipCopy;
                if(auto *agg = detail::motionDebugAggregate()) {
                    agg->note(
                        "skipCopy " + item.sourceKey.substr(0, 48),
                        fmt::format("meshType={} meshDiv=({},{}) "
                                    "meshPoints={} clip=[{},{},{},{}]",
                                    item.meshType, item.meshDivX, item.meshDivY,
                                    static_cast<int>(item.worldPoints().size()),
                                    clip.left, clip.top, clip.right,
                                    clip.bottom));
                }
                return false;
            }
            if(auto *stats = current)
                ++stats->slaCopiedItems;
            if(copyCacheEnabled) {
                auto &cached = _accurateSlaCopyCache[itemLayerObject];
                cached.layerRef = tTJSVariant(itemLayerObject, itemLayerObject);
                cached.valid = true;
                cached.sourceRevision = _runtime->sourceCacheNative->revision();
                cached.sourceKey = item.sourceKey;
                cached.blendMode = item.blendMode;
                cached.packedColors = item.packedColors;
                cached.clipLeft = clip.left;
                cached.clipTop = clip.top;
                cached.movedSinceCopy = false;
                cached.clipWidth = clipWidth;
                cached.clipHeight = clipHeight;
                cached.meshType = item.meshType;
                cached.meshDivX = item.meshDivX;
                cached.meshDivY = item.meshDivY;
                cached.stretchType = stretchType;
                cached.localPoints.swap(localPoints);
                cached.touchedPass = copyPass;
                cached.pixelRevision = ++_accurateSlaPixelRevision;
                cached.maskApplied = false;
                cached.maskDeps.clear();
            }
            return true;
        };
        // Snapshot the diagnostic switch once for the whole prepare pass; the
        // per-item loop below must not re-evaluate the environment.
        const auto &skipSrcEnv = skipSourceEnv();
        for(auto *itemPtr : _runtime->preparedRenderItemsTopLevel) {
            if(!itemPtr) {
                continue;
            }
            if(!shouldRenderAccurateSlaItem(*itemPtr, skipSrcEnv)) {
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
            Timer itemTimer(&Counters::slaItem);

            RenderClipRect clip;
            if(!computeAccurateSlaClip(item, static_cast<int>(canvasWidth),
                                       static_cast<int>(canvasHeight), clip)) {
                ++debugSkipClip;
                continue;
            }

            const int clipWidth = clip.right - clip.left;
            const int clipHeight = clip.bottom - clip.top;
            const auto layerType = accurateSlaLayerType(item.blendMode);
            const auto itemLayerResult =
                ensureAccurateSlaItemLayer(item, layerType);
            auto *itemLayerObject = itemLayerResult.object;
            auto *itemLayer = resolveNativeLayer(itemLayerObject);
            if(!itemLayerObject || !itemLayer) {
                ++debugSkipNoLayer;
                continue;
            }

            bool copyReused = false;
            if(itemLayerResult.createdOrChanged) {
                const int stretchType = static_cast<int>(motionStretchType());
                const float offsetX = -0.5f - static_cast<float>(clip.left);
                const float offsetY = -0.5f - static_cast<float>(clip.top);
                const bool meshGeometryValid =
                    (item.meshType == 1 || item.meshType == 2) &&
                    item.meshDivX >= 2 && item.meshDivY >= 2 &&
                    !item.worldPoints().empty();
                const bool geometryValid =
                    item.meshType == 0 || meshGeometryValid;
                bool reusedCopy = false;
                if(copyCacheEnabled && geometryValid) {
                    if(auto cachedIt =
                           _accurateSlaCopyCache.find(itemLayerObject);
                       cachedIt != _accurateSlaCopyCache.end()) {
                        auto &cached = cachedIt->second;
                        bool localGeometrySame = false;
                        if(cached.valid &&
                           cached.sourceRevision ==
                               _runtime->sourceCacheNative->revision() &&
                           cached.meshType == item.meshType &&
                           cached.meshDivX == item.meshDivX &&
                           cached.meshDivY == item.meshDivY &&
                           cached.clipWidth == clipWidth &&
                           cached.clipHeight == clipHeight &&
                           cached.stretchType == stretchType) {
                            if(item.meshType == 0) {
                                if(cached.localPoints.size() == 3) {
                                    const auto pts = buildAffineTrianglePoints(
                                        item.corners, offsetX, offsetY);
                                    localGeometrySame = std::equal(
                                        pts.begin(), pts.end(),
                                        cached.localPoints.begin(),
                                        [](const auto &a, const auto &b) {
                                            return a.x == b.x && a.y == b.y;
                                        });
                                }
                            } else if(cached.localPoints.size() * 2u ==
                                      item.worldPoints().size()) {
                                localGeometrySame = true;
                                for(size_t i = 0;
                                    i + 1 < item.worldPoints().size(); i += 2) {
                                    const double x = static_cast<double>(
                                        item.worldPoints()[i] + offsetX);
                                    const double y = static_cast<double>(
                                        item.worldPoints()[i + 1] + offsetY);
                                    if(cached.localPoints[i / 2].x != x ||
                                       cached.localPoints[i / 2].y != y) {
                                        localGeometrySame = false;
                                        break;
                                    }
                                }
                            }
                        }
                        const bool sameInputs = localGeometrySame &&
                            cached.layerRef.Type() == tvtObject &&
                            cached.layerRef.AsObjectNoAddRef() ==
                                itemLayerObject &&
                            cached.sourceKey == item.sourceKey &&
                            cached.blendMode == item.blendMode &&
                            cached.packedColors == item.packedColors &&
                            itemLayer->GetWidth() ==
                                static_cast<tjs_uint>(clipWidth) &&
                            itemLayer->GetHeight() ==
                                static_cast<tjs_uint>(clipHeight) &&
                            itemLayer->GetMainImage() != nullptr &&
                            cached.pixels &&
                            cached.pixels->GetTexture() ==
                                itemLayer->GetMainImage()->GetTexture() &&
                            !(cached.maskApplied &&
                              (item.surfaceMaskRefs.empty() ||
                               maskInputs.count(layerKey(item))));
                        if(sameInputs) {
                            reusedCopy = true;
                            copyReused = true;
                            cached.movedSinceCopy =
                                cached.clipLeft != clip.left ||
                                cached.clipTop != clip.top;
                            cached.clipLeft = clip.left;
                            cached.clipTop = clip.top;
                            cached.touchedPass = copyPass;
                            if(auto *stats = current)
                                ++stats->slaReusedItems;
                        }
                    }
                }
                if(!reusedCopy) {
                    if(!copySlaItemLayerNow(item, itemLayerObject, itemLayer,
                                            clip, clipWidth, clipHeight)) {
                        // The ordinal may have retained last frame's visible
                        // layer even when its current source cannot be read.
                        itemLayer->SetVisible(false);
                        renderedSlaLayers.erase(layerKey(item));
                        continue;
                    }
                }
            }

            if(auto *agg = detail::motionDebugAggregate()) {
                agg->note("rendered " + item.sourceKey.substr(0, 56),
                          fmt::format("[{},{},{},{}]", clip.left, clip.top,
                                      clip.right, clip.bottom));
            }
            {
                Timer postTimer(&Counters::slaPost);
                if(copyReused &&
                   _accurateSlaCopyCache.find(itemLayerObject)
                       ->second.movedSinceCopy) {
                    // 复用像素且图层原点移动：先按旧位置补一次更新，对齐原
                    // AffineCopy/MeshCopy 在 SetPosition 前 Mark/Update
                    // 的顺序， 再由 SetPosition 清理旧区并标脏新区。
                    itemLayer->Update();
                }
                itemLayer->SetPosition(clip.left, clip.top);
                itemLayer->SetType(layerType);
                itemLayer->SetVisible(true);
                itemLayer->SetOpacity(std::clamp(item.opacity, 0, 255));
            }
            if(hasMasks)
                renderedSlaLayers[layerKey(item)] = { itemLayerObject, clip };
            ++renderedItems;
        }

        // sdl3 maskTarget/SetMask: icons whose render stack inherited a type12
        // stencilCompositeMaskLayerList are clipped by the union of the mask
        // layers (mask alpha < 128 discarded). Layers are already rendered in
        // their final local coordinates, so apply the mask on the candidate
        // image after all item layers exist.
        std::set<LayerKey> maskedItems;
        auto *maskDebug = detail::motionDebugAggregate();
        unsigned directMasks = 0, accumulatedMasks = 0;
        static const bool groupCacheEnabled =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_GROUP_CACHE", false);
        if(groupCacheEnabled)
            _stableMaskGroups.begin(krkr::sdl::gpu::SharedDeviceCreateCount(),
                                    _runtime->sourceCacheNative->revision());
        struct MaskSource {
            iTJSDispatch2 *object;
            iTVPBaseBitmap *image = nullptr;
            int relLeft = 0;
            int relTop = 0;
        };
        std::vector<MaskSource> maskSources;
        std::vector<AccurateSlaMaskDep> maskDeps;
        auto findSlaCacheEntry =
            [&](iTJSDispatch2 *layerObject) -> AccurateSlaCopyCacheEntry * {
            auto it = _accurateSlaCopyCache.find(
                static_cast<const void *>(layerObject));
            return it == _accurateSlaCopyCache.end() ? nullptr : &it->second;
        };
        if(hasMasks)
            for(auto &item : _runtime->preparedRenderItems) {
                if(item.surfaceMaskRefs.empty() || !item.hasOwnSource) {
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
                const RenderClipRect dstClip = dstIt->second.clip;
                iTJSDispatch2 *dstObject = dstIt->second.object;
                const int dstWidth = dstClip.right - dstClip.left;
                const int dstHeight = dstClip.bottom - dstClip.top;
                if(dstWidth <= 0 || dstHeight <= 0) {
                    continue;
                }
                maskSources.clear();
                maskDeps.clear();
                auto *dstEntry =
                    copyCacheEnabled ? findSlaCacheEntry(dstObject) : nullptr;
                bool maskCacheable = copyCacheEnabled && maskCacheEnabled &&
                    dstEntry && dstEntry->valid;
                for(const auto &ref : item.surfaceMaskRefs) {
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
                    const int relLeft = maskLayer.clip.left - dstClip.left;
                    const int relTop = maskLayer.clip.top - dstClip.top;
                    maskSources.push_back(
                        { maskLayer.object, maskImage, relLeft, relTop });
                    if(!maskCacheable) {
                        continue;
                    }
                    auto *maskEntry = findSlaCacheEntry(maskLayer.object);
                    if(!maskEntry || !maskEntry->valid) {
                        maskCacheable = false;
                        maskDeps.clear();
                        continue;
                    }
                    AccurateSlaMaskDep dep;
                    dep.layerObject =
                        static_cast<const void *>(maskLayer.object);
                    dep.pixelRevision = maskEntry->pixelRevision;
                    dep.relLeft = relLeft;
                    dep.relTop = relTop;
                    dep.width = static_cast<int>(maskImage->GetWidth());
                    dep.height = static_cast<int>(maskImage->GetHeight());
                    maskDeps.push_back(dep);
                }
                const bool hasMaskSource = !maskSources.empty();

                if(maskCacheable && dstEntry) {
                    const bool sameMaskState =
                        dstEntry->maskApplied == hasMaskSource &&
                        (!hasMaskSource || dstEntry->maskDeps == maskDeps);
                    if(sameMaskState) {
                        if(hasMaskSource) {
                            if(maskDebug)
                                maskedItems.insert(layerKey(item));
                            if(auto *stats = current)
                                ++stats->slaReusedMaskItems;
                        }
                        continue;
                    }
                }
                // 目标像素已经烘入旧遮罩且无法判定当前遮罩一致时必须先恢复
                // 干净底图，否则会在已遮罩结果上再次裁剪。目标底图本身未变
                // （复制缓存命中）时由这里补拷，随后再走当前遮罩。
                if(dstEntry && dstEntry->maskApplied &&
                   (!maskCacheable || !hasMaskSource ||
                    dstEntry->maskDeps != maskDeps)) {
                    auto *dstLayer = resolveNativeLayer(dstObject);
                    if(!dstLayer ||
                       !copySlaItemLayerNow(item, dstObject, dstLayer, dstClip,
                                            dstWidth, dstHeight)) {
                        renderedSlaLayers.erase(dstIt);
                        if(dstLayer)
                            dstLayer->SetVisible(false);
                        continue;
                    }
                    dstEntry = findSlaCacheEntry(dstObject);
                    if(!hasMaskSource) {
                        continue;
                    }
                } else if(!hasMaskSource) {
                    continue;
                }

                if(dstEntry)
                    dstEntry->pixels.reset();
                Timer maskTimer(&Counters::slaMask);
                // sdl3 draws all referenced mask layers into one cleared mask
                // target (source-over alpha), then draws the icon with SetMask
                // (cutoff alpha < 0.5 = 128). Accumulate the already-rendered
                // mask layers into a temporary hidden layer, then cut once.
                const auto &single = maskSources.front();
                bool applied = false;
                // Source-over on transparent black preserves source alpha. A
                // partial overlap still needs the zero border of the
                // accumulator.
                if(directMaskEnabled && maskSources.size() == 1 &&
                   single.object != dstObject &&
                   coversMaskTarget(
                       single.relLeft, single.relTop, single.image->GetWidth(),
                       single.image->GetHeight(), dstWidth, dstHeight)) {
                    applied = applyMotionAlphaMask(
                        dstObject, 0, 0, single.object, -single.relLeft,
                        -single.relTop, dstWidth, dstHeight, 128, 5, 4);
                }
                // Cache only a transparent, background-independent group, never
                // its destination. The same group can clip changing sprites.
                const bool isolated = !applied && groupCacheEnabled &&
                    maskCacheable &&
                    _stableMaskGroups.fits(dstWidth, dstHeight) &&
                    std::none_of(maskSources.begin(), maskSources.end(),
                                 [&](const auto &source) {
                                     return source.object == dstObject;
                                 });
                if(applied) {
                    ++directMasks;
                } else if(isolated) {
                    if(auto cached = _stableMaskGroups.find(dstWidth, dstHeight,
                                                            maskDeps)) {
                        applied = applyBitmapAlphaMask(
                            dstObject, 0, 0, cached.get(), 0, 0, dstWidth,
                            dstHeight, 128, 5, 4);
                        if(applied && current)
                            ++current->groupHits;
                    }
                }
                if(!applied) {
                    ++accumulatedMasks;
                    bool hasAccumSource = false;
                    iTJSDispatch2 *maskAccumObject = ensureReusableLayerObject(
                        _runtime->surfaceMaskAccumLayer, layerTreeOwner,
                        targetLayerObject, ltAlpha, false);
                    auto *maskAccumLayer = resolveNativeLayer(maskAccumObject);
                    if(maskAccumObject && maskAccumLayer &&
                       prepareLayerForRender(maskAccumObject, dstWidth,
                                             dstHeight, 0x00000000)) {
                        maskAccumLayer->SetVisible(false);
                        for(const auto &source : maskSources) {
                            const tTVPRect maskRect(0, 0,
                                                    source.image->GetWidth(),
                                                    source.image->GetHeight());
                            maskAccumLayer->OperateRect(
                                source.relLeft, source.relTop, source.image,
                                maskRect, omAlpha, 255);
                            hasAccumSource = true;
                        }
                    }
                    if(hasAccumSource)
                        applied = applyMotionAlphaMask(
                            dstObject, 0, 0, maskAccumObject, 0, 0, dstWidth,
                            dstHeight, 128, 5, 4);
                    if(applied && isolated && maskAccumLayer->GetMainImage() &&
                       _stableMaskGroups.admit(dstWidth, dstHeight, maskDeps)) {
                        // Retain the texture by reference. The next full clear
                        // detaches the scratch bitmap via IndependNoCopy().
                        auto image = std::make_shared<tTVPBaseTexture>(
                            *maskAccumLayer->GetMainImage());
                        auto evicted = _stableMaskGroups.insert(
                            dstWidth, dstHeight, maskDeps, std::move(image));
                        if(current) {
                            ++current->groupStores;
                            current->groupEvictions += evicted;
                        }
                    }
                }
                if(applied) {
                    if(maskDebug)
                        maskedItems.insert(layerKey(item));
                    if(maskCacheable) {
                        dstEntry = findSlaCacheEntry(dstObject);
                        if(dstEntry) {
                            dstEntry->maskApplied = true;
                            dstEntry->maskDeps = maskDeps;
                            dstEntry->pixelRevision =
                                ++_accurateSlaPixelRevision;
                        } else {
                            _accurateSlaCopyCache.erase(
                                static_cast<const void *>(dstObject));
                        }
                    } else {
                        // 无法可靠跟踪遮罩输入（缓存关闭、遮罩层自身被遮罩等）：
                        // 遮罩原地改写像素后丢弃缓存，下一次重新复制。
                        _accurateSlaCopyCache.erase(
                            static_cast<const void *>(dstObject));
                    }
                }
            }
        if(current)
            current->groupBytes += _stableMaskGroups.sizeBytes();
        if(current && (directMasks || accumulatedMasks))
            std::fprintf(stderr, "[motion-mask] direct=%u accumulated=%u\n",
                         directMasks, accumulatedMasks);
        if(auto *agg = detail::motionDebugAggregate()) {
            agg->note(
                "accurate",
                fmt::format("items={} rendered={} skipClip={} skipNoLayer={} "
                            "skipNoSource={} skipCopy={} masked={}",
                            debugItems, renderedItems, debugSkipClip,
                            debugSkipNoLayer, debugSkipNoSource, debugSkipCopy,
                            static_cast<int>(maskedItems.size())));
        }
        for(auto it = _accurateSlaCopyCache.begin();
            it != _accurateSlaCopyCache.end();) {
            if(it->second.touchedPass != copyPass) {
                it = _accurateSlaCopyCache.erase(it);
                continue;
            }
            // Keep a COW reference to the exact pixels written. A later
            // script edit, assignImages or resize detaches the bitmap and
            // fails the identity check, even if the layer size is unchanged.
            auto &entry = it->second;
            if(entry.valid && !entry.pixels &&
               entry.layerRef.Type() == tvtObject) {
                auto *layer =
                    resolveNativeLayer(entry.layerRef.AsObjectNoAddRef());
                if(layer && layer->GetMainImage())
                    entry.pixels = std::make_shared<tTVPBaseTexture>(
                        *layer->GetMainImage());
            }
            ++it;
        }
        return true;
    }

    bool Player::renderToD3DAdaptor(D3DAdaptor *adaptor, bool prepared) {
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

        if(!prepared) {
            prepareRenderItems();
            applyPreparedRenderItemTranslateOffsets();
        }
        return renderFromPlayer(adaptor);
    }

    bool Player::renderFromPlayer(D3DAdaptor *adaptor) {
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
        return renderItemsToD3DTexture(adaptor);
    }

    bool Player::renderItemsToD3DTexture(D3DAdaptor *adaptor) {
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
        buildRenderCommands(width, height, false);

        int stencilRefs = 0;
        if(!_preview) {
            // Mirrors 0x6ADFBC's non-preview prepass: clear item+22/+23,
            // assign stencil refs, then operate on the freshly clipped items.
            stencilRefs = assignStencilRefs(_runtime->preparedRenderItems);
        }
        const bool stencilEnabled = stencilRefs > 0;
        auto *renderManager = TVPGetRenderManager();
        const bool stencilCapability = MotionStencilCapability(renderManager);
        motionStencilTraceLog("d3d", stencilRefs,
                              stencilCapability ? "stencil" : "accurate",
                              stencilCapability, static_cast<unsigned>(width),
                              static_cast<unsigned>(height));
        if((stencilEnabled && !stencilCapability) ||
           _runtime->preparedHasSurfaceMasks) {
            // Surface masks can refer to later items or multiple layers.
            // A single stencil reference does not represent that union.
            // Compose off-screen and publish only after the whole pass
            // succeeds.
            auto *window = adaptor->getWindowObject();
            auto *parent = resolvePrimaryLayerObject(window);
            auto *copy = renderManager->GetRenderMethod("Copy");
            if(!parent || !copy)
                return false;
            auto *scratch = ensureReusableLayerObject(
                _runtime->internalRenderLayer, window, parent, ltAlpha, false);
            auto *layer = resolveNativeLayer(scratch);
            if(!layer ||
               !prepareLayerForRender(scratch, width, height,
                                      adaptor->getClearColor()))
                return false;
            const auto transfer = [&](iTVPTexture2D *dst, iTVPTexture2D *src) {
                if(!dst || !src)
                    return false;
                tRenderTexRectArray::Element inputs[] = {
                    tRenderTexRectArray::Element(src, targetRect)
                };
                renderManager->OperateRect(copy, dst, nullptr, targetRect,
                                           tRenderTexRectArray(inputs));
                return true;
            };
            if(!adaptor->getClearEnabled() &&
               !transfer(
                   layer->GetMainImage()->GetTextureForRender(false, nullptr),
                   targetTexture))
                return false;
            SeparateLayerAdaptor layers(_runtime->internalRenderLayer);
            if(!renderAccurateSla(&layers, window, scratch, width, height))
                return false;
            bool composed = false;
            for(const auto *item : _runtime->preparedRenderItemsTopLevel) {
                if(!item || item->leafLayer.Type() != tvtObject ||
                   shouldSkipD3DRenderItem(*item, _preview))
                    continue;
                auto *source =
                    resolveNativeLayer(item->leafLayer.AsObjectNoAddRef());
                RenderClipRect clip;
                if(!source || !source->GetVisible() ||
                   !source->GetMainImage() ||
                   !computeAccurateSlaClip(*item, width, height, clip))
                    continue;
                const tTVPRect src(0, 0, clip.right - clip.left,
                                   clip.bottom - clip.top);
                const int opacity = std::clamp(
                    privateMotionGLLOpacity(*item, _preview), 0, 255);
                layer->OperateRect(
                    clip.left, clip.top, source->GetMainImage(), src,
                    resolveBlendOperationMode(item->blendMode), opacity);
                composed = true;
            }
            return (composed || adaptor->getClearEnabled()) &&
                transfer(targetTexture, layer->GetMainImage()->GetTexture());
        }
        bool submitted = false;
        if(adaptor->getClearEnabled()) {
            adaptor->clearTargetTexture();
            // A successful clear is the complete image of an empty pose.
            // Rejected nonempty lists must still take the normal fallback.
            if(_runtime->preparedRenderItems.empty())
                return true;
        }
        BeginMotionStencilFrame(targetTexture, stencilEnabled);
        struct StencilGuard {
            iTVPRenderManager *manager;
            bool enabled;
            ~StencilGuard() { EndMotionStencilFrame(manager, enabled); }
        } stencilGuard{ renderManager, stencilEnabled };

        for(auto &item : _runtime->preparedRenderItems) {
            if(shouldSkipD3DRenderItem(item, _preview)) {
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
            // SourceCache has already applied the authored tint. The opacity
            // parameter must be the only multiplier for the resulting alpha.
            auto *method = selectD3DRenderMethod(
                item.blendMode & 0xF, 0xffffffffu, adaptor->getAlphaOpAdd(),
                item.stencilMaskRef != 0, opacity, targetTexture, targetRect,
                probeQuadPtr, sourceTexture, sourceRect);
            if(!method) {
                continue;
            }

            MotionBlendScope resetBlend{ renderManager, method };
            if(item.meshType == 0) {
                submitted |= operateD3DAffine(method, targetTexture, targetRect,
                                              item, sourceTexture);
            } else if(item.meshType == 1 || item.meshType == 2) {
                const auto meshPoints =
                    buildOffsetMeshPoints(item.worldPoints(), 0.5, 0.5);
                submitted |= operateD3DMesh(method, targetTexture, targetRect,
                                            item, sourceTexture, meshPoints);
            }
        }
        return submitted;
    }

    bool Player::renderToTargetCanvas(tTJSVariant *target,
                                      bool willCallUpdateLayerAfterDraw) {
        KRKR2_ZONE("motion.draw.canvas");
        if(!target) {
            return false;
        }

        ensureMotionLoaded();
        if(!_runtime || !_runtime->activeMotion) {
            return false;
        }

        iTJSDispatch2 *resolvedLayerObject = tryResolveLayerDispatch(*target);
        if(!resolvedLayerObject && target->Type() == tvtObject) {
            resolvedLayerObject = target->AsObjectNoAddRef();
        }
        if(!resolvedLayerObject) {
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
        return true;
    }

    bool Player::renderToLayer(iTJSDispatch2 *layerObject, bool skipUpdate) {
        if(_drawing || !layerObject) {
            return false;
        }

        ensureMotionLoaded();
        if(!_runtime || !_runtime->activeMotion) {
            return false;
        }

        detail::DrawingScope scope(_drawing);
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

        prepareRenderItems();
        applyPreparedRenderItemTranslateOffsets();

        const bool needsInternalAssignBeforeRender =
            _needsInternalAssignImages && !skipUpdate;
        if(!renderToTargetCanvas(&target, !skipUpdate)) {
            return false;
        }

        if(!skipUpdate) {
            if(needsInternalAssignBeforeRender) {
                updateTargetAfterDraw(&target);
            } else if(auto *layer = resolveNativeLayer(resolvedLayerObject)) {
                layer->Update(false);
            }
        }

        return true;
    }

    bool Player::renderToSeparateLayerAdaptor(iTJSDispatch2 *slaObject) {
        KRKR2_ZONE("motion.draw.sla");
        using namespace krkr::frame_stats;
        Timer slaTimer(&Counters::sla);
        struct SubmissionScope {
            Counters *stats = current;
            std::int64_t submit = stats ? stats->submit.ns : 0;
            std::int64_t wait = stats ? stats->wait.ns : 0;
            ~SubmissionScope() {
                if(stats) {
                    stats->slaSubmitNs += stats->submit.ns - submit;
                    stats->slaWaitNs += stats->wait.ns - wait;
                }
            }
        } submissions;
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

        int canvasWidth = 0;
        int canvasHeight = 0;
        {
            Timer timer(&Counters::slaPrepare);
            KRKR2_ZONE("motion.draw.sla.prepare");
            prepareRenderItems();
            applyPreparedRenderItemTranslateOffsets();
        }
        const bool accurateSla =
            isAccurateSlaRenderEnabled() || _runtime->preparedHasSurfaceMasks;
        if(accurateSla && sla->getPrivateRenderTargetObject())
            sla->clear();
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
            if(!sla->getPrivateRenderTargetObject())
                sla->clear();
            renderTarget = resolveSeparateLayerRenderTarget(sla, canvasWidth,
                                                            canvasHeight);
            if(!targetLayerObject) {
                targetLayerObject =
                    tryResolveLayerDispatch(sla->getTargetLayer());
            }
        }
        if(!renderTarget) {
            return false;
        }

        // G8：带遮罩项的帧在本机没有模板能力时整帧走下面的精确路径（真实子图层
        // + 图层类型做遮罩）。这里按 D3D 路径同一套规则先分配一次模板 ref，并落
        // 一行 [motion-stencil] 记录 refs 与路由决定——精确路径本身用真实图层
        // 裁剪、不依赖这些字段，但迁移前后要靠这条线对拍遮罩形态。
        static const bool traceStencil = [] {
            const char *v = std::getenv("KRKR2_MOTION_TRACE_STENCIL");
            return v && *v && *v != '0';
        }();
        if(!accurateSla || traceStencil) {
            int stencilRefs = 0;
            if(!_preview) {
                stencilRefs = assignStencilRefs(_runtime->preparedRenderItems);
            }
            const bool stencilCapability =
                MotionStencilCapability(TVPGetRenderManager());
            motionStencilTraceLog(
                "sla", stencilRefs, accurateSla ? "accurate" : "stencil",
                stencilCapability, static_cast<unsigned>(canvasWidth),
                static_cast<unsigned>(canvasHeight));
        }

        if(accurateSla) {
            if(!renderAccurateSla(sla, slaObject, targetLayerObject,
                                  canvasWidth, canvasHeight)) {
                return false;
            }
            Timer timer(&Counters::slaUpdate);
            KRKR2_ZONE("motion.draw.sla.update");
            updateAccurateSLAAfterDraw(targetLayerObject);
        } else if(!renderMotionFrameToTarget(renderTarget, canvasWidth,
                                             canvasHeight)) {
            return false;
        } else if(auto *renderLayer =
                      resolvePrivateMotionGLLNative(renderTarget)) {
            renderLayer->Update(false);
        } else {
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
        return true;
    }

    bool Player::updateTargetAfterDraw(tTJSVariant *target) {
        if(!_needsInternalAssignImages) {
            return true;
        }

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
            return ok;
        } catch(...) {
            return false;
        }
    }

    bool Player::updateLayerAfterDraw(iTJSDispatch2 *targetLayerObject) {
        if(!targetLayerObject) {
            return !_needsInternalAssignImages;
        }
        tTJSVariant target(targetLayerObject, targetLayerObject);
        return updateTargetAfterDraw(&target);
    }

    bool Player::updateAccurateSLAAfterDraw(iTJSDispatch2 *targetLayerObject) {
        if(!targetLayerObject) {
            return false;
        }

        if(!_needsInternalAssignImages) {
            return true;
        }

        int canvasWidth = 0;
        int canvasHeight = 0;
        if(!queryLayerCanvasSize(targetLayerObject, canvasWidth,
                                 canvasHeight)) {
            return false;
        }

        tTJSVariant ownerStorage;
        iTJSDispatch2 *layerTreeOwner =
            resolveLayerWindowObject(targetLayerObject, ownerStorage);
        if(!layerTreeOwner) {
            layerTreeOwner = resolveMainWindowOwnerObject();
        }

        iTJSDispatch2 *internalLayerObject = ensureReusableLayerObject(
            _runtime->internalRenderLayer, layerTreeOwner, targetLayerObject,
            static_cast<tTVPLayerType>(ltAlpha), false);
        if(!internalLayerObject ||
           !setLayerSize(internalLayerObject, canvasWidth, canvasHeight)) {
            return false;
        }

        try {
            const bool ok =
                piledCopyLayer(internalLayerObject, targetLayerObject,
                               canvasWidth, canvasHeight);
            return ok;
        } catch(...) {
            return false;
        }
    }

} // namespace motion
