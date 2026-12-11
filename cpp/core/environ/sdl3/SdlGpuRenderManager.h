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
} // namespace krkr::sdl::gpu
