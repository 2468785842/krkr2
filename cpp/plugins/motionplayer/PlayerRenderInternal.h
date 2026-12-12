#pragma once

#include "PlayerInternal.h"
#include "BitmapIntf.h"

#include <cstdlib>

class iTVPRenderManager;
class iTVPRenderMethod;

namespace motion::internal::render_detail {

    // E-mote sprites are drawn at ~0.9x of the PSB pixel grid, so nearest
    // sampling drops every ~10th texel and leaves stair-stepped edges.
    // The reference player samples textures with GL_LINEAR; this switch keeps
    // nearest as the default until the linear path is measured on the same
    // frames (A/B via KRKR2_MOTION_LINEAR=1).
    inline tTVPBBStretchType motionStretchType() {
        static const bool linear =
            std::getenv("KRKR2_MOTION_LINEAR") != nullptr;
        return linear ? stFastLinear : stNearest;
    }

#if defined(KRKR2_WASMTIME_HEADLESS)
    extern "C" void TVPResetSoftwareAffineDiagnosticsForWasmtime();
#endif

    bool getLayerClassDispatchVariantLike_0x5CB08C(tTJSVariant &layerClassVar);
    tjs_error callLayerOperateAffineLike_0x6C7440(
        const tTJSVariant &layerClassObject, iTJSDispatch2 *renderLayerObject,
        const tTVPPointD *points, const tTJSVariant &sourceObject,
        const tTVPRect &sourceRect, tTVPBlendOperationMode blendMode,
        tjs_int opacity, tTVPBBStretchType type);
    std::array<int, 4> unpackPackedRgba(std::uint32_t packedColor);
    iTJSDispatch2 *
    resolvePrimaryLayerObject(iTJSDispatch2 *layerTreeOwnerObject);
    iTJSDispatch2 *resolveMainWindowOwnerObject();
    iTJSDispatch2 *resolveMainWindowPrimaryLayerObject();
    void pushGraphicCandidates(std::vector<ttstr> &candidates,
                               const ttstr &base);
    ttstr
    resolveMotionSourcePath(const motion::detail::MotionSnapshot &snapshot,
                            const std::string &source);
    iTJSDispatch2 *createLayerObject(iTJSDispatch2 *layerTreeOwnerObject,
                                     iTJSDispatch2 *parentLayerObject);
    bool configureReusableLayerObject(iTJSDispatch2 *layerObject,
                                      iTJSDispatch2 *parentLayerObject,
                                      tTVPLayerType layerType, bool visible,
                                      bool absoluteOrderMode);
    iTJSDispatch2 *ensureReusableLayerObject(
        tTJSVariant &slot, iTJSDispatch2 *layerTreeOwnerObject,
        iTJSDispatch2 *parentLayerObject, tTVPLayerType layerType, bool visible,
        bool absoluteOrderMode = false);
    tTJSNI_BaseLayer *resolveNativeLayer(iTJSDispatch2 *layerObject);
    bool queryLayerCanvasSize(iTJSDispatch2 *layerObject, int &width,
                              int &height);
    bool setObjectIntProperty(iTJSDispatch2 *object, const tjs_char *name,
                              tjs_int value);
    bool prepareLayerForRender(iTJSDispatch2 *layerObject, int width,
                               int height, tjs_uint32 clearColor);
    std::string summarizeLayerChildren(tTJSNI_BaseLayer *layer,
                                       int maxChildren = 12);
    bool shouldUseDirectRenderPathLike_0x6C7440(
        const motion::detail::PlayerRuntime::PreparedRenderItem &item,
        bool clearEnabled);

    tTVPBlendOperationMode
    resolveBlendOperationModeLike_0x6C7440(int rawBlendMode);

    std::array<tTVPPointD, 3>
    buildAffineTrianglePoints(const std::array<float, 8> &corners,
                              float xOffset, float yOffset);
    std::vector<tTVPPointD> buildMeshPoints(const std::vector<float> &points,
                                            float xOffset, float yOffset);

    motion::D3DAdaptor *
    ensureSharedD3DAdaptor(iTJSDispatch2 *targetLayerObject);

    struct RenderClipRect {
        int left = 0;
        int top = 0;
        int right = 0;
        int bottom = 0;
    };

    bool computeRenderClipRect(
        const motion::detail::PlayerRuntime::PreparedRenderItem &item,
        int renderWidth, int renderHeight, RenderClipRect &out,
        std::string *failureReason = nullptr);
    bool isAccurateSlaRenderEnabled();

    tTVPRect localRectFromItem(
        const motion::detail::PlayerRuntime::PreparedRenderItem &item);

