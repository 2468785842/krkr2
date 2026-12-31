#pragma once

// SDL_GPU 设备的最小封装。这里只提供后端需要的底层能力，不涉及图层合成策略。
//
// 着色器通过 SDL_GPU 需要各平台的预编译字节码，且 vcpkg 的 sdl3-shadercross
// 依赖 directx-dxc，而后者只支持 Windows 与 Linux x64，macOS 无法安装。因此
// 当前只提供 Metal 后端可用的 MSL 源码；Windows/Linux/Android 需要离线用
// glslang + spirv-cross 生成 SPIR-V/DXIL 后再接入，见
// .agents/notes/archived/architecture/2026-12-07-sdl-gpu-backend.md。

#include <array>
#include <cstdint>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <SDL3/SDL_gpu.h>

#include "FrameDiagnostics.h"
#include "RenderManager.h"

namespace krkr::sdl::gpu {
    struct MeshCompute;

    // 当前平台是否可能创建 SDL_GPU 设备（不创建，只判断着色器与驱动形态）。
    bool Supported();

    // KRKR2_GPU_STATS 的图层传输统计（诊断与单测共用）。
    //
    // 计数**无条件**累加：一次图层搬运是 KB～MB 级的 memcpy/传输，几次加法可以
    // 忽略；是否打印仍由 KRKR2_GPU_STATS 控制。统计 HybridTexture 的上传
    // （EnsureGpu）与回读（SyncToSoftware / EnsureCpu），字节是**实际搬运量**：
    // 整层与脏矩形都记在 uploads/readbacks 里，其中"不是整层"的那部分另记在
    // rectUploads/rectReadbacks，方便区分"还剩多少次整层搬运"。
    // 整层上传的来源归因（t3）。t1 的 136596 次整层上传里混着两类完全不同
    // 的东西：**资源供给**（还没有 GPU 副本的首用纹理、解码/插件位图）和
    // **CPU 权威重传**（已有 GPU 副本、被 CPU 侧改脏后整层重传）。前者是正常
    // 装载，后者是 P6 的剩余缺口（由 t10/t11/t12 消除），不能合成一个数字。
    enum class UploadOrigin {
        FirstUse = 0, // 还没有 GPU 副本：首用/资源供给
        CpuAuthority, // 已有 GPU 副本、CPU 侧改脏后的整层重传
        Snapshot, // 快照复制（CopyOverlap）的源上传
        Draw, // 绘制算子的源/目标上传
        RenderTarget, // RenderTexture 之类的一次性目标
        Count
    };
    const char *UploadOriginName(UploadOrigin origin);
    constexpr int kUploadOriginCount = static_cast<int>(UploadOrigin::Count);

    // 传输来源归因见 visual/RenderManager.h 的 krkr::render::TransferSource。

    // 仅在宿主帧内合并连续绘制。帧外设备调用维持同步提交语义。
    class DrawBatchScope {
    public:
        DrawBatchScope();
        ~DrawBatchScope();
        DrawBatchScope(const DrawBatchScope &) = delete;
        DrawBatchScope &operator=(const DrawBatchScope &) = delete;
    };

    struct TransferStats {
        long long areaHits = 0, areaMisses = 0;
        long long batchDraws = 0, batchSubmits = 0;
        long long passStarts = 0, passReuses = 0;
        long long pipelineHits = 0, pipelineBuilds = 0;
        long long meshCacheHits = 0, meshCacheMisses = 0;
        long long meshCacheEvictions = 0;
        long long meshCachePromotions = 0;
        long long meshPartialUploads = 0, meshPartialBytes = 0;
        long long scratchReaps = 0;
        // 当前网格缓存占用、历史峰值与最近一次未命中生成的顶点字节数（诊断）。
        long long meshCacheBytes = 0;
        long long meshCachePeakBytes = 0;
        long long meshLastVertexBytes = 0;
        // 尺寸分档上界：16KB / 64KB / 256KB / 1MB / 4MB，最后一档是 >=4MB。
        // 目的是把"还剩多少次整层搬运"从次数细化到尺寸：字形级传输落在前两
        // 档，1280x720 的整层（3.5MB）落在最后两档。
        static constexpr int BucketCount = 6;
        long long uploads = 0; // 向 GPU 上传的次数（整层 + 脏矩形）
        long long uploadBytes = 0;
        long long staticUploads =
            0; // 其中源纹理 IsStatic() 的次数（旧 static=）
        long long readbacks = 0; // 回读次数（回读与上传是孪生，单独记）
        // 局部（子矩形）上传：HybridTexture::Update 的增量路径（字形图集插入）
        // 只传那一块，不整页重传。单列一类，否则新路径在直方图里是隐形的。
        long long presentUploads = 0;
        long long fenceWaits = 0;
        long long cpuSyncRequests = 0; // 有待回读内容时调用 EnsureCpu
        long long fallbackSyncRequests = 0;
        long long localUploads = 0;
        long long localUploadBytes = 0;
        long long readbackBytes = 0;
        // 其中"只搬了脏矩形"的那部分（不是整层）。uploadBytes/readbackBytes
        // 含这部分，所以两者相减就是整层搬运的字节。
        long long rectUploads = 0;
        long long rectUploadBytes = 0;
        long long rectReadbacks = 0;
        long long rectReadbackBytes = 0;
        // 整层上传按来源拆分（t3）。uploads/uploadBytes 保持原样不变，这里只是
        // 同一批事件的分类视图，便于"本任务不优化重传、但把来源讲清楚"。
        long long wholeUploadOrigins[kUploadOriginCount] = {};
        long long wholeUploadOriginBytes[kUploadOriginCount] = {};
        // 资源供给上传的批量提交（t3）：同帧多块共享一个 transfer buffer、
        // 一次提交。supplyUploadItems/supplyUploadBatches 就是平均批量。
        long long supplyUploadBatches = 0;
        long long supplyUploadItems = 0;
        long long supplyUploadBytes = 0;
        long long supplyUploadMaxItems = 0;
        long long uploadBuckets[BucketCount] = {};
        long long readbackBuckets[BucketCount] = {};
        // 按触发来源拆分（Phase 0，见 TransferSource）。
        long long uploadSources[krkr::render::kTransferSourceCount] = {};
        long long uploadSourceBytes[krkr::render::kTransferSourceCount] = {};
        long long readbackSources[krkr::render::kTransferSourceCount] = {};
        long long readbackSourceBytes[krkr::render::kTransferSourceCount] = {};
        // 单次矩形上传的字节数（用于说明 DataSupply 供应上传的实际粒度）。
        long long supplyUploadRectCount = 0;
        long long supplyUploadRectBytes = 0;
        // P1 累计 CPU 耗时（只在计时开关打开时累加，单位微秒）。
        long long uploadMicros = 0;
        long long readbackMicros = 0;
        long long pipelineBuildMicros = 0;
    };

    // ---- P6 传输批量化（t3）----
    //
    // 资源供给增量上传（解码输出、字形图集、插件位图）按批提交：多块矩形共享一个
    // transfer buffer、一次 command buffer、一次提交；提交前自动落盘（见
    // SubmitWithPendingUploads），保证"上传先于使用它的绘制"这条顺序不变。
    // 只做合并，不做缓存/旁路：数据每次都真的搬，计数照旧（NoteUpload 在
    // flush 时逐块记）。
    //
    // t23/F4：同帧回读批（BeginReadbackBatch/EndReadbackBatch/FlushReadbackBatch
    // 与 readbackBatch* 计数）已删除——t14 关闭 CPU 合成出口后没有调用方打开它，
    // 默认场景 readbackBatches 恒为 0；回读走 SyncRects 的逐块/同纹理多矩形路径
    // （DownloadRows）。供给批在默认场景平均批量≈1。
    void FlushPendingUploads();
    [[nodiscard]] bool UploadBatchPending();
    // 诊断/单测（t23/F5）：让下一次供给上传批提交失败一次，用来验证失败后
    // EnsureGpu 会整层重传、不得误用陈旧 GPU 内容。
    void SetTestFailNextSupplyUpload(bool fail);
    // 提交前先把排队的供给上传落盘。所有 SDL_SubmitGPUCommandBuffer* 调用点都
    // 应该走这两个包装，否则"排队的上传"可能排在使用它的绘制之后。
    bool SubmitWithPendingUploads(SDL_GPUCommandBuffer *cmd,
                                  render_metrics::SubmitReason reason =
                                      render_metrics::SubmitReason::Other);
    SDL_GPUFence *SubmitAndAcquireFenceWithPendingUploads(
        SDL_GPUCommandBuffer *cmd,
        render_metrics::SubmitReason reason =
            render_metrics::SubmitReason::Other);

    // 进程级累计值的快照（单测只读）。
    TransferStats SnapshotTransferStats();
    void NotePresentUpload();

    // 与退出时打印的 `[gpu-stats] summary …` 同一份文本（不含
    // "[gpu-stats] " 前缀）。既有字段与顺序保持不变，末尾追加
    // readbacks / readbackKB / uploadSizes / readbackSizes。
    std::string FormatGpuStats();

    // ------------------------------------------------------------------
    // 按算子族的三类指标（t28；族划分与 t27 盘点 §3.5 一致）
    // ------------------------------------------------------------------
    //
    // 迁移批次用「四条验收门」判定，门①③必须按族看：哪些族还在整族回退、
    // 哪些族的回读是算子实现缺失（计算替代性）而不是数据消费。全局
    // uploads/readbacks 顶不了这两个问题，所以这里按族记三组数：
    //
    //   * fallbackHits          软件回退**真的落笔**的次数（不是"某一笔被某个
    //                           Try* 拒绝"——拒绝后可能被别的 Try* 接管）；
    //   * substitutionReadbacks 被这次回退**触发**的回读（次数 / 字节）；
    //   * cpuMutationReuploads  因 CPU 侧改像素而重传（次数 / 字节）。
    //
    // 归因规则（写死在这里，避免口径漂移）：
    //   * 回读只归因到「触发它的软件回退族」：t14a 起 CPU 合成出口已关闭，
    //     未接管的一笔直接显式失败（不再落笔/回读），族计数改由拒绝路径
    //     NoteFallbackFamilyHit 维护；此外的回读（脚本 GetScanLineForRead /
    //     GetPoint、截图与帧哈希、导入导出）落在 Unknown
    //     桶，**不摊到任何族上**；
    //   * 重传只算「GPU 副本已经存在、且这次搬的内容是 CPU 侧改脏的」；首次
    //     上传（还没有 GPU 副本）与数据供给（Update() 的增量 localUploads）
    //     都不计；一次上传里混了多个族的标脏时记 Unknown（宁可不归因，也不
    //     假装精确）。
    //
    // 计数**无条件**累加（几次加法），打印仍由 KRKR2_GPU_STATS 控制——关时只有
    // 计数本身的开销，没有新增分支热路径。
    enum class OpFamily : int {
        Fill = 0, // FillARGB / FillColor / FillMask
        Copy, // bmCopy：Copy / CopyColor / CopyMask / CopyOpaqueImage
        AlphaBlend, // AlphaBlend(_d) / AdditiveAlphaBlend /
                    // Add·Darken·Lighten·Screen
        SD, // 名字带 _SD 的三纹理插值族
        Filter, // 单纹理整数算子：灰度/伽马/加算
                // alpha/BoxBlur/RemoveConstOpacity
        ColorMap, // ApplyColorMap 族 / RemoveOpacity（8bit 覆盖率源）
        Ps, // Ps* 全族（双采样目标混合）
        Warp, // 任意几何 / 四边形顶点管线（OperateTriangles /
              // OperatePerspective）
        Count // 不是族：表示"当前没有族上下文"
    };
    constexpr int kOpFamilyCount = static_cast<int>(OpFamily::Count);
    // 族名（小写，直接当 [gpu-stats] 的字段键）：fill / copy / alphablend /
    // sd / filter / colormap / ps / warp / unknown。
    const char *OpFamilyName(OpFamily family);

