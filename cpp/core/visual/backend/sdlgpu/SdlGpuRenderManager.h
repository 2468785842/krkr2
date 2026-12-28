#pragma once

// "hardware" 渲染后端。
//
// GPU 与软件镜像按矩形同步。IsSoftware() 表示 CPU 可以同步访问像素，
// 具体的合成能力与本次绘制是否接管分别由管理器和预判接口报告。

#include "RenderManager.h"

namespace krkr::sdl::gpu {
    // 幂等注册；重复调用无副作用。必须在 TVPGetRenderManager 之前执行。
    void RegisterRenderManager();

    // Clear optional per-draw state on the cached GPU method.
    void ResetBlendParameters(iTVPRenderMethod *method);

    // 已在 GPU 上真正完成权重重采样（StretchType=2/3 且源/目标尺寸不同）的
    // 绘制次数。单测用它确认这条路真的跑过，而不是没接管。
    long long WeightedResampleDrawCount();

    // 某个渲染方法名是否已经在 GPU 上接管并打印过一次性「[gpu] 接管 <方法>」
    // 日志。验收与单测用它确认名字真的接了线（否则像素对比会在"两边都是软件"
    // 的情况下假通过）。只读、进程内只增。
    bool TakenOverOnGpu(const char *name);

    // G4：任意三角形/透视四边形由 GPU 顶点管线绘制的笔数（每画一个四边形记
    // 一次）。单测用它区分"真的接管了"与"被拒绝"。
    long long WarpDrawCount();

    // 本进程里 hardware 管理器的 COPY 或 AUTHORITY 开关状态：1:1（无缩放）绘制
    // 是否会被接管由它决定。测试据此判断接管断言是否适用。
    bool CopyTakeoverEnabled();

    // ---- G7b：模板能力（motionplayer 迁移的硬前置）----
    //
    // 为什么不给 iTVPRenderManager 加两个虚函数：那个头
    // （cpp/core/visual/RenderManager.h）不在这里改。这里用一个**可选能力
    // 接口**表达同一件事，宿主/插件对 iTVPRenderManager* 做 dynamic_cast 查询
    // 即可；设备不可用或未实现模板能力时
    // `HasStencil(mgr) == false` 就是"这一侧没有模板能力"的判据。将来若把
    // HasStencil()/SetStencilState() 加进 iTVPRenderManager，这里的自由函数
    // 可以直接转调虚函数，调用方代码不用改。
    class StencilCapability {
    public:
        virtual ~StencilCapability() = default;
        virtual bool HasStencil() const = 0;
        // compare 用下面的 StencilCompare（0=Disabled、4=LessEqual、8=Always，
        // 即 SDL_GPUCompareOp 的编号），ref / writeMask 是 8 位；
        // writeMask==0 表示只测试不写。
        virtual void SetStencilState(int compare, int ref, int writeMask) = 0;
    };

    // 模板比较函数的取值。**直接就是 SDL_GPUCompareOp 的数值**（0 表示不启用
    // 模板测试），命名是为了让调用方不必记数字：
    //   迁移设计稿里写的"1=ALWAYS、8=LEQUAL"与 SDL 的编号不一致（SDL 的 8 是
    //   ALWAYS、LEQUAL 是 4），这里以 SDL 为准并把名字暴露出来，避免插件按
    //   设计稿的数字传参把"裁剪"传成"全通过"（实测会画出未被遮罩的像素）。
    enum class StencilCompare : int {
        Disabled = 0, // 不启用模板测试
        Never = 1,
        Less = 2,
        Equal = 3,
        LessEqual = 4, // GL 的 GL_LEQUAL
        Greater = 5,
        NotEqual = 6,
        GreaterEqual = 7,
        Always = 8,
    };

    // 这一侧有没有模板能力（无设备、着色器不可用或设备自检不通过都返回
    // false）。
    bool HasStencil(iTVPRenderManager *manager);
    // 设置模板状态；没有能力时无操作（调用方应先查 HasStencil）。
    void SetStencilState(iTVPRenderManager *manager, int compare, int ref,
                         int writeMask);
    // 模板附件真正被创建的次数（单测断言"按尺寸复用"）。
    long long StencilAttachmentAllocCount();

