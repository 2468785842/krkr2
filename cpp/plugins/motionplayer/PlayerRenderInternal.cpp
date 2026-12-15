// PlayerRenderInternal.cpp — shared render helpers moved from PlayerRender.cpp
// Split from PlayerRender.cpp for maintainability.
//
#include "PlayerRenderInternal.h"
#include "MotionTraceWeb.h"
#include "RenderManager.h"

// 模板能力（StencilCapability / StencilCompare）与纯 CPU 权威标记都在 sdl3 后端
// 的**声明型**头里（不拉 SDL 头）。其它宿主没有这个后端时 HasStencil 恒 false，
// 插件按"无模板能力"回退精确路径。
#if __has_include("sdl3/SdlGpuRenderManager.h")
#include "sdl3/SdlGpuRenderManager.h"
#include "sdl3/EnvSwitch.h"
#define KRKR2_MOTION_HAVE_SDLGPU_CAPABILITY 1
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace motion::internal;

#if defined(KRKR2_WASMTIME_HEADLESS)
extern "C" const char *TVPGetSoftwareAffinePathForWasmtime();
extern "C" const char *TVPGetSoftwareAffineRendererForWasmtime();
extern "C" int TVPGetSoftwareAffineAlphaBlendDReadyForWasmtime();
extern "C" int TVPGetSoftwareAffineTempFirstPixelValidForWasmtime();
extern "C" unsigned int TVPGetSoftwareAffineTempFirstPixelForWasmtime();
extern "C" int TVPGetSoftwareAffineTargetFirstPixelBeforeValidForWasmtime();
extern "C" unsigned int TVPGetSoftwareAffineTargetFirstPixelBeforeForWasmtime();
extern "C" int TVPGetSoftwareAffineTargetFirstPixelAfterValidForWasmtime();
extern "C" unsigned int TVPGetSoftwareAffineTargetFirstPixelAfterForWasmtime();
extern "C" int TVPGetSoftwareAffineAlphaBlendDProbeValidForWasmtime();
extern "C" unsigned int TVPGetSoftwareAffineAlphaBlendDProbePixelForWasmtime();
extern "C" int TVPGetSoftwareAffineAlphaBlendDCProbeValidForWasmtime();
extern "C" unsigned int TVPGetSoftwareAffineAlphaBlendDCProbePixelForWasmtime();
extern "C" int TVPGetSoftwareAffineAlphaBlendDPointsToCForWasmtime();
extern "C" int TVPGetSoftwareAffineRenderMethodOpacityForWasmtime();
extern "C" const char *TVPGetSoftwareAffineRenderMethodBranchForWasmtime();
#endif

namespace motion::internal::render_detail {

    tTJSNI_BaseLayer *resolveNativeLayer(iTJSDispatch2 *layerObject);

    bool getLayerClassDispatchVariantLike_0x5CB08C(tTJSVariant &layerClassVar) {
        iTJSDispatch2 *global = TVPGetScriptDispatch();
        if(!global) {
            return false;
        }
        const bool ok =
            TJS_SUCCEEDED(global->PropGet(0, TJS_W("Layer"), nullptr,
                                          &layerClassVar, global)) &&
            layerClassVar.Type() == tvtObject &&
            layerClassVar.AsObjectNoAddRef();
        global->Release();
        return ok;
    }

    tjs_error callLayerOperateAffineLike_0x6C7440(
        const tTJSVariant &layerClassObject, iTJSDispatch2 *renderLayerObject,
        const tTVPPointD *points, const tTJSVariant &sourceObject,
        const tTVPRect &sourceRect, tTVPBlendOperationMode blendMode,
        tjs_int opacity, tTVPBBStretchType type) {
        if(!renderLayerObject || !points ||
           layerClassObject.Type() != tvtObject ||
           !layerClassObject.AsObjectNoAddRef()) {
            return TJS_E_FAIL;
        }
        if(sourceObject.Type() != tvtObject ||
           !sourceObject.AsObjectNoAddRef()) {
            return TJS_E_NATIVECLASSCRASH;
        }

        tTJSVariant sourceArg(sourceObject);
        tTJSVariant srcLeft(sourceRect.left);
        tTJSVariant srcTop(sourceRect.top);
        tTJSVariant srcWidth(sourceRect.get_width());
        tTJSVariant srcHeight(sourceRect.get_height());
        tTJSVariant useAffineMatrix(false);
        tTJSVariant x0(points[0].x);
        tTJSVariant y0(points[0].y);
        tTJSVariant x1(points[1].x);
        tTJSVariant y1(points[1].y);
        tTJSVariant x2(points[2].x);
        tTJSVariant y2(points[2].y);
        tTJSVariant mode(static_cast<tjs_int32>(blendMode));
        tTJSVariant opa(static_cast<tjs_int32>(opacity));
        tTJSVariant stretchType(static_cast<tjs_int32>(type));

        tTJSVariant *args[] = {
            &sourceArg, &srcLeft,   &srcTop,
            &srcWidth,  &srcHeight, &useAffineMatrix,
            &x0,        &y0,        &x1,
            &y1,        &x2,        &y2,
            &mode,      &opa,       &stretchType,
        };

        static tjs_uint32 operateAffineHint = 0;
        // libkrkr2.so 0x6C7440 dispatches through the Layer class object and
        // passes the render layer only as objthis.
        return layerClassObject.AsObjectNoAddRef()->FuncCall(
            0, TJS_W("operateAffine"), &operateAffineHint, nullptr, 15, args,
            renderLayerObject);
    }

    std::array<int, 4> unpackPackedRgba(std::uint32_t packedColor) {
        return {
            static_cast<int>(packedColor & 0xFFu),
            static_cast<int>((packedColor >> 8) & 0xFFu),
            static_cast<int>((packedColor >> 16) & 0xFFu),
            static_cast<int>((packedColor >> 24) & 0xFFu),
        };
    }

    iTJSDispatch2 *
    resolvePrimaryLayerObject(iTJSDispatch2 *layerTreeOwnerObject) {
        if(!layerTreeOwnerObject) {
            return nullptr;
        }

        tTJSVariant ownerVar(layerTreeOwnerObject, layerTreeOwnerObject);
        tTJSVariant primaryVar;
        if(!getObjectProperty(ownerVar, TJS_W("primaryLayer"), primaryVar) ||
           primaryVar.Type() != tvtObject || !primaryVar.AsObjectNoAddRef()) {
            return nullptr;
        }

        if(auto *resolved = tryResolveLayerDispatch(primaryVar)) {
            return resolved;
        }
        return primaryVar.AsObjectNoAddRef();
    }

    iTJSDispatch2 *resolveMainWindowOwnerObject() {
        if(!TVPMainWindow) {
            return nullptr;
        }
        auto *owner = TVPMainWindow->GetOwnerNoAddRef();
        if(owner) {
            return owner;
        }

        iTJSDispatch2 *global = TVPGetScriptDispatch();
        if(!global) {
            return nullptr;
        }

        tTJSVariant windowClassVar;
        tTJSVariant mainWindowVar;
        iTJSDispatch2 *resolved = nullptr;
        if(TJS_SUCCEEDED(global->PropGet(0, TJS_W("Window"), nullptr,
                                         &windowClassVar, global)) &&
           windowClassVar.Type() == tvtObject &&
           windowClassVar.AsObjectNoAddRef() &&
           TJS_SUCCEEDED(windowClassVar.AsObjectNoAddRef()->PropGet(
               0, TJS_W("mainWindow"), nullptr, &mainWindowVar,
               windowClassVar.AsObjectNoAddRef())) &&
           mainWindowVar.Type() == tvtObject &&
           mainWindowVar.AsObjectNoAddRef()) {
            resolved = mainWindowVar.AsObjectNoAddRef();
        }

        global->Release();
        return resolved;
    }