    // 三个族桶：8 个族 + 一个 Unknown（数据消费、多族混合、无族上下文）。
    struct FamilyStats {
        static constexpr int Buckets = kOpFamilyCount + 1;
        long long fallbackHits[Buckets] = {};
        long long substitutionReadbacks[Buckets] = {};
        long long substitutionReadbackBytes[Buckets] = {};
        long long cpuMutationReuploads[Buckets] = {};
        long long cpuMutationReuploadBytes[Buckets] = {};
        // 每族 OperateRect/Triangles/Perspective 入口调用数与 CPU
        // 耗时（纳秒）。 调用数无条件累加；耗时只在
        // KRKR2_GPU_STATS/KRKR2_RENDER_METRICS 下测量。
        long long opCalls[Buckets] = {};
        long long opCpuNs[Buckets] = {};
    };
    // 进程级快照（单测与诊断只读）。
    FamilyStats SnapshotFamilyStats();
    // `[gpu-stats] summary` 的 families= 字段：
    //   families=<族>:hits,subRB,subRBBytes,reup,reupBytes;…;unknown:…
    // 固定族序 fill,copy,alphablend,sd,filter,colormap,ps,warp,unknown。
    std::string FormatFamilyStats();
    // 软件回退的族上下文：SdlGpuRenderManager 在落笔期间设置，SdlGpu.cpp 的
    // NoteReadback / MarkCpuModifiedRect 据此归因。返回 OpFamily::Count 表示
    // 当前不在任何软件回退的落笔里。
    OpFamily CurrentFallbackFamily();
    void SetFallbackFamily(OpFamily family);
    // 记一次软件回退落笔（族由调用方分类）。
    void NoteFallbackFamilyHit(OpFamily family);
    // 记一次算子入口调用（族由调用方分类；cpuNs<0 表示本次未测量耗时）。
    void NoteOpFamilyCall(OpFamily family, long long cpuNs);

    // 设备与驱动名；失败返回 nullptr。调用方负责 Release。
    // 能直接映射到固定管线混合的运算。Screen 等需要读目标像素的模式不在其中。
    enum class BlendMode { None, Alpha, Add, AddAlpha, Darken, Lighten };

    // 需要读取目标像素的混合，由双采样着色器实现。
    //
    // 名字与 cpp/core/visual/RenderManager.cpp 里真实注册的渲染方法名一一对应：
    // 同一个方法实例同时承担"opa==255 走不带 _o 的函数"和"opa<255 走 _o 函数"
    // 两条路径，因此调用方必须把 opacity 一起传进来（默认 255）。
    enum class DstBlendOp {
        Screen, // ScreenBlend
        MulBlend, // MulBlend（软件侧 alpha 位一并清零）
        MulBlendHda, // MulBlend_HDA（保目标 alpha）
        SubBlend, // SubBlend（线性减淡，保目标 alpha）
        ColorDodgeBlend, // ColorDodgeBlend
        PsAlpha, // PsAlphaBlend
        PsAdd, // PsAddBlend
        PsSub, // PsSubBlend
        PsMul, // PsMulBlend
        PsScreen, // PsScreenBlend
        PsLighten, // PsLightenBlend
        PsDarken, // PsDarkenBlend
        PsDiff, // PsDiffBlend
        PsSoftLight, // PsSoftLightBlend
        PsColorDodge, // PsColorDodgeBlend
        PsColorBurn, // PsColorBurnBlend
        PsOverlay, // PsOverlayBlend
        PsHardLight, // PsHardLightBlend
        PsColorDodge5, // PsColorDodge5Blend
        PsDiff5, // PsDiff5Blend
        PsExclusion, // PsExclusionBlend
        CopyOpaque, // CopyOpaqueImage（RGB 来自源，alpha 置 255）
        CopyMask, // CopyMask（只取源的 alpha）
        // 目标 alpha 修正类：sopa = 255*bt/(at+bt-at*bt)，并改写目标 alpha，
        // 固定管线表达不了，全部在着色器里算完直接覆写。
        ConstAlphaBlendD, // ConstAlphaBlend_d
        ConstAlphaBlendA, // ConstAlphaBlend_a（预乘 alpha 空间）
        ConstAlphaBlendSd, // ConstAlphaBlend_SD（src→dst 插值，丢 alpha）
        ConstAlphaBlendSdA, // ConstAlphaBlend_SD_a（四通道插值）
        ConstAlphaBlendSdD, // ConstAlphaBlend_SD_d（sopa 表 + alpha 插值）
        AlphaBlendSd, // AlphaBlend_SD（dst→src 插值，丢 alpha）
        AlphaBlendA, // AlphaBlend_a / PerspectiveAlphaBlend_a
        AdditiveAlphaBlendA, // AdditiveAlphaBlend_a
        // 纯色目标 alpha 修正（不采样源纹理，颜色由调用方传入）。
        ConstColorAlphaBlend, // ConstColorAlphaBlend
        ConstColorAlphaBlendD, // ConstColorAlphaBlend_d
        ConstColorAlphaBlendA, // ConstColorAlphaBlend_a（预乘空间）
        // 普通 alpha 混合的透明度变体：opa<255 才走这里（opa==255 仍用
        // CopyRect 的固定管线，保留局部矩形加速）。
        AlphaBlend, // AlphaBlend（软件 hda_translucent_op<alpha_blend_func>）
        AdditiveAlphaBlend, // AdditiveAlphaBlend（premulalpha_blend_HDA_o）
        AlphaBlendD, // AlphaBlend_d（sopa 表 + 更新目标 alpha，单趟）
        // 下面三个只在 opacity < 255 时使用：软件侧会换成 *_blend_func(d,s,a)
        // （先把结果按 opa 从目标插值过去），固定管线的 ADD/MIN/MAX 表达不了。
        AddBlendOpa,
        DarkenBlendOpa,
        LightenBlendOpa,
        // bmCopy 带不透明度（opa<255）时软件选 const_alpha_blend_functor：
        // 逐通道（含 alpha）从目标向源插值 d + ((s-d)*opa>>8)。
        ConstAlphaBlend
    };

    // 双采样混合的绘制区域：目标矩形 (x,y,w,h)（w/h 为 0 表示整张）与源矩形
    // 原点 (srcX,srcY)。源与目标可以不同尺寸，尺寸比由着色器按 textureSize 算。
    struct BlendRegion {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        int srcX = 0;
        int srcY = 0;
        // 源矩形尺寸（正数）与翻转标志：缩放时着色器按目标矩形尺寸换算采样
        // 位置，翻转按该轴的起点反向步进。
        int srcW = 0;
        int srcH = 0;
        bool flipX = false;
        bool flipY = false;
    };

    // 把引擎的（可能倒置的）源矩形与目标矩形规整成 BlendRegion。
    //
    // tTVPRect 的 right/bottom 是开区间；倒置（right<left / bottom<top）表示
    // 翻转。翻转总是精确的，由调用方按 allowFlip 决定是否接管；缩放只有在
    // allowScale 为真或已经由权重重采样对齐到 1:1 后才接管，否则返回 false
    // 由调用方拒绝并记账。
    bool MakeBlendRegion(const tTVPRect &rctar, const tTVPRect &rcsrc,
                         BlendRegion &region, bool allowScale = false,
                         bool allowFlip = false);

    // 权重重采样模式，对应引擎 StretchType 的 2（Linear）与 3（Cubic）。
    // 系数与软件 krkr::imageops::Resize
    // 同一份生成代码，所以缩放结果与软件同值。
    // G4：任意四边形/透视绘制（gpu_warp.vert/frag）。四边形的形状由单应映射
    // 带进来：四个顶点是目标上**裁剪矩形**的四角，每个顶点带源像素索引空间的
    // 齐次坐标；片元里 齐次.xy / 齐次.z 完成透视除法并手动复刻软件
    // WarpPerspective 的 1/32 量化双线性采样。
    //
    // 覆盖范围与软件一致（整块 clip 矩形，四边形外按同一映射外推、越界采样
    // 得 0）：只光栅化四边形本身会让其余区域留着目标原有内容，旋转图层会
    // 出现残影。
    // 局部逆变换，按列拆成五段 10 位有符号定点数；w 留空以匹配 std140。
    struct WarpTransform {
        int32_t columns[5][3][4]{};
    };

    struct WarpCorner {
        float x, y; // 目标窗口坐标（像素角点）
        // 源像素索引坐标（texel 中心在整数）的齐次值：(u*d, v*d, d)。
        float u, v, d;
    };
    // 采样方式（对应软件 Interpolation：Area 在 dispatchWarp 里退化成双线性）
    enum class WarpFilter { Nearest = 0, Linear = 1, Cubic = 2 };
    // 目标写入方式：Copy 写 RGBA、CopyRgb 只写 RGB（保留目标 alpha，对应
    // CopyColor），这两个是纯写入；PremulAlphaA 是 PerspectiveAlphaBlend_a /
    // AlphaBlend_a 的预乘 alpha 合成，着色器读目标快照后按软件的整数公式
    // （TVPMulColor 截断 + da' 修正 + 饱和加算）算完直接覆写四个通道，
    // 所以与软件逐字节相等，不走固定管线混合。
    // 非预乘的 AlphaBlend（软件 hda_translucent_op）仍在管理器侧整条回退。
    enum class WarpBlend {
        Copy = 0,
        CopyRgb = 1,
        PremulAlphaA = 2,
    };

