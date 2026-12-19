#include "PrivateMotionGLL.h"

#include "LayerBitmapIntf.h"
#include "MsgIntf.h"
#include "PlayerInternal.h"
#include "PlayerRenderInternal.h"
#include "RenderManager.h"
#include "SeparateLayerAdaptor.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <vector>

using namespace motion::internal;
using namespace motion::internal::render_detail;

namespace {

    tjs_uint32 g_PrivateMotionGLL_ClassID = static_cast<tjs_uint32>(-1);

    const tjs_char *privateMotionGLLClassName() {
        return TJS_W("__Private_Motion_GLLayer");
    }

    struct OwnerResolution {
        tTJSVariantClosure closure;
        iTVPLayerTreeOwner *layerTreeOwner = nullptr;
    };

    struct PrivateMotionGLLRenderItem {
        std::uint64_t pointsBegin = 0; // item+0; heap-owned in native
        std::uint64_t pointsEnd = 0; // item+8
        std::uint64_t pointsCapacity = 0; // item+16
        std::uint32_t opacity = 0; // item+24
        std::uint8_t stencilRefFromItem22 = 0; // item+28
        std::uint8_t stencilRefFromItem23 = 0; // item+29
        std::uint16_t reserved30 = 0;
        std::int32_t blendMode = 0; // item+32
        std::int32_t geometryType = 0; // item+36
        std::int32_t meshDivX = 0; // item+40
        std::int32_t meshDivY = 0; // item+44
        std::uint32_t color0 = 0; // item+48
        std::uint32_t color1 = 0; // item+52
        std::uint64_t color2And3 = 0; // item+56
        std::uint64_t sourceRect0 = 0; // item+64
        std::uint64_t sourceRect1 = 0; // item+72
        std::uint64_t sourceTexture = 0; // item+80; AddRef/Release in native
    };

    static_assert(
        sizeof(PrivateMotionGLLRenderItem) == 88,
        "PrivateMotionGLL render item must mirror native 88-byte items");

    static_assert(sizeof(motion::PrivateMotionGLLPackedPoint) == 8,
                  "PrivateMotionGLL points mirror native packed float pairs");

    std::uint64_t storeNativePointer(const void *ptr) {
        return static_cast<std::uint64_t>(
            reinterpret_cast<std::uintptr_t>(ptr));
    }

    template <typename T>
    T *loadNativePointer(std::uint64_t ptr) {
        return reinterpret_cast<T *>(static_cast<std::uintptr_t>(ptr));
    }

    void cleanupRenderItem(PrivateMotionGLLRenderItem &item) {
        if(auto *texture =
               loadNativePointer<iTVPTexture2D>(item.sourceTexture)) {
            texture->Release();
            item.sourceTexture = 0;
        }
        if(auto *points = loadNativePointer<void>(item.pointsBegin)) {
            operator delete(points);
            item.pointsBegin = 0;
            item.pointsEnd = 0;
            item.pointsCapacity = 0;
        }
    }

    tTVPRect getSourceRect(const PrivateMotionGLLRenderItem &item) {
        return tTVPRect(
            static_cast<std::int32_t>(item.sourceRect0 & 0xffffffffu),
            static_cast<std::int32_t>((item.sourceRect0 >> 32) & 0xffffffffu),
            static_cast<std::int32_t>(item.sourceRect1 & 0xffffffffu),
            static_cast<std::int32_t>((item.sourceRect1 >> 32) & 0xffffffffu));
    }

    const motion::PrivateMotionGLLPackedPoint *
    packedPointsBegin(const PrivateMotionGLLRenderItem &item) {
        return loadNativePointer<motion::PrivateMotionGLLPackedPoint>(
            item.pointsBegin);
    }

    std::size_t packedPointCount(const PrivateMotionGLLRenderItem &item) {
        if(item.pointsEnd < item.pointsBegin) {
            return 0;
        }
        return static_cast<std::size_t>(
            (item.pointsEnd - item.pointsBegin) /
            sizeof(motion::PrivateMotionGLLPackedPoint));
    }

    unsigned int
    packedColorWithOpacity(const PrivateMotionGLLRenderItem &item) {
        const auto rgb = item.color0 == 0xff808080u
            ? 0x00ffffffu
            : (item.color0 & 0x00ffffffu);
        return rgb | ((item.opacity & 0xffu) << 24u);
    }