    iTJSDispatch2 *resolveMainWindowPrimaryLayerObject() {
        return resolvePrimaryLayerObject(resolveMainWindowOwnerObject());
    }

    void pushGraphicCandidates(std::vector<ttstr> &candidates,
                               const ttstr &base) {
        if(base.IsEmpty()) {
            return;
        }

        candidates.push_back(base);
        const auto raw = motion::detail::narrow(base);
        if(raw.find('.') != std::string::npos) {
            return;
        }

        static const char *exts[] = { ".png", ".webp", ".jpg",  ".jpeg",
                                      ".bmp", ".tlg",  ".pimg", ".psb" };
        for(const auto *ext : exts) {
            candidates.emplace_back(base + ttstr{ ext });
        }
    }

    // Try to resolve a source image path for the given source name in the
    // motion snapshot. Uses the same candidate generation logic as
    // loadMotionSourceImage but without OpenCV.
    ttstr
    resolveMotionSourcePath(const motion::detail::MotionSnapshot &snapshot,
                            const std::string &source) {
        if(source.empty() || isStructuralSource(source)) {
            return {};
        }

        std::vector<ttstr> candidates;
        const auto sourcePath = motion::detail::widen(source);
        const auto lastSlash = source.rfind('/');
        const auto baseName = (lastSlash != std::string::npos)
            ? source.substr(lastSlash + 1)
            : source;

        const auto appendCandidatesForSnapshot =
            [&](const motion::detail::MotionSnapshot &snap) {
                candidates.push_back(sourcePath);
                pushGraphicCandidates(candidates, sourcePath);
                motion::detail::appendEmbeddedSourceCandidates(snap, source,
                                                               candidates);
                for(const auto &alias : snap.resourceAliases) {
                    const auto embeddedBase = ttstr{ TJS_W("psb://") } +
                        motion::detail::widen(alias) + TJS_W("/") + sourcePath;
                    pushGraphicCandidates(candidates, embeddedBase);
                }
                for(const auto &[resPath, _] : snap.resourcesByPath) {
                    const auto targetSuffix = "/" + baseName + "/pixel";
                    if(resPath.size() >= targetSuffix.size() &&
                       resPath.compare(resPath.size() - targetSuffix.size(),
                                       targetSuffix.size(),
                                       targetSuffix) == 0) {
                        for(const auto &alias : snap.resourceAliases) {
                            const auto psbPath = ttstr{ TJS_W("psb://") } +
                                motion::detail::widen(alias) + TJS_W("/") +
                                motion::detail::widen(resPath);
                            pushGraphicCandidates(candidates, psbPath);
                        }
                    }
                }
            };

        appendCandidatesForSnapshot(snapshot);
        for(const auto &attached : snapshot.attachedSnapshots) {
            if(attached) {
                appendCandidatesForSnapshot(*attached);
            }
        }

        std::unordered_set<std::string> seen;
        for(const auto &candidate : candidates) {
            const auto candidateKey = motion::detail::narrow(candidate);
            if(!seen.insert(candidateKey).second || candidate.IsEmpty()) {
                continue;
            }
            if(candidateKey.rfind("psb://", 0) == 0) {
                // Probing must never abort the frame: "psb://" is only a
                // registered media while psbfile is linked, and any other
                // scheme-shaped name raises "Not supported media type".
                try {
                    if(TVPIsExistentStorage(candidate)) {
                        return candidate;
                    }
                } catch(...) {
                }
                continue;
            }
            try {
                if(const auto placed = TVPGetPlacedPath(candidate);
                   !placed.IsEmpty()) {
                    return placed;
                }
            } catch(...) {
            }
        }
        return {};
    }

    iTJSDispatch2 *createLayerObject(iTJSDispatch2 *layerTreeOwnerObject,
                                     iTJSDispatch2 *parentLayerObject) {
        if(!layerTreeOwnerObject) {
            return nullptr;
        }

        tTJSVariant layerClassVar;
        iTJSDispatch2 *created = nullptr;
        const bool haveLayerClass =
            getLayerClassDispatchVariantLike_0x5CB08C(layerClassVar);
        if(haveLayerClass) {
            tTJSVariant ownerVar(layerTreeOwnerObject, layerTreeOwnerObject);
            tTJSVariant parentVar = parentLayerObject
                ? tTJSVariant(parentLayerObject, parentLayerObject)
                : tTJSVariant();
            tTJSVariant *args[] = { &ownerVar, &parentVar };
            if(TJS_FAILED(layerClassVar.AsObjectNoAddRef()->CreateNew(
                   0, nullptr, nullptr, &created, 2, args,
                   layerClassVar.AsObjectNoAddRef()))) {
                created = nullptr;
            }
        }

        return created;
    }

    bool configureReusableLayerObject(iTJSDispatch2 *layerObject,
                                      iTJSDispatch2 *parentLayerObject,
                                      tTVPLayerType layerType, bool visible,
                                      bool absoluteOrderMode) {
        auto *layer = resolveNativeLayer(layerObject);
        if(!layer) {
            return false;
        }

        if(parentLayerObject) {
            if(auto *parentLayer = resolveNativeLayer(parentLayerObject);
               parentLayer && layer->GetParent() != parentLayer) {
                layer->SetParent(parentLayer);
            }
        }

        layer->SetType(layerType);
        layer->SetAbsoluteOrderMode(absoluteOrderMode);
        layer->SetVisible(visible);
        return true;
    }