    // 重采样的系数来源。Linear / Cubic 对应 krkr::imageops::MakeAxisFilter（与
    // Resize(Linear)/Resize(Cubic) 同一份生成代码）；AreaUpscale 对应软件
    // Resize(Area) 在"有方向放大"时退化的 ResizeFiltered Linear 分支
    // （FilterAxis，整数倍放大时权重退化成 (2048,0)，也就是看起来像最近邻）。
    // Nearest：软件 Resize(Nearest) 的 resizeNearest 映射
    // （inverse = 1/(dw/sw)，index = min(int(x*inverse), sw-1)），1 抽头 Q11。
    enum class ResampleMode { Linear, Cubic, AreaUpscale, Nearest };


    // 8bit 覆盖率（Gray）源纹理的合成算子，对应引擎的 ApplyColorMap 族与
    // RemoveOpacity（文字路径 LayerBitmapImpl::InternalBlendText）。
    enum class ColorMapOp {
        ApplyColorMap, // ApplyColorMap（HDA：保目标 alpha）
        ApplyColorMapD, // ApplyColorMap_d（用目标 alpha 查 sopa 表并改写
                        // alpha）
        ApplyColorMapA, // ApplyColorMap_a（加算 alpha 空间）
        RemoveOpacity // RemoveOpacity（按覆盖率削减目标 alpha）
    };

    // 单纹理"读目标 + 整数运算"算子（sdl3/shaders/gpu_filter.frag），
    // 对应 RenderManager.cpp 注册的同名方法。逐位复刻 tvpgl.cpp 的整数写法；
    // 定点表（TVPDivTable / TVPRecipTable256_16 / gamma 表）原样上传。
    // Copy9Patch 的几何（源/目标尺寸与由标记边框解析出的可拉伸区域）。
    struct Patch9Geometry {
        int SrcWidth = 0;
        int SrcHeight = 0;
        int DstWidth = 0;
        int DstHeight = 0;
        int ScaleLeft = 0;
        int ScaleTop = 0;
        int ScaleRight = 0;
        int ScaleBottom = 0;
    };

    enum class FilterOp {
        DoGrayScale, // DoGrayScale
        AdjustGamma, // AdjustGamma（tTVPGLGammaAdjustTempData 原表）
        AdjustGammaA, // AdjustGamma_a
        AlphaToAdditiveAlpha, // AlphaToAdditiveAlpha
        AdditiveAlphaToAlpha, // AdditiveAlphaToAlpha（TVPDivTable）
        RemoveConstOpacity, // RemoveConstOpacity（只改目标 alpha）
        // Gray(R8) 覆盖率目标上的 ConstColorAlphaBlend 族。R8 的唯一通道按
        // 覆盖率（alpha）解释：_c 保持覆盖率不变、_d 把覆盖率向 255 混合、
        // _a 按饱和加算合并两个 alpha。数值避开着色器内部的 BoxBlur 水平/垂直
        // 趟（6/7）。
        GrayConstColorAlphaBlend = 8,
        GrayConstColorAlphaBlendD = 9,
        GrayConstColorAlphaBlendA = 10,
        // Layer.light(brightness, contrast)：用 CPU 按精确 double 算式生成的
        // 256 项查表替换 RGB，保留 alpha（避免 GPU 浮点与 double 差 1）。
        LightContrast = 11
    };

    class Device;

    // GPU 纹理可按需分配 CPU 镜像。HybridTexture 直接在软件行与传输
    // 缓冲间复制像素；原生纹理的读写与显式下载仍可使用内部镜像。
    class Texture final : public iTVPTexture2D {
        friend class Device;
        friend class HybridTexture;

    public:
        // format 目前支持 RGBA（4 字节/像素）与 Gray（1
        // 字节/像素，文字覆盖率）。
        Texture(Device &device, int width, int height, const void *pixels,
                int pitch, bool opaque,
                TVPTextureFormat::e format = TVPTextureFormat::RGBA);
        ~Texture() override;

        [[nodiscard]] TVPTextureFormat::e GetFormat() const override {
            return Format;
        }
        const void *GetScanLineForRead(tjs_uint l) override;
        void *GetScanLineForWrite(tjs_uint l) override;
        [[nodiscard]] tjs_int GetPitch() const override {
            return Width * BytesPerPixel();
        }
        void Update(const void *pixel, TVPTextureFormat::e format, int pitch,
                    const tTVPRect &rc) override;
        uint32_t GetPoint(int x, int y) override;
        void SetPoint(int x, int y, uint32_t clr) override;
        bool IsStatic() override { return false; }
        bool IsOpaque() override { return Opaque; }
        krkr::render::TextureFrame GetPresentationFrame() override;

        // 把 CPU 镜像同步到 GPU；已同步时直接返回。失败返回 false。
        bool Upload();
        // 带来源标注的整层上传（t3 的归因用）。Upload() 等于 Upload(Draw)。
        bool Upload(UploadOrigin origin);
        // 只创建 GPU 纹理、不上传内容；内容由 GPU 侧操作填充。
        bool EnsureAllocated();
        // 把 GPU 内容读回 CPU 镜像，使 GetScanLineForRead 拿到最新像素。
        bool Download();
        // 无头帧消费，同步计入整帧读回。
        bool DownloadFrame();
        // 只把 rc 这块矩形从 GPU 副本读回 CPU 镜像（不做整张回读）。
        //
        // 双驻留纹理按脏矩形物化时用：只有被软件路径真正读到的那块需要落地。
        // 要求 GPU 副本已存在（否则返回 false，调用方退回整张回读）。
        bool DownloadRect(const tTVPRect &rc);
        bool DownloadRects(const tTVPRect *rects, size_t count);

        // 只把 rc 这块矩形写进 CPU 镜像，**不改 GpuValid**（供增量路径用）。
        // 与 Update() 的区别：Update() 认为"CPU 改了所有使用方"，会把 GPU 副本
        // 标脏；这里只想顺带更新镜像，GPU 副本由调用方紧接着按矩形增量上传。
        void UpdateMirror(const void *pixel, TVPTextureFormat::e format,
                          int pitch, const tTVPRect &rc);
        // 只把 rc 这块矩形从镜像上传到 GPU 副本（不做整张上传）。
        //
        // 给 HybridTexture::Update 的增量路径用：字形图集往页里插一个字块时，
        // 整页重传是净损失（1024x1024 R8 = 1MB/次），这里只传那几十个字节的
        // 行。镜像必须**已经**被 UpdateMirror 更新过（否则传上去的是旧内容）。
        // 要求 GPU 副本已存在且内容有效（否则返回 false，调用方退回整张上传）。
        bool UploadRect(const tTVPRect &rc);
        // 资源供给的增量上传入批（t3）：直接从输入行拷进本帧共享的 staging
        // buffer，真正的 GPU 拷贝由 FlushPendingUploads() 一次提交完成。
        // 返回 false 表示不能入批（没有 GPU 副本/尺寸非法），调用方退回同步
        // 的 UploadRect()。
        bool QueueSupplyUploadRect(const tTVPRect &rc, const void *pixels,
                                   int pitch);
        // 仅有效 GPU 副本能入队。提交时不能覆盖入队后 CPU 写入导致的失效。
        void CommitBatchedUpload() { ++Uploads; }
        // 批量提交失败时由 flush 调用：不能让上层误以为已经同步。
        void FailBatchedUpload() { GpuValid = false; }
        // 设备句柄（回读批计算 transfer 尺寸/落盘顺序用）。非内联：Device
        // 在这个头里只有前置声明。
        void *DeviceHandle() const;
        // GPU 内容已被绘制修改：CPU 镜像失效，下次读取前必须 Download。
        void MarkGpuModified() {
            GpuValid = true;
            CpuValid = false;
        }
        void *GpuHandle() const { return GpuTexture; }
        bool SupportsStorageReadWrite() const { return AlphaStorage; }
        // 真正发生过的整张上传次数（单测用来断言"回读不再触发上传"）。
        [[nodiscard]] int UploadCount() const { return Uploads; }
        // GPU-only 纹理默认不分配 CPU 镜像（Pixels 为空）；只有确实发生
        // CPU 读写/整帧下载时才惰性分配。
        [[nodiscard]] bool HasCpuMirror() const { return !Pixels.empty(); }
        // t23/F5：GPU 副本存在且内容有效（上传/批量提交成功）。批量供给上传失败
        // 后 GpuValid 被清掉，上层（HybridTexture::EnsureGpu 早退 / GpuCurrent
        // / GpuPresentationHandle）必须据此触发整层重传，不能把陈旧内容当最新。
        [[nodiscard]] bool GpuUploadValid() const {
            return GpuTexture != nullptr && GpuValid;
        }

    private:
        [[nodiscard]] int BytesPerPixel() const {
            return Format == TVPTextureFormat::Gray ? 1 : 4;
        }
        [[nodiscard]] SDL_GPUTextureFormat GpuFormat() const {
            return Format == TVPTextureFormat::Gray
                ? SDL_GPU_TEXTUREFORMAT_R8_UNORM
                : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        }
        void MarkCpuModified() {
            GpuValid = false;
            CpuValid = true;
        }
        void EnsurePixels();
        // 传入软件纹理时直接使用其行接口，避免再维护一份整图镜像。
        bool UploadRows(const tTVPRect &rc, iTVPTexture2D *software);
        bool DownloadRows(const tTVPRect *rects, size_t count,
                          iTVPTexture2D *software);

        Device *Owner;
        std::vector<uint8_t> Pixels;
        bool Opaque;
        TVPTextureFormat::e Format;
        void *GpuTexture = nullptr;
        bool AlphaStorage = false; // 与 GPU 句柄一起交换
        void *UploadBuffer = nullptr;
        bool GpuValid = false;
        bool CpuValid = true;
        int Uploads = 0;
        // UploadBuffer 当前容量（字节）：UploadRect 按需增长，避免每次新分配。
        Uint32 uploadBufferBytes = 0;
    };