    // 现有方法名（全仓库没有 *_color* / *_AlphaTest 这些名字）。t8 给这些
    // 对象挂了 color / alpha_threshold 两个可选参数，插件按
    // EnumParameterID(...) 查询能力，而不是按名字后缀区分。
    const char *blendMethodNameForPrivateMotionGLL(int blendLowNibble) {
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
                return "AlphaBlend";
        }
    }

    iTVPRenderMethod *selectPrivateMotionGLLRenderMethod(
        int blendLowNibble, unsigned int color, bool alphaTest, int opacity,
        iTVPTexture2D *target, const tTVPRect &clipRect,
        const tTVPPointD *quad4, iTVPTexture2D *source,
        const tTVPRect &sourceRect) {
        // G8：不再读 IsSoftware()。按「这一笔能不能带 color/alpha_threshold
        // 参数」选方法，并先用 t42 的三角预判 WillTakeOverTriangles 判断会不会
        // 被接管；会回退的笔用软件方法对象（否则软件侧静默丢参数）。
        return selectMotionBlendMethod(
            TVPGetRenderManager(),
            blendMethodNameForPrivateMotionGLL(blendLowNibble), color,
            alphaTest, opacity, target, clipRect, quad4, source, sourceRect);
    }

    int privateMotionGLLStencilNeeded(
        const std::deque<PrivateMotionGLLRenderItem> &items) {
        int count = 0;
        for(const auto &item : items) {
            if(item.stencilRefFromItem22 || item.stencilRefFromItem23) {
                ++count;
            }
        }
        return count;
    }

    std::array<tTVPPointD, 6>
    affineTargetQuad(const PrivateMotionGLLRenderItem &item, double xOffset,
                     double yOffset) {
        std::array<tTVPPointD, 6> out{};
        const auto *points = packedPointsBegin(item);
        if(!points || packedPointCount(item) < 3) {
            return out;
        }
        const tTVPPointD p0{ points[0].x + xOffset, points[0].y + yOffset };
        const tTVPPointD p1{ points[1].x + xOffset, points[1].y + yOffset };
        const tTVPPointD p2{ points[2].x + xOffset, points[2].y + yOffset };
        const tTVPPointD p3{ p1.x + p2.x - p0.x, p1.y + p2.y - p0.y };
        out = { { p0, p1, p2, p1, p2, p3 } };
        return out;
    }

    std::array<tTVPPointD, 6> affineSourceQuad(const tTVPRect &sourceRect) {
        const double left = sourceRect.left;
        const double top = sourceRect.top;
        const double right = sourceRect.right;
        const double bottom = sourceRect.bottom;
        return { {
            { left, top },
            { right, top },
            { left, bottom },
            { right, top },
            { left, bottom },
            { right, bottom },
        } };
    }

    std::vector<tTVPPointD>
    offsetMeshPoints(const PrivateMotionGLLRenderItem &item, double xOffset,
                     double yOffset) {
        std::vector<tTVPPointD> out;
        const auto *points = packedPointsBegin(item);
        const auto count = packedPointCount(item);
        if(!points) {
            return out;
        }
        out.reserve(count);
        for(std::size_t i = 0; i < count; ++i) {
            out.push_back({ points[i].x + xOffset, points[i].y + yOffset });
        }
        return out;
    }

    std::vector<tTVPPointD>
    tessellateRenderPatch(const PrivateMotionGLLRenderItem &item,
                          double xOffset, double yOffset) {
        std::vector<tTVPPointD> out;
        const auto *points = packedPointsBegin(item);
        const auto count = packedPointCount(item);
        if(!points || count < 16 || item.meshDivX < 2 || item.meshDivY < 2) {
            return out;
        }
        const auto cubicBlend = [](double p0, double p1, double p2, double p3,
                                   double t) {
            const double mt = 1.0 - t;
            return mt * mt * mt * p0 + 3.0 * mt * mt * t * p1 +
                3.0 * mt * t * t * p2 + t * t * t * p3;
        };
        const auto samplePatch = [&](double u, double v) {
            tTVPPointD curve[4];
            for(int row = 0; row < 4; ++row) {
                const auto *base = points + row * 4;
                curve[row].x =
                    cubicBlend(base[0].x, base[1].x, base[2].x, base[3].x, u);
                curve[row].y =
                    cubicBlend(base[0].y, base[1].y, base[2].y, base[3].y, u);
            }
            return tTVPPointD{
                cubicBlend(curve[0].x, curve[1].x, curve[2].x, curve[3].x, v) +
                    xOffset,
                cubicBlend(curve[0].y, curve[1].y, curve[2].y, curve[3].y, v) +
                    yOffset,
            };
        };

        out.reserve(static_cast<std::size_t>(item.meshDivX) *
                    static_cast<std::size_t>(item.meshDivY));
        for(int y = 0; y < item.meshDivY; ++y) {
            const double v =
                static_cast<double>(y) / static_cast<double>(item.meshDivY - 1);
            for(int x = 0; x < item.meshDivX; ++x) {
                const double u = static_cast<double>(x) /
                    static_cast<double>(item.meshDivX - 1);
                out.push_back(samplePatch(u, v));
            }
        }
        return out;
    }

    bool operatePrivateMotionGLLAffine(iTVPRenderMethod *method,
                                       iTVPTexture2D *targetTexture,
                                       const tTVPRect &targetRect,
                                       const PrivateMotionGLLRenderItem &item,
                                       iTVPTexture2D *sourceTexture,
                                       double xOffset, double yOffset) {
        if(packedPointCount(item) < 3) {
            return false;
        }
        auto dst = affineTargetQuad(item, xOffset, yOffset);
        auto src = affineSourceQuad(getSourceRect(item));
        tRenderTexQuadArray::Element srcTex[] = { tRenderTexQuadArray::Element(
            sourceTexture, src.data()) };
        TVPGetRenderManager()->OperateTriangles(
            method, 2, targetTexture, targetTexture, targetRect, dst.data(),
            tRenderTexQuadArray(srcTex));
        return true;
    }

    bool operatePrivateMotionGLLMesh(
        iTVPRenderMethod *method, iTVPTexture2D *targetTexture,
        const tTVPRect &targetRect, const PrivateMotionGLLRenderItem &item,
        iTVPTexture2D *sourceTexture,
        const std::vector<tTVPPointD> &meshPoints) {
        if(item.meshDivX < 2 || item.meshDivY < 2 ||
           meshPoints.size() < static_cast<std::size_t>(item.meshDivX) *
                   static_cast<std::size_t>(item.meshDivY)) {
            return false;
        }

        const auto sourceRect = getSourceRect(item);
        const double srcW = sourceRect.get_width();
        const double srcH = sourceRect.get_height();
        for(int y = 0; y < item.meshDivY - 1; ++y) {
            const double v0 =
                static_cast<double>(y) / static_cast<double>(item.meshDivY - 1);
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
                const auto &p3 = meshPoints[(y + 1) * item.meshDivX + x + 1];
                std::array<tTVPPointD, 6> dst{ { p0, p1, p2, p1, p2, p3 } };
                std::array<tTVPPointD, 6> src{ {
                    { sourceRect.left + std::floor(srcW * u0),
                      sourceRect.top + std::floor(srcH * v0) },
                    { sourceRect.left + std::ceil(srcW * u1),
                      sourceRect.top + std::floor(srcH * v0) },
                    { sourceRect.left + std::floor(srcW * u0),
                      sourceRect.top + std::ceil(srcH * v1) },
                    { sourceRect.left + std::ceil(srcW * u1),
                      sourceRect.top + std::floor(srcH * v0) },
                    { sourceRect.left + std::floor(srcW * u0),
                      sourceRect.top + std::ceil(srcH * v1) },
                    { sourceRect.left + std::ceil(srcW * u1),
                      sourceRect.top + std::ceil(srcH * v1) },
                } };
                tRenderTexQuadArray::Element srcTex[] = {
                    tRenderTexQuadArray::Element(sourceTexture, src.data())
                };
                TVPGetRenderManager()->OperateTriangles(
                    method, 2, targetTexture, targetTexture, targetRect,
                    dst.data(), tRenderTexQuadArray(srcTex));
            }
        }
        return true;
    }

    OwnerResolution requireOwnerClosure(const tTJSVariant &ownerVariant) {
        if(ownerVariant.Type() != tvtObject ||
           !ownerVariant.AsObjectNoAddRef()) {
            TVPThrowExceptionMessage(
                TJS_W("Please specify layerTreeOwnerInterface object"));
        }

        auto closure = ownerVariant.AsObjectClosureNoAddRef();
        if(!closure.Object) {
            TVPThrowExceptionMessage(
                TJS_W("Please specify layerTreeOwnerInterface object"));
        }

        tTJSVariant ownerInterface;
        iTJSDispatch2 *objthis =
            closure.ObjThis ? closure.ObjThis : closure.Object;
        const tjs_error hr =
            closure.Object->PropGet(0, TJS_W("layerTreeOwnerInterface"),
                                    nullptr, &ownerInterface, objthis);
        if(TJS_FAILED(hr)) {
            TVPThrowExceptionMessage(
                TJS_W("Cannot Retrive Layer Tree Owner Interface."));
        }
        auto *layerTreeOwner = reinterpret_cast<iTVPLayerTreeOwner *>(
            static_cast<tjs_intptr_t>(static_cast<tjs_int64>(ownerInterface)));
        if(!layerTreeOwner) {
            TVPThrowExceptionMessage(
                TJS_W("Cannot Retrive Layer Tree Owner Interface."));
        }
        return { closure, layerTreeOwner };
    }

    tTJSNI_BaseLayer *
    resolveTargetLayerNativeOrNull(const tTJSVariant &targetLayerVariant,
                                   iTJSDispatch2 *targetLayerObject) {
        if(targetLayerVariant.Type() != tvtObject ||
           !targetLayerVariant.AsObjectNoAddRef() || !targetLayerObject) {
            return nullptr;
        }

        tTJSNI_BaseLayer *layer = nullptr;
        if(TJS_FAILED(
               targetLayerVariant.AsObjectNoAddRef()->NativeInstanceSupport(
                   TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
                   reinterpret_cast<iTJSNativeInstance **>(&layer)))) {
            TVPThrowExceptionMessage(TVPSpecifyLayer);
        }
        return layer;
    }

    class tTJSNI_PrivateMotionGLLLayer final : public tTJSNI_Layer {
    public:
        tTJSNI_PrivateMotionGLLLayer() {
            // __Private_Motion_GLLayer::CreateNativeInstance @ 0x6DD430
            // runs the base Layer constructor path that allocates the default
            // alpha image/clip before storing the private render queue.
            AllocateImage();
        }

        ~tTJSNI_PrivateMotionGLLLayer() override { ClearRenderQueue(); }

        tjs_error Construct(tjs_int numparams, tTJSVariant **param,
                            iTJSDispatch2 *tjs_obj) override {
            if(numparams < 2) {
                return TJS_E_BADPARAMCOUNT;
            }

            auto owner = requireOwnerClosure(*param[0]);
            iTJSDispatch2 *targetObject = param[1]->Type() == tvtObject
                ? param[1]->AsObjectNoAddRef()
                : nullptr;
            auto *parentLayer =
                resolveTargetLayerNativeOrNull(*param[1], targetObject);

            if(parentLayer && parentLayer == this) {
                TVPThrowExceptionMessage(TVPCannotSetParentSelf);
            }
            if(parentLayer &&
               parentLayer->GetLayerTreeOwner() != owner.layerTreeOwner) {
                TVPThrowExceptionMessage(TVPCannotMoveToUnderOtherPrimaryLayer);
            }

            // PrivateMotionGLL @ 0x800438 resolves the owner LTO and target
            // native Layer before the raw child-layer attach. This bypasses
            // the public Layer constructor's script-side lookup while the TJS
            // object remains registered only as __Private_Motion_GLLayer.
            const tjs_error hr = ConstructResolvedTreeOwnerLike_0x800438(
                owner.layerTreeOwner, parentLayer, tjs_obj, owner.closure);
            if(TJS_FAILED(hr)) {
                return hr;
            }

            // sub_8361A8 binds the child owner and immediately applies
            // visible=true and opacity=255 to the new layer.
            SetVisible(true);
            SetOpacity(255);
            return TJS_S_OK;
        }

        void Draw_GPU(tTVPDrawable *target, int x, int y, const tTVPRect &r,
                      bool visiblecheck = true) override {
            if(visiblecheck && !IsSeen()) {
                return;
            }

            tTVPRect rect;
            if(!TVPIntersectRect(&rect, r, Rect)) {
                return;
            }

            x += rect.left - r.left;
            y += rect.top - r.top;
            tTVPRect targetRect(rect);
            targetRect.set_offsets(x, y);
            ParentRectToChildRect(rect);
            SetFace(dfAuto);


            CurrentDrawTarget = target;
            auto resetTarget = [&] { CurrentDrawTarget = nullptr; };
            tTVPRect clipRect;
            auto *targetBitmap = target
                ? target->GetDrawTargetBitmap(targetRect, clipRect)
                : nullptr;
            if(!targetBitmap) {
                resetTarget();
                return;
            }

            auto *targetTexture =
                targetBitmap->GetTextureForRender(true, &clipRect);
            if(!targetTexture) {
                resetTarget();
                return;
            }

            auto *mgr = TVPGetRenderManager();
            mgr->SetRenderTarget(targetTexture);
            const int stencilRefs = privateMotionGLLStencilNeeded(_renderQueue);
            const bool stencilEnabled = stencilRefs > 0;
            const bool stencilCapability = MotionStencilCapability(mgr);
            motionStencilTraceLog(
                "gll", stencilRefs, stencilCapability ? "stencil" : "accurate",
                stencilCapability,
                static_cast<unsigned>(targetTexture->GetWidth()),
                static_cast<unsigned>(targetTexture->GetHeight()));
            if(stencilEnabled && !stencilCapability) {
                // 没有模板能力：这一帧不能在这里画（否则会画出本该被遮罩的
                // 像素）。回退由调用方按 isAccurateSlaRenderEnabled() 决定。
                ResetClip();
                resetTarget();
                return;
            }
            BeginMotionStencilFrame(targetTexture, stencilEnabled);
            const double xOffset = static_cast<double>(x) - 0.5;
            const double yOffset = static_cast<double>(y) - 0.5;

            for(const auto &item : _renderQueue) {
                auto *sourceTexture =
                    loadNativePointer<iTVPTexture2D>(item.sourceTexture);
                if(!sourceTexture) {
                    break;
                }
                // 三角预判角点（LT/RT/LB/RB），与 affineTargetQuadLike 的
                // p0/p1/p2/p3 同序；网格项形状在 operate*Mesh 里逐格生成，这里
                // 传 nullptr（保守：不请求 colour）。
                const std::array<tTVPPointD, 6> dstQuad =
                    affineTargetQuad(item, xOffset, yOffset);
                const tTVPPointD probeQuad[4] = { dstQuad[0], dstQuad[1],
                                                  dstQuad[2], dstQuad[5] };
                const bool probeShapeKnown =
                    item.geometryType == 0 && packedPointCount(item) >= 3;
                auto *method = selectPrivateMotionGLLRenderMethod(
                    item.blendMode & 0x0f, packedColorWithOpacity(item),
                    item.stencilRefFromItem22 != 0,
                    static_cast<int>(item.opacity), targetTexture, clipRect,
                    probeShapeKnown ? probeQuad : nullptr, sourceTexture,
                    getSourceRect(item));
                if(!method) {
                    continue;
                }

                ApplyMotionStencilState(
                    mgr,
                    MotionStencilRefs{ item.stencilRefFromItem22,
                                       item.stencilRefFromItem23 },
                    stencilEnabled);
                switch(item.geometryType) {
                    case 0:
                        operatePrivateMotionGLLAffine(
                            method, targetTexture, clipRect, item,
                            sourceTexture, xOffset, yOffset);
                        break;
                    case 1:
                    case 2: {
                        // 精确 sdl3 曲面链已在 PlayerUpdateGeometry 生成
                        // (div+1)^2 网格；与 meshType=2 一样直接按网格点绘制，
                        // 不能再把网格当前 4x4 控制点做一次 Bezier 细分。
                        const auto meshPoints =
                            offsetMeshPoints(item, xOffset, yOffset);
                        operatePrivateMotionGLLMesh(method, targetTexture,
                                                    clipRect, item,
                                                    sourceTexture, meshPoints);
                        break;
                    }
                    default:
                        break;
                }
                // 颜色/阈值是方法对象级状态（按名字缓存），画完立刻复位，
                // 免得下一笔继承这一笔的颜色。
                ResetMotionBlendMethod(mgr, method);
            }

            EndMotionStencilFrame(mgr, stencilEnabled);
            ResetClip();
            resetTarget();
        }

        void ClearRenderQueue() {
            // Player_RenderMotionFrame @ 0x6DE738 clears the deque rooted at
            // native this+824 before appending the current frame's 88-byte
            // render commands.
            for(auto &item : _renderQueue) {
                cleanupRenderItem(item);
            }
            _renderQueue.clear();
        }

        void
        AppendRenderItem(const motion::PrivateMotionGLLRenderItemInput &input) {
            PrivateMotionGLLRenderItem item;
            struct OperatorDelete {
                void operator()(void *ptr) const { operator delete(ptr); }
            };
            std::unique_ptr<void, OperatorDelete> pointsOwner;
            if(!input.points.empty()) {
                const auto bytes = input.points.size() *
                    sizeof(motion::PrivateMotionGLLPackedPoint);
                auto *points =
                    static_cast<motion::PrivateMotionGLLPackedPoint *>(
                        operator new(bytes));
                std::memcpy(points, input.points.data(), bytes);
                pointsOwner.reset(points);
                item.pointsBegin = storeNativePointer(points);
                item.pointsEnd =
                    storeNativePointer(points + input.points.size());
                item.pointsCapacity = item.pointsEnd;
            }
            item.opacity = static_cast<std::uint32_t>(input.opacity);
            item.stencilRefFromItem22 = input.stencilMaskRef;
            item.stencilRefFromItem23 = input.stencilWriteRef;
            item.blendMode = input.blendMode;
            item.geometryType = input.geometryType;
            item.meshDivX = input.meshDivX;
            item.meshDivY = input.meshDivY;
            item.color0 = input.packedColors[0];
            item.color1 = input.packedColors[1];
            item.color2And3 =
                static_cast<std::uint64_t>(input.packedColors[2]) |
                (static_cast<std::uint64_t>(input.packedColors[3]) << 32);
            item.sourceRect0 = static_cast<std::uint32_t>(input.sourceRect[0]) |
                (static_cast<std::uint64_t>(
                     static_cast<std::uint32_t>(input.sourceRect[1]))
                 << 32);
            item.sourceRect1 = static_cast<std::uint32_t>(input.sourceRect[2]) |
                (static_cast<std::uint64_t>(
                     static_cast<std::uint32_t>(input.sourceRect[3]))
                 << 32);
            if(input.sourceTexture) {
                input.sourceTexture->AddRef();
                item.sourceTexture = storeNativePointer(input.sourceTexture);
            }
            try {
                _renderQueue.push_back(item);
                pointsOwner.release();
            } catch(...) {
                if(input.sourceTexture) {
                    input.sourceTexture->Release();
                }
                throw;
            }
        }

        std::size_t RenderQueueSize() const { return _renderQueue.size(); }

    private:
        // sub_6DD430 zeroes native +824..+904 and initializes this deque via
        // sub_6DDBD8(..., 0). The default std::deque construction gives the
        // same source-level lifetime: constructed after base Layer, destroyed
        // before tTJSNI_Layer/tTJSNI_BaseLayer.
        std::deque<PrivateMotionGLLRenderItem> _renderQueue;
    };

    tTJSNI_PrivateMotionGLLLayer *
    resolvePrivateMotionGLLNativeInternal(iTJSDispatch2 *object) {
        if(!object ||
           g_PrivateMotionGLL_ClassID == static_cast<tjs_uint32>(-1)) {
            return nullptr;
        }
        tTJSNI_PrivateMotionGLLLayer *layer = nullptr;
        if(TJS_FAILED(object->NativeInstanceSupport(
               TJS_NIS_GETINSTANCE, g_PrivateMotionGLL_ClassID,
               reinterpret_cast<iTJSNativeInstance **>(&layer))) ||
           !layer) {
            return nullptr;
        }
        return layer;
    }

    tjs_error PrivateMotionGLL_constructor(tTJSVariant * /*result*/,
                                           tjs_int numparams,
                                           tTJSVariant **param,
                                           iTJSDispatch2 *objthis) {
        auto *self = resolvePrivateMotionGLLNativeInternal(objthis);
        if(!self) {
            return TJS_E_NATIVECLASSCRASH;
        }
        return self->Construct(numparams, param, objthis);
    }

    tjs_error PrivateMotionGLL_setSize(tTJSVariant * /*result*/,
                                       tjs_int numparams, tTJSVariant **param,
                                       iTJSDispatch2 *objthis) {
        auto *self = resolvePrivateMotionGLLNativeInternal(objthis);
        if(!self) {
            return TJS_E_NATIVECLASSCRASH;
        }
        if(numparams < 2) {
            return TJS_E_BADPARAMCOUNT;
        }
        self->SetSize(static_cast<tjs_int>(*param[0]),
                      static_cast<tjs_int>(*param[1]));
        return TJS_S_OK;
    }

    tjs_error PrivateMotionGLL_getVisible(tTJSVariant *result,
                                          iTJSDispatch2 *objthis) {
        auto *self = resolvePrivateMotionGLLNativeInternal(objthis);
        if(!self) {
            return TJS_E_NATIVECLASSCRASH;
        }
        if(result) {
            *result = self->GetVisible();
        }
        return TJS_S_OK;
    }

    tjs_error PrivateMotionGLL_setVisible(const tTJSVariant *param,
                                          iTJSDispatch2 *objthis) {
        auto *self = resolvePrivateMotionGLLNativeInternal(objthis);
        if(!self) {
            return TJS_E_NATIVECLASSCRASH;
        }
        self->SetVisible(*param);
        return TJS_S_OK;
    }

    tjs_error PrivateMotionGLL_getAbsolute(tTJSVariant *result,
                                           iTJSDispatch2 *objthis) {
        auto *self = resolvePrivateMotionGLLNativeInternal(objthis);
        if(!self) {
            return TJS_E_NATIVECLASSCRASH;
        }
        if(result) {
            *result = static_cast<tjs_int>(self->GetAbsoluteOrderIndex());
        }
        return TJS_S_OK;
    }

    tjs_error PrivateMotionGLL_setAbsolute(const tTJSVariant *param,
                                           iTJSDispatch2 *objthis) {
        auto *self = resolvePrivateMotionGLLNativeInternal(objthis);
        if(!self) {
            return TJS_E_NATIVECLASSCRASH;
        }
        self->SetAbsoluteOrderIndex(static_cast<tjs_int>(*param));
        return TJS_S_OK;
    }

    class tTJSNC_PrivateMotionGLLLayer final : public tTJSNativeClass {
    public:
        tTJSNC_PrivateMotionGLLLayer() :
            tTJSNativeClass(privateMotionGLLClassName()) {
            const tjs_char *className = privateMotionGLLClassName();
            g_PrivateMotionGLL_ClassID = TJSRegisterNativeClass(className);
            SetClassID(g_PrivateMotionGLL_ClassID);

            TJSNativeClassRegisterNCM(
                this, className,
                TJSCreateNativeClassConstructor(PrivateMotionGLL_constructor),
                className, nitMethod);
            TJSNativeClassRegisterNCM(
                this, TJS_W("setSize"),
                TJSCreateNativeClassMethod(PrivateMotionGLL_setSize), className,
                nitMethod);
            TJSNativeClassRegisterNCM(
                this, TJS_W("visible"),
                TJSCreateNativeClassProperty(PrivateMotionGLL_getVisible,
                                             PrivateMotionGLL_setVisible),
                className, nitProperty);
            TJSNativeClassRegisterNCM(
                this, TJS_W("absolute"),
                TJSCreateNativeClassProperty(PrivateMotionGLL_getAbsolute,
                                             PrivateMotionGLL_setAbsolute),
                className, nitProperty);
        }

    protected:
        tTJSNativeInstance *CreateNativeInstance() override {
            return new tTJSNI_PrivateMotionGLLLayer();
        }
    };

    tTJSNC_PrivateMotionGLLLayer *privateMotionGLLClassDispatch() {
        // Player_ResolveSLATarget @ 0x6D5948 guards qword_1AB8578, initialized
        // by PrivateMotionGLL_CreateClass @ 0x6DD284, then reuses it forever.
        static auto *klass = new tTJSNC_PrivateMotionGLLLayer();
        return klass;
    }

    iTJSDispatch2 *createPrivateLayerObjectWithNativeClass(
        const tTJSVariant &ownerVariant,
        const tTJSVariant &targetLayerVariant) {
        auto *layerClass = privateMotionGLLClassDispatch();
        iTJSDispatch2 *created = nullptr;
        tTJSVariant ownerArg(ownerVariant);
        tTJSVariant targetArg(targetLayerVariant);
        tTJSVariant *args[] = { &ownerArg, &targetArg };
        const tjs_error hr = layerClass->CreateNew(
            0, nullptr, nullptr, &created, 2, args, layerClass);
        if(TJS_FAILED(hr) || !created) {
            TVPThrowExceptionMessage(TJS_W("Cannot create PrivateMotionGLL."));
        }
        return created;
    }

    iTJSDispatch2 *
    createPrivateLayerObject(const tTJSVariant &ownerVariant,
                             const tTJSVariant &targetLayerVariant,
                             iTJSDispatch2 *targetLayerObject) {
        requireOwnerClosure(ownerVariant);
        if(!resolveTargetLayerNativeOrNull(targetLayerVariant,
                                           targetLayerObject)) {
            TVPThrowExceptionMessage(TVPSpecifyLayer);
        }

        return createPrivateLayerObjectWithNativeClass(ownerVariant,
                                                       targetLayerVariant);
    }

    void invalidateObjectVariant(tTJSVariant &value) {
        if(value.Type() == tvtObject && value.AsObjectNoAddRef()) {
            auto closure = value.AsObjectClosureNoAddRef();
            if(closure.Object) {
                closure.Invalidate(0, nullptr, nullptr, nullptr);
            }
        }
        value.Clear();
    }

} // namespace