    void persistNativeRenderItemFieldLifetimeLike_0x6C4E28(
        motion::detail::PlayerRuntime::PreparedRenderItem &item);
    bool clearLayerAlphaOutsideRect(tTJSNI_BaseLayer *layer,
                                    const tTVPRect &outerRect,
                                    const tTVPRect &innerRect);
    bool applyMotionAlphaMaskLike_0x6AF104(
        iTJSDispatch2 *dstLayerObject, int dstX, int dstY,
        iTJSDispatch2 *srcLayerObject, int srcX, int srcY, int width,
        int height, int threshold, int playerStencilType, int itemFlags,
        const std::string &motionPath, double frameTime, int dstNodeIndex,
        int srcNodeIndex);
    void emitDirectExecuteDiagnostics(
        motion::Player *player, const char *samplePoint, const char *probePhase,
        const char *branch, const char *executionMethod,
        const motion::detail::PlayerRuntime::PreparedRenderItem &item,
        tTJSNI_BaseLayer *renderLayer,
        const std::shared_ptr<tTVPBaseBitmap> &srcBmp,
        iTJSDispatch2 *sourceArgObject, tTJSNI_BaseLayer *sourceArgLayer,
        const char *sourceArgClass, tTVPBlendOperationMode blendMode,
        tjs_int opacity, tTVPBBStretchType type);

    // ---------------------------------------------------------------------
    // G8 前置：按能力查询选混合方法（骨架，行为与迁移前等价）
    // ---------------------------------------------------------------------
    //
    // 迁移目标（设计稿决策 2）是让两个 select*RenderMethod 不再读
    // IsSoftware()，而是先问「渲染管理器给这个方法注册了 color /
    // alpha_threshold 参数吗」（EnumParameterID >= 0，走现有
    // SetParameterColor4B/SetParameterOpa 通道）。参数由 GPU 后端注册，本任务
    // 只落骨架：
    //
    //   * 查询不可用（参数 id < 0）时一律走迁移前的软件分支；
    //   * 因为 hardware 后端目前 IsSoftware() 如实报 true，骨架保持「先问
    //     IsSoftware()，再问参数」的顺序——否则会提前调用
    //     GetRenderMethod("<Ps*Blend>_color")，而那些名字全仓库未注册，
    //     GetRenderMethod 会走 ReportUnsupportedOperation 打日志，是今天不
    //     存在的可观察行为（也会污染回退汇总的证据）。
    //
    // 由此在本任务里两个 select* 的调用序列、返回值与迁移前逐位相同。
    struct MotionBlendMethodCaps {
        iTVPRenderMethod *method = nullptr;
        int colorId = -1;
        int alphaThresholdId = -1;

        bool HasMethod() const noexcept { return method != nullptr; }
        bool SupportsColor() const noexcept { return method && colorId >= 0; }
        bool SupportsAlphaThreshold() const noexcept {
            return method && alphaThresholdId >= 0;
        }
    };

    // Unavailable：非软件后端且方法名未注册——迁移前这里返回 nullptr，调用
    // 方跳过这一笔绘制。
    enum class MotionBlendRoute { Unavailable, Legacy, Capability };

    MotionBlendRoute motionBlendRouteFor(const MotionBlendMethodCaps &caps,
                                         bool softwareManager,
                                         bool alphaTest) noexcept;

    // 选择入口需要的管理器表面。生产实现直接转发 iTVPRenderManager，单测用
    // 假实现逐条锁住"同一输入选到同一方法对象"。
    struct MotionBlendSelector {
        virtual ~MotionBlendSelector() = default;
        virtual bool IsSoftware() = 0;
        virtual iTVPRenderMethod *LegacyMethod(tTVPBBBltMethod method,
                                               int opacity) = 0;
        virtual iTVPRenderMethod *MethodByName(const char *name) = 0;
        virtual int EnumParameterID(iTVPRenderMethod *method,
                                    const char *name) = 0;
        virtual void SetParameterColor4B(iTVPRenderMethod *method, int id,
                                         unsigned int color) = 0;
        virtual void SetParameterOpa(iTVPRenderMethod *method, int id,
                                     int value) = 0;
    };

    // 两个 select*RenderMethod 的共同实现。
    //   legacySoftwareMethod：软件分支的 bm* 方法（两处映射相同，各自传入）
    //   gpuMethodName：这一笔的 GPU 方法名（GLL 无 _a 变体，由调用方决定）
    iTVPRenderMethod *
    selectMotionBlendMethod(MotionBlendSelector &selector,
                            tTVPBBBltMethod legacySoftwareMethod,
                            const char *gpuMethodName, unsigned int color,
                            bool alphaTest, int opacity);

    // 生产入口：等价于对 TVPGetRenderManager() 调用上面的版本。
    iTVPRenderMethod *
    selectMotionBlendMethod(iTVPRenderManager *manager,
                            tTVPBBBltMethod legacySoftwareMethod,
                            const char *gpuMethodName, unsigned int color,
                            bool alphaTest, int opacity);

    // KRKR2_MOTION_TRACE_STENCIL=1：模板真正生效的每一笔落一行
    // `[motion-stencil] path=… refs=… isSoftware=… gpuComposited=…`。
    // 迁移前这是"hardware 下模板不生效"的唯一运行时证据（IsSoftware() 目前
    // 没有任何日志），也用来把帧哈希对到带遮罩的那一帧。关闭时不构造字符串。
    void motionStencilTraceLog(const char *path, int refs, unsigned int width,
                               unsigned int height);

} // namespace motion::internal::render_detail