    // 一组待同步矩形（半开区间 [left,right) x [top,bottom)，纹理坐标）。
    //
    // 双驻留纹理的脏区域不是"一个大矩形"，而是"几块分散的矩形"：软件回退的
    // 一次落笔常常只碰图层的一小块（一行字、一个图标、局部贴图），把它们并成
    // 一个包围盒会让子矩形上传退化成整层。这里存矩形列表，数量有硬上限
    // （kMaxRects）：超过就把整组并成包围盒——并集只会变大、不会漏，最坏退化
    // 回整层语义。Add 与 Remove **都是超集安全的**：Remove 会把被切开的矩形
    // 留在列表里（已同步的区域可能被重复搬运，但绝不会漏同步）。
    class RectRegion {
    public:
        static constexpr size_t kMaxRects = 8;

        // 加一块矩形（调用方负责裁剪；空/倒置矩形忽略）。
        void Add(int left, int top, int right, int bottom);
        void Add(const tTVPRect &rc) {
            Add(static_cast<int>(rc.left), static_cast<int>(rc.top),
                static_cast<int>(rc.right), static_cast<int>(rc.bottom));
        }
        // 从待同步区域里去掉一块（这块刚刚同步过）。
        void Remove(const tTVPRect &rc);
        void Clear() { rects.clear(); }
        [[nodiscard]] bool Empty() const { return rects.empty(); }
        [[nodiscard]] size_t Size() const { return rects.size(); }
        const std::vector<tTVPRect> &Rects() const { return rects; }
        // 是否与 rc 有交集。
        [[nodiscard]] bool Intersects(const tTVPRect &rc) const;
        // 整组的包围盒；空时返回 false。
        [[nodiscard]] bool Bounds(tTVPRect &out) const;

    private:
        // 超过 kMaxRects 就把整组并成一个包围盒。
        void MergeToBounds();
        std::vector<tTVPRect> rects;
    };

    // 双驻留纹理：cpuNewer 记录软件行中需要上传的矩形，gpuNewer
    // 记录 GPU 上需要按需读回的矩形。整层上传成功或 GPU 绘制后可以
    // 释放独占的软件像素，访问时再分配。覆盖写入不需要回读旧像素。
    class HybridTexture final : public iTVPTexture2D {
    public:
        HybridTexture(Device &device, iTVPTexture2D *software);
        ~HybridTexture() override;

        [[nodiscard]] TVPTextureFormat::e GetFormat() const override {
            return Software->GetFormat();
        }
        const void *GetScanLineForRead(tjs_uint l) override;
        void *GetScanLineForWrite(tjs_uint l) override;
        [[nodiscard]] tjs_int GetPitch() const override {
            return Software->GetPitch();
        }
        void Update(const void *pixel, TVPTextureFormat::e format, int pitch,
                    const tTVPRect &rc) override;
        // 插件绕过渲染管理器直接写扫描线之后调用：把权威标记回 CPU（GPU 副本
        // 作废，下次使用整层重传）。缓存失效（窗口合成、图集等）由调用方负责。
        void NotifyCpuDirectWrite() { MarkCpuModified(); }
        uint32_t GetPoint(int x, int y) override {
            render::TransferSourceScope scope(
                render::TransferSource::CpuPixelAccess, true);
            // 命中测试只读一个像素，不为已知的整层清屏值重建镜像或等待栅栏。
            if(clearColor && writeDepth == 0 && x >= 0 && y >= 0 && x < Width &&
               y < Height)
                return *clearColor;
            EnsureCpuRect(tTVPRect(x, y, x + 1, y + 1));
            return Software->GetPoint(x, y);
        }
        void SetPoint(int x, int y, uint32_t clr) override {
            render::TransferSourceScope scope(
                render::TransferSource::CpuPixelAccess, true);
            RequirePixels();
            if(cpuMissing) {
                if(Software->AllocCpuPixels()) {
                    SetCpuMissing(false);
                    gpuNewer.Add(0, 0, static_cast<int>(Width),
                                 static_cast<int>(Height));
                }
            }
            MarkCpuModifiedRect(tTVPRect(x, y, x + 1, y + 1));
            Software->SetPoint(x, y, clr);
        }
        bool IsStatic() override { return Software->IsStatic(); }
        bool IsOpaque() override { return Software->IsOpaque(); }
        krkr::render::TextureFrame GetPresentationFrame() override;
        // 需要 CPU 像素的消费者（无头宿主、截图）用它拿软件帧。
        krkr::render::TextureFrame GetSoftwarePresentationFrame() override {
            render::TransferSourceScope scope(
                render::TransferSource::FrameCapture, true);
            EnsureCpu();
            return Software->GetPresentationFrame();
        }
        bool GpuPresentationHandle(void *&texture) const;
        bool GetScale(float &x, float &y) override {
            return Software->GetScale(x, y);
        }
        [[nodiscard]] tjs_uint GetInternalWidth() const override {
            return Software->GetInternalWidth();
        }
        [[nodiscard]] tjs_uint GetInternalHeight() const override {
            return Software->GetInternalHeight();
        }

        // 从软件副本上传到 GPU。支持 RGBA 与 Gray（R8）；其他格式返回 false，
        // 调用方应当退回软件路径。只上传待上传的脏矩形（没有 GPU 副本时整层）。
        bool EnsureGpu();
        // 延迟内容由生成方持有输入。可直接在窗口遍历时合成，其他消费者
        // 先取得完整像素。回调只负责底层 Texture，外层同步由这里统一维护。
        enum class CompositeOp { Alpha, AlphaOnAlpha, Copy };
        struct DeferredContent {
            virtual ~DeferredContent() = default;
            virtual bool Materialize(Device &device, Texture &dst) = 0;
            virtual bool Composite(Device &device, HybridTexture &target,
                                   const tTVPRect &dst, const tTVPRect &src,
                                   int opacity, CompositeOp op) = 0;
        };
        bool HasDeferredContent() const { return deferred != nullptr; }
        bool CpuWriteActive() const { return writeDepth != 0; }
        // 用于插件整层覆盖。只有在成功录制后才能用 ReplaceContent 发布。
        Texture *PrepareReplacement() {
            return !writeDepth && IsIndependent() && !IsStatic() &&
                    AllocateStorage()
                ? GpuTexture.get()
                : nullptr;
        }
        template <typename T>
        T *ReplaceContent() {
            if(writeDepth || !IsIndependent() || IsStatic())
                return nullptr;
            auto *content = dynamic_cast<T *>(deferred.get());
            if(!content) {
                auto replacement = std::make_unique<T>();
                content = replacement.get();
                deferred = std::move(replacement);
            }
            MarkGpuModified();
            return content;
        }
        bool TryCompositeDeferred(HybridTexture *target, const tTVPRect &dst,
                                  const tTVPRect &src, int opacity,
                                  CompositeOp op);
        bool PrepareForSampling() override { return EnsureGpu(); }
        // 只分配 GPU 纹理（不上传镜像），用于 GPU 侧拷贝的目标。
        bool EnsureGpuAllocated();
        bool FillWhole(uint32_t color);
        // 仅 GPU 已持有完整最新内容时，冻结独立帧供稍后读取。
        bool SnapshotFrame(std::unique_ptr<Texture> &snapshot);
        // 把 GPU 内容回写到软件副本，之后 CPU 侧读到的是绘制结果。
        // 只回读 gpuNewer 里的矩形，不动 cpuNewer：回读一次不会再触发上传。
        bool SyncToSoftware();
        // GPU 内容已被绘制修改（整张），软件副本失效。
        void MarkGpuModified() {
            MarkGpuModifiedRect(tTVPRect(0, 0, static_cast<tjs_int>(Width),
                                         static_cast<tjs_int>(Height)));
            if(gpuAuthority)
                DropCpuPixels();
        }
        // GPU 内容已被绘制修改（只这块矩形）：下次 CPU 访问只回读这块。
        void MarkGpuModifiedRect(const tTVPRect &rc);
        // 软件副本被写（只这块矩形）：下次 EnsureGpu 只上传这块。
        // 会同时把这块从待回读区域里去掉（CPU 内容已经覆盖了 GPU 的旧值）。
        void MarkCpuModifiedRect(const tTVPRect &rc);
        // 软件回退落笔的括号。Begin 只物化"这次落笔会读/写的矩形"（不再整层
        // 回读），End 把真正取过写扫描线的矩形标脏（不再整层标脏）。
        // 成对调用，可嵌套（目标同时是源时会套两层）。
        //
        // materialize=false 只给"纯覆写目标的落笔"（bmCopy 的 Copy 是裸
        // memcpy，从不读目标）：目标那块旧内容会被整块覆盖，回读它纯属浪费。
        // 现在仍会保证 CPU 镜像已分配（否则写指针是空的），只是不下载内容。
        void BeginCpuWrite(const tTVPRect &rc, bool materialize = true);
        void EndCpuWrite();
        void *BeginCpuWriteBase(const tTVPRect &rc,
                                bool materialize = true) override;
        void EndCpuWriteBase() override;
        void MaterializeCpuReadRect(const tTVPRect &rc) override;
        const void *CpuReadBase() override;
        // 只物化 rc 这块矩形（GPU→CPU），其他待回读区域保持不动。
        void EnsureCpuRect(const tTVPRect &rc);
        // GPU 权威托管：GPU 副本最新期间允许释放 CPU 镜像，需要 CPU 像素时
        // 再按矩形物化（下载）。默认关闭，由合成器按 GPU 合成开关打开。
        void SetGpuAuthority(bool enable) { gpuAuthority = enable; }
        bool DropCpuPixels() override;
        bool AllocCpuPixels() override;
        [[nodiscard]] Texture *Gpu() const {
            return deferred ? nullptr : GpuTexture.get();
        }
        [[nodiscard]] Device *OwnerDevice() const { return Owner; }
        // 诊断与单测：待上传 / 待回读的矩形（纹理坐标，半开）。
        [[nodiscard]] std::vector<tTVPRect> PendingUploads() const {
            return cpuNewer.Rects();
        }
        [[nodiscard]] std::vector<tTVPRect> PendingReadbacks() const {
            return gpuNewer.Rects();
        }
        // 诊断与单测：CPU 镜像是否已被释放（GPU 权威托管下）。
        [[nodiscard]] bool CpuMirrorDropped() const { return cpuMissing; }
        // GPU 副本是否已经是最新的（不需要上传）。t23/F5：还必须要求 GPU 副本
        // 内容有效——批量供给上传失败（GpuValid=false）后这里必须为 false。
        [[nodiscard]] bool GpuCurrent() const {
            return !deferred && GpuTexture != nullptr &&
                GpuTexture->GpuUploadValid() && cpuNewer.Empty();
        }

