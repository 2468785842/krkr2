#pragma once

#include "PlayerInternal.h"
#include "BitmapIntf.h"

#include <cstdlib>

class iTVPBaseBitmap;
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

    bool getLayerClassDispatchVariant(tTJSVariant &layerClassVar);
    tjs_error callLayerOperateAffine(const tTJSVariant &layerClassObject,
                                     iTJSDispatch2 *renderLayerObject,
                                     const tTVPPointD *points,
                                     const tTJSVariant &sourceObject,
                                     const tTVPRect &sourceRect,
                                     tTVPBlendOperationMode blendMode,
                                     tjs_int opacity, tTVPBBStretchType type);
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
    bool shouldUseDirectRenderPath(
        const motion::detail::PlayerRuntime::PreparedRenderItem &item,
        bool clearEnabled);

    tTVPBlendOperationMode resolveBlendOperationMode(int rawBlendMode);

    std::array<tTVPPointD, 3>
    buildAffineTrianglePoints(const std::array<float, 8> &corners,
                              float xOffset, float yOffset);
    void fillMeshPoints(std::vector<tTVPPointD> &result,
                        const std::vector<float> &points, float xOffset,
                        float yOffset);
    std::vector<tTVPPointD> buildMeshPoints(const std::vector<float> &points,
                                            float xOffset, float yOffset);

    motion::D3DAdaptor *
    ensureSharedD3DAdaptor(std::shared_ptr<motion::D3DAdaptor> &slot);

    struct RenderClipRect {
        int left = 0;
        int top = 0;
        int right = 0;
        int bottom = 0;
    };

    bool computeRenderClipRect(
        const motion::detail::PlayerRuntime::PreparedRenderItem &item,
        int renderWidth, int renderHeight, RenderClipRect &out);
    bool isAccurateSlaRenderEnabled();

    tTVPRect localRectFromItem(
        const motion::detail::PlayerRuntime::PreparedRenderItem &item);

    void persistNativeRenderItemFieldLifetime(
        motion::detail::PlayerRuntime::PreparedRenderItem &item,
        bool localGeometry = true);
    bool clearLayerAlphaOutsideRect(tTJSNI_BaseLayer *layer,
                                    const tTVPRect &outerRect,
                                    const tTVPRect &innerRect);
    // A cropped direct mask has no transparent border outside its image.
    constexpr bool coversMaskTarget(int left, int top, int width, int height,
                                    int dstWidth, int dstHeight) {
        return left <= 0 && top <= 0 && width + left >= dstWidth &&
            height + top >= dstHeight;
    }

    bool applyBitmapAlphaMask(iTJSDispatch2 *dstLayerObject, int dstX, int dstY,
                              iTVPBaseBitmap *srcBmp, int srcX, int srcY,
                              int width, int height, int threshold,
                              int playerStencilType, int itemFlags);
    bool applyMotionAlphaMask(iTJSDispatch2 *dstLayerObject, int dstX, int dstY,
                              iTJSDispatch2 *srcLayerObject, int srcX, int srcY,
                              int width, int height, int threshold,
                              int playerStencilType, int itemFlags);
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
    // G8：按能力查询选混合方法（不再读 IsSoftware()）
    // ---------------------------------------------------------------------
    //
    // t8 给「走双采样混合」的方法对象（Ps*
    // 全族、AlphaBlend、AdditiveAlphaBlend…） 挂了两个**可选参数** color /
    // alpha_threshold，全仓库仍然没有
    // `*_color*` / `*_AlphaTest` 这些方法名。所以选方法变成：
    //
    //   1. 用**现有名字**（PsAddBlend / AlphaBlend / AlphaBlend_a …）查方法；
    //   2. `EnumParameterID("color") >= 0` 说明这一笔可以带颜色参数 →
    //   用这个方法，
    //      并把打包色写进 color；alphaTest 时再要求 alpha_threshold >= 0 并写
    //      64；
    //   3. 查询不可用（软件管理器、Add/Darken 等固定管线家族）→ **回退到软件
    //      方法对象**：软件侧的 OperateTriangles 不认识这两个参数，拿带参数的
    //      对象过去会静默丢参数（管理器记 blendColorDropped）。
    //
    // 参数是**方法对象级**状态且按名字缓存，所以同一帧画完必须复位
    // （ResetMotionBlendMethod），否则下一笔会继承上一笔的颜色。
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

    // 选择入口需要的管理器表面。生产实现转发 iTVPRenderManager / 软件管理器，
    // 单测用假实现锁住"能力可用/不可用各选到哪个对象"。
    struct MotionBlendSelector {
        virtual ~MotionBlendSelector() = default;
        // 当前管理器的名字查询（hardware 下会拿到挂了可选参数的装饰器）。
        virtual iTVPRenderMethod *NamedMethod(const char *name) = 0;
        // 软件方法对象（能力不可用时的回退项；带 opacity）。
        // t12：回退项按名字向当前管理器取方法对象（不再要软件方法对象）。
        virtual iTVPRenderMethod *SoftwareMethod(const char *name,
                                                 int opacity) = 0;
        virtual int EnumParameterID(iTVPRenderMethod *method,
                                    const char *name) = 0;
        virtual void SetParameterColor4B(iTVPRenderMethod *method, int id,
                                         unsigned int color) = 0;
        virtual void SetParameterInt(iTVPRenderMethod *method, int id,
                                     int value) = 0;
        // t40/t42 的绘制接管预判（三角形状，motionplayer 实际用的就是
        // OperateTriangles）：这一笔会不会真的在 GPU 上落笔。插件据此决定
        // 是否请求 color/alpha_threshold —— 会回退的笔必须用软件方法对象且
        // **不设** colour，否则软件侧不认识这两个参数、管理器记
        // blendColorDropped（"该帧颜色没画对"的可见信号）。
        // quad4 是 4 个目标角点（LT/RT/LB/RB，与 OperateTriangles 同约定）；
        // 传 nullptr 表示"形状未知"（网格项），调用方保守地不请求 colour。
        virtual bool WillTakeOverTriangles(iTVPRenderMethod *method,
                                           iTVPTexture2D *target,
                                           const tTVPRect &clipRect,
                                           const tTVPPointD *quad4,
                                           iTVPTexture2D *source,
                                           const tTVPRect &sourceRect) = 0;
    };

    // 两个 select*RenderMethod 的共同实现。
    //   baseMethodName：回退项按这个方法名向当前管理器取对象（CPU 合成时由
    //   管理器内部拆出软件原型，参数一致）
    //   baseMethodName：现有方法名（不含 _color/_AlphaTest 后缀）
    //   target/clipRect/quad4/source/sourceRect：这一笔的几何（三角形状），
    //   用来做 t42 的接管预判（预判不落笔、不计回退）。
    iTVPRenderMethod *
    selectMotionBlendMethod(MotionBlendSelector &selector,
                            const char *baseMethodName, unsigned int color,
                            bool alphaTest, int opacity, iTVPTexture2D *target,
                            const tTVPRect &clipRect, const tTVPPointD *quad4,
                            iTVPTexture2D *source, const tTVPRect &sourceRect);

    // 生产入口：等价于对 TVPGetRenderManager() / 软件管理器调用上面的版本。
    iTVPRenderMethod *
    selectMotionBlendMethod(iTVPRenderManager *manager,
                            const char *baseMethodName, unsigned int color,
                            bool alphaTest, int opacity, iTVPTexture2D *target,
                            const tTVPRect &clipRect, const tTVPPointD *quad4,
                            iTVPTexture2D *source, const tTVPRect &sourceRect);

    // 同名方法跨绘制复用，颜色和可选阈值都要恢复。
    void ResetMotionBlendMethod(iTVPRenderManager *manager,
                                iTVPRenderMethod *method);

    struct MotionBlendScope {
        iTVPRenderManager *manager;
        iTVPRenderMethod *method;
        ~MotionBlendScope() { ResetMotionBlendMethod(manager, method); }
    };

    // ---------------------------------------------------------------------
    // G8：模板三函数的一份实现（迁移前 GLL 与 D3D 各一份逐字重复）
    // ---------------------------------------------------------------------
    //
    // 迁移前这两份函数直接调 GL（StencilFunc / StencilMask / StencilOp …），
    // 现在改成 HasStencil() → BeginStencil() → 每项 SetStencilState() →
    // EndStencil()。state 映射**照抄**迁移前的 GL 语义，不"修正"：
    //   writeRef!=0 && maskRef!=0 → LEQUAL / writeRef / 写掩码 maskRef
    //   writeRef!=0 && maskRef==0 → LEQUAL / writeRef / 写掩码 0（只测不写）
    //   writeRef==0 && maskRef!=0 → ALWAYS / maskRef / 写掩码 maskRef
    //   两者皆 0                  → Disabled
    // 其中 writeRef 是"比较 ref"（GLL 的 item+23 / D3D 的 stencilWriteRef），
    // maskRef 是"写掩码"（GLL 的 item+22 / D3D 的 stencilMaskRef）。
    //
    // compare 一律用 SDL 的编号与命名枚举（Disabled=0 / LessEqual=4 /
    // Always=8）——设计稿早期写的 "1=ALWAYS、8=LEQUAL" 是错的，照那个传会把
    // 裁剪传成全通过，画面会画出本应被遮罩的像素。
    struct MotionStencilRefs {
        std::uint8_t maskRef = 0; // 写掩码（item+22 / stencilMaskRef）
        std::uint8_t writeRef = 0; // 比较 ref（item+23 / stencilWriteRef）

        [[nodiscard]] bool Needed() const noexcept {
            return maskRef != 0 || writeRef != 0;
        }
    };

    // 这一侧**要不要走模板路径**：显式选开开关（KRKR2_GPU_MOTION_STENCIL，
    // 默认关闭）× 设备真的能用模板。软件后端、无设备、着色器不可用、以及
    // 没显式选开时都是 false——默认保留"精确合成"（真实子图层 + 图层类型做
    // 遮罩），与软件后端逐字节等价。
    bool MotionStencilCapability(iTVPRenderManager *manager);

    // 上面的开关那一半，单独暴露给单测：锁住"默认不选开"，不必伪造一个带
    // 模板能力的渲染管理器。没有 sdl3 后端接缝时恒 false。
    bool MotionStencilEnabledBySwitch();

    // 帧级：SetRenderTarget + BeginStencil（内部负责清模板）。只有在
    // capability && needed 时才真正调用，否则是空操作。
    void BeginMotionStencilFrame(iTVPTexture2D *target, bool needed);

    // 逐项状态；capability 缺失或 needed 为假时不做任何事（调用方负责回退）。
    void ApplyMotionStencilState(iTVPRenderManager *manager,
                                 const MotionStencilRefs &refs, bool needed);

    // 帧级结束：只剩 EndStencil()。迁移前的 DepthMask(TRUE) 恢复调用已删除
    // （那是 GL 全局状态，渲染管理器按笔设置，没有对应概念）。
    void EndMotionStencilFrame(iTVPRenderManager *manager, bool needed);

    // 帧级模板诊断（KRKR2_MOTION_TRACE_STENCIL=1）：
    // `[motion-stencil] path=… refs=N capability=0|1 route=accurate|stencil
    //  target=WxH isSoftware=… gpuComposited=… stencilSwitch=unset|off|on`
    // refs 是这一帧被分配到的模板项个数（refs=3 意味同帧存在 ref=1/2/3）。
    // route 记录的是**路由决定**：没有能力时整帧走精确路径（accurate），有
    // 能力时走模板（stencil）。`capability` 是**有效决定**（开关 × 设备能力），
    // `stencilSwitch` 单独给出 KRKR2_GPU_MOTION_STENCIL 的取值（unset=未设置，
    // 即默认不选开；on/off=显式设置），避免把默认关闭误读成设备没有模板。
    // `capabilityCompiled` 说明模板能力这条接缝是否真的编进来了（找不到 sdl3
    // 后台头时为 0，避免"静默恒 false"冒充"本机无能力"）。 关闭时不构造字符串。
    void motionStencilTraceLog(const char *path, int refs, const char *route,
                               bool capability, unsigned int width,
                               unsigned int height);

    // ---------------------------------------------------------------------
    // G8：直写 CPU 像素之后的呈现失效链路
    // ---------------------------------------------------------------------
    //
    // 捕获把像素**直写**进 Layer 主图像，绕过纹理包装（hardware 下是「CPU 镜像
    // + GPU 副本」的混合纹理）与窗口合成缓存。顺序固定为：
    //   capture → 纹理侧 CPU 权威 → Layer/合成缓存失效（layer->Update(false)）
    // 三步各记一个计数；KRKR2_MOTION_TRACE_CPUDIRECT=1 时每次捕获落一行
    // `[motion-cpudirect] capture → notify → update target=… captures=N
    //  notifies=N updates=N`，单测/探针断言三个计数相等。
    //
    // 注意：这不是"缓存机制坏了"，而是"直写本身不标脏"。修好之后夹具里的 1×1
    // 时钟层（t25 用来催合成的绕法）应当删除，而不是当成语义。
    enum class MotionCpuDirectStage { Capture, Notify, Update };

    void MotionCpuDirectNote(MotionCpuDirectStage stage);
    // 返回 {capture, notify, update} 三个计数（进程内累计）。
    std::array<long long, 3> MotionCpuDirectCounts();
    void MotionCpuDirectResetCounts();
    // 纹理侧 CPU 权威：直写像素后调用。与 sdl3 的
    // HybridTexture::NotifyCpuDirectWrite() 等价（插件不能直接写那个类型，
    // SDL3 是 core 的私有依赖，所以走 iTVPTexture2D 接口的写扫描线）。
    bool NotifyLayerTextureCpuAuthority(tTJSNI_BaseLayer *layer);
    // 一次捕获之后的完整失效链路 + 门控日志。
    void FinishLayerDirectWrite(tTJSNI_BaseLayer *layer, const void *targetTag);

} // namespace motion::internal::render_detail
