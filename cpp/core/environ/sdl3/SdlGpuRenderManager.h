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
} // namespace krkr::sdl::gpu