    private:
        // GPU 绘制后不立即回读：第一次真正访问 CPU 像素时才物化（按矩形）。
        void EnsureCpu();
        void MarkCpuModified() {
            MarkCpuModifiedRect(tTVPRect(0, 0, static_cast<tjs_int>(Width),
                                         static_cast<tjs_int>(Height)));
        }
        // 把 rc 这块矩形从 GPU 读回软件副本；成功返回 true。
        bool SyncRects(const tTVPRect *rects, size_t count);
        // 把 rc 这块矩形从软件副本上传到 GPU 副本（不做整层上传）。
        bool UploadRectFromSoftware(const tTVPRect &rc);
        // 把 rc 按纹理范围裁剪成半开矩形；空返回 false。
        [[nodiscard]] bool ClipToTexture(const tTVPRect &rc,
                                         tTVPRect &out) const;
        [[nodiscard]] int BytesPerPixel() const {
            return GetFormat() == TVPTextureFormat::Gray ? 1 : 4;
        }
        // P1 内存统计：软件镜像只在 cpuMissing=false 时计入 CPU 镜像字节。
        [[nodiscard]] long long CpuMirrorBytes() const {
            return static_cast<long long>(Width) *
                static_cast<long long>(Height) *
                static_cast<long long>(BytesPerPixel());
        }
        void NoteCpuMirror(bool present) const {
            krkr::render_metrics::AdjustCpuMirrorBytes(
                present ? CpuMirrorBytes() : -CpuMirrorBytes());
        }
        void SetCpuMissing(bool missing) {
            if(cpuMissing == missing)
                return;
            cpuMissing = missing;
            NoteCpuMirror(!missing);
        }

        Device *Owner;
        iTVPTexture2D *Software;
        std::unique_ptr<Texture> GpuTexture;
        std::unique_ptr<DeferredContent> deferred;
        bool MaterializeDeferred();
        void RequirePixels();
        bool AllocateStorage();
        // 只由成功的 FillWhole 建立；任意后续局部写也使整层推断失效。
        std::optional<uint32_t> clearColor;
        // 待上传（软件副本更新）与待回读（GPU 副本更新）的矩形，互斥。
        RectRegion cpuNewer;
        RectRegion gpuNewer;
        bool gpuAuthority = false;
        // 软件镜像已按权威策略释放：下次 CPU 访问要重新分配并物化。
        bool cpuMissing = false;
        // 软件回退落笔的括号状态：writeDepth>0 期间不逐行物化/标脏，改由
        // Begin/End 用矩形一次性处理。writeTouched 表示这次落笔真的取过写
        // 扫描线（没取过就什么也没画，不该标脏）。
        int writeDepth = 0;
        bool writeTouched = false;
        // 落笔取过写扫描线但行超出括号矩形：说明矩形边界不可信，退回整层。
        bool writeOutOfRect = false;
        RectRegion bracketRects;
        // 这批 cpuNewer 是哪些族改脏的（t28 的重传归因）：位图而不是逐矩形，
        // 因为上传可能把几块合成一次搬；多族混合时按 Unknown 记。
        uint8_t cpuNewerFamilies = 0;
    };

    // 呈现目标。swapchain 的纹理格式随平台而异（Metal 上 SDR 是 B8G8R8A8），
    // 图形管线必须按目标的真实格式创建，否则 Metal 拒绝把绘制提交到该目标。
    struct PresentTarget {
        void *texture = nullptr; // SDL_GPUTexture*，可以是 swapchain 纹理
        unsigned format = 0; // SDL_GPUTextureFormat
    };

    // 目标上的一块矩形（像素，左上原点）。dst 是缩放后的绘制区域，clip 是
    // 允许绘制到的范围（引擎图层在窗口里的区域）。
    struct PresentRect {
        int x = 0, y = 0, w = 0, h = 0;
    };

    // 采样方式。主画面与视频叠加层用线性（窗口缩放对应原版默认开启的
    // 线性过滤），虚拟光标与 FPS 叠加层用最近邻。
    enum class PresentFilter { Nearest, Linear };

    // 插件自行创建管线、纹理并录制 SDL 命令。设备只协调提交顺序和寿命。
    // BeginCommands 到 FinishCommands/AbortCommands 之间不得再次进入引擎绘制
    // 或上传。切换目标、读回、提交、销毁目标前都会要求上一个使用者结束通道。
    class DeviceClient {
        friend class Device;
        uint64_t lastUse = 0;

    public:
        virtual ~DeviceClient() = default;
        virtual void EndPass() noexcept = 0;
        virtual bool References(SDL_GPUTexture *) const noexcept {
            return false;
        }

    protected:
        SDL_GPUCommandBuffer *
        BeginCommands(SDL_GPUDevice *dev, SDL_GPUTexture *target, bool resume);
        // 只有连续直绘才请求放宽本作用域内的命令数，单笔遮罩和常规
        // 引擎网格仍使用普通提交边界。
        bool FinishCommands(SDL_GPUCommandBuffer *cmd, bool bulk = false);
        void AbortCommands(SDL_GPUCommandBuffer *cmd);
    };

    class Device {
        friend class Texture;
        friend class HybridTexture;

    public:
        Device() = default;
        ~Device();
        Device(const Device &) = delete;
        Device &operator=(const Device &) = delete;

        // 创建成功后 DriverName() 返回 "metal" / "vulkan" / "direct3d12"。
        bool Create();
        void Reset();

        [[nodiscard]] bool Valid() const { return device != nullptr; }
        [[nodiscard]] const char *DriverName() const;
        [[nodiscard]] std::string LastError() const { return lastError; }

        // 本设备可用的深度/模板附件格式。Apple Silicon 的 Metal 不支持
        // Depth24Unorm_Stencil8：SDL 3.4.8 把 D24_UNORM_S8_UINT 映射成
        // MTLPixelFormatDepth24Unorm_Stencil8(255)，创建纹理时直接触发
        // Metal 断言中止（Apple M3 实测），所以 Metal 走 D32_FLOAT_S8_UINT
        // （同上映射到受支持的 Depth32Float_Stencil8）。纹理创建与管线声明
        // 必须用同一份返回值，格式不一致会被 SDL_GPU 拒绝。
        [[nodiscard]] SDL_GPUTextureFormat DepthStencilFormat() const;

        // 离屏渲染自检：画一张纯色三角形并读回，覆盖设备、着色器、管线、
        // 渲染通道与读回链路。rgba 按 RGBA8 顺序、行紧密排列。
        bool SelfTest(unsigned width, unsigned height,
                      std::vector<uint8_t> &rgba);

        // 把纹理整张画到同尺寸离屏目标并读回，覆盖上传、采样与读回。
        bool RenderTexture(Texture &texture, std::vector<uint8_t> &rgba);

        // 把 src 以普通 alpha 混合叠到 dst 上。用于需要混合的合成操作。
        bool Blit(Texture &dst, Texture &src);

        // 覆写式拷贝：不做混合，src 的 RGBA 直接替换 dst 的同位置像素。
        // 对应引擎里 bmCopy 的 Copy 方法（软件实现是裸 memcpy）。
        bool CopyPixels(Texture &dst, Texture &src);
        // 写时复制专用，目标为新分配的纹理，仅保留左上角重叠部分。
        bool CopyOverlap(Texture &dst, Texture &src);

        // 只覆写 RGB、保留目标 alpha。对应 bmCopy 的 CopyColor 方法
        // （软件实现是 dest = (dest & 0xFF000000) | (src & 0x00FFFFFF)）。
        bool CopyRgb(Texture &dst, Texture &src);

        // 部分矩形拷贝：把 src 的 (sx,sy,sw,sh) 1:1 画到 dst 的
        // (dx,dy,dw,dh)。不做缩放，尺寸必须相等。writeAlpha 为 false 时只写
        // RGB、保留目标 alpha（对应 CopyColor）。
        // flipX/flipY 表示源矩形在对应轴上反向（引擎用倒置的 rect 表达
        // 左右/上下翻转）。
        // blend 为 true 时按源 alpha 做普通混合（对应 TVPAlphaBlend）；
        // 此时 writeAlpha 通常为 false，因为软件实现不改目标 alpha。
        // 同时采样源与目标的混合：先把 dst 拷到临时纹理，再在着色器里
        // 逐像素按软件实现（blend_functor_c.h）的整数公式组合结果写回 dst。
        // opacity 是渲染方法的 "opacity" 参数，软件侧 opa==255 时走不带 _o
        // 的函数，否则走 _o；这里用同一分支规则，因此必须原样传入。
        // over 非空时用它代替目标快照充当"目标操作数"（软件侧 SD 系列拿两个
        // 纹理：textures[0]=src1、textures[1]=dst，输出只由这两个决定，与目标
        // 纹理原有内容无关）。over 必须与 dst 同尺寸；SD 系列 over/src2 与 dst
        // 纹理尺寸不同时用 BlendWithOverRect（t27）。
        //
        // G7b 前置的两个可选参数（只在混合前生效，不改变任何混合算子本身）：
        //   sourceColor 非 0 时把采样到的源像素按它缩放：RGB×color.rgb、
        //     alpha×color.a，逐通道 >>8（与 tvpgl.h 的 mul_color 同口径）。
        //     0 表示"不缩放"——不进入乘法分支，绝不用 0xFFFFFFFF 之类的
        //     identity 近似，避免多一次乘法引入舍入差。
        //   alphaThreshold >= 0 时，缩放后的源 alpha ≤ 该阈值的像素整像素丢弃
        //     （目标保持原值），对应插件 *_AlphaTest 变体的语义。
        bool BlendWithDst(Texture &dst, Texture &src, DstBlendOp op,
                          int opacity = 255, uint32_t color = 0,
                          Texture *over = nullptr,
                          const BlendRegion &region = BlendRegion(),
                          uint32_t sourceColor = 0, int alphaThreshold = -1);

        // SD 混合（t27）：src1 按 region.srcX/srcY/srcW/srcH 取源、over（软件
        // textures[1]=src2）按 (overX, overY, w, h) 取源，输出写 dst 的
        // region。 矩形必须等尺寸（w×h =
        // region.w×region.h，不缩放/不翻转，与软件 TransBlt::DoRender
        // 一致）；over 纹理可以与 dst 不同尺寸。
        bool BlendWithOverRect(Texture &dst, Texture &src, DstBlendOp op,
                               int opacity, uint32_t color, Texture &over,
                               int overX, int overY, const BlendRegion &region,
                               uint32_t sourceColor = 0,
                               int alphaThreshold = -1);

        // 纯色目标 alpha 修正：只在 dst 的 (x,y,w,h) 矩形内做双采样运算，
        // 不采样源纹理（ConstColorAlphaBlend 系列）。
        bool FillWithDstBlend(Texture &dst, int x, int y, int w, int h,
                              DstBlendOp op, uint32_t color, int opacity);

