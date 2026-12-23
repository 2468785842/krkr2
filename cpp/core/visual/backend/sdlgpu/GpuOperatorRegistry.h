#pragma once

// GPU 渲染算子登记表：唯一真源。
//
// 62 个方法名（Cpp 侧按 RenderManager.cpp 注册表核对：42 处
// RegisterRenderMethod
// + 25 处 REGISER_BLEND_4 去重）在这里一次性给出：
//   * 算子族（回退统计、逐帧 ops 计数、渲染管理器分派共用）；
//   * 参数 profile/transform（GetRenderMethod 原型只按这张表建立参数结构）；
//   * 是否由 GPU 路径打算接管（拒绝统计口径）；
//   * 是否映射到双采样 DstBlendOp（名字为旧 LookupDstBlend 的单一来源）。
//
// 41 个 DstBlendOp 与 gpu_blend2.frag 的 u.op 取值映射也集中在本文件；
// 单测与 tools/trace/scene_matrix.py --check 会校验表、shader 与场景矩阵一致。

#include "SdlGpu.h"

#include <cstddef>
#include <string>

namespace krkr::sdl::gpu {
    // tTVPRenderMethod_* 参数结构分类：id 必须逐类与软件实现一致，引擎多处
    // 会把 id 跨方法对象缓存（见原 GpuMethodSchemaRow 注释）。
    enum class GpuParamProfile : int {
        NONE, // 无参数：Copy/CopyColor/CopyMask/DirectCopy/ConstAlphaBlend_SD*
        OPA0, // opacity=0：RemoveOpacity/FillMask/RemoveConstOpacity/Blt 全族
        COLOR0, // color=0：FillARGB/FillColor
        COLOR_OPA1, // color=0、opacity=1：ConstColorAlphaBlend 全族
        OPA_COLOR, // opacity=0、color=1：ApplyColorMap 全族
        UNIV, // phase=0、vague=1、blendTable=2：UnivTransBlend 全族
        GAMMA, // gammaAdjustData=0：AdjustGamma 全族
        AREA, // area_left/top/right/bottom=0..3：BoxBlur 全族
    };

    enum class GpuParamTransform : int {
        None,
        AdjustGamma, // SetParameterPtr 走 TVPInitGammaAdjustTempData
        UnivTransBlend, // phase 写入时 TVPInitUnivTransBlendTable*
        UnivTransBlend_d,
        UnivTransBlend_a,
    };

    struct GpuOperatorSpec {
        const char *name;
        OpFamily family; // 算子族（warp 路径由入口单独覆盖为 Warp）
        GpuParamProfile profile;
        GpuParamTransform transform;
        bool gpuSupported; // GPU 路径"打算接管"：只有这些名字的拒绝才计回退
        bool hasDstBlend;
        DstBlendOp dstBlend; // hasDstBlend=false 时为占位值 Screen
    };

    inline constexpr int kDstBlendOpCount = 41;

    std::size_t GpuOperatorCount();
    const GpuOperatorSpec *GpuOperatorTable();
    const GpuOperatorSpec *FindGpuOperator(const char *name);
    const GpuOperatorSpec *FindGpuOperator(const std::string &name);
    // 方法名 → 算子族。warpPath=true 恒为 Warp；未登记名字保持历史默认
    // AlphaBlend（不新造族，见原 ClassifyOpFamily 注释）。
    OpFamily GpuFamilyForOperator(const std::string &name, bool warpPath);
    bool GpuDstBlendForOperator(const std::string &name, DstBlendOp &op);
    bool GpuOperatorSupported(const std::string &name);
    // 是否给 GpuRenderMethod 挂 color/alpha_threshold 可选参数。
    bool GpuOperatorNeedsBlendParams(const std::string &name);
    // DstBlendOp → 着色器 u.op 编码（必须与 gpu_blend2.frag switch 对应）。
    int GpuDstBlendOpCode(DstBlendOp op);
    const char *GpuDstBlendOpName(DstBlendOp op);
} // namespace krkr::sdl::gpu