namespace motion {

    iTJSDispatch2 *ensurePrivateMotionGLL(SeparateLayerAdaptor &sla,
                                          const tTJSVariant &ownerVariant,
                                          const tTJSVariant &targetLayerVariant,
                                          iTJSDispatch2 *targetLayerObject,
                                          int canvasWidth, int canvasHeight) {
        if(!targetLayerObject || canvasWidth <= 0 || canvasHeight <= 0) {
            return nullptr;
        }

        if(sla._privateTarget.Type() != tvtObject) {
            if(sla._privateTarget.Type() != tvtVoid) {
                sla._privateTarget.Clear();
            }

            iTJSDispatch2 *created = createPrivateLayerObject(
                ownerVariant, targetLayerVariant, targetLayerObject);
            sla._privateTarget = tTJSVariant(created, created);
            created->Release();

            if(auto *layer = resolvePrivateMotionGLLNative(
                   sla._privateTarget.AsObjectNoAddRef())) {
                // Player_ResolveSLATarget @ 0x6D5948 performs these writes
                // immediately after the newly created object is stored in
                // SLA+40, before the per-frame SetSize call.
                layer->SetAbsoluteOrderIndex(sla.getAbsolute());
                layer->SetVisible(true);
            }
            sla.trackManagedTarget(sla._privateTarget, 0);
        }

        iTJSDispatch2 *layerObject = sla.getPrivateRenderTargetObject();
        auto *privateLayer = resolvePrivateMotionGLLNative(layerObject);
        if(!layerObject || !privateLayer) {
            invalidateObjectVariant(sla._privateTarget);
            return nullptr;
        }

        // The native reuse path always applies Layer_SetSize_thunk after the
        // PrivateMotionGLL native instance is fetched from SLA+40.
        privateLayer->SetSize(canvasWidth, canvasHeight);
        if(auto *agg = detail::motionDebugAggregate()) {
            auto *targetNative = resolveTargetLayerNativeOrNull(
                targetLayerVariant, targetLayerObject);
            agg->note("gll",
                      fmt::format(
                          "created={} native={} parent={} target={} "
                          "targetChildren={} "
                          "visible={} size={}x{}",
                          static_cast<const void *>(layerObject),
                          static_cast<const void *>(privateLayer),
                          static_cast<const void *>(privateLayer->GetParent()),
                          static_cast<const void *>(targetNative),
                          targetNative
                              ? static_cast<int>(targetNative->GetCount())
                              : -1,
                          privateLayer->GetVisible() ? 1 : 0,
                          static_cast<int>(privateLayer->GetWidth()),
                          static_cast<int>(privateLayer->GetHeight())));
        }
        return layerObject;
    }

    tTJSNI_BaseLayer *resolvePrivateMotionGLLNative(iTJSDispatch2 *object) {
        return resolvePrivateMotionGLLNativeInternal(object);
    }

    void clearPrivateMotionGLLRenderQueue(iTJSDispatch2 *object) {
        if(auto *layer = resolvePrivateMotionGLLNativeInternal(object)) {
            layer->ClearRenderQueue();
        }
    }

    void appendPrivateMotionGLLRenderItem(
        iTJSDispatch2 *object, const PrivateMotionGLLRenderItemInput &item) {
        if(auto *layer = resolvePrivateMotionGLLNativeInternal(object)) {
            layer->AppendRenderItem(item);
        }
    }

    std::size_t privateMotionGLLRenderQueueSize(iTJSDispatch2 *object) {
        if(auto *layer = resolvePrivateMotionGLLNativeInternal(object)) {
            return layer->RenderQueueSize();
        }
        return 0;
    }

} // namespace motion