        // AlphaBlend_d：按目标 alpha 修正混合强度，并写回新的目标 alpha。
        // 软件侧是单趟（sopa 表 + alpha 表），opacity 先按 (srcA*opa)>>8 乘进
        // 源 alpha；这里同样一趟整数运算写完。
        bool BlendAlphaD(Texture &dst, Texture &src, int opacity = 255,
                         const BlendRegion &region = BlendRegion());

        // 把源纹理缩放到目标纹理的一个矩形并提交。自行提交并等待完成，
        // pipeline/sampler 不能在命令缓冲执行前释放。targetTexture 是
        // SDL_GPUTexture*（可以是 swapchain 纹理）。
        bool PresentScaled(Texture &src, void *targetTexture, int dstX,
                           int dstY, int dstW, int dstH);

        // 宿主呈现用：把已上传的裸纹理句柄画进目标，使用按目标格式缓存的
        // pipeline 与 sampler，因此可以在调用方的命令缓冲里直接使用（swapchain
        // 必须先 acquire 再提交）。dst 为目标矩形，clip 为允许绘制到的范围；
        // blend 为真时按源 alpha 混合（虚拟光标这类带透明边缘的叠加层）。
        // 资源随 Device 存活，Reset() 等 GPU 空闲后才释放。
        bool PresentInto(void *commandBuffer, void *sourceTexture,
                         const PresentTarget &target, const PresentRect &dst,
                         const PresentRect &clip,
                         PresentFilter filter = PresentFilter::Nearest,
                         bool blend = false);

        // 在调用方已经开启的 render pass 里画一个呈现 quad，不自行开始或
        // 结束 pass。target 提供目标格式，管线仍按 (format, blend) 缓存；
        // PresentInto 是它加一对 Begin/EndGPURenderPass 的兼容包装。
        bool PresentIntoPass(void *renderPass, void *sourceTexture,
                             const PresentTarget &target,
                             const PresentRect &dst, const PresentRect &clip,
                             PresentFilter filter = PresentFilter::Nearest,
                             bool blend = false);

        // 等价于 PresentInto(..., RGBA8, Linear, 不混合)：离屏 RGBA8 目标
        // （截帧）的快捷入口，采样方式与窗口主画面一致。
        bool PresentHandleInto(void *commandBuffer, void *sourceTexture,
                               void *targetTexture, int dstX, int dstY,
                               int dstW, int dstH);

        enum class SuperResolutionMode {
            Fsr1,
            Lanczos,
        };

        // 在主画面呈现前执行一次离屏超分。source/scratch/output 都是 RGBA8
        // 纹理句柄；FSR1 使用 scratch 做 EASU 中间结果，Lanczos 使用它做
        // 水平趟，最终结果写入 output（尺寸 dstW x dstH）。所有 pass 录制在
        // 调用方的 command buffer 中，不自行提交。
        bool SuperResolution(void *commandBuffer, void *sourceTexture, int srcW,
                             int srcH, void *scratchTexture,
                             void *outputTexture, int dstW, int dstH,
                             SuperResolutionMode mode, float sharpness);

        // 在调用方 command buffer 中把相邻两帧视频补间到 phase 时刻并写入
        // dstTexture。flow 为真时先用 motionTexture（RGBA8，宽高为
        // ceil(w/16) x ceil(h/16)）估计运动场，再做运动补偿混合。
        bool FrameInterpolation(void *commandBuffer, void *prevTexture,
                                void *nextTexture, void *dstTexture,
                                void *motionTexture, int width, int height,
                                float phase, bool flow);

        // 用 8bit 覆盖率纹理（mask）在 dst 的矩形内做文字合成。color 是
        // ApplyColorMap 族的颜色（0xAARRGGBB），opacity 是方法参数。
        // 两张 256x256 定点表由 Device 常驻上传成 R8 纹理，着色器只查表不重算。
        bool ColorMap(Texture &dst, Texture &mask, ColorMapOp op,
                      uint32_t color, int opacity, const BlendRegion &region);

        // 通用转场（UnivTransBlend 的 lerp 路径）在 GPU 上复刻
        // TVPUnivTransBlend_c：src1/src2 只读、规则掩码是 8bit，目标是纯写
        // （不需要目标快照）。四个矩形同尺寸，各自的左上角单独给出。
        // blendTable 是软件方法类里那张 BlendTable 的 256 个 8 位值：由软件
        // 同一个 TVPInitUnivTransBlendTable 生成，这里原样上传成 R8 256x1，
        // 不在着色器里重算（软件只在写 phase 时重算，写 vague 不重算）。
        // variant：0 = UnivTransBlend（_c，alpha 位按掩码丢弃）、1 = _d（sopa
        // 表求强度 + alpha 位插值）、2 = _a（TVPBlendARGB 四通道 lerp）。
        // switchPath 为真时走 vague < 512 的阈值分支：rule >= src1lv 直接取
        // src1、rule < src2lv 直接取 src2，过渡带里才查表。
        bool UnivTransBlend(Texture &dst, Texture &src1, Texture &src2,
                            Texture &rule, const tjs_uint8 *blendTable,
                            int variant, bool switchPath, int src1lv,
                            int src2lv, int dx, int dy, int s1x, int s1y,
                            int s2x, int s2y, int rx, int ry, int w, int h);

        // sampleX/Y/W/H 是源采样空间的整数边界：软件会把源裁到四边形外接矩形
        // （OperateTriangles 的 isSrcRect 分支）或直接用整张纹理
        // （OperatePerspective），裁掉的部分采样为 0。
        // blend == PremulAlphaA 时目标会对 clip 矩形拍一份快照（着色器不能边
        // 采样边写同一张纹理），opacity 是渲染方法的 opacity 参数（软件先在
        // 源 alpha 上按 (sa*opa)>>8 缩放再预乘）。
        bool WarpQuad(Texture &dst, Texture &src, WarpFilter filter,
                      WarpBlend blend, int clipX, int clipY, int clipW,
                      int clipH, const WarpCorner corners[4],
                      const WarpTransform &transform, int sampleX, int sampleY,
                      int sampleW, int sampleH, int opacity = 255,
                      bool finalTarget = true);

        // sdl3 DrawMesh-equivalent textured triangle-list copy for a
        // tessellated mesh grid (dst-local pixel coordinates + source texture
        // pixels).
        bool WarpMeshCopy(Texture &dst, Texture &src, const tTVPRect &dstClip,
                          const tTVPRect &srcRect, const tTVPPointD *points,
                          int divX, int divY, bool linear,
                          std::optional<uint32_t> clearColor = {});

        // 两张 256x256 定点表按需常驻上传（R8）。混合与文字两条路径都要采样，
        // 失败返回 false（调用方拒绝并记账，不能静默用错表）。
        bool EnsureLookupTables();

        // 单纹理整数算子（gpu_filter.frag）：读取 dst 的矩形快照，按 op 逐像素
        // 运算后写回 dst 的 (x,y,w,h)。gammaTables 是 tTVPGLGammaAdjustTempData
        // 的 3x256 字节（B、G、R 顺序），按原表上传（AdjustGamma* 用，其他算子
        // 可传 nullptr）。strength 是 RemoveConstOpacity 的 255-opacity。
        // 不做缩放、不做翻转；失败返回 false，调用方拒绝并记账。
        bool Filter(Texture &dst, FilterOp op, int x, int y, int w, int h,
                    const uint8_t *gammaTables = nullptr, int strength = 0);

        // BoxBlur / BoxBlurAlpha：可分离两趟。把 src 的 (sx,sy,sw,sh) 按核
        // kw x kh（面积 > 1）盒式模糊后写到 dst 的 (dx,dy,sw,sh)。边界按软件
        // ImageOps::BoxBlur 的 reflect 规则取像素；除法规则（area<=256 定点、
        // 否则四舍六入五取偶）与软件逐位一致。失败返回 false。
        bool BoxBlur(Texture &dst, Texture &src, int sx, int sy, int sw, int sh,
                     int dx, int dy, int kw, int kh);

        // 9-patch：按 geometry 把 src 的九块区域拉伸/拷贝到 dst。水平拉伸按
        // TVPInterpStretchCopy、纵向中间区按 TVPResampleImage(stSemiFastLinear)
        // 逐位复刻原 CPU 实现；全部在 GPU 上完成。失败返回 false。
        bool Patch9(Texture &dst, Texture &src, const Patch9Geometry &geometry);

        // Layer.gaussianBlur(radius, sigma)：可分离两趟 float 卷积，逐通道按
        // CPU 实现的循环顺序累加并截断/钳制；weights 是 2*radius+1 个归一化
        // 系数（CPU 侧生成）。
        bool GaussianBlur(Texture &dst, int radius, const float *weights);

        // motionplayer/emoteplayer 遮罩 alpha 合成：只改 dst 的 alpha，公式
        // 逐条复刻原 CPU 实现（itemFlags 1/2/5/6 + threshold/stencil
        // 两种模式）。
        bool MaskAlpha(Texture &dst, Texture &src, int dstX, int dstY, int srcX,
                       int srcY, int width, int height, int threshold,
                       int flags, int stencilType);

        // Filter/BoxBlur 用到的常驻表（按需上传；失败返回 nullptr）。
        const Texture *DivTable();
        const Texture *RecipTable();

        // 供混合路径内部使用的快照暂存纹理：按尺寸只增不减地复用，避免每次
        // 双采样绘制都新建一张（整层时约 3.7MB）。池跟着 Device 走，设备销毁时
        // 由 SDL_DestroyGPUDevice 一并回收（Texture 析构看到 Handle()
        // 为空即跳过）。
        Texture *
        SnapshotScratch(int w, int h,
                        TVPTextureFormat::e format = TVPTextureFormat::RGBA);
        // 快照池是否还持有纹理。Reset() 之后必须为 false——旧的设备纹理不能
        // 留到下一次 Create()，否则会拿悬垂句柄去拷贝（见 R2）。
        bool HasSnapshotScratch() const {
            return snapshotScratch != nullptr || snapshotScratchGray != nullptr;
        }

        // 常驻查表纹理（256x256 R8，来自 tvpgl.cpp 的 TVPOpacityOnOpacityTable
        // / TVPNegativeMulTable）。单测要逐值比对，所以给只读访问。
        const Texture *OpacityOnOpacityTable();
        const Texture *NegativeMulTable();
        // 两张常驻查表纹理**被创建**的累计次数（每张各一次，正常为 2；Reset 后
        // 从 0
        // 重新计）。单测用它断言"只建一次"：反复取表、跑查表算子都不会再建。
        int LookupTableAllocCount() const { return lookupTableAllocs; }