    // ---- t40：绘制接管预判（插件在设 color/alpha_threshold 之前先问一句）----
    //
    // 为什么需要它：带可选参数（t8 的 color/alpha_threshold）的一笔如果没被 GPU
    // 接管，软件侧不认识这两个参数，回退会静默丢参数（计 blendColorDropped）。
    // 插件要按设计稿"回退项必须用软件方法对象"，就必须**先**知道这一笔会不会
    // 被接管。
    //
    // 实现上不复制规则：查询把线程局部标记打开后，照常跑 OperateRect 的那条
    // 派发（TryGpuFill/TryGpuCopy/TryGpuAlphaD/TryGpuUnivTrans/TryGpuFilter/
    // TryGpuColorMap 依次尝试），只是每个 Try* 在真正调 Device 之前就返回
    // true、 落到软件出口时直接返回，并把回退类别记进查询结果。所以它与真实绘制
    // **共享同一套前置条件**，不会漂移。
    struct TakeOverProbe {
        // 这一笔会不会真的在 GPU 上落笔。
        bool willTakeOver = false;
        // willTakeOver==false 时：会采用的回退类别名，与 [gpu-fallback] 汇总里
        // 的名字一致（"scale"/"flip"/"notHybrid"/"geometry"/"freeGeom"/…）；
        // 查询本身不成立（管理器不支持/参数非法）时为空串。
        const char *fallback = "";
    };

    // ------------------------------------------------------------------
    // t8：CPU 合成回退的显式化与严格模式
    // ------------------------------------------------------------------
    //
    // t14a：CPU 合成出口已关闭——未接管算子一律**显式失败**（不再有任何
    // CPU 合成回退，也不再读旧 KRKR2_GPU_STRICT 开关）：
    //   * 真实绘制打印
    //     `[gpu] refusing CPU composition: method=… kind=… rect=(…) site=…
    //     reason=…` 并抛 std::runtime_error；
    //   * 预判（WillTakeOverProbe）只记类别、不抛错；
    //   * `compose=` 仍计数（被拒绝的 CPU 合成请求数），便于"回退为 0"的验收；
    //   * 旧 `KRKR2_GPU_STRICT` 开关不再读取（严格语义成为唯一行为）。
    struct SoftwareCompositionRecord {
        std::string method; // 渲染方法名（"?" 表示未知）
        std::string kind; // 回退类别（与 [gpu-fallback] 汇总同名）
        int left = 0;
        int top = 0;
        int right = 0;
        int bottom = 0;
        [[nodiscard]] bool Valid() const { return !method.empty(); }
    };
    // 进程级累计：真正走了 CPU 合成的次数（含严格模式下被拒绝的次数）。
    long long SoftwareCompositionCount();
    // 最近一条 CPU 合成记录（单测/诊断只读）。
    SoftwareCompositionRecord LastSoftwareComposition();
    // 严格模式是否生效。t14a 起恒为 true（保留查询供诊断与单测）。
    bool GpuStrictModeEnabled();

    // 预判一次 OperateRect（单源纹理、目标自拷贝，即插件最常见的形状）。
    // method 必须是 GetRenderMethod 拿到的对象（含 t8 的装饰器）。
    // 可在设置 color/alpha_threshold 之前调用；查询本身不改变任何绘制状态、
    // 不落笔、不计入 [gpu-fallback]。
    TakeOverProbe WillTakeOver(iTVPRenderManager *manager,
                               iTVPRenderMethod *method, iTVPTexture2D *target,
                               const tTVPRect &rctar, iTVPTexture2D *src,
                               const tTVPRect &rcsrc);

    // 三角/透视形状（OperateTriangles，motionplayer 走的就是这条）的预判。
    // pttar 是 4 个目标角点（LT/RT/LB/RB，与 OperateTriangles 同一约定），
    // rcclip 是这一项的裁剪矩形。判据与真实三角派发一致
    // （TryRectTriangles → TryGpuWarpTriangles → 软件）；形状不匹配时安全返回
    // {false, ""}，不会让进程退出。
    TakeOverProbe
    WillTakeOverTriangles(iTVPRenderManager *manager, iTVPRenderMethod *method,
                          iTVPTexture2D *target, const tTVPRect &rcclip,
                          const tTVPPointD *pttar, iTVPTexture2D *src,
                          const tTVPRect &rcsrc);
} // namespace krkr::sdl::gpu
