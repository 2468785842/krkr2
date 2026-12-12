#pragma once

// "hardware" 渲染后端。
//
// 当前阶段是**双驻留的过渡形态**：管理器本身注册为 hardware，但把所有操作
// 转发给软件渲染管理器，因此输出与 software 完全一致。这样可以在真实游戏
// 的无头对拍里先验证"选择链路 + 生命周期"，之后再把 OperateRect 逐步搬到
// GPU，每一步都能用帧哈希比对兜住。
//
// IsSoftware() 如实转发软件管理器的结果：在合成仍然完全由 CPU 完成之前，
// 不能让 LayerIntf 的 IsGPU 分支切到 GPU 语义。

#include "RenderManager.h"

namespace krkr::sdl::gpu {
    // 幂等注册；重复调用无副作用。必须在 TVPGetRenderManager 之前执行。
    void RegisterRenderManager();

    // 已在 GPU 上真正完成权重重采样（StretchType=2/3 且源/目标尺寸不同）的
    // 绘制次数。单测用它确认这条路真的跑过，而不是静默回退软件。
    long long WeightedResampleDrawCount();

    // 某个渲染方法名是否已经在 GPU 上接管并打印过一次性「[gpu] 接管 <方法>」
    // 日志。验收与单测用它确认名字真的接了线（否则像素对比会在"两边都是软件"
    // 的情况下假通过）。只读、进程内只增。
    bool TakenOverOnGpu(const char *name);

    // G4：任意三角形/透视四边形由 GPU 顶点管线绘制的笔数（每画一个四边形记
    // 一次）。单测用它区分"真的接管了"与"回退软件"。
    long long WarpDrawCount();

    // 本进程里 hardware 管理器建立时的 KRKR2_GPU_COPY 状态：1:1（无缩放）绘制
    // 是否会被接管由它决定。测试据此判断接管断言是否适用。
    bool CopyTakeoverEnabled();

    // ---- G7b：模板能力（motionplayer 迁移的硬前置）----
    //
    // 为什么不给 iTVPRenderManager 加两个虚函数：那个头
    // （cpp/core/visual/RenderManager.h）不在本任务的改动范围。这里用一个
    // **可选能力接口**表达同一件事，宿主/插件对 iTVPRenderManager* 做
    // dynamic_cast 查询即可；软件管理器不实现它，所以
    // `HasStencil(mgr) == false` 就是"这一侧没有模板能力"的判据（与迁移设计
    // 稿的语义一致）。
    //
    // 将来若 core-sem 把 HasStencil()/SetStencilState() 加进
    // iTVPRenderManager， 这里的自由函数可以直接转调虚函数，调用方代码不用改。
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

    // 这一侧有没有模板能力（软件管理器、无设备、着色器不可用都返回 false）。
    bool HasStencil(iTVPRenderManager *manager);
    // 设置模板状态；没有能力时无操作（调用方应先查 HasStencil）。
    void SetStencilState(iTVPRenderManager *manager, int compare, int ref,
                         int writeMask);
    // 模板附件真正被创建的次数（单测断言"按尺寸复用"）。
    long long StencilAttachmentAllocCount();
} // namespace krkr::sdl::gpu