        // ---- G7b：模板（D24S8，Metal 用 D32S8）与当前渲染目标 ----
        //
        // BeginStencil 分配/复用一块与 (width,height) 同尺寸的模板附件（格式见
        // DepthStencilFormat()）并
        // 清 0（一次 depth-only 的 render
        // pass：load_op=CLEAR、clear_stencil=0）； 返回 false
        // 表示这台设备拿不到模板附件，调用方必须放弃带模板的 GPU
        // 路径——绝不能画出未被遮罩的像素。
        bool BeginStencil(int width, int height);
        void EndStencil();
        // compare 与 SDL_GPUCompareOp 数值对齐（0=禁用、1=ALWAYS、8=LEQUAL）；
        // ref / writeMask 是 8 位（与插件的 glStencilFunc/glStencilMask
        // 同口径）。 模板动作固定映射 GL 的 (KEEP, REPLACE,
        // REPLACE)：测试失败保持，通过或 深度失败都写入
        // ref——与迁移设计稿的"通过/深度失败写 ref"一致。
        void SetStencilState(int compare, int ref, int writeMask);
        // 模板附件是否处于"已 Begin 未 End"状态（绘制通道据此决定是否绑定）。
        bool StencilActive() const { return stencilActive; }
        // 当前参考值：绘制前用 SDL_SetGPUStencilReference 单独设置，不进管线
        // 缓存键（迁移设计稿的决策）。
        int CurrentStencilRef() const { return stencilRef; }
        // 模板附件被创建（分配）的次数；按尺寸复用时应远小于 BeginStencil
        // 次数。
        int StencilAttachmentAllocCount() const { return stencilAllocs; }
        // 本设备上"深度/模板附件是否真的生效"的一次性自检结果。
        //
        // 为什么要自检：SDL 3.4.x + Vulkan 实测存在"管线里 enable_stencil_test
        // / depthTest 全对、渲染通道也绑了 D24S8，但 compare=NEVER 与
        // depthCompare=NEVER 都照样画"的惰性行为（见 glyph-atlas note
        // 的实测）。 这种情况下把 HasStencil() 报成 true
        // 会让插件走模板路径画出**未被遮罩** 的像素，比没有模板更糟。自检做一次
        // 2x2 的探针绘制并缓存结果。
        bool StencilCapable();
        // 当前模板附件（SDL_GPUTexture*），未激活返回 nullptr。
        void *StencilTarget() const {
            return stencilActive ? stencilTexture : nullptr;
        }
        // 把当前模板状态写进管线（没有模板时不改 pipe）。返回"这一笔要不要绑定
        // 模板附件"。
        bool ApplyStencilState(SDL_GPUGraphicsPipelineCreateInfo &pipe) const;
        // 绘制通道的前置校验：模板激活时目标必须不超过附件尺寸，否则 Vulkan
        // 会直接报错。不符返回 false 并置 lastError（调用方拒绝并记账）。
        bool StencilFits(const Texture &dst);

        // 用指定 RGBA8 颜色填充目标矩形。
        //   writeAlpha=false 保留目标 alpha（FillColor）
        //   blendAlpha>0 时按该 alpha 与目标混合（ConstAlphaBlend），此时
        //   颜色通道取自 rgba，alpha 取自 blendAlpha。
        bool FillRect(Texture &dst, int x, int y, int w, int h, uint32_t rgba,
                      bool writeAlpha = true, int blendAlpha = 0);

        // 只把矩形内的目标 alpha 写成 alpha、RGB 保持不变。对应 bmCopy 里的
        // FillMask（软件实现是 dest = (dest & 0x00ffffff) | (value << 24)）。
        bool FillAlphaRect(Texture &dst, int x, int y, int w, int h, int alpha);

        bool CopyRect(Texture &dst, Texture &src, int sx, int sy, int sw,
                      int sh, int dx, int dy, int dw, int dh, bool writeAlpha,
                      bool flipX, bool flipY,
                      BlendMode blend = BlendMode::None);

        // 权重重采样：把 src 的 (sx,sy,sw,sh) 按软件 krkr::imageops::Resize 的
        // Linear/Cubic 算法重采样到 dst 的 (0,0,dw,dh)。权重表由 CPU 侧用同一
        // 份系数生成代码算出（Q11 定点）后上传，着色器只做加权求和，所以结果
        // 与软件逐通道 ≤1（多数像素 0 差）。只写 GPU 纹理、不读回 CPU；dst 必须
        // 是已分配的 RGBA 纹理且不小于 dw×dh。失败返回
        // false（调用方拒绝并记账）。
        bool ResampleWeighted(Texture &dst, Texture &src, int sx, int sy,
                              int sw, int sh, int dw, int dh,
                              ResampleMode mode);

        // Area（StretchType=1 / stFastLinear）缩放：把 src 的 (sx,sy,sw,sh)
        // 按软件 krkr::imageops::Resize(Interpolation::Area) 的 resizeArea
        // 缩小到 dst 的 (0,0,dw,dh)。两个方向都必须缩小（sw>=dw &&
        // sh>=dh）——软件 只要有一个方向放大就退化成 Linear 的
        // FilterAxis，那条路走 ResampleWeighted(Linear)。权重与源下标在 CPU
        // 侧用软件同一套算式 生成后上传成 RGBA32F
        // 抽头表，着色器只做加权求和与软件同款取整。 失败返回
        // false（调用方拒绝并记账）。
        bool ResampleArea(Texture &dst, Texture &src, int sx, int sy, int sw,
                          int sh, int dw, int dh);

        // 重采样结果用的暂存纹理（按尺寸只增不减复用）。与快照池分开：同一趟
        // 绘制里混合算子还要用快照池，共用一个纹理会把重采样结果覆盖掉。
        Texture *ResampleScratch(int w, int h);
        // Reset() 之后必须为 false，理由与 HasSnapshotScratch 相同。
        bool HasResampleScratch() const { return resampleScratch != nullptr; }
        // Area 缩放的水平趟中间结果（RGBA32F，dw x sh：垂直趟要按源行号取，
        // 所以行数按源矩形高而不是目标高分配）是否还持有纹理；Reset() 之后
        // 必须为 false，理由与 HasSnapshotScratch 相同。
        bool HasAreaScratch() const { return areaScratch != nullptr; }

        void *Handle() const { return device; }
        bool SupportsStorageTargets() const { return alphaCompute != nullptr; }

        // 按实际设备隔离，Reset 在销毁 SDL 句柄之前释放所有使用者。
        template <typename T>
        T &Client() {
            for(auto &client : clients) {
                if(auto *match = dynamic_cast<T *>(client.get())) {
                    client->lastUse = scratchEpoch;
                    return *match;
                }
            }
            auto client =
                std::make_unique<T>(static_cast<SDL_GPUDevice *>(device));
            auto &result = *client;
            client->lastUse = scratchEpoch;
            clients.emplace_back(std::move(client));
            return result;
        }

        // 推进设备帧纪元。空闲超过阈值的临时/快照纹理池会被释放，容量在
        // 后续需求到来时按需重建。由宿主在每个引擎帧结束调用，单测可直接调用。
        void AdvanceScratchEpoch();

    private:
        // 按 (目标格式, 是否混合) 缓存呈现管线；sampler 共用。
        struct PresentPipeline {
            unsigned format;
            bool blend;
            void *pipeline;
        };
        struct PostPipeline {
            unsigned format;
            int kind;
            void *pipeline;
        };

        SDL_GPURenderPass *BeginColorPass(SDL_GPUCommandBuffer *cmd,
                                          SDL_GPUColorTargetInfo &target,
                                          bool stencilOn);
        bool CopyRegion(Texture &dst, Texture &src, int sx, int sy, int dx,
                        int dy, int w, int h);
        Texture *PingPongScratch(int w, int h);
        void EncodeCopyRegion(SDL_GPUCommandBuffer *cmd, Texture &dst,
                              Texture &src, int sx, int sy, int dx, int dy,
                              int w, int h);
        bool Blend2Draw(Texture &dst, Texture &snapshot, Texture *src,
                        int opCode, int opacity, uint32_t color,
                        const BlendRegion &region, uint32_t sourceColor = 0,
                        int alphaThreshold = -1,
                        SDL_GPUCommandBuffer *externalCmd = nullptr,
                        bool sharedSnapshot = false);
        SDL_GPUGraphicsPipeline *blendPipeline = nullptr;
        SDL_GPUComputePipeline *alphaCompute = nullptr;
        bool EncodeAlphaCompute(SDL_GPUCommandBuffer *cmd, Texture &dst,
                                Texture &src, DstBlendOp op, int opacity,
                                const BlendRegion &region);
        SDL_GPUGraphicsPipeline *instancePipeline = nullptr;
        std::unique_ptr<Texture> blendAtlas;
        uint64_t blendAtlasUsed = 0;
        SDL_GPUSampler *NearestSampler();
        SDL_GPUSampler *nearestSampler = nullptr;
        // 模板状态动态变化，不进入以下固定变体缓存。
        static constexpr size_t rectModes =
            static_cast<size_t>(BlendMode::Lighten) + 1;
        SDL_GPUGraphicsPipeline *rectPipelines[rectModes][2]{};
        SDL_GPUGraphicsPipeline *fillPipelines[2][2][2]{};
        SDL_GPUGraphicsPipeline *areaHorizontal = nullptr;
        SDL_GPUGraphicsPipeline *areaVertical = nullptr;
        bool EnsurePresentResources(unsigned format, bool blend);
        bool EnsurePresentSamplers();
        bool EnsurePostPipeline(unsigned format, int kind);