    iTJSDispatch2 *ensureReusableLayerObject(
        tTJSVariant &slot, iTJSDispatch2 *layerTreeOwnerObject,
        iTJSDispatch2 *parentLayerObject, tTVPLayerType layerType, bool visible,
        bool absoluteOrderMode) {
        if(!parentLayerObject && layerTreeOwnerObject) {
            parentLayerObject = resolvePrimaryLayerObject(layerTreeOwnerObject);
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

        if(!configureReusableLayerObject(layerObject, parentLayerObject,
                                         layerType, visible,
                                         absoluteOrderMode)) {
            return nullptr;
        }
        return layerObject;
    }

    tTJSNI_BaseLayer *resolveNativeLayer(iTJSDispatch2 *layerObject) {
        if(!layerObject) {
            return nullptr;
        }
        tTJSNI_BaseLayer *layer = nullptr;
        if(TJS_FAILED(layerObject->NativeInstanceSupport(
               TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
               reinterpret_cast<iTJSNativeInstance **>(&layer))) ||
           !layer) {
            return nullptr;
        }
        return layer;
    }

    bool queryLayerCanvasSize(iTJSDispatch2 *layerObject, int &width,
                              int &height) {
        width = 0;
        height = 0;
        if(auto *layer = resolveNativeLayer(layerObject)) {
            width = static_cast<int>(layer->GetWidth());
            height = static_cast<int>(layer->GetHeight());
            if(width <= 0 || height <= 0) {
                width = static_cast<int>(layer->GetImageWidth());
                height = static_cast<int>(layer->GetImageHeight());
            }
        }
        return width > 0 && height > 0;
    }

    bool setObjectIntProperty(iTJSDispatch2 *object, const tjs_char *name,
                              tjs_int value) {
        if(!object) {
            return false;
        }
        tTJSVariant var(value);
        return TJS_SUCCEEDED(
            object->PropSet(TJS_MEMBERENSURE, name, nullptr, &var, object));
    }

    bool prepareLayerForRender(iTJSDispatch2 *layerObject, int width,
                               int height, tjs_uint32 clearColor) {
        auto *layer = resolveNativeLayer(layerObject);
        if(!layer || width <= 0 || height <= 0) {
            return false;
        }

        if(!layer->GetHasImage()) {
            layer->SetHasImage(true);
        }
        layer->SetImageSize(static_cast<tjs_uint>(width),
                            static_cast<tjs_uint>(height));
        layer->SetSize(width, height);
        layer->SetClip(0, 0, width, height);
        tTVPRect rect(0, 0, width, height);
        layer->FillRect(rect, clearColor);
        return true;
    }

    std::string summarizeLayerChildren(tTJSNI_BaseLayer *layer,
                                       int maxChildren) {
        if(!layer) {
            return "<null-layer>";
        }
        int visibleChildren = 0;
        const auto totalChildren = static_cast<int>(layer->GetCount());
        for(int i = 0; i < totalChildren; ++i) {
            auto *child = layer->GetChildren(i);
            if(child && child->GetVisible() && child->GetOpacity() != 0) {
                ++visibleChildren;
            }
        }
        std::string summary = fmt::format(
            "children={} visibleChildren={} selfVisible={} opacity={}",
            totalChildren, visibleChildren, layer->GetVisible() ? 1 : 0,
            layer->GetOpacity());
        const int count = std::min(totalChildren, maxChildren);
        for(int i = 0; i < count; ++i) {
            auto *child = layer->GetChildren(i);
            if(!child) {
                continue;
            }
            summary += fmt::format(
                " | [{}] ptr={} name={} vis={} nodeVis={} opacity={} "
                "size={}x{}",
                i, static_cast<const void *>(child),
                child->GetName().AsU8String(), child->GetVisible() ? 1 : 0,
                child->GetNodeVisible() ? 1 : 0, child->GetOpacity(),
                child->GetWidth(), child->GetHeight());
        }
        return summary;
    }

    tTVPBlendOperationMode
    resolveBlendOperationModeLike_0x6C7440(int rawBlendMode) {
        // libkrkr2.so 0x6C7440 does not pass the raw item blend flag through to
        // operateRect. It first maps the low 4 bits to the final TVP blend
        // operation mode: 1->0xE, 2/5->0xF, 3->0x10, 4->0x11, and the raw 0 /
        // default path ultimately composites with mode 2 in the common case.
        switch(rawBlendMode & 0x0F) {
            case 1:
                return omPsAdditive; // 0xE
            case 2:
            case 5:
                return omPsSubtractive; // 0xF
            case 3:
                return omPsMultiplicative; // 0x10
            case 4:
                return omPsScreen; // 0x11
            case 0:
            default:
                return omAlpha; // 0x2
        }
    }

    bool shouldUseDirectRenderPathLike_0x6C7440(
        const motion::detail::PlayerRuntime::PreparedRenderItem &item,
        bool clearEnabled) {
        const unsigned lowNibble =
            static_cast<unsigned>(item.blendMode) & 0x0Fu;
        // blend mode 6 means "do not draw" in the original renderer; it must be
        // rejected here as well, otherwise it falls into the direct path and is
        // composited with the default operation.
        return !clearEnabled && item.visibleAncestorIndex < 0 &&
            lowNibble != 6u && (lowNibble == 0u || lowNibble > 5u);
    }

    std::array<tTVPPointD, 3>
    buildAffineTrianglePoints(const std::array<float, 8> &corners,
                              float xOffset, float yOffset) {
        return { {
            { static_cast<double>(corners[0] + xOffset),
              static_cast<double>(corners[1] + yOffset) },
            { static_cast<double>(corners[2] + xOffset),
              static_cast<double>(corners[3] + yOffset) },
            { static_cast<double>(corners[6] + xOffset),
              static_cast<double>(corners[7] + yOffset) },
        } };
    }

    std::vector<tTVPPointD> buildMeshPoints(const std::vector<float> &points,
                                            float xOffset, float yOffset) {
        std::vector<tTVPPointD> result;
        result.reserve(points.size() / 2u);
        for(size_t i = 0; i + 1 < points.size(); i += 2) {
            result.push_back({
                static_cast<double>(points[i] + xOffset),
                static_cast<double>(points[i + 1] + yOffset),
            });
        }
        return result;
    }

    motion::D3DAdaptor *
    ensureSharedD3DAdaptor(iTJSDispatch2 *targetLayerObject) {
        (void)targetLayerObject;
        if(!TVPMainWindow) {
            return nullptr;
        }
        iTJSDispatch2 *windowObject = TVPMainWindow->GetOwnerNoAddRef();
        if(!windowObject) {
            return nullptr;
        }

        static std::unique_ptr<motion::D3DAdaptor> s_sharedAdaptor;
        if(!s_sharedAdaptor) {
            s_sharedAdaptor = std::make_unique<motion::D3DAdaptor>();
            // Player_drawCompat @ 0x6D5FB8 constructs the shared adaptor from
            // the main Window size, not from the destination Layer size.
            const int width = static_cast<int>(TVPMainWindow->GetWidth());
            const int height = static_cast<int>(TVPMainWindow->GetHeight());
            const auto halfLike_0x6D5FB8 = [](int value) {
                return (value >= 0 ? value : value + 1) >> 1;
            };
            tTJSVariant window(windowObject, windowObject);
            s_sharedAdaptor->initializeLike_0x6ADB10(window, width, height,
                                                     halfLike_0x6D5FB8(width),
                                                     halfLike_0x6D5FB8(height));
        }
        s_sharedAdaptor->setVisible(true);
        return s_sharedAdaptor.get();
    }

    bool computeRenderClipRect(
        const motion::detail::PlayerRuntime::PreparedRenderItem &entry,
        int canvasWidth, int canvasHeight, RenderClipRect &out,
        std::string *failureReason) {
        (void)canvasWidth;
        (void)canvasHeight;
        // sub_6C4E28 writes the render item's own paint/viewport bounds to
        // the build-stage clip rect. It does not clamp this intermediate
        // Layer rect to the final target canvas; final target clipping
        // happens when the prepared Layer is submitted by sub_6C7440.
        float clipLeft = entry.paintBox[0];
        float clipTop = entry.paintBox[1];
        float clipRight = entry.paintBox[2];
        float clipBottom = entry.paintBox[3];

        if(entry.hasViewport && entry.viewport[2] >= entry.viewport[0] &&
           entry.viewport[3] >= entry.viewport[1]) {
            clipLeft = std::max(clipLeft, floorf(entry.viewport[0]));
            clipTop = std::max(clipTop, floorf(entry.viewport[1]));
            clipRight = std::min(clipRight, ceilf(entry.viewport[2]));
            clipBottom = std::min(clipBottom, ceilf(entry.viewport[3]));
        }

        if(!(clipLeft < clipRight && clipTop < clipBottom)) {
            if(failureReason) {
                *failureReason = fmt::format(
                    "invalid_intersection "
                    "paintBox=[{:.3f},{:.3f},{:.3f},{:.3f}] viewport={}",
                    entry.paintBox[0], entry.paintBox[1], entry.paintBox[2],
                    entry.paintBox[3],
                    entry.hasViewport
                        ? fmt::format("[{:.3f},{:.3f},{:.3f},{:.3f}]",
                                      entry.viewport[0], entry.viewport[1],
                                      entry.viewport[2], entry.viewport[3])
                        : std::string("<invalid default>"));
            }
            return false;
        }

        out.left = static_cast<int>(floorf(clipLeft));
        out.top = static_cast<int>(floorf(clipTop));
        out.right = static_cast<int>(ceilf(clipRight));
        out.bottom = static_cast<int>(ceilf(clipBottom));
        if(failureReason) {
            failureReason->clear();
        }
        return out.left < out.right && out.top < out.bottom;
    }

    bool isAccurateSlaRenderEnabled() {
        // G8：不再读 IsSoftware()（那是"像素权威在 CPU"的回答，与"能不能用模板
        // 裁剪"无关）。判据换成模板能力查询：没有模板能力时，带遮罩项的帧必须
        // 走精确路径（用真实子图层与图层类型做遮罩），不能走"忽略模板"的 GPU
        // 路径——后者会把本该被遮罩的像素画出来。
        auto *renderManager = TVPGetRenderManager();
        return !MotionStencilCapability(renderManager);
    }

    namespace {

        // G8 的生产端口：名字查询与回退项都走当前管理器。t12 起回退项不再向
        // 软件管理器要方法对象——hardware 管理器返回的 GpuRenderMethod 在真正
        // 走 CPU 合成时会由管理器内部拆出软件原型（InnerOf），所以这里拿到
        // 的方法对象可以直接用于绘制，参数也不会在回退时丢失。
        class ManagerMotionBlendSelector final : public MotionBlendSelector {
        public:
            explicit ManagerMotionBlendSelector(iTVPRenderManager *manager) :
                _manager(manager) {}

            iTVPRenderMethod *NamedMethod(const char *name) override {
                return _manager ? _manager->GetRenderMethod(name) : nullptr;
            }
            iTVPRenderMethod *SoftwareMethod(const char *name,
                                             int opacity) override {
                // t12：回退项也走当前管理器（按名字取），不再向软件管理器要
                // 方法对象。真正的 CPU 合成由管理器的 InnerOf 拆出软件原型。
                iTVPRenderMethod *method = (_manager && name)
                    ? _manager->GetRenderMethod(name)
                    : nullptr;
                if(!method)
                    return nullptr;
                const int opacityId = method->EnumParameterID("opacity");
                if(opacityId >= 0)
                    method->SetParameterInt(opacityId, opacity);
                return method;
            }
            int EnumParameterID(iTVPRenderMethod *method,
                                const char *name) override {
                return method ? method->EnumParameterID(name) : -1;
            }
            void SetParameterColor4B(iTVPRenderMethod *method, int id,
                                     unsigned int color) override {
                if(method && id >= 0) {
                    method->SetParameterColor4B(id, color);
                }
            }
            void SetParameterInt(iTVPRenderMethod *method, int id,
                                 int value) override {
                if(method && id >= 0) {
                    method->SetParameterInt(id, value);
                }
            }
            bool WillTakeOverTriangles(iTVPRenderMethod *method,
                                       iTVPTexture2D *target,
                                       const tTVPRect &clipRect,
                                       const tTVPPointD *quad4,
                                       iTVPTexture2D *source,
                                       const tTVPRect &sourceRect) override {
#if defined(KRKR2_MOTION_HAVE_SDLGPU_CAPABILITY)
                // 形状未知（网格项）时保守地不请求 colour。
                if(!_manager || !method || !target || !quad4 || !source) {
                    return false;
                }
                // t42 的三角预判与真实三角派发共享同一套前置条件
                // （TryRectTriangles -> TryGpuWarpTriangles ->
                // 软件）：查询不落笔、 不计回退，形状不匹配时安全返回 false。
                const auto probe = krkr::sdl::gpu::WillTakeOverTriangles(
                    _manager, method, target, clipRect, quad4, source,
                    sourceRect);
                static const char *traceSwitch = [] {
                    return std::getenv("KRKR2_MOTION_TRACE_BLEND");
                }();
                if(traceSwitch && *traceSwitch && *traceSwitch != '0') {
                    std::fprintf(
                        stderr,
                        "[motion-blend] method=%s willTakeOver=%d "
                        "fallback=%s quad=%.1fx%.1f src=%dx%d\n",
                        method->GetName().c_str(), probe.willTakeOver ? 1 : 0,
                        probe.fallback, quad4[1].x - quad4[0].x,
                        quad4[2].y - quad4[0].y, sourceRect.get_width(),
                        sourceRect.get_height());
                }
                return probe.willTakeOver;
#else
                (void)method;
                (void)target;
                (void)clipRect;
                (void)quad4;
                (void)source;
                (void)sourceRect;
                return false;
#endif
            }

        private:
            iTVPRenderManager *_manager = nullptr;
        };

    } // namespace

    iTVPRenderMethod *
    selectMotionBlendMethod(MotionBlendSelector &selector,
                            const char *baseMethodName, unsigned int color,
                            bool alphaTest, int opacity, iTVPTexture2D *target,
                            const tTVPRect &clipRect, const tTVPPointD *quad4,
                            iTVPTexture2D *source, const tTVPRect &sourceRect) {
        iTVPRenderMethod *named =
            baseMethodName ? selector.NamedMethod(baseMethodName) : nullptr;
        const int colorId =
            named ? selector.EnumParameterID(named, "color") : -1;
        const int thresholdId = (named && alphaTest)
            ? selector.EnumParameterID(named, "alpha_threshold")
            : -1;
        // t40：先问「这一笔会不会真的在 GPU 上落笔」。会回退的笔必须用软件
        // 方法对象且不设 colour（软件侧不认识 color/alpha_threshold，设了就是
        // blendColorDropped，画面等于没上色）。
        const bool willTakeOver = named &&
            selector.WillTakeOverTriangles(named, target, clipRect, quad4,
                                           source, sourceRect);

        // 能力可用且这一笔真的会被接管：带颜色参数（PS 家族走双采样着色器）。
        if(named && willTakeOver && colorId >= 0 &&
           (!alphaTest || thresholdId >= 0)) {
            selector.SetParameterColor4B(named, colorId, color);
            // opacity 与颜色是两个独立参数：迁移前的软件分支用
            // GetRenderMethod(opa,false,bm*) 把不透明度写进 opacity 参数，
            // 能力路径也必须显式写一次，否则这一笔会按"不透明"画出来。
            const int opacityId = selector.EnumParameterID(named, "opacity");
            if(opacityId >= 0) {
                selector.SetParameterInt(named, opacityId, opacity);
            }
            if(alphaTest) {
                // 迁移前的 alpha 测试阈值固定 64（两处 select* 同值）。
                selector.SetParameterInt(named, thresholdId, 64);
            }
            return named;
        }

        // 能力不可用（软件管理器、固定管线家族、名字未注册）：回退软件方法
        // 对象。软件侧不认识 color/alpha_threshold，带参数过去会静默丢参数。
        return selector.SoftwareMethod(baseMethodName, opacity);
    }

    iTVPRenderMethod *
    selectMotionBlendMethod(iTVPRenderManager *manager,
                            const char *baseMethodName, unsigned int color,
                            bool alphaTest, int opacity, iTVPTexture2D *target,
                            const tTVPRect &clipRect, const tTVPPointD *quad4,
                            iTVPTexture2D *source, const tTVPRect &sourceRect) {
        ManagerMotionBlendSelector selector(manager);
        return selectMotionBlendMethod(selector, baseMethodName, color,
                                       alphaTest, opacity, target, clipRect,
                                       quad4, source, sourceRect);
    }

    void ResetMotionBlendMethod(iTVPRenderManager *manager,
                                iTVPRenderMethod *method) {
        (void)manager;
        if(!method) {
            return;
        }
        // color=0 表示"不缩放"（不是乘成全透明黑）；参数是方法对象级状态，
        // 不复位的话下一笔会继承这一笔的颜色。
        const int colorId = method->EnumParameterID("color");
        if(colorId >= 0) {
            method->SetParameterColor4B(colorId, 0);
        }
    }

    bool MotionStencilEnabledBySwitch() {
#if defined(KRKR2_MOTION_HAVE_SDLGPU_CAPABILITY)
        // 显式选开：默认关闭（保留精确合成）。设备有模板能力并不足以证明
        // 插件的模板合成与真实子图层等价（t1/t2 实测带遮罩姿态仍有差异），
        // 所以模板路径只作为对拍入口存在。
        return krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_MOTION_STENCIL", false);
#else
        return false;
#endif
    }

    bool MotionStencilCapability(iTVPRenderManager *manager) {
        // 模板能力由 sdl3
        // 后端的可选能力接口提供（StencilCapability），软件管理器
        // 不实现它。插件只对 iTVPRenderManager*
        // 做能力查询，不需要知道后端类型。
#if defined(KRKR2_MOTION_HAVE_SDLGPU_CAPABILITY)
        // 两个条件都成立才走模板路径：显式选开 × 设备真的能用模板。
        // 这里是**唯一**的选择点：路由决定（isAccurateSlaRenderEnabled）、
        // 逐帧 Begin/Apply/End 与诊断日志都经过它；别在别处单独判
        // HasStencil()，否则会出现"路由走精确、绘制仍设模板"这种半开状态。
        return MotionStencilEnabledBySwitch() &&
            krkr::sdl::gpu::HasStencil(manager);
#else
        (void)manager;
        return false;
#endif
    }

    void BeginMotionStencilFrame(iTVPTexture2D *target, bool needed) {
        if(!needed || !target) {
            return;
        }
        auto *manager = TVPGetRenderManager();
        if(!MotionStencilCapability(manager)) {
            // 没有模板能力：整帧应由调用方回退到精确路径，这里不碰任何状态。
            return;
        }
        manager->SetRenderTarget(target);
        manager->BeginStencil(target);
    }

    void ApplyMotionStencilState(iTVPRenderManager *manager,
                                 const MotionStencilRefs &refs, bool needed) {
        if(!needed || !manager || !MotionStencilCapability(manager)) {
            return;
        }
        // 照抄迁移前的 GL 语义（见头文件表格），compare 用 SDL 编号的命名枚举。
        if(refs.writeRef) {
            krkr::sdl::gpu::SetStencilState(
                manager,
                static_cast<int>(krkr::sdl::gpu::StencilCompare::LessEqual),
                refs.writeRef, refs.maskRef);
        } else if(refs.maskRef) {
            krkr::sdl::gpu::SetStencilState(
                manager,
                static_cast<int>(krkr::sdl::gpu::StencilCompare::Always),
                refs.maskRef, refs.maskRef);
        } else {
            krkr::sdl::gpu::SetStencilState(
                manager,
                static_cast<int>(krkr::sdl::gpu::StencilCompare::Disabled), 0,
                0);
        }
    }

    void EndMotionStencilFrame(iTVPRenderManager *manager, bool needed) {
        if(!needed || !manager) {
            return;
        }
        // 迁移前的 DepthMask(TRUE) 恢复调用随裸 GL 一起删除：渲染管理器按笔设置
        // 深度状态，没有"恢复全局默认"这种概念。
        manager->EndStencil();
    }

    void motionStencilTraceLog(const char *path, int refs, const char *route,
                               bool capability, unsigned int width,
                               unsigned int height) {
        static const char *switchValue = [] {
            return std::getenv("KRKR2_MOTION_TRACE_STENCIL");
        }();
        if(!switchValue || !*switchValue || *switchValue == '0') {
            return;
        }
        // 默认只记真正带遮罩（refs>0）的帧；`all` 连无遮罩的绘制也记一行，
        // 用来确认某条渲染路径到底有没有被走到。
        static const bool logAll = std::strcmp(switchValue, "all") == 0;
        if(refs <= 0 && !logAll) {
            return;
        }
        auto *manager = TVPGetRenderManager();
#if defined(KRKR2_MOTION_HAVE_SDLGPU_CAPABILITY)
        const int capabilityCompiled = 1;
        // capability 是**有效决定**（开关 × 设备能力）：单看数字分不清"本机
        // 没有模板"与"默认没选开模板"。把开关状态一并打出来，这条日志才能
        // 给默认值评估当证据（t2 收尾）。字段追加在行尾，既有解析脚本的前缀
        // 匹配不受影响。
        const char *routeSwitch = "unset";
        switch(krkr::sdl::ReadEnvSwitch("KRKR2_GPU_MOTION_STENCIL")) {
            case krkr::sdl::EnvSwitchState::On:
                routeSwitch = "on";
                break;
            case krkr::sdl::EnvSwitchState::Off:
                routeSwitch = "off";
                break;
            default:
                break;
        }
#else
        const int capabilityCompiled = 0;
        const char *routeSwitch = "unavailable";
#endif
        std::fprintf(stderr,
                     "[motion-stencil] path=%s refs=%d capability=%d "
                     "capabilityCompiled=%d route=%s target=%ux%u "
                     "isSoftware=%d gpuComposited=%d stencilSwitch=%s\n",
                     path ? path : "?", refs, capability ? 1 : 0,
                     capabilityCompiled, route ? route : "?", width, height,
                     manager && manager->IsSoftware() ? 1 : 0,
                     manager && manager->IsGpuComposited() ? 1 : 0,
                     routeSwitch);
    }

    //---------------------------------------------------------------------------
    // 直写 CPU 像素之后的呈现失效（G8）
    //---------------------------------------------------------------------------
    namespace {
        struct CpuDirectCounters {
            std::atomic<long long> capture{ 0 };
            std::atomic<long long> notify{ 0 };
            std::atomic<long long> update{ 0 };
        } g_cpuDirect;
    } // namespace

    void MotionCpuDirectNote(MotionCpuDirectStage stage) {
        switch(stage) {
            case MotionCpuDirectStage::Capture:
                g_cpuDirect.capture.fetch_add(1, std::memory_order_relaxed);
                break;
            case MotionCpuDirectStage::Notify:
                g_cpuDirect.notify.fetch_add(1, std::memory_order_relaxed);
                break;
            case MotionCpuDirectStage::Update:
                g_cpuDirect.update.fetch_add(1, std::memory_order_relaxed);
                break;
        }
    }

    std::array<long long, 3> MotionCpuDirectCounts() {
        return { g_cpuDirect.capture.load(std::memory_order_relaxed),
                 g_cpuDirect.notify.load(std::memory_order_relaxed),
                 g_cpuDirect.update.load(std::memory_order_relaxed) };
    }

    void MotionCpuDirectResetCounts() {
        g_cpuDirect.capture.store(0, std::memory_order_relaxed);
        g_cpuDirect.notify.store(0, std::memory_order_relaxed);
        g_cpuDirect.update.store(0, std::memory_order_relaxed);
    }

    bool NotifyLayerTextureCpuAuthority(tTJSNI_BaseLayer *layer) {
        if(!layer) {
            return false;
        }
        auto *bitmap = layer->GetMainImage();
        if(!bitmap) {
            return false;
        }
        // GetTextureForRender 先 Independ()（必要时把图像从父层独立出来），
        // 再返回该图层的渲染纹理。直写之后必须让它把权威标记回 CPU。
        auto *texture = bitmap->GetTextureForRender(false, nullptr);
        if(!texture) {
            return false;
        }
        // iTVPTexture2D::GetScanLineForWrite 在混合纹理上的语义正是
        // "EnsureCpu() + MarkCpuModified()"（sdl3 的 HybridTexture），与
        // HybridTexture::NotifyCpuDirectWrite() 等价。插件不能直接写那个类型
        // （SDL3 是 core 的私有依赖），所以走接口做同一件事。
        (void)texture->GetScanLineForWrite(0);
        return true;
    }

    void FinishLayerDirectWrite(tTJSNI_BaseLayer *layer,
                                const void *targetTag) {
        MotionCpuDirectNote(MotionCpuDirectStage::Capture);
        const bool notified = NotifyLayerTextureCpuAuthority(layer);
        if(notified) {
            MotionCpuDirectNote(MotionCpuDirectStage::Notify);
        }
        if(layer) {
            // 合成侧缓存失效（与 PlayerRenderTargets.cpp:710、
            // D3DAdaptor.cpp 既有写法一致）。
            layer->Update(false);
            MotionCpuDirectNote(MotionCpuDirectStage::Update);
        }

        static const char *switchValue = [] {
            return std::getenv("KRKR2_MOTION_TRACE_CPUDIRECT");
        }();
        if(!switchValue || !*switchValue || *switchValue == '0') {
            return;
        }
        const auto counts = MotionCpuDirectCounts();
        std::fprintf(stderr,
                     "[motion-cpudirect] capture → notify → update target=%p "
                     "captures=%lld notifies=%lld updates=%lld\n",
                     targetTag, counts[0], counts[1], counts[2]);
    }


    tTVPRect localRectFromItem(
        const motion::detail::PlayerRuntime::PreparedRenderItem &item) {
        return tTVPRect(0, 0, item.clipRect[2] - item.clipRect[0],
                        item.clipRect[3] - item.clipRect[1]);
    }

    void persistNativeRenderItemFieldLifetimeLike_0x6C4E28(
        motion::detail::PlayerRuntime::PreparedRenderItem &item) {
        auto *owner = item.nativeLifetimeOwner;
        if(!owner) {
            return;
        }
        auto &state =
            owner->renderItemNativeFieldLifetimeByNode[item.nativeLifetimeKey];
        state.rawFlag20 = item.rawFlag20;
        state.rawFlag21 = item.rawFlag21;
        state.clipRect = item.clipRect;
        state.dirtyRect = item.dirtyRect;
        state.localCorners = item.localCorners;
        state.localMeshPoints = item.localMeshPoints;
    }

    bool clearLayerAlphaOutsideRect(tTJSNI_BaseLayer *layer,
                                    const tTVPRect &outerRect,
                                    const tTVPRect &innerRect) {
        if(!layer || !layer->GetMainImage()) {
            return false;
        }
        auto *bmp = layer->GetMainImage();
        if(outerRect.left >= outerRect.right ||
           outerRect.top >= outerRect.bottom) {
            return true;
        }

        auto clearMask = [&](const tTVPRect &rect) {
            if(rect.left < rect.right && rect.top < rect.bottom) {
                bmp->FillMask(rect, 0);
            }
        };

        clearMask(tTVPRect(outerRect.left, outerRect.top, innerRect.left,
                           outerRect.bottom));
        clearMask(tTVPRect(innerRect.right, outerRect.top, outerRect.right,
                           outerRect.bottom));
        clearMask(tTVPRect(
            std::max(outerRect.left, innerRect.left), outerRect.top,
            std::min(outerRect.right, innerRect.right), innerRect.top));
        clearMask(tTVPRect(
            std::max(outerRect.left, innerRect.left), innerRect.bottom,
            std::min(outerRect.right, innerRect.right), outerRect.bottom));
        return true;
    }

    bool applyMotionAlphaMaskLike_0x6AF104(
        iTJSDispatch2 *dstLayerObject, int dstX, int dstY,
        iTJSDispatch2 *srcLayerObject, int srcX, int srcY, int width,
        int height, int threshold, int playerStencilType, int itemFlags,
        const std::string &motionPath, double frameTime, int dstNodeIndex,
        int srcNodeIndex) {
        auto *dstLayer = resolveNativeLayer(dstLayerObject);
        auto *srcLayer = resolveNativeLayer(srcLayerObject);
        if(!dstLayer || !srcLayer || !dstLayer->GetHasImage() ||
           !srcLayer->GetHasImage() || !dstLayer->GetMainImage() ||
           !srcLayer->GetMainImage()) {
            return false;
        }

        auto *dstBmp = dstLayer->GetMainImage();
        auto *srcBmp = srcLayer->GetMainImage();
        const auto &dstClip = dstLayer->GetClip();
        const int dstImageWidth = static_cast<int>(dstLayer->GetImageWidth());
        const int dstImageHeight = static_cast<int>(dstLayer->GetImageHeight());
        const int srcImageWidth = static_cast<int>(srcLayer->GetImageWidth());
        const int srcImageHeight = static_cast<int>(srcLayer->GetImageHeight());

        const int requestedLeft = dstX;
        const int requestedTop = dstY;
        const int requestedRight = dstX + width;
        const int requestedBottom = dstY + height;

        if(dstClip.left > dstX) {
            srcX += dstClip.left - dstX;
            width -= dstClip.left - dstX;
            dstX = dstClip.left;
        }
        if(dstClip.top > dstY) {
            srcY += dstClip.top - dstY;
            height -= dstClip.top - dstY;
            dstY = dstClip.top;
        }
        if(srcX < 0) {
            dstX -= srcX;
            width += srcX;
            srcX = 0;
        }
        if(srcY < 0) {
            dstY -= srcY;
            height += srcY;
            srcY = 0;
        }

        const int dstLimitRight = std::min(dstClip.right, dstImageWidth);
        const int dstLimitBottom = std::min(dstClip.bottom, dstImageHeight);
        if(dstX + width > dstLimitRight) {
            width = dstLimitRight - dstX;
        }
        if(dstY + height > dstLimitBottom) {
            height = dstLimitBottom - dstY;
        }
        if(srcX + width > srcImageWidth) {
            width = srcImageWidth - srcX;
        }
        if(srcY + height > srcImageHeight) {
            height = srcImageHeight - srcY;
        }

        const tTVPRect requestedRect(std::max(requestedLeft, dstClip.left),
                                     std::max(requestedTop, dstClip.top),
                                     std::min(requestedRight, dstLimitRight),
                                     std::min(requestedBottom, dstLimitBottom));
        const tTVPRect overlapRect(dstX, dstY, dstX + width, dstY + height);

        if((itemFlags & 3) == 1) {
            clearLayerAlphaOutsideRect(dstLayer, requestedRect, overlapRect);
        }

        if(width <= 0 || height <= 0) {
            return true;
        }

        iTVPRenderManager *manager = TVPGetRenderManager();
        iTVPTexture2D *dstTexture =
            dstBmp->GetTextureForRender(true, &overlapRect);
        iTVPTexture2D *srcTexture = srcBmp->GetTexture();
        const tTVPRect dstRect(dstX, dstY, dstX + width, dstY + height);
        const tTVPRect srcRect(srcX, srcY, srcX + width, srcY + height);
        const bool gpuMasked = manager && dstTexture && srcTexture &&
            manager->MaskAlpha(dstTexture, srcTexture, dstRect, srcRect,
                               threshold, itemFlags, playerStencilType);
        if(!gpuMasked) {
            // 非双驻留/非 RGBA 图层的兜底：保持原 CPU 逐像素公式。
            const bool thresholdMaskMode = playerStencilType == 0;
            for(int y = 0; y < height; ++y) {
                auto *dstRow = static_cast<std::uint8_t *>(
                    dstBmp->GetScanLineForWrite(dstY + y));
                const auto *srcRow = static_cast<const std::uint8_t *>(
                    srcBmp->GetScanLine(srcY + y));
                for(int x = 0; x < width; ++x) {
                    auto *dstPixel = dstRow + (dstX + x) * 4;
                    const auto *srcPixel = srcRow + (srcX + x) * 4;
                    const auto srcAlpha = static_cast<int>(srcPixel[3]);
                    auto &dstAlpha = dstPixel[3];
                    if((itemFlags & 4) != 0) {
                        // krkrsdl3 emoteplayer 的复合蒙版：二值裁剪（alpha<128
                        // 丢弃像素），不是 libkrkr2 的 union/multiply 公式。
                        if(srcAlpha < 128)
                            dstAlpha = 0;
                        continue;
                    }
                    switch(itemFlags) {
                        case 1:
                            if(thresholdMaskMode) {
                                if(srcAlpha < threshold)
                                    dstAlpha = 0;
                            } else {
                                dstAlpha = static_cast<std::uint8_t>(
                                    (static_cast<int>(dstAlpha) * srcAlpha) /
                                    255);
                            }
                            break;
                        case 2:
                            if(thresholdMaskMode) {
                                if(srcAlpha >= threshold)
                                    dstAlpha = 0;
                            } else {
                                dstAlpha = static_cast<std::uint8_t>(
                                    ((255 - srcAlpha) *
                                     static_cast<int>(dstAlpha)) /
                                    255);
                            }
                            break;
                        case 5:
                        case 6:
                            if(thresholdMaskMode) {
                                if(srcAlpha >= threshold)
                                    dstAlpha = 255;
                            } else {
                                dstAlpha = static_cast<std::uint8_t>(
                                    srcAlpha +
                                    ((255 - srcAlpha) *
                                     static_cast<int>(dstAlpha)) /
                                        255);
                            }
                            break;
                        default:
                            break;
                    }
                }
            }
        }

        motion::detail::logoChainTraceLogf(
            motionPath, "execute.mask", "0x6AF104", frameTime,
            "dstNode={} srcNode={} itemFlags={} playerStencilType={} "
            "threshold={} requested=[{},{},{},{}] overlap=[{},{},{},{}]",
            dstNodeIndex, srcNodeIndex, itemFlags, playerStencilType, threshold,
            requestedRect.left, requestedRect.top, requestedRect.right,
            requestedRect.bottom, overlapRect.left, overlapRect.top,
            overlapRect.right, overlapRect.bottom);
        return true;
    }

#if defined(KRKR2_WASMTIME_HEADLESS)
    struct FirstPixelProbe {
        bool ok = false;
        std::uint32_t bgra = 0;
        int b = 0;
        int g = 0;
        int r = 0;
        int a = 0;
        int x = 0;
        int y = 0;
    };

    FirstPixelProbe readPixelForDiagnostics(const iTVPBaseBitmap *bitmap, int x,
                                            int y) {
        FirstPixelProbe probe;
        probe.x = x;
        probe.y = y;
        if(!bitmap || bitmap->GetWidth() <= 0 || bitmap->GetHeight() <= 0) {
            return probe;
        }
        if(x < 0 || y < 0 || x >= static_cast<int>(bitmap->GetWidth()) ||
           y >= static_cast<int>(bitmap->GetHeight())) {
            return probe;
        }
        const auto *row = static_cast<const std::uint8_t *>(
            bitmap->GetScanLine(static_cast<tjs_uint>(y)));
        if(!row) {
            return probe;
        }
        std::memcpy(&probe.bgra, row + static_cast<size_t>(x) * 4u,
                    sizeof(probe.bgra));
        probe.b = static_cast<int>(probe.bgra & 0xffu);
        probe.g = static_cast<int>((probe.bgra >> 8) & 0xffu);
        probe.r = static_cast<int>((probe.bgra >> 16) & 0xffu);
        probe.a = static_cast<int>((probe.bgra >> 24) & 0xffu);
        probe.ok = true;
        return probe;
    }

    FirstPixelProbe readFirstPixelForDiagnostics(const iTVPBaseBitmap *bitmap) {
        return readPixelForDiagnostics(bitmap, 0, 0);
    }

    void appendPointerJson(std::string &out, const char *name,
                           const void *ptr) {
        out += ",\"";
        out += name;
        out += "\":";
        if(ptr) {
            out += "\"";
            out += fmt::format("{}", ptr);
            out += "\"";
        } else {
            out += "null";
        }
    }

    void appendPixelProbeJson(std::string &out, const char *name,
                              const FirstPixelProbe &probe) {
        out += fmt::format(",\"{}\":{{\"ok\":{},\"x\":{},\"y\":{},\"bgra\":"
                           "\"0x{:08x}\",\"b\":{},\"g\":{},\"r\":{},\"a\":{}}}",
                           name, probe.ok ? "true" : "false", probe.x, probe.y,
                           probe.bgra, probe.b, probe.g, probe.r, probe.a);
    }

    void appendPixelSamplesJson(std::string &out, const char *name,
                                const std::vector<FirstPixelProbe> &samples) {
        out += ",\"";
        out += name;
        out += "\":[";
        for(size_t i = 0; i < samples.size(); ++i) {
            const auto &probe = samples[i];
            if(i != 0) {
                out += ",";
            }
            out += fmt::format("{{\"ok\":{},\"x\":{},\"y\":{},\"bgra\":\"0x{:"
                               "08x}\",\"b\":{},\"g\":{},\"r\":{},\"a\":{}}}",
                               probe.ok ? "true" : "false", probe.x, probe.y,
                               probe.bgra, probe.b, probe.g, probe.r, probe.a);
        }
        out += "]";
    }

    template <size_t N>
    void appendFloatArrayJson(std::string &out, const char *name,
                              const std::array<float, N> &values) {
        out += ",\"";
        out += name;
        out += "\":[";
        for(size_t i = 0; i < values.size(); ++i) {
            if(i != 0) {
                out += ",";
            }
            out += fmt::format("{:.9g}", values[i]);
        }
        out += "]";
    }

    void appendPointArrayJson(std::string &out, const char *name,
                              const std::array<tTVPPointD, 3> &points) {
        out += ",\"";
        out += name;
        out += "\":[";
        for(size_t i = 0; i < points.size(); ++i) {
            if(i != 0) {
                out += ",";
            }
            out += fmt::format("[{:.17g},{:.17g}]", points[i].x, points[i].y);
        }
        out += "]";
    }

    const char *bltMethodNameForDiagnostics(tTVPBBBltMethod method) {
        switch(method) {
            case bmCopy:
                return "bmCopy";
            case bmCopyOnAlpha:
                return "bmCopyOnAlpha";
            case bmAlpha:
                return "bmAlpha";
            case bmAlphaOnAlpha:
                return "bmAlphaOnAlpha";
            case bmAddAlphaOnAlpha:
                return "bmAddAlphaOnAlpha";
            case bmAlphaOnAddAlpha:
                return "bmAlphaOnAddAlpha";
            case bmCopyOnAddAlpha:
                return "bmCopyOnAddAlpha";
            default:
                return "other";
        }
    }

    void emitDirectExecuteDiagnostics(
        motion::Player *player, const char *samplePoint, const char *probePhase,
        const char *branch, const char *executionMethod,
        const motion::detail::PlayerRuntime::PreparedRenderItem &item,
        tTJSNI_BaseLayer *renderLayer,
        const std::shared_ptr<tTVPBaseBitmap> &srcBmp,
        iTJSDispatch2 *sourceArgObject, tTJSNI_BaseLayer *sourceArgLayer,
        const char *sourceArgClass, tTVPBlendOperationMode blendMode,
        tjs_int opacity, tTVPBBStretchType type) {
        tTVPBBBltMethod bltMethod = bmCopy;
        const bool bltMethodOk = renderLayer &&
            renderLayer->ResolveBltMethodForDiagnostics(bltMethod, blendMode);
        const iTVPBaseBitmap *sourceImage = sourceArgLayer
            ? static_cast<const iTVPBaseBitmap *>(
                  sourceArgLayer->GetMainImage())
            : static_cast<const iTVPBaseBitmap *>(srcBmp.get());
        auto *targetImage = renderLayer ? renderLayer->GetMainImage() : nullptr;
        const auto sourcePixel = readFirstPixelForDiagnostics(sourceImage);
        const auto targetPixel = readFirstPixelForDiagnostics(targetImage);
        const auto affinePointArgs =
            buildAffineTrianglePoints(item.corners, -0.5f, -0.5f);
        std::vector<FirstPixelProbe> sourcePixelSamples;
        for(const auto &[x, y] : {
                std::pair<int, int>{ 0, 0 },
                std::pair<int, int>{ 1, 42 },
                std::pair<int, int>{ 2, 42 },
                std::pair<int, int>{ 3, 42 },
                std::pair<int, int>{ 1, 43 },
                std::pair<int, int>{ 2, 43 },
                std::pair<int, int>{ 3, 43 },
                std::pair<int, int>{ 1, 49 },
                std::pair<int, int>{ 3, 49 },
                std::pair<int, int>{ 1, 50 },
                std::pair<int, int>{ 3, 50 },
            }) {
            sourcePixelSamples.push_back(
                readPixelForDiagnostics(sourceImage, x, y));
        }
        std::vector<FirstPixelProbe> targetPixelSamples;
        for(const auto &[x, y] : {
                std::pair<int, int>{ 725, 693 },
                std::pair<int, int>{ 725, 694 },
                std::pair<int, int>{ 725, 695 },
                std::pair<int, int>{ 725, 696 },
                std::pair<int, int>{ 725, 697 },
                std::pair<int, int>{ 726, 700 },
                std::pair<int, int>{ 726, 701 },
            }) {
            targetPixelSamples.push_back(
                readPixelForDiagnostics(targetImage, x, y));
        }

        std::string payload;
        payload += fmt::format(
            "\"probePhase\":\"{}\",\"branch\":\"{}\","
            "\"executionMethod\":\"{}\",\"nodeIndex\":{},"
            "\"meshType\":{},\"blendMode\":{},\"opacity\":{},\"stretchType\":{}"
            ","
            "\"targetFace\":{},\"targetDrawFace\":{},\"targetHoldAlpha\":{},"
            "\"resolvedBltMethodOk\":{},\"resolvedBltMethod\":{},"
            "\"resolvedBltMethodName\":\"{}\"",
            probePhase ? probePhase : "", branch ? branch : "",
            executionMethod ? executionMethod : "", item.nodeIndex,
            item.meshType, static_cast<int>(blendMode), opacity,
            static_cast<int>(type),
            renderLayer ? static_cast<int>(renderLayer->GetFace()) : -1,
            renderLayer
                ? static_cast<int>(renderLayer->GetDrawFaceForDiagnostics())
                : -1,
            renderLayer && renderLayer->GetHoldAlpha() ? 1 : 0,
            bltMethodOk ? "true" : "false",
            bltMethodOk ? static_cast<int>(bltMethod) : -1,
            bltMethodOk ? bltMethodNameForDiagnostics(bltMethod)
                        : "unresolved");
        appendPointerJson(payload, "renderLayer", renderLayer);
        appendPointerJson(payload, "targetImage", targetImage);
        appendPointerJson(payload, "sourceBitmap", srcBmp.get());
        appendPointerJson(payload, "sourceObject", sourceArgObject);
        appendPointerJson(payload, "sourceNativeLayer", sourceArgLayer);
        appendPointerJson(payload, "sourceImage", sourceImage);
        payload +=
            fmt::format(",\"sourceArgClass\":\"{}\"",
                        sourceArgClass ? sourceArgClass
                                       : (sourceArgLayer ? "Layer" : "Bitmap"));
        payload += fmt::format(
            ",\"sourceSize\":[{},{}],\"targetSize\":[{},{}]",
            sourceImage ? static_cast<int>(sourceImage->GetWidth()) : 0,
            sourceImage ? static_cast<int>(sourceImage->GetHeight()) : 0,
            renderLayer ? static_cast<int>(renderLayer->GetWidth()) : 0,
            renderLayer ? static_cast<int>(renderLayer->GetHeight()) : 0);
        appendFloatArrayJson(payload, "renderItemCorners", item.corners);
        appendPointArrayJson(payload, "operateAffinePointArgs",
                             affinePointArgs);
        payload += fmt::format(
            ",\"softwareAffinePath\":\"{}\","
            "\"softwareAffineRenderer\":\"{}\","
            "\"softwareAffineAlphaBlendDReady\":{},"
            "\"softwareAffineTempFirstPixelValid\":{},"
            "\"softwareAffineTempFirstPixel\":\"0x{:08x}\","
            "\"softwareAffineTargetFirstPixelBeforeValid\":{},"
            "\"softwareAffineTargetFirstPixelBefore\":\"0x{:08x}\","
            "\"softwareAffineTargetFirstPixelAfterValid\":{},"
            "\"softwareAffineTargetFirstPixelAfter\":\"0x{:08x}\","
            "\"softwareAffineAlphaBlendDProbeValid\":{},"
            "\"softwareAffineAlphaBlendDProbePixel\":\"0x{:08x}\","
            "\"softwareAffineAlphaBlendDCProbeValid\":{},"
            "\"softwareAffineAlphaBlendDCProbePixel\":\"0x{:08x}\","
            "\"softwareAffineAlphaBlendDPointsToC\":{},"
            "\"softwareAffineRenderMethodOpacity\":{},"
            "\"softwareAffineRenderMethodBranch\":\"{}\"",
            TVPGetSoftwareAffinePathForWasmtime(),
            TVPGetSoftwareAffineRendererForWasmtime(),
            TVPGetSoftwareAffineAlphaBlendDReadyForWasmtime() ? "true"
                                                              : "false",
            TVPGetSoftwareAffineTempFirstPixelValidForWasmtime() ? "true"
                                                                 : "false",
            TVPGetSoftwareAffineTempFirstPixelForWasmtime(),
            TVPGetSoftwareAffineTargetFirstPixelBeforeValidForWasmtime()
                ? "true"
                : "false",
            TVPGetSoftwareAffineTargetFirstPixelBeforeForWasmtime(),
            TVPGetSoftwareAffineTargetFirstPixelAfterValidForWasmtime()
                ? "true"
                : "false",
            TVPGetSoftwareAffineTargetFirstPixelAfterForWasmtime(),
            TVPGetSoftwareAffineAlphaBlendDProbeValidForWasmtime() ? "true"
                                                                   : "false",
            TVPGetSoftwareAffineAlphaBlendDProbePixelForWasmtime(),
            TVPGetSoftwareAffineAlphaBlendDCProbeValidForWasmtime() ? "true"
                                                                    : "false",
            TVPGetSoftwareAffineAlphaBlendDCProbePixelForWasmtime(),
            TVPGetSoftwareAffineAlphaBlendDPointsToCForWasmtime() ? "true"
                                                                  : "false",
            TVPGetSoftwareAffineRenderMethodOpacityForWasmtime(),
            TVPGetSoftwareAffineRenderMethodBranchForWasmtime());
        appendPixelProbeJson(payload, "sourceFirstPixel", sourcePixel);
        appendPixelProbeJson(payload, "targetFirstPixel", targetPixel);
        appendPixelSamplesJson(payload, "sourcePixelSamples",
                               sourcePixelSamples);
        appendPixelSamplesJson(payload, "targetPixelSamples",
                               targetPixelSamples);
        motion::detail::motionTraceRenderDirectExecuteProbe(player, samplePoint,
                                                            payload.c_str());
    }
#endif

} // namespace motion::internal::render_detail