        void *device = nullptr;
        void *presentSampler = nullptr; // 最近邻
        void *presentLinearSampler = nullptr;
        std::vector<PresentPipeline> presentPipelines;
        std::vector<PostPipeline> postPipelines;
        // 常驻查表纹理：TVPOpacityOnOpacityTable / TVPNegativeMulTable。
        std::unique_ptr<Texture> opacityOnOpacityTable;
        std::unique_ptr<Texture> negativeMulTable;
        // 两张表被创建（分配）的累计次数，见 LookupTableAllocCount()。
        int lookupTableAllocs = 0;
        // 模板附件（格式见 DepthStencilFormat()）：按需要"只增不减"地复用，
        // Reset 时释放。
        void *stencilTexture = nullptr;
        int stencilWidth = 0;
        int stencilHeight = 0;
        int stencilAllocs = 0;
        bool stencilActive = false;
        // 一次性自检：stencilProbed / stencilCapable（见 StencilCapable()）。
        bool stencilProbed = false;
        bool stencilCapable = false;
        // 当前模板状态（SetStencilState 写入，绘制时映射进管线）。
        int stencilCompare = 0; // 0 = 禁用
        int stencilRef = 0;
        int stencilWriteMask = 0;
        // 混合路径的目标快照暂存纹理（复用，见 SnapshotScratch()）。RGBA 与
        // Gray(R8) 各一份，避免两种格式交替使用时把对方的内容当成有效副本。
        std::unique_ptr<Texture> snapshotScratch;
        int snapshotScratchWidth = 0;
        int snapshotScratchHeight = 0;
        std::unique_ptr<Texture> snapshotScratchGray;
        int snapshotScratchGrayWidth = 0;
        int snapshotScratchGrayHeight = 0;
        // 整目标 destination-reading blend 的 ping-pong 目标池（按精确尺寸
        // 复用）。渲染到 spare 后交换两张纹理的 GPU 句柄，省掉整张拷贝。
        struct PingPongScratchEntry {
            int width = 0;
            int height = 0;
            std::unique_ptr<Texture> texture;
            uint64_t lastUsed = 0;
        };
        std::vector<PingPongScratchEntry> pingPongScratch;
        // 权重重采样暂存纹理与权重表（RGBA32F，见 ResampleWeighted）。
        std::unique_ptr<Texture> resampleScratch;
        int resampleScratchWidth = 0;
        int resampleScratchHeight = 0;
        // Area 缩放的水平趟中间结果：RGBA32F、只作渲染目标与采样源，没有
        // CPU 镜像，所以直接持有 SDL 句柄（与 BoxBlur 的 blurScratch
        // 同一做法）。
        void *AreaScratchHandle(int w, int h);
        void *areaScratch = nullptr; // SDL_GPUTexture*
        int areaScratchWidth = 0;
        int areaScratchHeight = 0;
        // Filter/BoxBlur 的常驻表：TVPDivTable（R8 256x256）、
        // TVPRecipTable256_16（R8 256x2，高/低字节各一行）、BoxBlur 水平趟的
        // RGBA32F 暂存纹理（按尺寸只增不减复用）。
        std::unique_ptr<Texture> divTable;
        std::unique_ptr<Texture> recipTable;
        // BoxBlur 水平趟的 RGBA32F 暂存纹理（SDL_GPUTexture*，按尺寸只增
        // 不减复用，Reset() 时释放）。
        void *blurScratch = nullptr;
        int blurScratchWidth = 0;
        int blurScratchHeight = 0;
        // G4 透视绘制的顶点缓冲与上传缓冲（每次一笔、6 个顶点 × 20 字节，
        // 固定大小，只建一次）。Reset() 释放。
        SDL_GPUGraphicsPipeline *warpPipelines[2]{};
        std::unique_ptr<Texture> warpWeights;
        SDL_GPUSampler *warpSampler = nullptr;
        void *warpVertices = nullptr; // SDL_GPUBuffer*
        uint32_t warpVertexBytes = 0;
        void *warpUpload = nullptr; // SDL_GPUTransferBuffer*
        uint32_t warpUploadBytes = 0;
        MeshCompute *meshCompute = nullptr;
        // BoxBlur 的平局取向表（256x1 R8，按 area 缓存；见 BlurEvenBytes）。
        std::unique_ptr<Texture> evenTable;
        int evenTableArea = 0;
        // UnivTransBlend 的 BlendTable（R8 256x1）。表随 phase 变化，按内容
        // 缓存：只有 256 个字节真的变了才重建纹理。
        std::unique_ptr<Texture> univTransTable;
        tjs_uint8 univTransTableBytes[256] = {};
        bool univTransTableValid = false;
        void *resampleWeights = nullptr; // SDL_GPUTexture*
        int resampleWeightsWidth = 0;
        // X/Y 分池，查找 Y 时不能淘汰本次绘制已经选中的 X。
        struct AreaWeight {
            SDL_GPUTexture *texture = nullptr;
            int source = 0, target = 0, taps = 0;
            bool integer = false;
            int width = 0; // 权重纹理宽（列数），用于内存记账
        };
        struct AreaCache {
            std::array<AreaWeight, 8> entries{};
            size_t next = 0;
        };
        AreaCache areaX, areaY;
        AreaWeight *GetAreaWeight(AreaCache &cache, int source, int target,
                                  bool integer);
        // 重采样、色彩映射、遮罩、模糊等算子的设备级管线缓存（无模板变体）。
        void ReleaseOperatorResources(SDL_GPUDevice *dev);
        SDL_GPUGraphicsPipeline *colorMapPipeline = nullptr;
        SDL_GPUGraphicsPipeline *resizePipeline = nullptr;
        SDL_GPUGraphicsPipeline *maskAlphaPipeline = nullptr;
        SDL_GPUGraphicsPipeline *motionCutPipeline = nullptr;
        SDL_GPUGraphicsPipeline *filterPipelines[2]{};
        SDL_GPUGraphicsPipeline *gaussianPipeline = nullptr;
        SDL_GPUGraphicsPipeline *boxBlurPipelineF32 = nullptr;
        SDL_GPUGraphicsPipeline *boxBlurPipelineR8 = nullptr;
        // 高斯模糊的两趟中间纹理（RGBA8）与一维权重表（RGBA32F）。
        // 中间纹理按尺寸只增不减复用；权重表宽度必须等于 2*radius+1，
        // 半径变化时重建。
        SDL_GPUTexture *gaussianScratch = nullptr;
        int gaussianScratchWidth = 0;
        int gaussianScratchHeight = 0;
        SDL_GPUTexture *gaussianWeights = nullptr;
        int gaussianWeightsWidth = 0;
        std::vector<float> gaussianWeightsData;
        // 最近一次上传到 resampleWeights 的系数生成参数；键不变时跳过生成
        // 与权重表上传。
        int resampleWeightSw = 0;
        int resampleWeightSh = 0;
        int resampleWeightDw = 0;
        int resampleWeightDh = 0;
        int resampleWeightMode = -1;
        // 临时/快照纹理池的回收纪元。
        std::vector<std::unique_ptr<DeviceClient>> clients;
        uint64_t scratchEpoch = 1;
        uint64_t snapshotScratchUsed = 0;
        uint64_t snapshotScratchGrayUsed = 0;
        uint64_t resampleScratchUsed = 0;
        uint64_t areaScratchUsed = 0;
        uint64_t blurScratchUsed = 0;
        uint64_t stencilTextureUsed = 0;
        uint64_t gaussianScratchUsed = 0;
        uint64_t gaussianWeightsUsed = 0;
        // 网格顶点 GPU 缓存：键为 float 化后的实际输入、源矩形与网格尺寸，
        // 值是该顶点数据的专用 GPU 缓冲。命中时不再生成顶点、也不再上传。
        enum class MeshOrigin { Cpu, Grid, Surface };
        struct MeshGeometryEntry {
            uint64_t hash = 0;
            // 曲面读投影程序，其余路径读网格点。两者不会同时使用。
            std::vector<float> input;
            int depth = 0;
            int srcLeft = 0;
            int srcTop = 0;
            int srcRight = 0;
            int srcBottom = 0;
            int divX = 0;
            int divY = 0;
            MeshOrigin origin = MeshOrigin::Cpu;
            SDL_GPUBuffer *buffer = nullptr;
            uint32_t bytes = 0;
        };
        // 动态网格几乎每帧都变化。按使用顺序串联，避免每次未命中都
        // 扫描和搬移整张表。哈希只筛选候选，命中仍需逐项核对。
        using MeshGeometryList = std::list<MeshGeometryEntry>;
        MeshGeometryList meshGeometryCache;
        std::unordered_multimap<uint64_t, MeshGeometryList::iterator>
            meshGeometryIndex;
        uint64_t meshGeometryBytes = 0;
        uint64_t meshGeometryClock = 0;
        struct MeshBufferSlot {
            SDL_GPUBuffer *buffer = nullptr;
            uint32_t bytes = 0;
            uint64_t lastUsed = 0;
        };
        std::vector<MeshBufferSlot> meshFreeBuffers;
        uint64_t meshFreeBytes = 0;
        bool EnsureWarpUpload(Uint32 bytes);
        bool PatchMeshPositions(SDL_GPUCommandBuffer *cmd,
                                const MeshGeometryEntry &base,
                                const tTVPPointD *points, Uint32 bytes);
        void TrimMeshGeometryCache();
        std::string lastError;
    };

    // 进程内唯一的 SDL_GPUDevice。引擎合成（renderer=hardware）与窗口呈现必须
    // 共用它：SDL 不允许把 A 设备的纹理采样进 B 设备的命令缓冲，而所有平台的
    // 窗口呈现都直接采样 GPU 合成纹理。
    //
    // 所有权：Device 对象由本模块持有、生命周期覆盖整个进程（纹理与窗口可能
    // 持着 Device*，不能随静态析构提前失效）；SDL 句柄由 ResetSharedDevice()
    // 在所有窗口与纹理都释放之后显式销毁。调用方只借指针，不得自己 Reset。
    Device *AcquireSharedDevice();
    // 当前已创建且有效的共享设备；不会触发创建。跨线程缓存共享设备句柄
    // 的调用方用它区分“仍是原句柄”与“设备已 Reset/重建”。
    Device *CurrentSharedDevice();
    // One-shot notification for GPU-only state that must survive an orderly
    // shared-device reset. Invoked under the shared lock while SDL handles are
    // still valid. Callbacks may use SDL directly, never the shared getters.
    struct SharedDeviceResetObserver {
        virtual ~SharedDeviceResetObserver() = default;
        virtual void BeforeDeviceReset() noexcept = 0;
    };
    bool ObserveSharedDeviceReset(
        SDL_GPUDevice *device,
        const std::shared_ptr<SharedDeviceResetObserver> &observer);
    // 已创建过的共享 SDL_GPUDevice 个数（0 或 1），验收自证用。
    int SharedDeviceCreateCount();
    // 共享设备创建失败的原因（AcquireSharedDevice 返回 nullptr 时可用）。
    std::string SharedDeviceLastError();
    // 释放共享设备的 SDL 句柄：内部先等 GPU 空闲。
    void ResetSharedDevice();
    // 通知共享设备推进一个引擎帧纪元，用于回收空闲的临时纹理池。
    void AdvanceSharedScratchEpoch();
} // namespace krkr::sdl::gpu
