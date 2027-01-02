#include "GpuDiagnostics.h"
#include "TVPPlatform.h"
#include "SdlGpu.h"
#include "SdlGpuDeviceContract.h"
#include "EditorPreview.h"
#include "GpuOperatorRegistry.h"
#include "SdlGpuMeshCompute.h"
#include "MotionGridLod.h"
#include "MotionMesh.h"

#include "GpuShaders.h"

#include "EnvSwitch.h"
#include "Krkr2Profile.h"
// 权重重采样与软件 Resize 共用同一份一维系数生成（MakeAxisFilter）；软件路径
// 是唯一基准，所以不能在这里另写一套浮点公式。
#include "imageops/ImageOps.h"
// 共享设备的释放要挂在引擎的 at-exit 链上：宿主 Run() 的收尾不一定执行。
#include "GlyphAtlas.h"
#include "tjsCommHead.h"
#include "SysInitIntf.h"
#include "Platform.h"
#include "launch/DesktopLaunch.h"

#include <SDL3/SDL.h>
#include "TVPLog.h"
#include "TVPFileLog.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <stdexcept>


extern "C" {
// 由 cpp/core/visual/tvpgl.cpp 的 TVPCreateTable() 生成，和软件路径共用同一份。
extern unsigned char TVPOpacityOnOpacityTable[256 * 256];
extern unsigned char TVPNegativeMulTable[256 * 256];
extern unsigned char TVPDivTable[256 * 256];
extern tjs_uint16 TVPRecipTable256_16[256];
}

namespace krkr::sdl::gpu {
    static bool DrainPendingUploads(SDL_GPUDevice *nextDraw);

    // 直接持有 SDL_GPUTexture 句柄的常驻暂存/权重纹理的字节口径。权重/浮点
    // 暂存是 RGBA32F（16B/px），高斯中间纹理与 probe 目标为 RGBA8（4B/px），
    // 深度/模板附件按实际格式 4 或 8B/px。Texture 类管理的纹理由它自己记账。
    constexpr int kWeightRows = 4;
    inline long long RawTexelTextureBytes(SDL_GPUTextureFormat format,
                                          int width, int height) {
        const long long bpp = format == SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT
            ? 16
            : format == SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM ? 4
            : (format == SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT ||
               format == SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT)
            ? (format == SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT ? 8 : 4)
            : 4;
        return bpp * static_cast<long long>(width) * height;
    }
    inline long long RawScratchBytes(int width, int height, int bpp) {
        return static_cast<long long>(width) * height * bpp;
    }

    namespace {
        std::atomic<bool> g_failNextSupplyUpload{ false };
    }

    namespace {
        TransferStats &Transfers();
        void NoteUploadMicros(long long micros);
        void NoteReadbackMicros(long long micros);
        void NotePipelineBuildMicros(long long micros);

        // P1：上传/回读/管线构建的 CPU 耗时只在计时开关打开时读取时钟。
        class TransferTimingScope {
            bool upload;
            bool timing;
            std::chrono::steady_clock::time_point start{};

        public:
            explicit TransferTimingScope(bool isUpload) :
                upload(isUpload),
                timing(krkr::render_metrics::current != nullptr ||
                       krkr::render_metrics::MetricsTimingEnabled()) {
                if(timing)
                    start = std::chrono::steady_clock::now();
            }

            ~TransferTimingScope() {
                if(!timing)
                    return;
                const long long ns =
                    std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now() - start)
                        .count();
                if(upload)
                    NoteUploadMicros(ns / 1000);
                else
                    NoteReadbackMicros(ns / 1000);
                if(auto *metrics = krkr::render_metrics::current) {
                    if(upload)
                        metrics->timing.uploadCpuNs += ns;
                    else
                        metrics->timing.readbackCpuNs += ns;
                }
            }

            TransferTimingScope(const TransferTimingScope &) = delete;
            TransferTimingScope &
            operator=(const TransferTimingScope &) = delete;
        };

        SDL_GPUGraphicsPipeline *CreateGraphicsPipelineMeasured(
            SDL_GPUDevice *dev, const SDL_GPUGraphicsPipelineCreateInfo *info) {
            KRKR2_ZONE("render.gpu.pipeline");
            const bool timing = krkr::render_metrics::current != nullptr ||
                krkr::render_metrics::MetricsTimingEnabled();
            const auto start = timing ? std::chrono::steady_clock::now()
                                      : std::chrono::steady_clock::time_point{};
            const auto compatible = WithDevicePipelineContract(*info);
            auto *pipeline = SDL_CreateGPUGraphicsPipeline(dev, &compatible);
            if(auto *metrics = krkr::render_metrics::current)
                ++metrics->timing.pipelineBuilds;
            if(timing) {
                const long long ns =
                    std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now() - start)
                        .count();
                NotePipelineBuildMicros(ns / 1000);
                if(auto *metrics = krkr::render_metrics::current)
                    metrics->timing.pipelineBuildCpuNs += ns;
            }
            return pipeline;
        }

        // 同一目标的连续填充和矩形绘制可延续颜色 pass。取出编码期间，不能由
        // 内层上传或读回路径提前提交仍在录制的命令。
        // 普通提交上限也与 gpu_blend_instances.vert 的 32 个槽一致。
        // 插件可以延长命令缓冲，但实例、快照和供给上传仍各自限长。
        constexpr unsigned MaxBatchDraws = 32;
        // 尽早把首批网格交给 GPU。积压整窗的绘制会阻塞下帧首个
        // 需要同步返回结果的计算任务。
        constexpr unsigned MaxClientBatchDraws = 64;
        constexpr SDL_GPUTextureUsageFlags ColorUsage =
            SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        constexpr SDL_GPUTextureUsageFlags AlphaStorageUsage = ColorUsage |
            SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_SIMULTANEOUS_READ_WRITE;
        // 源矩形在入批时就拷入图集，延迟绘制不持有调用方的源纹理。
        struct BlendCommands {
            SDL_GPUTexture *target = nullptr;
            SDL_GPUGraphicsPipeline *pipeline = nullptr;
            SDL_GPUTextureSamplerBinding bindings[4];
            uint32_t params[4];
            float bounds[MaxBatchDraws][4];
            unsigned count = 0;
        };
        struct BlendInstances : BlendCommands {
            SDL_GPUCopyPass *copy = nullptr;
            SDL_GPUCommandBuffer *cmd = nullptr;
        };
        struct AlphaRegion {
            int dstX, dstY, srcX, srcY;
            int width, height, opacity, op;
        };
        bool EncodeSingleAlpha(SDL_GPUCommandBuffer *cmd,
                               SDL_GPUComputePipeline *alphaCompute,
                               SDL_GPUTexture *dst, SDL_GPUTexture *src,
                               SDL_GPUTexture *opacityTable,
                               SDL_GPUTexture *negativeTable,
                               SDL_GPUSampler *sampler,
                               const AlphaRegion &region) {
            SDL_GPUStorageTextureReadWriteBinding output{};
            output.texture = dst;
            // 每次只发一笔。下一笔可能覆盖相同像素，必须跨 pass 同步。
            auto *pass = SDL_BeginGPUComputePass(cmd, &output, 1, nullptr, 0);
            if(!pass)
                return false;
            SDL_GPUTextureSamplerBinding inputs[3] = {
                { src, sampler },
                { opacityTable, sampler },
                { negativeTable, sampler }
            };
            SDL_PushGPUComputeUniformData(cmd, 0, &region, sizeof(region));
            SDL_BindGPUComputePipeline(pass, alphaCompute);
            SDL_BindGPUComputeSamplers(pass, 0, inputs, 3);
            SDL_DispatchGPUCompute(pass, (region.width + 7u) / 8u,
                                   (region.height + 7u) / 8u, 1);
            SDL_EndGPUComputePass(pass);
            return true;
        }

        struct DrawBatch {
            BlendInstances instances;
            DeviceClient *client = nullptr;
            SDL_GPUDevice *device = nullptr;
            SDL_GPUCommandBuffer *pending = nullptr;
            SDL_GPURenderPass *pass = nullptr;
            SDL_GPUCopyPass *copy = nullptr;
            Texture *copySource = nullptr;
            SDL_GPUTexture *target = nullptr;
            // 保存到提交时以便失败时使 GPU 副本失效。超过容量的上传单独提交。
            Texture *uploads[64];
            size_t uploadCount = 0;
            // 原样拷贝和共享快照各自只延续到尚未写过的目标区域。
            Texture *blendSnapshot = nullptr;
            SDL_Rect written[MaxBatchDraws];
            unsigned writtenCount = 0;
            unsigned count = 0;
            unsigned limit = MaxBatchDraws;
            unsigned depth = 0;

            bool CanAppendRegion(const SDL_Rect &rect) const {
                if(writtenCount == std::size(written))
                    return false;
                for(unsigned i = 0; i < writtenCount; ++i)
                    if(SDL_HasRectIntersection(&written[i], &rect))
                        return false;
                return true;
            }
        };
        thread_local DrawBatch draws;

        void ReplayBlend(SDL_GPUCommandBuffer *cmd,
                         const BlendCommands &batch) {
            frame_stats::Timer timer(&frame_stats::Counters::blendReplay);
            if(auto *stats = frame_stats::current)
                stats->blendInstances += batch.count;
            // 图集和快照均按目标坐标放置。两个采样器都用片元坐标 1:1 取样。
            const float unit[4] = { 1, 1, 1, 1 };
            const float origin[4] = {};
            SDL_PushGPUVertexUniformData(cmd, 0, batch.bounds,
                                         sizeof(batch.bounds));
            SDL_PushGPUFragmentUniformData(cmd, 0, unit, sizeof(unit));
            SDL_PushGPUFragmentUniformData(cmd, 1, origin, sizeof(origin));
            SDL_PushGPUFragmentUniformData(cmd, 2, batch.params,
                                           sizeof(batch.params));
            SDL_GPUColorTargetInfo target{};
            target.texture = batch.target;
            target.load_op = SDL_GPU_LOADOP_LOAD;
            target.store_op = SDL_GPU_STOREOP_STORE;
            auto *pass =
                frame_stats::BeginGPURenderPass(cmd, &target, 1, nullptr);
            ++Transfers().passStarts;
            SDL_BindGPUGraphicsPipeline(pass, batch.pipeline);
            SDL_BindGPUFragmentSamplers(pass, 0, batch.bindings, 4);
            frame_stats::DrawGPUPrimitives(pass, 6, batch.count, 0, 0);
            SDL_EndGPURenderPass(pass);
        }

        void FinishInstances() {
            auto &batch = draws.instances;
            if(!batch.copy)
                return;
            SDL_EndGPUCopyPass(batch.copy);
            batch.copy = nullptr;
            if(!batch.count)
                return; // 已复制目标，首笔源不适合实例化。
            // 源像素已经复制到图集。封存参数后，编码不再访问可变批次。
            const BlendCommands snapshot = batch;
            ReplayBlend(batch.cmd, snapshot);
            batch.count = 0;
        }

        void EndDrawPass() {
            FinishInstances();
            if(draws.copy) {
                SDL_EndGPUCopyPass(draws.copy);
                draws.copy = nullptr;
                draws.copySource = nullptr;
            }
            if(draws.pass)
                SDL_EndGPURenderPass(draws.pass);
            if(draws.client) {
                draws.client->EndPass();
                draws.client = nullptr;
            }
            draws.pass = nullptr;
            draws.target = nullptr;
            draws.blendSnapshot = nullptr;
            draws.writtenCount = 0;
        }

        // 仅用于无模板、单颜色附件、STORE 且不轮换目标的绘制。
        SDL_GPURenderPass *BeginDrawPass(SDL_GPUCommandBuffer *cmd,
                                         const SDL_GPUColorTargetInfo &target) {
            if(draws.pass) {
                ++Transfers().passReuses;
                krkr::render_metrics::RecordRenderPassReuse();
                return draws.pass;
            }
            ++Transfers().passStarts;
            draws.pass =
                frame_stats::BeginGPURenderPass(cmd, &target, 1, nullptr, true);
            draws.target = target.texture;
            return draws.pass;
        }

        bool FlushDraws(krkr::render_metrics::FlushReason reason =
                            krkr::render_metrics::FlushReason::Submit) {
            // 上限跟随最外层作用域和设备。读回、上传或满批只结束当前
            // 命令缓冲。即使最后一笔恰好已提交，退出时也必须恢复默认值。
            using Reason = krkr::render_metrics::FlushReason;
            if(reason == Reason::ScopeExit || reason == Reason::DeviceChange ||
               reason == Reason::Reset)
                draws.limit = MaxBatchDraws;
            if(!draws.pending)
                return true;
            auto *cmd = draws.pending;
            draws.pending = nullptr;
            EndDrawPass();
            draws.count = 0;
            ++Transfers().batchSubmits;
            if(auto *stats = frame_stats::current)
                ++stats->gpu.drawBatchSubmits;
            const bool ok = krkr::render_metrics::MeasureSubmit(
                krkr::render_metrics::SubmitReason::Draw,
                [&] {
                    return krkr::frame_stats::Measure(
                        &krkr::frame_stats::Counters::submit,
                        SDL_SubmitGPUCommandBuffer, cmd);
                },
                [&](krkr::render_metrics::Counters &metrics) {
                    ++metrics.batches.flushes;
                    ++metrics.batches
                          .flushReasons[static_cast<unsigned>(reason)];
                });
            for(size_t i = 0; i < draws.uploadCount; ++i) {
                auto *texture = draws.uploads[i];
                if(!texture)
                    continue;
                if(ok)
                    texture->CommitBatchedUpload();
                else
                    texture->FailBatchedUpload();
            }
            draws.uploadCount = 0;
            if(ok)
                return true;
            SDL_LogError(SDL_LOG_CATEGORY_GPU, "draw batch submit failed: %s",
                         SDL_GetError());
            return false;
        }

        SDL_GPUCommandBuffer *AcquireDraw(SDL_GPUDevice *dev,
                                          SDL_GPUTexture *loadTarget = nullptr,
                                          bool continueBlend = false,
                                          DeviceClient *client = nullptr,
                                          Texture *copySource = nullptr) {
            if(!DrainPendingUploads(dev))
                return nullptr;
            if(draws.device != dev &&
               !FlushDraws(krkr::render_metrics::FlushReason::DeviceChange))
                return nullptr;
            // 同目标的拷贝和渲染必须切换 pass。供给上传也会先结束旧 pass。
            if(draws.copySource != copySource || draws.client != client ||
               draws.target != loadTarget ||
               (draws.blendSnapshot && !continueBlend))
                EndDrawPass();
            draws.device = dev;
            if(!draws.pending)
                return frame_stats::AcquireGPUCommandBuffer(dev);
            auto *cmd = draws.pending;
            draws.pending = nullptr;
            return cmd;
        }

        bool FinishDraw(SDL_GPUCommandBuffer *cmd, bool bulk = false) {
            if(!draws.depth) {
                EndDrawPass();
                return SubmitWithPendingUploads(
                    cmd, krkr::render_metrics::SubmitReason::Draw);
            }
            draws.pending = cmd;
            ++Transfers().batchDraws;
            krkr::render_metrics::RecordBatchDraw();
            if(bulk && draws.client) {
                static const unsigned clientLimit =
                    EnvSwitchEnabled("KRKR2_GPU_CLIENT_BATCH", false)
                    ? MaxClientBatchDraws
                    : MaxBatchDraws;
                draws.limit = clientLimit;
            }
            // 限制单个命令缓冲持有的资源和 uniform 数据量。
            return ++draws.count < draws.limit ||
                FlushDraws(krkr::render_metrics::FlushReason::BatchFull);
        }

        void AbortDraw(SDL_GPUCommandBuffer *cmd) {
            if(!draws.count) {
                SDL_CancelGPUCommandBuffer(cmd);
                return;
            }
            // 本次失败前最多编码了暂存快照，不能取消之前已完成的绘制。
            draws.pending = cmd;
            FlushDraws(krkr::render_metrics::FlushReason::Abort);
        }

        // 着色器由构建期的 gen_shaders.py 生成：SPIR-V 给 Vulkan/Android，
        // MSL 给 Metal。D3D12 需要 DXIL，只能在装有 dxc 的 Windows 构建上
        // 额外生成，当前未提供。
        struct ShaderBlob {
            const void *code;
            size_t size;
            SDL_GPUShaderFormat format;
            const char *entrypoint;
        };

        ShaderBlob Blend(const void *msl, const void *spirv, size_t spirvSize) {
#if defined(TVP_PLATFORM_MACOS)
            // spirv-cross 输出的入口名固定为 main0。
            return { msl, std::strlen(static_cast<const char *>(msl)),
                     SDL_GPU_SHADERFORMAT_MSL, "main0" };
#else
            return { spirv, spirvSize, SDL_GPU_SHADERFORMAT_SPIRV, "main" };
#endif
        }

        ShaderBlob RectVertexBlob() {
            return Blend(kGpuRectVertMsl, kGpuRectVertSpirv,
                         kGpuRectVertSpirvSize);
        }
        ShaderBlob FillFragmentBlob() {
            return Blend(kGpuFillFragMsl, kGpuFillFragSpirv,
                         kGpuFillFragSpirvSize);
        }
        ShaderBlob Blend2FragmentBlob() {
            return Blend(kGpuBlend2FragMsl, kGpuBlend2FragSpirv,
                         kGpuBlend2FragSpirvSize);
        }
        ShaderBlob PresentVertexBlob() {
            return Blend(kGpuPresentVertMsl, kGpuPresentVertSpirv,
                         kGpuPresentVertSpirvSize);
        }
        ShaderBlob VertexBlob() {
            return Blend(kGpuVertMsl, kGpuVertSpirv, kGpuVertSpirvSize);
        }
        ShaderBlob SolidFragmentBlob() {
            return Blend(kGpuSolidFragMsl, kGpuSolidFragSpirv,
                         kGpuSolidFragSpirvSize);
        }
        ShaderBlob ColorMapFragmentBlob() {
            return Blend(kGpuColorMapFragMsl, kGpuColorMapFragSpirv,
                         kGpuColorMapFragSpirvSize);
        }
        ShaderBlob TextureFragmentBlob() {
            return Blend(kGpuTextureFragMsl, kGpuTextureFragSpirv,
                         kGpuTextureFragSpirvSize);
        }
        ShaderBlob SrEasuFragmentBlob() {
            return Blend(kGpuSrEasuFragMsl, kGpuSrEasuFragSpirv,
                         kGpuSrEasuFragSpirvSize);
        }
        ShaderBlob SrRcasFragmentBlob() {
            return Blend(kGpuSrRcasFragMsl, kGpuSrRcasFragSpirv,
                         kGpuSrRcasFragSpirvSize);
        }
        ShaderBlob SrLanczosFragmentBlob() {
            return Blend(kGpuSrLanczosFragMsl, kGpuSrLanczosFragSpirv,
                         kGpuSrLanczosFragSpirvSize);
        }
        ShaderBlob FiBlendFragmentBlob() {
            return Blend(kGpuFiBlendFragMsl, kGpuFiBlendFragSpirv,
                         kGpuFiBlendFragSpirvSize);
        }
        ShaderBlob FiFlowFieldFragmentBlob() {
            return Blend(kGpuFiFlowFieldFragMsl, kGpuFiFlowFieldFragSpirv,
                         kGpuFiFlowFieldFragSpirvSize);
        }
        ShaderBlob FiFlowWarpFragmentBlob() {
            return Blend(kGpuFiFlowWarpFragMsl, kGpuFiFlowWarpFragSpirv,
                         kGpuFiFlowWarpFragSpirvSize);
        }
        ShaderBlob ResizeFragmentBlob() {
            return Blend(kGpuResizeFragMsl, kGpuResizeFragSpirv,
                         kGpuResizeFragSpirvSize);
        }
        ShaderBlob FilterFragmentBlob() {
            return Blend(kGpuFilterFragMsl, kGpuFilterFragSpirv,
                         kGpuFilterFragSpirvSize);
        }
        ShaderBlob UnivTransFragmentBlob() {
            return Blend(kGpuUnivTransFragMsl, kGpuUnivTransFragSpirv,
                         kGpuUnivTransFragSpirvSize);
        }
        ShaderBlob AreaFragmentBlob() {
            return Blend(kGpuAreaFragMsl, kGpuAreaFragSpirv,
                         kGpuAreaFragSpirvSize);
        }
        ShaderBlob Patch9FragmentBlob() {
            return Blend(kGpuPatch9FragMsl, kGpuPatch9FragSpirv,
                         kGpuPatch9FragSpirvSize);
        }
        ShaderBlob GaussFragmentBlob() {
            return Blend(kGpuGaussFragMsl, kGpuGaussFragSpirv,
                         kGpuGaussFragSpirvSize);
        }
        ShaderBlob MotionMaskFragmentBlob() {
            return Blend(kGpuMotionMaskFragMsl, kGpuMotionMaskFragSpirv,
                         kGpuMotionMaskFragSpirvSize);
        }
        ShaderBlob WarpVertexBlob() {
            return Blend(kGpuWarpVertMsl, kGpuWarpVertSpirv,
                         kGpuWarpVertSpirvSize);
        }
        ShaderBlob WarpFragmentBlob() {
            return Blend(kGpuWarpFragMsl, kGpuWarpFragSpirv,
                         kGpuWarpFragSpirvSize);
        }

        SDL_GPUShaderFormat DeviceShaderFormats() {
            return RectVertexBlob().format;
        }

        // 把 BlendMode 映射到固定管线状态。各通道用同样的因子与操作，
        // 与软件侧逐通道饱和运算一致。
        void ApplyBlend(BlendMode mode, SDL_GPUColorTargetBlendState *state) {
            state->enable_blend = mode != BlendMode::None;
            if(mode == BlendMode::None)
                return;
            if(mode == BlendMode::AddAlpha) {
                // dst = src + dst * (1 - srcA)，输出 alpha 取源 alpha。
                state->src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
                state->dst_color_blendfactor =
                    SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                state->color_blend_op = SDL_GPU_BLENDOP_ADD;
                state->src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
                state->dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
                state->alpha_blend_op = SDL_GPU_BLENDOP_ADD;
                return;
            }
            if(mode == BlendMode::Alpha) {
                state->src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
                state->dst_color_blendfactor =
                    SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                state->color_blend_op = SDL_GPU_BLENDOP_ADD;
                state->src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
                state->dst_alpha_blendfactor =
                    SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                state->alpha_blend_op = SDL_GPU_BLENDOP_ADD;
                return;
            }
            state->src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            state->dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            state->src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            state->dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            switch(mode) {
                case BlendMode::Add:
                    state->color_blend_op = SDL_GPU_BLENDOP_ADD;
                    state->alpha_blend_op = SDL_GPU_BLENDOP_ADD;
                    break;
                case BlendMode::Darken:
                    state->color_blend_op = SDL_GPU_BLENDOP_MIN;
                    state->alpha_blend_op = SDL_GPU_BLENDOP_MIN;
                    break;
                case BlendMode::Lighten:
                    state->color_blend_op = SDL_GPU_BLENDOP_MAX;
                    state->alpha_blend_op = SDL_GPU_BLENDOP_MAX;
                    break;
                default:
                    state->enable_blend = false;
                    break;
            }
        }

        SDL_GPUShader *CreateShader(SDL_GPUDevice *device,
                                    SDL_GPUShaderStage stage,
                                    const ShaderBlob &blob, Uint32 samplers,
                                    std::string &error, Uint32 uniforms = 0) {
            SDL_GPUShaderCreateInfo info{};
            info.num_uniform_buffers = uniforms;
            info.code_size = blob.size;
            info.code = static_cast<const Uint8 *>(blob.code);
            info.entrypoint = blob.entrypoint;
            info.format = blob.format;
            info.stage = stage;
            info.num_samplers = samplers;
            SDL_GPUShader *shader = SDL_CreateGPUShader(device, &info);
            if(!shader)
                error = std::string("SDL_CreateGPUShader failed: ") +
                    SDL_GetError();
            return shader;
        }

        enum class MotionPass { Mask, Cut };
        SDL_GPUGraphicsPipeline *CreateMotionPipeline(SDL_GPUDevice *dev,
                                                      MotionPass mode,
                                                      std::string &error) {
            const bool cut = mode == MotionPass::Cut;
            const auto fragment = cut
                ? Blend(kGpuMotionCutFragMsl, kGpuMotionCutFragSpirv,
                        kGpuMotionCutFragSpirvSize)
                : MotionMaskFragmentBlob();
            auto *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                    VertexBlob(), 0, error, 0);
            if(!vs)
                return nullptr;
            const Uint32 slots = cut ? 1 : 2;
            auto *fs = CreateShader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, fragment,
                                    slots, error, slots);
            SDL_GPUGraphicsPipeline *result = nullptr;
            if(fs) {
                SDL_GPUGraphicsPipelineCreateInfo pipe{};
                pipe.vertex_shader = vs;
                pipe.fragment_shader = fs;
                pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
                SDL_GPUColorTargetDescription color{};
                color.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
                if(cut) {
                    color.blend_state.enable_color_write_mask = true;
                    color.blend_state.color_write_mask =
                        SDL_GPU_COLORCOMPONENT_A;
                }
                pipe.target_info.color_target_descriptions = &color;
                pipe.target_info.num_color_targets = 1;
                result = CreateGraphicsPipelineMeasured(dev, &pipe);
                if(!result)
                    error = std::string("motion pipeline failed: ") +
                        SDL_GetError();
                SDL_ReleaseGPUShader(dev, fs);
            }
            SDL_ReleaseGPUShader(dev, vs);
            return result;
        }
    } // namespace

    bool Supported() {
#if KRKR2_SDLGPU_SHADERS && KRKR2_SDLGPU_SHADERS_AVAILABLE
        return true;
#else
        // 构建机没有 glslang/spirv-cross，着色器没能生成，GPU 后端整体不可用。
        return false;
#endif
    }

    DrawBatchScope::DrawBatchScope() { ++draws.depth; }
    DrawBatchScope::~DrawBatchScope() {
        if(!--draws.depth)
            FlushDraws(krkr::render_metrics::FlushReason::ScopeExit);
    }

    SDL_GPUCommandBuffer *DeviceClient::BeginCommands(SDL_GPUDevice *dev,
                                                      SDL_GPUTexture *target,
                                                      bool resume) {
        auto *cmd = AcquireDraw(dev, resume ? target : nullptr, false, this);
        if(cmd) {
            draws.target = target;
            draws.client = this;
        }
        return cmd;
    }

    bool DeviceClient::FinishCommands(SDL_GPUCommandBuffer *cmd, bool bulk) {
        return FinishDraw(cmd, bulk);
    }

    void DeviceClient::AbortCommands(SDL_GPUCommandBuffer *cmd) {
        EndDrawPass();
        AbortDraw(cmd);
    }

    void Device::ReleaseOperatorResources(SDL_GPUDevice *dev) {
        auto releasePipeline = [dev](SDL_GPUGraphicsPipeline *&pipeline) {
            if(pipeline)
                SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            pipeline = nullptr;
        };
        releasePipeline(colorMapPipeline);
        releasePipeline(resizePipeline);
        releasePipeline(maskAlphaPipeline);
        releasePipeline(motionCutPipeline);
        for(auto &pipeline : filterPipelines)
            releasePipeline(pipeline);
        releasePipeline(gaussianPipeline);
        releasePipeline(boxBlurPipelineF32);
        releasePipeline(boxBlurPipelineR8);
        if(gaussianScratch) {
            krkr::render_metrics::AdjustRawTextureBytes(-RawScratchBytes(
                gaussianScratchWidth, gaussianScratchHeight, 4));
            SDL_ReleaseGPUTexture(dev, gaussianScratch);
            gaussianScratch = nullptr;
        }
        gaussianScratchWidth = 0;
        gaussianScratchHeight = 0;
        if(gaussianWeights) {
            krkr::render_metrics::AdjustRawTextureBytes(
                -RawScratchBytes(gaussianWeightsWidth, 1, 16));
            SDL_ReleaseGPUTexture(dev, gaussianWeights);
            gaussianWeights = nullptr;
        }
        gaussianWeightsWidth = 0;
        gaussianWeightsData.clear();
        resampleWeightSw = 0;
        resampleWeightSh = 0;
        resampleWeightDw = 0;
        resampleWeightDh = 0;
        resampleWeightMode = -1;
    }

    void Device::AdvanceScratchEpoch() {
        ++scratchEpoch;
        // 每 30 帧检查一次；连续 180 帧未使用的池释放，避免场景切换后
        // 最大需求尺寸的纹理永久常驻。SDL 延迟销毁在途资源，不需要等 GPU。
        if(scratchEpoch % 30 != 0 || !device)
            return;
        constexpr uint64_t kIdleFrames = 180;
        const auto idle = [this, kIdleFrames](uint64_t used) {
            return used != 0 && scratchEpoch - used > kIdleFrames;
        };
        TransferStats &stats = Transfers();
        clients.erase(std::remove_if(clients.begin(), clients.end(),
                                     [&](const auto &client) {
                                         if(client.get() == draws.client ||
                                            !idle(client->lastUse))
                                             return false;
                                         ++stats.scratchReaps;
                                         return true;
                                     }),
                      clients.end());
        if(blendAtlas && idle(blendAtlasUsed)) {
            blendAtlas.reset();
            blendAtlasUsed = 0;
            ++stats.scratchReaps;
        }
        if(snapshotScratch && idle(snapshotScratchUsed)) {
            snapshotScratch.reset();
            snapshotScratchWidth = 0;
            snapshotScratchHeight = 0;
            snapshotScratchUsed = 0;
            ++stats.scratchReaps;
        }
        if(snapshotScratchGray && idle(snapshotScratchGrayUsed)) {
            snapshotScratchGray.reset();
            snapshotScratchGrayWidth = 0;
            snapshotScratchGrayHeight = 0;
            snapshotScratchGrayUsed = 0;
            ++stats.scratchReaps;
        }
        if(resampleScratch && idle(resampleScratchUsed)) {
            resampleScratch.reset();
            resampleScratchWidth = 0;
            resampleScratchHeight = 0;
            resampleScratchUsed = 0;
            ++stats.scratchReaps;
        }
        pingPongScratch.erase(
            std::remove_if(pingPongScratch.begin(), pingPongScratch.end(),
                           [&](const PingPongScratchEntry &entry) {
                               if(!idle(entry.lastUsed))
                                   return false;
                               ++stats.scratchReaps;
                               return true;
                           }),
            pingPongScratch.end());
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        if(areaScratch && idle(areaScratchUsed)) {
            krkr::render_metrics::AdjustRawTextureBytes(
                -RawScratchBytes(areaScratchWidth, areaScratchHeight, 16));
            SDL_ReleaseGPUTexture(dev,
                                  static_cast<SDL_GPUTexture *>(areaScratch));
            areaScratch = nullptr;
            areaScratchWidth = 0;
            areaScratchHeight = 0;
            areaScratchUsed = 0;
            ++stats.scratchReaps;
        }
        if(blurScratch && idle(blurScratchUsed)) {
            krkr::render_metrics::AdjustRawTextureBytes(
                -RawScratchBytes(blurScratchWidth, blurScratchHeight, 16));
            SDL_ReleaseGPUTexture(dev,
                                  static_cast<SDL_GPUTexture *>(blurScratch));
            blurScratch = nullptr;
            blurScratchWidth = 0;
            blurScratchHeight = 0;
            blurScratchUsed = 0;
            ++stats.scratchReaps;
        }
        if(stencilTexture && idle(stencilTextureUsed)) {
            const SDL_GPUTextureFormat format = DepthStencilFormat();
            krkr::render_metrics::AdjustRawTextureBytes(
                -RawTexelTextureBytes(format, stencilWidth, stencilHeight));
            SDL_ReleaseGPUTexture(
                dev, static_cast<SDL_GPUTexture *>(stencilTexture));
            stencilTexture = nullptr;
            stencilWidth = 0;
            stencilHeight = 0;
            stencilTextureUsed = 0;
            ++stats.scratchReaps;
        }
        if(gaussianScratch && idle(gaussianScratchUsed)) {
            krkr::render_metrics::AdjustRawTextureBytes(-RawScratchBytes(
                gaussianScratchWidth, gaussianScratchHeight, 4));
            SDL_ReleaseGPUTexture(dev, gaussianScratch);
            gaussianScratch = nullptr;
            gaussianScratchWidth = 0;
            gaussianScratchHeight = 0;
            gaussianScratchUsed = 0;
            ++stats.scratchReaps;
        }
        if(gaussianWeights && idle(gaussianWeightsUsed)) {
            krkr::render_metrics::AdjustRawTextureBytes(
                -RawScratchBytes(gaussianWeightsWidth, 1, 16));
            SDL_ReleaseGPUTexture(dev, gaussianWeights);
            gaussianWeights = nullptr;
            gaussianWeightsWidth = 0;
            gaussianWeightsData.clear();
            gaussianWeightsUsed = 0;
            ++stats.scratchReaps;
        }
    }

    Device::~Device() { Reset(); }

    void Device::Reset() {
        FlushDraws(krkr::render_metrics::FlushReason::Reset);
        clients.clear();
        // 常驻查表纹理与快照池都属于这个设备，必须在销毁设备前释放。
        // 快照池尤其容易漏：它只是混合路径内部的暂存纹理，`Owner` 又是同一个
        // Device 对象，所以 Create→Reset→Create 之后旧纹理句柄看起来"还在"，
        // 下一次双采样绘制会拿它去拷贝/采样（旧设备已销毁 →
        // UB，实测画出错值）。
        negativeMulTable.reset();
        opacityOnOpacityTable.reset();
        lookupTableAllocs = 0;
        // 模板附件也是本设备的纹理：Reset 后旧句柄不能再用（否则下一次
        // BeginStencil 会拿已销毁的附件去开渲染通道）。
        if(stencilTexture) {
            if(device) {
                krkr::render_metrics::AdjustRawTextureBytes(
                    -RawTexelTextureBytes(DepthStencilFormat(), stencilWidth,
                                          stencilHeight));
                SDL_ReleaseGPUTexture(
                    static_cast<SDL_GPUDevice *>(device),
                    static_cast<SDL_GPUTexture *>(stencilTexture));
            }
            stencilTexture = nullptr;
        }
        stencilTexture = nullptr;
        stencilWidth = stencilHeight = 0;
        stencilAllocs = 0;
        stencilTextureUsed = 0;
        stencilActive = false;
        stencilProbed = false;
        // 字形图集的页 region 指向本设备的纹理：设备重建后它们全部失效，必须
        // 让图集整清（generation+1、条目/页归零），否则会画出旧字形。
        TVPGlyphAtlasInvalidateAll();
        stencilCapable = false;
        stencilCompare = 0;
        stencilRef = 0;
        stencilWriteMask = 0;
        blendAtlas.reset();
        blendAtlasUsed = 0;
        snapshotScratch.reset();
        snapshotScratchWidth = 0;
        snapshotScratchHeight = 0;
        snapshotScratchUsed = 0;
        snapshotScratchGray.reset();
        snapshotScratchGrayWidth = 0;
        snapshotScratchGrayHeight = 0;
        snapshotScratchGrayUsed = 0;
        pingPongScratch.clear();
        // 权重重采样的暂存纹理与权重表同样属于本设备：漏掉会在
        // Create→Reset→Create 后拿旧设备的句柄去采样。
        resampleScratch.reset();
        resampleScratchWidth = 0;
        resampleScratchHeight = 0;
        resampleScratchUsed = 0;
        resampleWeightSw = 0;
        resampleWeightSh = 0;
        resampleWeightDw = 0;
        resampleWeightDh = 0;
        resampleWeightMode = -1;
        divTable.reset();
        recipTable.reset();
        blurScratchWidth = 0;
        blurScratchHeight = 0;
        blurScratchUsed = 0;
        areaScratchUsed = 0;
        gaussianScratchUsed = 0;
        gaussianWeightsUsed = 0;
        scratchEpoch = 1;
        evenTable.reset();
        evenTableArea = 0;
        // 转场 BlendTable 也是本设备的纹理（Reset 之后旧句柄不能再用）。
        univTransTable.reset();
        univTransTableValid = false;
        if(device) {
            auto *dev = static_cast<SDL_GPUDevice *>(device);
            // 缓存的呈现资源可能还被在途命令缓冲引用：必须等 GPU 空闲再释放，
            // 否则 Metal/Vulkan 会读到已销毁的 pipeline/sampler。
            krkr::render_metrics::MeasureIdleWait([&] {
                return krkr::frame_stats::Measure(
                    &krkr::frame_stats::Counters::wait, SDL_WaitForGPUIdle,
                    dev);
            });
            if(meshCompute)
                ReleaseMeshCompute(meshCompute);
            if(alphaCompute) {
                SDL_ReleaseGPUComputePipeline(dev, alphaCompute);
                alphaCompute = nullptr;
            }
            if(blurScratch) {
                krkr::render_metrics::AdjustRawTextureBytes(
                    -RawScratchBytes(blurScratchWidth, blurScratchHeight, 16));
                SDL_ReleaseGPUTexture(
                    dev, static_cast<SDL_GPUTexture *>(blurScratch));
                blurScratch = nullptr;
            }
            if(areaScratch) {
                krkr::render_metrics::AdjustRawTextureBytes(
                    -RawScratchBytes(areaScratchWidth, areaScratchHeight, 16));
                SDL_ReleaseGPUTexture(
                    dev, static_cast<SDL_GPUTexture *>(areaScratch));
                areaScratch = nullptr;
            }
            areaScratchWidth = 0;
            areaScratchHeight = 0;
            auto releasePipeline = [dev](SDL_GPUGraphicsPipeline *&pipeline) {
                if(pipeline)
                    SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
                pipeline = nullptr;
            };
            ReleaseOperatorResources(dev);
            for(auto &entry : meshGeometryCache) {
                if(entry.buffer)
                    SDL_ReleaseGPUBuffer(dev, entry.buffer);
                entry.buffer = nullptr;
            }
            meshGeometryIndex.clear();
            meshGeometryCache.clear();
            for(auto &slot : meshFreeBuffers)
                if(slot.buffer)
                    SDL_ReleaseGPUBuffer(dev, slot.buffer);
            meshFreeBuffers.clear();
            meshFreeBytes = 0;
            meshGeometryBytes = 0;
            meshGeometryClock = 0;
            releasePipeline(blendPipeline);
            releasePipeline(instancePipeline);
            releasePipeline(areaHorizontal);
            releasePipeline(areaVertical);
            for(auto &mode : rectPipelines)
                for(auto &pipeline : mode)
                    releasePipeline(pipeline);
            for(auto &format : fillPipelines)
                for(auto &blend : format)
                    for(auto &pipeline : blend)
                        releasePipeline(pipeline);
            if(nearestSampler)
                SDL_ReleaseGPUSampler(dev, nearestSampler);
            nearestSampler = nullptr;
            for(auto &pipeline : warpPipelines) {
                if(pipeline)
                    SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
                pipeline = nullptr;
            }
            if(warpSampler)
                SDL_ReleaseGPUSampler(dev, warpSampler);
            warpSampler = nullptr;
            warpWeights.reset();
            if(warpVertices)
                SDL_ReleaseGPUBuffer(
                    dev, static_cast<SDL_GPUBuffer *>(warpVertices));
            warpVertices = nullptr;
            warpVertexBytes = 0;
            if(warpUpload)
                SDL_ReleaseGPUTransferBuffer(
                    dev, static_cast<SDL_GPUTransferBuffer *>(warpUpload));
            warpUpload = nullptr;
            warpUploadBytes = 0;
            for(auto *cache : { &areaX, &areaY }) {
                for(auto &entry : cache->entries) {
                    if(entry.texture) {
                        krkr::render_metrics::AdjustRawTextureBytes(
                            -RawScratchBytes(entry.width, entry.taps, 16));
                        SDL_ReleaseGPUTexture(dev, entry.texture);
                    }
                }
                *cache = {};
            }
            if(resampleWeights) {
                krkr::render_metrics::AdjustRawTextureBytes(
                    -RawScratchBytes(resampleWeightsWidth, kWeightRows, 16));
                SDL_ReleaseGPUTexture(
                    dev, static_cast<SDL_GPUTexture *>(resampleWeights));
            }
            resampleWeights = nullptr;
            resampleWeightsWidth = 0;
            for(const auto &entry : presentPipelines)
                SDL_ReleaseGPUGraphicsPipeline(
                    dev,
                    static_cast<SDL_GPUGraphicsPipeline *>(entry.pipeline));
            presentPipelines.clear();
            for(const auto &entry : postPipelines)
                SDL_ReleaseGPUGraphicsPipeline(
                    dev,
                    static_cast<SDL_GPUGraphicsPipeline *>(entry.pipeline));
            postPipelines.clear();
            if(presentSampler)
                SDL_ReleaseGPUSampler(
                    dev, static_cast<SDL_GPUSampler *>(presentSampler));
            if(presentLinearSampler)
                SDL_ReleaseGPUSampler(
                    dev, static_cast<SDL_GPUSampler *>(presentLinearSampler));
            presentSampler = nullptr;
            presentLinearSampler = nullptr;
            SDL_DestroyGPUDevice(static_cast<SDL_GPUDevice *>(device));
            device = nullptr;
        }
    }

    namespace {
        // Capture diagnostics from the real SDL device creation; no extra probe
        // or loader.
        class SdlGpuLog {
            SDL_LogOutputFunction previous = nullptr;
            void *previousData = nullptr;
            bool installed = false;

            static void SDLCALL Output(void *data, int category,
                                       SDL_LogPriority priority,
                                       const char *message) {
                const auto &scope = *static_cast<SdlGpuLog *>(data);
                if(scope.previous)
                    scope.previous(scope.previousData, category, priority,
                                   message);
                if(category != SDL_LOG_CATEGORY_GPU &&
                   priority < SDL_LOG_PRIORITY_WARN)
                    return;
                const auto level = priority >= SDL_LOG_PRIORITY_ERROR
                    ? TVPLogLevel::Error
                    : priority >= SDL_LOG_PRIORITY_WARN ? TVPLogLevel::Warn
                                                        : TVPLogLevel::Info;
                TVPWriteFileLog(level, "sdl", message ? message : "");
            }

        public:
            SdlGpuLog() {
                if(!TVPIsFileLogEnabled())
                    return;
                SDL_GetLogOutputFunction(&previous, &previousData);
                SDL_SetLogOutputFunction(Output, this);
                installed = true;
            }
            ~SdlGpuLog() {
                if(installed) {
                    SDL_SetLogOutputFunction(previous, previousData);
                    TVPFlushFileLog();
                }
            }
        };
    } // namespace

    bool Device::Create() {
        Reset();
        lastError.clear();
        TVPLog(TVPLogLevel::Info, "gpu", "SDL GPU initialization");
        if(!Supported()) {
            lastError = "shader toolchain was unavailable at build time";
            TVPLog(TVPLogLevel::Error, "gpu", lastError);
            return false;
        }
        SdlGpuLog sdlLog;
        // 调试模式会打开后端验证层，诊断时用 KRKR2_GPU_DEBUG=1 启用；
        // 0/false/off/no 关闭（开关语义见 EnvSwitch.h）。
        const bool debugMode =
            krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_DEBUG", false);
        const auto props = SDL_CreateProperties();
        if(!props) {
            lastError =
                std::string("SDL_CreateProperties failed: ") + SDL_GetError();
            TVPLog(TVPLogLevel::Error, "gpu", lastError);
            return false;
        }
        const bool configured =
            ConfigureDeviceProperties(props, DeviceShaderFormats(), debugMode);
#if KRKR2_HAS_VULKAN_PREVIEW
        // Opt in before SDL selects a device. Failure must not prevent a
        // normal headless control session on drivers without Win32 interop.
        if(configured && EnvSwitchEnabled("KRKR2_EDITOR_PREVIEW", false)) {
            const char *extensions[] = { "VK_KHR_external_memory_win32",
                                         "VK_KHR_win32_keyed_mutex" };
            SDL_GPUVulkanOptions options{};
            options.vulkan_api_version = (1u << 22) | (1u << 12); // 1.1
            options.device_extension_count = 2;
            options.device_extension_names = extensions;
            constexpr auto key =
                SDL_PROP_GPU_DEVICE_CREATE_VULKAN_OPTIONS_POINTER;
            if(SDL_SetPointerProperty(props, key, &options)) {
                device = SDL_CreateGPUDeviceWithProperties(props);
                SDL_ClearProperty(props, key);
                if(device && std::strcmp(DriverName(), "vulkan") == 0)
                    SDL_SetBooleanProperty(
                        SDL_GetGPUDeviceProperties(
                            static_cast<SDL_GPUDevice *>(device)),
                        PreviewProperty, true);
            }
        }
#endif
        if(configured && !device)
            device = SDL_CreateGPUDeviceWithProperties(props);
        if(!device)
            lastError =
                std::string(configured
                                ? "SDL_CreateGPUDeviceWithProperties failed: "
                                : "SDL GPU property configuration failed: ") +
                SDL_GetError();
        SDL_DestroyProperties(props);
        if(!device) {
            TVPLog(TVPLogLevel::Error, "gpu", lastError);
            TVPFlushFileLog();
            return false;
        }
        const auto gpuProperties =
            SDL_GetGPUDeviceProperties(static_cast<SDL_GPUDevice *>(device));
        TVPLogFmt(
            TVPLogLevel::Info, "gpu", "SDL GPU: {} backend={} driver={}",
            SDL_GetStringProperty(gpuProperties,
                                  SDL_PROP_GPU_DEVICE_NAME_STRING, "unknown"),
            SDL_GetGPUDeviceDriver(static_cast<SDL_GPUDevice *>(device)),
            SDL_GetStringProperty(gpuProperties,
                                  SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING,
                                  "unknown"));
        if(EnvSwitchEnabled("KRKR2_MOTION_PARTIAL_UPLOAD", false))
            SDL_SetBooleanProperty(gpuProperties, "krkr.mesh.partial", true);
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        const bool alphaStorageSupported = DriverName() &&
            (std::strcmp(DriverName(), "vulkan") == 0 ||
             std::strcmp(DriverName(), "metal") == 0) &&
            SDL_GPUTextureSupportsFormat(dev,
                                         SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                         SDL_GPU_TEXTURETYPE_2D,
                                         AlphaStorageUsage);
        if(EnvSwitchEnabled("KRKR2_GPU_ALPHA_COMPUTE", true) &&
           alphaStorageSupported) {
            SDL_GPUComputePipelineCreateInfo info{};
#if defined(TVP_PLATFORM_MACOS)
            info.code = reinterpret_cast<const Uint8 *>(kGpuAlphaCompMsl);
            info.code_size = std::strlen(kGpuAlphaCompMsl);
            info.entrypoint = "main0";
            info.format = SDL_GPU_SHADERFORMAT_MSL;
#else
            info.code = kGpuAlphaCompSpirv;
            info.code_size = kGpuAlphaCompSpirvSize;
            info.entrypoint = "main";
            info.format = SDL_GPU_SHADERFORMAT_SPIRV;
#endif
            info.num_samplers = 3;
            info.num_readwrite_storage_textures = 1;
            info.num_uniform_buffers = 1;
            info.threadcount_x = info.threadcount_y = 8;
            info.threadcount_z = 1;
            alphaCompute = SDL_CreateGPUComputePipeline(dev, &info);
        }
        if(krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_MESH", true)) {
            const auto properties = SDL_GetGPUDeviceProperties(
                static_cast<SDL_GPUDevice *>(device));
            krkr::mesh::activeDevices.fetch_add(1, std::memory_order_relaxed);
            SDL_SetPointerPropertyWithCleanup(
                properties, "krkr.mesh.active", device,
                [](void *, void *) {
                    krkr::mesh::activeDevices.fetch_sub(
                        1, std::memory_order_relaxed);
                },
                nullptr);
            SDL_SetBooleanProperty(properties, "krkr.mesh.compute", true);
            if(DriverName() && std::strcmp(DriverName(), "vulkan") == 0 &&
               EnvSwitchEnabled("KRKR2_GPU_MESH_UNIFORM", true))
                SDL_SetBooleanProperty(properties, "krkr.mesh.uniform", true);
        }
        return true;
    }

    const char *Device::DriverName() const {
        if(!device)
            return nullptr;
        return SDL_GetGPUDeviceDriver(static_cast<SDL_GPUDevice *>(device));
    }

    SDL_GPUTextureFormat Device::DepthStencilFormat() const {
        const char *driver = DriverName();
        if(driver && std::strcmp(driver, "metal") == 0)
            return SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;
        return SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
    }

    // ---------------------------------------------------------------------
    // 共享设备：引擎合成与窗口呈现共用一个 SDL_GPUDevice。
    // 跨设备采样是 SDL 的未定义行为（Metal 上能跑只是"恰好同一个
    // MTLDevice"），而所有平台的窗口呈现都用 GPU swapchain，因此设备必须
    // 共享而不是各建一个。
    // ---------------------------------------------------------------------
    namespace {
        struct SharedDeviceHolder {
            // 对象故意不交给静态析构：纹理与窗口持有裸 Device*，设备对象必须
            // 活到进程结束，只有 SDL 句柄由 ResetSharedDevice() 显式释放。
            Device *device = new Device();
            // 创建与销毁串行化：纹理创建可能来自加载线程，销毁发生在宿主退出。
            std::mutex mutex;
            std::vector<std::weak_ptr<SharedDeviceResetObserver>> observers;
            // 创建失败（例如构建期没有着色器）后不再重试，避免每次取设备都
            // 尝试创建 SDL_GPUDevice。成功创建过再被销毁则允许重建——
            // 同一进程内先后跑 headless 与窗口宿主时才不会静默降级。
            bool creationFailed = false;
            int createCount = 0;
            // 设备存活期间持有的 SDL_INIT_VIDEO 引用：SDL_VideoQuit() 会
            // 卸载 Vulkan loader，而设备要活到进程结束（见
            // AcquireSharedDevice / ResetSharedDevice）。
            bool videoPinned = false;
        };

        SharedDeviceHolder &Shared() {
            static SharedDeviceHolder holder;
            return holder;
        }

        // 引擎的退出可能在帧更新里直接结束进程（`System.exit()` 与"关掉最后
        // 一个窗口"都会走 tTVPApplication::Run → TVPSystemUninit →
        // TVPExitApplication → exit()），宿主 Run() 尾部的收尾因此不一定执行。
        // 把释放挂到 at-exit 链上，让两条路径都显式销毁共享设备。
        void ResetSharedDeviceAtExit() { ResetSharedDevice(); }
    } // namespace

    Device *AcquireSharedDevice() {
        auto &shared = Shared();
        std::lock_guard<std::mutex> lock(shared.mutex);
        if(shared.device->Valid())
            return shared.device;
        if(shared.creationFailed)
            return nullptr;
        // The Vulkan backend loads its loader through the video subsystem.
        // Headless/unit callers can reach MotionPlayer compute before any
        // window initializes video, so pin the subsystem before creating the
        // device instead of only after it succeeds.
        if(!shared.videoPinned && SDL_InitSubSystem(SDL_INIT_VIDEO))
            shared.videoPinned = true;
        if(!shared.device->Create()) {
            shared.creationFailed = true;
            if(shared.videoPinned) {
                shared.videoPinned = false;
                SDL_QuitSubSystem(SDL_INIT_VIDEO);
            }
            return nullptr;
        }
        // SDL_GPU 设备依赖 VIDEO 子系统：当外部（测试夹具、窗口宿主）把
        // SDL_INIT_VIDEO 的引用计数退到 0 时，SDL_VideoQuit() 会卸载
        // Vulkan loader，而这里创建的设备要活到进程结束，其函数指针会全部
        // 指向已卸载的库（下一次 vk* 调用即访问违例，表现为单进程多用例的
        // 顺序依赖崩溃）。设备存活期间由本模块持有一个 VIDEO 引用，
        // ResetSharedDevice() 销毁设备后再释放。
        krkr::launch::CaptureLogGpu(
            static_cast<SDL_GPUDevice *>(shared.device->Handle()));
        ++shared.createCount;
        // 只登记一次；CLEANUP 优先级在排序后最后执行，保证此时其它清理
        // （含窗口与纹理）都已完成。
        static bool atExitRegistered = false;
        if(!atExitRegistered) {
            atExitRegistered = true;
            TVPAddAtExitHandler(TVP_ATEXIT_PRI_CLEANUP,
                                &ResetSharedDeviceAtExit);
        }
        // 自证：整个进程只创建这一台 SDL_GPUDevice，句柄可与呈现侧的日志对拍。
        std::fprintf(stderr,
                     "[gpu] shared SDL_GPUDevice created: driver=%s "
                     "handle=%p (count=%d)\n",
                     shared.device->DriverName(),
                     static_cast<const void *>(shared.device->Handle()),
                     shared.createCount);
        return shared.device;
    }

    Device *CurrentSharedDevice() {
        auto &shared = Shared();
        std::lock_guard<std::mutex> lock(shared.mutex);
        return shared.device->Valid() ? shared.device : nullptr;
    }

    bool ObserveSharedDeviceReset(
        SDL_GPUDevice *device,
        const std::shared_ptr<SharedDeviceResetObserver> &observer) {
        auto &shared = Shared();
        std::lock_guard<std::mutex> lock(shared.mutex);
        if(!device || !observer || device != shared.device->Handle())
            return false;
        auto &list = shared.observers;
        list.erase(
            std::remove_if(list.begin(), list.end(),
                           [](const auto &item) { return item.expired(); }),
            list.end());
        list.emplace_back(observer);
        return true;
    }

    int SharedDeviceCreateCount() {
        auto &shared = Shared();
        std::lock_guard<std::mutex> lock(shared.mutex);
        return shared.createCount;
    }

    std::string SharedDeviceLastError() {
        auto &shared = Shared();
        std::lock_guard<std::mutex> lock(shared.mutex);
        return shared.device->LastError();
    }

    void ResetSharedDevice() {
        auto &shared = Shared();
        std::lock_guard<std::mutex> lock(shared.mutex);
        if(!shared.device->Valid())
            return; // 从未创建或已销毁：重复调用是空操作，不重复打印。
        for(const auto &item : shared.observers) {
            if(auto observer = item.lock())
                observer->BeforeDeviceReset();
        }
        shared.observers.clear();
        // 与创建日志配对，用来证明"创建一次、销毁一次"。Device::Reset() 内部
        // 先 SDL_WaitForGPUIdle 再释放缓存管线与设备，调用方必须保证此时已经
        // 没有窗口或纹理在使用它。
        std::fprintf(stderr,
                     "[gpu] shared SDL_GPUDevice destroyed (created=%d)\n",
                     shared.createCount);
        shared.device->Reset();
        if(shared.videoPinned) {
            shared.videoPinned = false;
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
        }
    }

    void AdvanceSharedScratchEpoch() {
        auto &shared = Shared();
        std::lock_guard<std::mutex> lock(shared.mutex);
        if(shared.device->Valid())
            shared.device->AdvanceScratchEpoch();
    }

    bool Device::SelfTest(unsigned width, unsigned height,
                          std::vector<uint8_t> &rgba) {
        if(!Valid() || width == 0 || height == 0) {
            lastError = "device is not created";
            return false;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        const Uint32 bytesPerRow = width * 4u;

        SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                         VertexBlob(), 0, lastError);
        SDL_GPUShader *fs = CreateShader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT,
                                         SolidFragmentBlob(), 0, lastError);
        if(!vs || !fs) {
            if(vs)
                SDL_ReleaseGPUShader(dev, vs);
            if(fs)
                SDL_ReleaseGPUShader(dev, fs);
            return false;
        }

        SDL_GPUGraphicsPipelineCreateInfo pipe{};
        pipe.vertex_shader = vs;
        pipe.fragment_shader = fs;
        pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pipe.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;

        SDL_GPUColorTargetDescription color{};
        color.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        color.blend_state.enable_blend = false;
        color.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R |
            SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B |
            SDL_GPU_COLORCOMPONENT_A;
        pipe.target_info.color_target_descriptions = &color;
        pipe.target_info.num_color_targets = 1;

        SDL_GPUGraphicsPipeline *pipeline =
            CreateGraphicsPipelineMeasured(dev, &pipe);
        SDL_ReleaseGPUShader(dev, vs);
        SDL_ReleaseGPUShader(dev, fs);
        if(!pipeline) {
            lastError = std::string("SDL_CreateGPUGraphicsPipeline failed: ") +
                SDL_GetError();
            return false;
        }

        SDL_GPUTextureCreateInfo texInfo{};
        texInfo.type = SDL_GPU_TEXTURETYPE_2D;
        texInfo.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        texInfo.usage =
            SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        texInfo.width = width;
        texInfo.height = height;
        texInfo.layer_count_or_depth = 1;
        texInfo.num_levels = 1;
        texInfo.sample_count = SDL_GPU_SAMPLECOUNT_1;
        SDL_GPUTexture *target = SDL_CreateGPUTexture(dev, &texInfo);
        if(!target) {
            lastError =
                std::string("SDL_CreateGPUTexture failed: ") + SDL_GetError();
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }

        SDL_GPUTransferBufferCreateInfo bufInfo{};
        bufInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        bufInfo.size = bytesPerRow * height;
        SDL_GPUTransferBuffer *readback =
            SDL_CreateGPUTransferBuffer(dev, &bufInfo);
        if(!readback) {
            lastError = std::string("SDL_CreateGPUTransferBuffer failed: ") +
                SDL_GetError();
            SDL_ReleaseGPUTexture(dev, target);
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }

        SDL_GPUCommandBuffer *cmd = frame_stats::AcquireGPUCommandBuffer(dev);
        if(!cmd) {
            lastError = std::string("SDL_AcquireGPUCommandBuffer failed: ") +
                SDL_GetError();
            SDL_ReleaseGPUTransferBuffer(dev, readback);
            SDL_ReleaseGPUTexture(dev, target);
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }

        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = target;
        targetInfo.load_op = SDL_GPU_LOADOP_CLEAR;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        targetInfo.clear_color.r = 0.0f;
        targetInfo.clear_color.g = 0.0f;
        targetInfo.clear_color.b = 0.0f;
        targetInfo.clear_color.a = 1.0f;
        SDL_GPURenderPass *pass =
            frame_stats::BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        SDL_GPUCopyPass *copy = frame_stats::BeginGPUCopyPass(cmd);
        SDL_GPUTextureRegion region{};
        region.texture = target;
        region.w = width;
        region.h = height;
        region.d = 1;
        SDL_GPUTextureTransferInfo dst{};
        dst.transfer_buffer = readback;
        dst.pixels_per_row = width;
        dst.rows_per_layer = height;
        if(auto *stats = frame_stats::current)
            stats->gpu.readbackBytes += bufInfo.size;
        SDL_DownloadFromGPUTexture(copy, &region, &dst);
        krkr::render_metrics::RecordDownload(
            krkr::render_metrics::TransferKind::Texture,
            static_cast<std::uint64_t>(bytesPerRow) * height);
        SDL_EndGPUCopyPass(copy);

        SDL_GPUFence *fence = SubmitAndAcquireFenceWithPendingUploads(
            cmd, krkr::render_metrics::SubmitReason::SelfTest);
        if(!fence) {
            lastError = std::string("SDL_SubmitGPUCommandBuffer failed: ") +
                SDL_GetError();
            SDL_ReleaseGPUTransferBuffer(dev, readback);
            SDL_ReleaseGPUTexture(dev, target);
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }
        ++Transfers().fenceWaits;
        krkr::render_metrics::MeasureFenceWait(
            krkr::render_metrics::FenceReason::SelfTest, [&] {
                return krkr::frame_stats::Measure(
                    &krkr::frame_stats::Counters::readbackWait,
                    SDL_WaitForGPUFences, dev, true, &fence, 1);
            });
        SDL_ReleaseGPUFence(dev, fence);

        bool ok = false;
        void *mapped = SDL_MapGPUTransferBuffer(dev, readback, false);
        if(mapped) {
            rgba.resize(bytesPerRow * height);
            std::memcpy(rgba.data(), mapped, rgba.size());
            SDL_UnmapGPUTransferBuffer(dev, readback);
            ok = true;
        } else {
            lastError = std::string("SDL_MapGPUTransferBuffer failed: ") +
                SDL_GetError();
        }

        SDL_ReleaseGPUTransferBuffer(dev, readback);
        SDL_ReleaseGPUTexture(dev, target);
        SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
        return ok;
    }
} // namespace krkr::sdl::gpu

// ---------------------------------------------------------------------------
// Texture：GPU 资源与按需分配的 CPU 镜像。
// ---------------------------------------------------------------------------
namespace krkr::sdl::gpu {
    // ---- P6 传输批量化（t3）的线程本地队列 ----
    //
    // 只做"合并提交"：数据每次都真的搬，计数在 flush 时按块记，不引入缓存或
    // CPU 旁路。队列是 thread_local 的：绘制/上传都在宿主主线程，单测可能分线程
    // 跑，各线程各排各的批，互不影响。
    namespace {
        // 与 SDL_GPU 的 512 字节拷贝偏移对齐要求一致。
        size_t AlignTransferOffset(size_t value) {
            return (value + 511u) & ~static_cast<size_t>(511u);
        }

        struct PendingUploadItem {
            Texture *texture = nullptr;
            void *gpuTexture = nullptr;
            tTVPRect rc;
            size_t offset = 0; // staging 里的字节偏移（512 对齐）
            size_t rowBytes = 0;
            int cols = 0;
            int rows = 0;
        };
        struct PendingUploadBatch {
            SDL_GPUDevice *device = nullptr;
            std::vector<uint8_t> staging;
            std::vector<PendingUploadItem> items;
            bool flushing = false;
        };
        PendingUploadBatch &UploadBatchState() {
            static thread_local PendingUploadBatch batch;
            return batch;
        }

        // 统计口（实现在文件后面的匿名命名空间里，这里先声明以便队列/提交
        // 辅助函数使用）。
        TransferStats &Transfers();
        void NoteLocalUpload(long long bytes);
        void NoteReadback(long long bytes, bool rect);
        void NoteWholeUpload(UploadOrigin origin, long long bytes);
        void NoteSupplyUploadBatch(long long items, long long bytes);
    } // namespace

    Texture::Texture(Device &device, int width, int height, const void *pixels,
                     int pitch, bool opaque, TVPTextureFormat::e format) :
        iTVPTexture2D(width, height), Owner(&device), Opaque(opaque),
        Format(format) {
        // GPU-only 纹理（快照/暂存/重采样）不预分配 CPU 镜像；只有传入内容或
        // 之后真正发生 CPU 访问/整帧下载时才分配 Pixels。
        if(pixels && pitch > 0) {
            EnsurePixels();
            const size_t rowBytes = static_cast<size_t>(GetPitch());
            for(int y = 0; y < height; ++y) {
                std::memcpy(Pixels.data() + static_cast<size_t>(y) * rowBytes,
                            static_cast<const uint8_t *>(pixels) +
                                static_cast<size_t>(y) *
                                    static_cast<size_t>(pitch),
                            rowBytes);
            }
        }
    }

    void Texture::EnsurePixels() {
        if(!Pixels.empty())
            return;
        Pixels.assign(static_cast<size_t>(Width) * static_cast<size_t>(Height) *
                          static_cast<size_t>(BytesPerPixel()),
                      0);
        krkr::render_metrics::AdjustCpuMirrorBytes(
            static_cast<long long>(Pixels.size()));
    }

    Texture::~Texture() {
        // 已编码的拷贝由 SDL 持有资源，析构后不再回调纹理。
        for(size_t i = 0; i < draws.uploadCount; ++i)
            if(draws.uploads[i] == this)
                draws.uploads[i] = nullptr;
        if(draws.blendSnapshot == this || draws.copySource == this ||
           (GpuTexture &&
            (draws.target == GpuTexture ||
             (draws.client &&
              draws.client->References(
                  static_cast<SDL_GPUTexture *>(GpuTexture))))))
            EndDrawPass();
        // 队列里的供给上传还引用着这张纹理：先把它们落盘再释放 GPU 纹理，
        // 否则批里的 Texture*/GPU 句柄会悬垂（flush 之后立刻丢弃也无害）。
        if(UploadBatchPending())
            FlushPendingUploads();
        if(GpuTexture) {
            krkr::render_metrics::AdjustTextureBytes(
                -static_cast<long long>(Width) *
                static_cast<long long>(Height) *
                static_cast<long long>(BytesPerPixel()));
        }
        if(!Pixels.empty()) {
            krkr::render_metrics::AdjustCpuMirrorBytes(
                -static_cast<long long>(Pixels.size()));
            Pixels.clear();
        }
        auto *dev = static_cast<SDL_GPUDevice *>(Owner->Handle());
        if(dev) {
            if(GpuTexture)
                SDL_ReleaseGPUTexture(
                    dev, static_cast<SDL_GPUTexture *>(GpuTexture));
            if(UploadBuffer)
                SDL_ReleaseGPUTransferBuffer(
                    dev, static_cast<SDL_GPUTransferBuffer *>(UploadBuffer));
        }
    }

    const void *Texture::GetScanLineForRead(tjs_uint l) {
        if(l >= static_cast<tjs_uint>(Height))
            return nullptr;
        if(!CpuValid)
            Download();
        EnsurePixels();
        return Pixels.data() + static_cast<size_t>(l) * BytesPerPixel() * Width;
    }

    void *Texture::GetScanLineForWrite(tjs_uint l) {
        if(l >= static_cast<tjs_uint>(Height))
            return nullptr;
        MarkCpuModified();
        EnsurePixels();
        return Pixels.data() + static_cast<size_t>(l) * BytesPerPixel() * Width;
    }

    uint32_t Texture::GetPoint(int x, int y) {
        if(x < 0 || y < 0 || x >= Width || y >= Height)
            return 0;
        if(!CpuValid)
            Download();
        EnsurePixels();
        const size_t offset =
            (static_cast<size_t>(y) * Width + x) * BytesPerPixel();
        if(BytesPerPixel() == 1)
            return Pixels[offset];
        uint32_t value = 0;
        std::memcpy(&value, Pixels.data() + offset, 4);
        return value;
    }

    void Texture::SetPoint(int x, int y, uint32_t clr) {
        if(x < 0 || y < 0 || x >= Width || y >= Height)
            return;
        MarkCpuModified();
        EnsurePixels();
        const size_t offset =
            (static_cast<size_t>(y) * Width + x) * BytesPerPixel();
        if(BytesPerPixel() == 1)
            Pixels[offset] = static_cast<uint8_t>(clr);
        else
            std::memcpy(Pixels.data() + offset, &clr, 4);
    }

    void Texture::Update(const void *pixel, TVPTextureFormat::e format,
                         int pitch, const tTVPRect &rc) {
        // Gray(8bpp) 与 RGBA(32bpp) 都支持；二者不能混用。
        if(!pixel || format != Format)
            return;
        const int left = std::max(0, static_cast<int>(rc.left));
        const int top = std::max(0, static_cast<int>(rc.top));
        const int right = std::min(Width, static_cast<int>(rc.right));
        const int bottom = std::min(Height, static_cast<int>(rc.bottom));
        if(left >= right || top >= bottom)
            return;
        MarkCpuModified();
        EnsurePixels();
        const size_t bpp = static_cast<size_t>(BytesPerPixel());
        const size_t rowBytes = static_cast<size_t>(right - left) * bpp;
        for(int y = top; y < bottom; ++y) {
            const auto *src = static_cast<const uint8_t *>(pixel) +
                static_cast<size_t>(y - top) * static_cast<size_t>(pitch) +
                static_cast<size_t>(left) * bpp;
            std::memcpy(Pixels.data() +
                            (static_cast<size_t>(y) * Width + left) * bpp,
                        src, rowBytes);
        }
    }

    krkr::render::TextureFrame Texture::GetPresentationFrame() {
        if(!CpuValid)
            Download();
        EnsurePixels();
        return krkr::render::RGBAFrame{
            static_cast<unsigned>(Width), static_cast<unsigned>(Height),
            Pixels.data(), static_cast<std::ptrdiff_t>(Width) * 4
        };
    }

    bool Texture::EnsureAllocated() {
        auto *dev = static_cast<SDL_GPUDevice *>(Owner->Handle());
        if(!dev)
            return false;
        if(GpuTexture)
            return true;
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = GpuFormat();
        AlphaStorage = Owner->alphaCompute && Format == TVPTextureFormat::RGBA;
        info.usage = AlphaStorage ? AlphaStorageUsage : ColorUsage;
        info.width = static_cast<Uint32>(Width);
        info.height = static_cast<Uint32>(Height);
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        info.sample_count = SDL_GPU_SAMPLECOUNT_1;
        GpuTexture = SDL_CreateGPUTexture(dev, &info);
        if(!GpuTexture && AlphaStorage) {
            AlphaStorage = false;
            info.usage = ColorUsage;
            GpuTexture = SDL_CreateGPUTexture(dev, &info);
        }
        if(GpuTexture) {
            krkr::render_metrics::AdjustTextureBytes(
                static_cast<long long>(Width) * static_cast<long long>(Height) *
                static_cast<long long>(BytesPerPixel()));
        }
        return GpuTexture != nullptr;
    }

    void *Texture::DeviceHandle() const { return Owner->Handle(); }

    bool Texture::Upload() { return Upload(UploadOrigin::Draw); }

    bool Texture::Upload(UploadOrigin origin) {
        auto *dev = static_cast<SDL_GPUDevice *>(Owner->Handle());
        if(!dev)
            return false;
        if(GpuTexture && GpuValid)
            return true;
        EnsurePixels();

        if(!EnsureAllocated() ||
           !UploadRows(tTVPRect(0, 0, Width, Height), nullptr))
            return false;
        NoteWholeUpload(origin, static_cast<long long>(Pixels.size()));
        return true;
    }

    void Texture::UpdateMirror(const void *pixel, TVPTextureFormat::e format,
                               int pitch, const tTVPRect &rc) {
        if(!pixel || format != Format || pitch <= 0)
            return;
        const int left = std::max(0, static_cast<int>(rc.left));
        const int top = std::max(0, static_cast<int>(rc.top));
        const int right = std::min(Width, static_cast<int>(rc.right));
        const int bottom = std::min(Height, static_cast<int>(rc.bottom));
        if(left >= right || top >= bottom)
            return;
        EnsurePixels();
        const auto bpp = static_cast<size_t>(BytesPerPixel());
        const size_t rowBytes = static_cast<size_t>(right - left) * bpp;
        for(int y = top; y < bottom; ++y) {
            const auto *srcRow = static_cast<const uint8_t *>(pixel) +
                static_cast<size_t>(y - top) * static_cast<size_t>(pitch);
            std::memcpy(Pixels.data() +
                            (static_cast<size_t>(y) * Width + left) * bpp,
                        srcRow, rowBytes);
        }
    }

    bool Texture::UploadRect(const tTVPRect &rc) {
        if(Format != TVPTextureFormat::RGBA && Format != TVPTextureFormat::Gray)
            return false;
        auto *dev = static_cast<SDL_GPUDevice *>(Owner->Handle());
        if(!dev || !GpuTexture || !GpuValid)
            return false; // 没有可增量的 GPU 副本：调用方退回整张上传
        EnsurePixels();
        return UploadRows(rc, nullptr);
    }

    bool Texture::UploadRows(const tTVPRect &rc, iTVPTexture2D *software) {
        TransferTimingScope timingScope(true);
        auto *dev = static_cast<SDL_GPUDevice *>(Owner->Handle());
        if(!dev || !GpuTexture)
            return false;
        const int left = std::max(0, static_cast<int>(rc.left));
        const int top = std::max(0, static_cast<int>(rc.top));
        const int right = std::min(Width, static_cast<int>(rc.right));
        const int bottom = std::min(Height, static_cast<int>(rc.bottom));
        if(left >= right || top >= bottom)
            return true;
        const int w = right - left;
        const int h = bottom - top;
        const auto bpp = static_cast<size_t>(BytesPerPixel());
        const size_t rowBytes = static_cast<size_t>(w) * bpp;
        if(rowBytes > UINT32_MAX / static_cast<size_t>(h))
            return false;
        const Uint32 total = static_cast<Uint32>(rowBytes * h);
        // 首传后交给 SDL 回收。只有后续脏区写入才值得保留缓冲，
        // 避免动画逐帧改写时重复分配；原生纹理沿用自己的缓冲。
        const bool oneShot = software && !GpuValid;
        auto release = [dev](SDL_GPUTransferBuffer *p) {
            SDL_ReleaseGPUTransferBuffer(dev, p);
        };
        std::unique_ptr<SDL_GPUTransferBuffer, decltype(release)> transient(
            nullptr, release);
        auto *buffer = static_cast<SDL_GPUTransferBuffer *>(UploadBuffer);
        if(oneShot || !buffer || uploadBufferBytes < total) {
            SDL_GPUTransferBufferCreateInfo bi{};
            bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
            bi.size = total;
            auto *fresh = SDL_CreateGPUTransferBuffer(dev, &bi);
            if(!fresh)
                return false;
            if(oneShot) {
                transient.reset(fresh);
            } else {
                if(buffer)
                    release(buffer);
                UploadBuffer = fresh;
                uploadBufferBytes = total;
            }
            buffer = fresh;
        }
        // 复用时必须轮换，不能覆盖仍有在途命令引用的数据。
        auto *mapped = static_cast<uint8_t *>(
            SDL_MapGPUTransferBuffer(dev, buffer, !oneShot));
        if(!mapped)
            return false;
        if(!software && w == Width) {
            std::memcpy(mapped,
                        Pixels.data() + static_cast<size_t>(top) * rowBytes,
                        total);
        } else {
            for(int y = top; y < bottom; ++y) {
                const auto *row = software
                    ? static_cast<const uint8_t *>(
                          software->GetScanLineForRead(y))
                    : Pixels.data() + static_cast<size_t>(y) * Width * bpp;
                if(!row) {
                    SDL_UnmapGPUTransferBuffer(dev, buffer);
                    return false;
                }
                std::memcpy(mapped + static_cast<size_t>(y - top) * rowBytes,
                            row + static_cast<size_t>(left) * bpp, rowBytes);
            }
        }
        SDL_UnmapGPUTransferBuffer(dev, buffer);
        SDL_GPUCommandBuffer *cmd = frame_stats::AcquireGPUCommandBuffer(dev);
        if(!cmd)
            return false;
        SDL_GPUCopyPass *copy = frame_stats::BeginGPUCopyPass(cmd);
        SDL_GPUTextureTransferInfo src{};
        src.transfer_buffer = buffer;
        src.offset = 0;
        src.pixels_per_row = static_cast<Uint32>(w);
        src.rows_per_layer = static_cast<Uint32>(h);
        SDL_GPUTextureRegion dst{};
        dst.texture = static_cast<SDL_GPUTexture *>(GpuTexture);
        dst.x = static_cast<Uint32>(left);
        dst.y = static_cast<Uint32>(top);
        dst.w = static_cast<Uint32>(w);
        dst.h = static_cast<Uint32>(h);
        dst.d = 1;
        if(auto *stats = frame_stats::current)
            stats->gpu.uploadBytes += total;
        SDL_UploadToGPUTexture(copy, &src, &dst, false);
        krkr::render_metrics::RecordUpload(
            krkr::render_metrics::TransferKind::Texture, total);
        SDL_EndGPUCopyPass(copy);
        if(!SubmitWithPendingUploads(
               cmd, krkr::render_metrics::SubmitReason::Upload))
            return false;
        GpuValid = true;
        if(software)
            CpuValid = false;
        ++Uploads;
        return true;
    }
    bool Texture::QueueSupplyUploadRect(const tTVPRect &rc, const void *pixels,
                                        int pitch) {
        if(!pixels || pitch <= 0)
            return false;
        if(Format != TVPTextureFormat::RGBA && Format != TVPTextureFormat::Gray)
            return false;
        auto *dev = static_cast<SDL_GPUDevice *>(Owner->Handle());
        if(!dev || !GpuTexture || !GpuValid)
            return false; // 没有可增量的 GPU 副本：调用方退回同步路径
        const int left = std::max(0, static_cast<int>(rc.left));
        const int top = std::max(0, static_cast<int>(rc.top));
        const int right = std::min(Width, static_cast<int>(rc.right));
        const int bottom = std::min(Height, static_cast<int>(rc.bottom));
        if(left >= right || top >= bottom)
            return true; // 空矩形：与软件侧 Update 一样是无操作
        PendingUploadBatch &batch = UploadBatchState();
        if(batch.flushing)
            return false;
        if(batch.device && batch.device != dev)
            FlushPendingUploads(); // 跨设备：先把上一批落盘
        batch.device = dev;
        const size_t bpp = static_cast<size_t>(BytesPerPixel());
        const size_t rowBytes = static_cast<size_t>(right - left) * bpp;
        const size_t offset = AlignTransferOffset(batch.staging.size());
        const size_t h = static_cast<size_t>(bottom - top);
        const size_t total = offset + rowBytes * h;
        if(total > UINT32_MAX)
            return false; // 超出单次提交上限：调用方退回同步路径
        batch.staging.resize(total);
        for(size_t y = 0; y < h; ++y) {
            const auto *srcRow = static_cast<const uint8_t *>(pixels) +
                y * static_cast<size_t>(pitch);
            std::memcpy(batch.staging.data() + offset + y * rowBytes, srcRow,
                        rowBytes);
        }
        PendingUploadItem item;
        item.texture = this;
        item.gpuTexture = GpuTexture;
        item.rc = tTVPRect(left, top, right, bottom);
        item.offset = offset;
        item.rowBytes = rowBytes;
        item.cols = right - left;
        item.rows = bottom - top;
        batch.items.push_back(item);
        CpuValid = false;
        return true;
    }

    bool Texture::DownloadRect(const tTVPRect &rc) {
        if(UploadBatchPending())
            FlushPendingUploads(); // 读 GPU 前先把排队的供给上传落盘
        auto *dev = static_cast<SDL_GPUDevice *>(Owner->Handle());
        if(!dev || !GpuTexture)
            return false;
        const int left = std::max(0, static_cast<int>(rc.left));
        const int top = std::max(0, static_cast<int>(rc.top));
        const int right = std::min(Width, static_cast<int>(rc.right));
        const int bottom = std::min(Height, static_cast<int>(rc.bottom));
        if(left >= right || top >= bottom)
            return true; // 空矩形：无操作
        const tTVPRect clipped(left, top, right, bottom);
        return DownloadRects(&clipped, 1);
    }

    // 同一消费点的多个矩形共享下载缓冲和 fence，不跨越 CPU 读操作。
    bool Texture::DownloadRects(const tTVPRect *rects, size_t count) {
        return DownloadRows(rects, count, nullptr);
    }

    bool Texture::DownloadRows(const tTVPRect *rects, size_t count,
                               iTVPTexture2D *software) {
        TransferTimingScope timingScope(false);
        if(UploadBatchPending())
            FlushPendingUploads(); // 读 GPU 前先把排队的供给上传落盘
        auto *dev = static_cast<SDL_GPUDevice *>(Owner->Handle());
        if(!dev || !GpuTexture || !rects || !count ||
           count > RectRegion::kMaxRects)
            return false;
        if(!software)
            EnsurePixels();
        const auto bpp = static_cast<size_t>(BytesPerPixel());
        Uint32 offsets[RectRegion::kMaxRects];
        uint64_t total = 0;
        for(size_t i = 0; i < count; ++i) {
            const auto &rc = rects[i];
            if(rc.left < 0 || rc.top < 0 || rc.right > Width ||
               rc.bottom > Height || rc.right <= rc.left || rc.bottom <= rc.top)
                return false;
            // 兼容要求纹理拷贝偏移按 512 字节对齐的设备。
            total = (total + 511) & ~uint64_t(511);
            if(total > UINT32_MAX)
                return false;
            offsets[i] = static_cast<Uint32>(total);
            total += uint64_t(rc.get_width()) * rc.get_height() * bpp;
            if(total > UINT32_MAX)
                return false;
        }

        SDL_GPUTransferBufferCreateInfo bi{};
        bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        bi.size = static_cast<Uint32>(total);
        SDL_GPUTransferBuffer *readback = SDL_CreateGPUTransferBuffer(dev, &bi);
        if(!readback)
            return false;

        SDL_GPUCommandBuffer *cmd = frame_stats::AcquireGPUCommandBuffer(dev);
        if(!cmd) {
            SDL_ReleaseGPUTransferBuffer(dev, readback);
            return false;
        }
        SDL_GPUCopyPass *copy = frame_stats::BeginGPUCopyPass(cmd);
        for(size_t i = 0; i < count; ++i) {
            const auto &rc = rects[i];
            SDL_GPUTextureRegion src{};
            src.texture = static_cast<SDL_GPUTexture *>(GpuTexture);
            src.x = rc.left;
            src.y = rc.top;
            src.w = rc.get_width();
            src.h = rc.get_height();
            src.d = 1;
            SDL_GPUTextureTransferInfo dst{};
            dst.transfer_buffer = readback;
            dst.offset = offsets[i];
            dst.pixels_per_row = src.w;
            dst.rows_per_layer = src.h;
            if(auto *stats = frame_stats::current)
                stats->gpu.readbackBytes += src.w * bpp * src.h;
            SDL_DownloadFromGPUTexture(copy, &src, &dst);
            krkr::render_metrics::RecordDownload(
                krkr::render_metrics::TransferKind::Texture,
                static_cast<std::uint64_t>(src.w) * src.h * bpp);
        }
        SDL_EndGPUCopyPass(copy);

        SDL_GPUFence *fence = SubmitAndAcquireFenceWithPendingUploads(
            cmd, krkr::render_metrics::SubmitReason::Readback);
        bool ok = false;
        if(fence) {
            ++Transfers().fenceWaits;
            const bool ready = krkr::render_metrics::MeasureFenceWait(
                krkr::render_metrics::FenceReason::Readback, [&] {
                    return krkr::frame_stats::Measure(
                        &krkr::frame_stats::Counters::readbackWait,
                        SDL_WaitForGPUFences, dev, true, &fence, 1);
                });
            SDL_ReleaseGPUFence(dev, fence);
            void *mapped = ready
                ? SDL_MapGPUTransferBuffer(dev, readback, false)
                : nullptr;
            if(mapped) {
                ok = true;
                for(size_t i = 0; i < count && ok; ++i) {
                    const auto &rc = rects[i];
                    auto *src =
                        static_cast<const uint8_t *>(mapped) + offsets[i];
                    const size_t rowBytes = rc.get_width() * bpp;
                    for(int y = rc.top; y < rc.bottom; ++y) {
                        auto *row = software
                            ? static_cast<uint8_t *>(
                                  software->GetScanLineForWrite(y))
                            : Pixels.data() +
                                static_cast<size_t>(y) * Width * bpp;
                        if(!row) {
                            ok = false;
                            break;
                        }
                        std::memcpy(row + static_cast<size_t>(rc.left) * bpp,
                                    src, rowBytes);
                        src += rowBytes;
                    }
                }
                SDL_UnmapGPUTransferBuffer(dev, readback);
                if(!software)
                    CpuValid = true;
            }
        }
        SDL_ReleaseGPUTransferBuffer(dev, readback);
        return ok;
    }

    bool Texture::Download() {
        TransferTimingScope timingScope(false);
        if(UploadBatchPending())
            FlushPendingUploads(); // 读 GPU 前先把排队的供给上传落盘
        auto *dev = static_cast<SDL_GPUDevice *>(Owner->Handle());
        if(!dev || !GpuTexture)
            return false;
        EnsurePixels();

        SDL_GPUTransferBufferCreateInfo bi{};
        bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        bi.size = static_cast<Uint32>(Pixels.size());
        SDL_GPUTransferBuffer *readback = SDL_CreateGPUTransferBuffer(dev, &bi);
        if(!readback)
            return false;

        SDL_GPUCommandBuffer *cmd = frame_stats::AcquireGPUCommandBuffer(dev);
        if(!cmd) {
            SDL_ReleaseGPUTransferBuffer(dev, readback);
            return false;
        }
        SDL_GPUCopyPass *copy = frame_stats::BeginGPUCopyPass(cmd);
        SDL_GPUTextureRegion src{};
        src.texture = static_cast<SDL_GPUTexture *>(GpuTexture);
        src.w = static_cast<Uint32>(Width);
        src.h = static_cast<Uint32>(Height);
        src.d = 1;
        SDL_GPUTextureTransferInfo dst{};
        dst.transfer_buffer = readback;
        dst.pixels_per_row = static_cast<Uint32>(Width);
        dst.rows_per_layer = static_cast<Uint32>(Height);
        if(auto *stats = frame_stats::current)
            stats->gpu.readbackBytes += bi.size;
        SDL_DownloadFromGPUTexture(copy, &src, &dst);
        krkr::render_metrics::RecordDownload(
            krkr::render_metrics::TransferKind::Texture,
            static_cast<std::uint64_t>(Width) * Height * BytesPerPixel());
        SDL_EndGPUCopyPass(copy);

        SDL_GPUFence *fence = SubmitAndAcquireFenceWithPendingUploads(
            cmd, krkr::render_metrics::SubmitReason::Readback);
        bool ok = false;
        if(fence) {
            ++Transfers().fenceWaits;
            krkr::render_metrics::MeasureFenceWait(
                krkr::render_metrics::FenceReason::Readback, [&] {
                    return krkr::frame_stats::Measure(
                        &krkr::frame_stats::Counters::readbackWait,
                        SDL_WaitForGPUFences, dev, true, &fence, 1);
                });
            SDL_ReleaseGPUFence(dev, fence);
            void *mapped = SDL_MapGPUTransferBuffer(dev, readback, false);
            if(mapped) {
                std::memcpy(Pixels.data(), mapped, Pixels.size());
                SDL_UnmapGPUTransferBuffer(dev, readback);
                CpuValid = true;
                ok = true;
            }
        }
        SDL_ReleaseGPUTransferBuffer(dev, readback);
        return ok;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    namespace {} // namespace

    bool Device::RenderTexture(Texture &texture, std::vector<uint8_t> &rgba) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(!texture.Upload(UploadOrigin::RenderTarget)) {
            lastError = "texture upload failed";
            return false;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        const auto width = texture.GetWidth();
        const auto height = texture.GetHeight();
        const Uint32 bytesPerRow = width * 4u;

        SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                         VertexBlob(), 0, lastError);
        SDL_GPUShader *fs = CreateShader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT,
                                         TextureFragmentBlob(), 1, lastError);
        if(!vs || !fs) {
            if(vs)
                SDL_ReleaseGPUShader(dev, vs);
            if(fs)
                SDL_ReleaseGPUShader(dev, fs);
            return false;
        }

        SDL_GPUGraphicsPipelineCreateInfo pipe{};
        pipe.vertex_shader = vs;
        pipe.fragment_shader = fs;
        pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pipe.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        SDL_GPUColorTargetDescription color{};
        color.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        color.blend_state.enable_blend = false;
        pipe.target_info.color_target_descriptions = &color;
        pipe.target_info.num_color_targets = 1;
        SDL_GPUGraphicsPipeline *pipeline =
            CreateGraphicsPipelineMeasured(dev, &pipe);
        SDL_ReleaseGPUShader(dev, vs);
        SDL_ReleaseGPUShader(dev, fs);
        if(!pipeline) {
            lastError = std::string("CreateGraphicsPipelineMeasured(textured) "
                                    "failed: ") +
                SDL_GetError();
            return false;
        }

        SDL_GPUSamplerCreateInfo si{};
        si.min_filter = SDL_GPU_FILTER_NEAREST;
        si.mag_filter = SDL_GPU_FILTER_NEAREST;
        si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        si.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        si.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        SDL_GPUSampler *sampler = SDL_CreateGPUSampler(dev, &si);
        if(!sampler) {
            lastError =
                std::string("SDL_CreateGPUSampler failed: ") + SDL_GetError();
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }

        SDL_GPUTextureCreateInfo texInfo{};
        texInfo.type = SDL_GPU_TEXTURETYPE_2D;
        texInfo.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        texInfo.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        texInfo.width = width;
        texInfo.height = height;
        texInfo.layer_count_or_depth = 1;
        texInfo.num_levels = 1;
        texInfo.sample_count = SDL_GPU_SAMPLECOUNT_1;
        SDL_GPUTexture *target = SDL_CreateGPUTexture(dev, &texInfo);
        if(!target) {
            lastError = std::string("SDL_CreateGPUTexture(target) failed: ") +
                SDL_GetError();
            SDL_ReleaseGPUSampler(dev, sampler);
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }

        SDL_GPUTransferBufferCreateInfo bufInfo{};
        bufInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        bufInfo.size = bytesPerRow * height;
        SDL_GPUTransferBuffer *readback =
            SDL_CreateGPUTransferBuffer(dev, &bufInfo);
        if(!readback) {
            lastError = std::string("SDL_CreateGPUTransferBuffer failed: ") +
                SDL_GetError();
            SDL_ReleaseGPUTexture(dev, target);
            SDL_ReleaseGPUSampler(dev, sampler);
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }

        SDL_GPUCommandBuffer *cmd = frame_stats::AcquireGPUCommandBuffer(dev);
        if(!cmd) {
            lastError = std::string("SDL_AcquireGPUCommandBuffer failed: ") +
                SDL_GetError();
            SDL_ReleaseGPUTransferBuffer(dev, readback);
            SDL_ReleaseGPUTexture(dev, target);
            SDL_ReleaseGPUSampler(dev, sampler);
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }

        SDL_GPUTextureSamplerBinding binding{};
        binding.texture = static_cast<SDL_GPUTexture *>(texture.GpuHandle());
        binding.sampler = sampler;

        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = target;
        targetInfo.load_op = SDL_GPU_LOADOP_CLEAR;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        targetInfo.clear_color.r = 0.0f;
        targetInfo.clear_color.g = 0.0f;
        targetInfo.clear_color.b = 0.0f;
        targetInfo.clear_color.a = 1.0f;
        SDL_GPURenderPass *pass =
            frame_stats::BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        SDL_GPUCopyPass *copy = frame_stats::BeginGPUCopyPass(cmd);
        SDL_GPUTextureRegion region{};
        region.texture = target;
        region.w = width;
        region.h = height;
        region.d = 1;
        SDL_GPUTextureTransferInfo dst{};
        dst.transfer_buffer = readback;
        dst.pixels_per_row = width;
        dst.rows_per_layer = height;
        if(auto *stats = frame_stats::current)
            stats->gpu.readbackBytes += bufInfo.size;
        SDL_DownloadFromGPUTexture(copy, &region, &dst);
        krkr::render_metrics::RecordDownload(
            krkr::render_metrics::TransferKind::Texture,
            static_cast<std::uint64_t>(bytesPerRow) * height);
        SDL_EndGPUCopyPass(copy);

        SDL_GPUFence *fence = SubmitAndAcquireFenceWithPendingUploads(
            cmd, krkr::render_metrics::SubmitReason::Readback);
        bool ok = false;
        if(fence) {
            ++Transfers().fenceWaits;
            krkr::render_metrics::MeasureFenceWait(
                krkr::render_metrics::FenceReason::SelfTest, [&] {
                    return krkr::frame_stats::Measure(
                        &krkr::frame_stats::Counters::readbackWait,
                        SDL_WaitForGPUFences, dev, true, &fence, 1);
                });
            SDL_ReleaseGPUFence(dev, fence);
            void *mapped = SDL_MapGPUTransferBuffer(dev, readback, false);
            if(mapped) {
                rgba.resize(static_cast<size_t>(bytesPerRow) * height);
                std::memcpy(rgba.data(), mapped, rgba.size());
                SDL_UnmapGPUTransferBuffer(dev, readback);
                ok = true;
            } else {
                lastError = std::string("SDL_MapGPUTransferBuffer failed: ") +
                    SDL_GetError();
            }
        } else {
            lastError = std::string("submit failed: ") + SDL_GetError();
        }

        SDL_ReleaseGPUTransferBuffer(dev, readback);
        SDL_ReleaseGPUTexture(dev, target);
        SDL_ReleaseGPUSampler(dev, sampler);
        SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
        return ok;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    namespace {
        bool DrawOverlay(Device &self, void *deviceHandle, Texture &dst,
                         Texture &src, BlendMode blend, bool writeAlpha,
                         std::string &lastError);
    }

    bool Device::Blit(Texture &dst, Texture &src) {
        return DrawOverlay(*this, device, dst, src, BlendMode::Alpha, true,
                           lastError);
    }

    bool Device::CopyPixels(Texture &dst, Texture &src) {
        return DrawOverlay(*this, device, dst, src, BlendMode::None, true,
                           lastError);
    }

    bool Device::CopyOverlap(Texture &dst, Texture &src) {
        if(!Valid() || &dst == &src || dst.GetFormat() != src.GetFormat() ||
           !src.Upload(UploadOrigin::Snapshot) || !dst.EnsureAllocated())
            return false;
        return CopyRegion(dst, src, 0, 0, 0, 0,
                          std::min(src.GetWidth(), dst.GetWidth()),
                          std::min(src.GetHeight(), dst.GetHeight()));
    }

    // 仅用于已检查边界且格式相同、源目标不重叠的原样复制。
    bool Device::CopyRegion(Texture &dst, Texture &src, int sx, int sy, int dx,
                            int dy, int w, int h) {
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        auto *target = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        auto *cmd = AcquireDraw(dev, target, false, nullptr, &src);
        if(!cmd)
            return false;
        // 窗口脏区按块回写，间隙不动。重叠写或记录已满时另开复制通道。
        const SDL_Rect rect{ dx, dy, w, h };
        if(draws.copy && !draws.CanAppendRegion(rect))
            EndDrawPass();
        EncodeCopyRegion(cmd, dst, src, sx, sy, dx, dy, w, h);
        if(!draws.copy) {
            lastError = std::string("copy pass failed: ") + SDL_GetError();
            AbortDraw(cmd);
            return false;
        }
        draws.written[draws.writtenCount++] = rect;
        if(!FinishDraw(cmd))
            return false;
        dst.MarkGpuModified();
        return true;
    }

    void Device::EncodeCopyRegion(SDL_GPUCommandBuffer *cmd, Texture &dst,
                                  Texture &src, int sx, int sy, int dx, int dy,
                                  int w, int h) {
        SDL_GPUTextureLocation from{}, to{};
        from.texture = static_cast<SDL_GPUTexture *>(src.GpuHandle());
        to.texture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        if(!draws.copy) {
            draws.copy = frame_stats::BeginGPUCopyPass(cmd);
            if(!draws.copy)
                return;
            draws.target = to.texture;
            draws.copySource = &src;
        }
        from.x = sx;
        from.y = sy;
        to.x = dx;
        to.y = dy;
        if(auto *stats = frame_stats::current)
            stats->gpu.copyBytes += static_cast<unsigned long long>(w) * h *
                (src.GetFormat() == TVPTextureFormat::Gray ? 1 : 4);
        SDL_CopyGPUTextureToTexture(draws.copy, &from, &to, w, h, 1, false);
        krkr::render_metrics::RecordTextureCopy(
            w > 0 && h > 0 ? static_cast<std::uint64_t>(w) * h *
                    (src.GetFormat() == TVPTextureFormat::Gray ? 1 : 4)
                           : 0);
    }

    bool Device::CopyRgb(Texture &dst, Texture &src) {
        return DrawOverlay(*this, device, dst, src, BlendMode::None, false,
                           lastError);
    }

    namespace {
        bool DrawOverlay(Device &self, void *deviceHandle, Texture &dst,
                         Texture &src, BlendMode blend, bool writeAlpha,
                         std::string &lastError) {
            auto *device = static_cast<SDL_GPUDevice *>(deviceHandle);
            if(!device) {
                lastError = "device is not created";
                return false;
            }
            // 纯覆盖（BlendMode::None）时目标只**分配**不**上传**：这一笔是覆盖
            // 整张目标的满屏绘制，先上传一份马上被覆盖的 CPU 镜像纯属浪费
            // （Independ() 走的就是这里：原本每次拷贝都先整层上传一次零镜像）。
            // 混合模式要读目标原内容，必须先上传。回读语义不受影响——调用方会
            // 把目标标成 GPU 有效/CPU 失效，下次读像素会整张下载。
            const bool needsDstContent = blend != BlendMode::None;
            if(!(needsDstContent ? dst.Upload() : dst.EnsureAllocated()) ||
               !src.Upload()) {
                lastError = "texture upload failed";
                return false;
            }
            auto *dev = device;

            SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                             VertexBlob(), 0, lastError);
            SDL_GPUShader *fs =
                CreateShader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT,
                             TextureFragmentBlob(), 1, lastError);
            if(!vs || !fs) {
                if(vs)
                    SDL_ReleaseGPUShader(dev, vs);
                if(fs)
                    SDL_ReleaseGPUShader(dev, fs);
                return false;
            }

            SDL_GPUGraphicsPipelineCreateInfo pipe{};
            pipe.vertex_shader = vs;
            pipe.fragment_shader = fs;
            pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            pipe.rasterizer_state.front_face =
                SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;

            SDL_GPUColorTargetDescription color{};
            color.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            // 混合状态全部交给 ApplyBlend：它已经按 BlendMode 设好因子与算子
            // （Alpha 就是 src*srcA + dst*(1-srcA)）。这里**不能再**无条件覆盖
            // 固定为 alpha 配方——那样 Add/Darken/Lighten 之类的模式会被静默
            // 改回 alpha（评审 R7）。当前调用者只有 Alpha/None，所以行为不变。
            ApplyBlend(blend, &color.blend_state);
            // CopyRgb 只写 RGB；不开启掩码时 SDL_GPU 会写全部通道。
            color.blend_state.enable_color_write_mask = !writeAlpha;
            color.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R |
                SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;
            pipe.target_info.color_target_descriptions = &color;
            pipe.target_info.num_color_targets = 1;

            SDL_GPUGraphicsPipeline *pipeline =
                CreateGraphicsPipelineMeasured(dev, &pipe);
            SDL_ReleaseGPUShader(dev, vs);
            SDL_ReleaseGPUShader(dev, fs);
            if(!pipeline) {
                lastError = std::string("CreateGraphicsPipelineMeasured(blit) "
                                        "failed: ") +
                    SDL_GetError();
                return false;
            }

            SDL_GPUSamplerCreateInfo si{};
            si.min_filter = SDL_GPU_FILTER_NEAREST;
            si.mag_filter = SDL_GPU_FILTER_NEAREST;
            si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
            si.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            si.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            SDL_GPUSampler *sampler = SDL_CreateGPUSampler(dev, &si);
            if(!sampler) {
                lastError = std::string("SDL_CreateGPUSampler failed: ") +
                    SDL_GetError();
                SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
                return false;
            }

            SDL_GPUCommandBuffer *cmd =
                frame_stats::AcquireGPUCommandBuffer(dev);
            if(!cmd) {
                lastError =
                    std::string("SDL_AcquireGPUCommandBuffer failed: ") +
                    SDL_GetError();
                SDL_ReleaseGPUSampler(dev, sampler);
                SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
                return false;
            }

            SDL_GPUTextureSamplerBinding binding{};
            binding.texture = static_cast<SDL_GPUTexture *>(src.GpuHandle());
            binding.sampler = sampler;

            SDL_GPUColorTargetInfo targetInfo{};
            targetInfo.texture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
            targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
            targetInfo.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass *pass =
                frame_stats::BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
            frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
            SDL_EndGPURenderPass(pass);

            const bool submitted = SubmitWithPendingUploads(
                cmd, krkr::render_metrics::SubmitReason::Draw);
            if(!submitted)
                lastError =
                    std::string("blit submit failed: ") + SDL_GetError();
            SDL_ReleaseGPUSampler(dev, sampler);
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            if(submitted)
                dst.MarkGpuModified();
            return submitted;
        }
    } // namespace
} // namespace krkr::sdl::gpu

// ---------------------------------------------------------------------------
// HybridTexture：按脏区同步软件行与 GPU 纹理。
// ---------------------------------------------------------------------------
namespace krkr::sdl::gpu {
    // ------------------------------------------------------------------
    // RectRegion：待同步矩形集合（超集安全）
    // ------------------------------------------------------------------
    namespace {
        // 规整成半开矩形（倒置时交换两端）；空矩形返回 false。
        bool NormalizeRect(int left, int top, int right, int bottom,
                           tTVPRect &out) {
            if(right < left)
                std::swap(left, right);
            if(bottom < top)
                std::swap(top, bottom);
            if(left >= right || top >= bottom)
                return false;
            out = tTVPRect(left, top, right, bottom);
            return true;
        }
    } // namespace

    void RectRegion::Add(int left, int top, int right, int bottom) {
        tTVPRect rc;
        if(!NormalizeRect(left, top, right, bottom, rc))
            return;
        for(const auto &e : rects)
            if(e.left <= rc.left && e.top <= rc.top && e.right >= rc.right &&
               e.bottom >= rc.bottom)
                return; // 已覆盖
        // 新绘制覆盖旧矩形时，只需要搬运一次，尤其是局部绘制后整层覆写。
        rects.erase(std::remove_if(rects.begin(), rects.end(),
                                   [&](const tTVPRect &e) {
                                       return rc.left <= e.left &&
                                           rc.top <= e.top &&
                                           rc.right >= e.right &&
                                           rc.bottom >= e.bottom;
                                   }),
                    rects.end());
        rects.push_back(rc);
        if(rects.size() > kMaxRects)
            MergeToBounds();
    }

    void RectRegion::Remove(const tTVPRect &rc) {
        tTVPRect cut;
        if(!NormalizeRect(rc.left, rc.top, rc.right, rc.bottom, cut))
            return;
        std::vector<tTVPRect> next;
        next.reserve(rects.size());
        for(const auto &e : rects) {
            const int left = std::max(e.left, cut.left);
            const int top = std::max(e.top, cut.top);
            const int right = std::min(e.right, cut.right);
            const int bottom = std::min(e.bottom, cut.bottom);
            if(left >= right || top >= bottom) {
                next.push_back(e); // 不相交
                continue;
            }
            // 拆成最多四块：上、下、左、右（都不含被去掉的那一块）。
            if(e.top < top)
                next.push_back(tTVPRect(e.left, e.top, e.right, top));
            if(bottom < e.bottom)
                next.push_back(tTVPRect(e.left, bottom, e.right, e.bottom));
            if(e.left < left)
                next.push_back(tTVPRect(e.left, top, left, bottom));
            if(right < e.right)
                next.push_back(tTVPRect(right, top, e.right, bottom));
        }
        rects.swap(next);
        if(rects.size() > kMaxRects)
            MergeToBounds();
    }

    void RectRegion::MergeToBounds() {
        if(rects.size() < 2)
            return;
        tTVPRect bounds = rects.front();
        for(const auto &e : rects) {
            bounds.left = std::min(bounds.left, e.left);
            bounds.top = std::min(bounds.top, e.top);
            bounds.right = std::max(bounds.right, e.right);
            bounds.bottom = std::max(bounds.bottom, e.bottom);
        }
        // 包围盒是并集的超集：多搬一点，绝不漏搬。
        rects.assign(1, bounds);
    }

    bool RectRegion::Intersects(const tTVPRect &rc) const {
        for(const auto &e : rects)
            if(e.left < rc.right && rc.left < e.right && e.top < rc.bottom &&
               rc.top < e.bottom)
                return true;
        return false;
    }

    bool RectRegion::Bounds(tTVPRect &out) const {
        if(rects.empty())
            return false;
        out = rects.front();
        for(const auto &e : rects) {
            out.left = std::min(out.left, e.left);
            out.top = std::min(out.top, e.top);
            out.right = std::max(out.right, e.right);
            out.bottom = std::max(out.bottom, e.bottom);
        }
        return true;
    }

    bool HybridTexture::MaterializeDeferred() {
        if(!AllocateStorage() || !deferred->Materialize(*Owner, *GpuTexture))
            return false;
        deferred.reset();
        return true;
    }

    void HybridTexture::RequirePixels() {
        if(deferred && !MaterializeDeferred())
            throw std::runtime_error("Failed to materialize deferred texture");
    }

    bool HybridTexture::TryCompositeDeferred(HybridTexture *target,
                                             const tTVPRect &dst,
                                             const tTVPRect &src, int opacity,
                                             CompositeOp op) {
        if(!deferred || !target || !draws.depth || Owner->StencilActive() ||
           target == this || !target->IsIndependent() || target->IsStatic() ||
           target->GetFormat() != TVPTextureFormat::RGBA || opacity < 1 ||
           opacity > 255 || src.left < 0 || src.top < 0 || src.right > Width ||
           src.bottom > Height || src.is_empty() || dst.left < 0 ||
           dst.top < 0 || dst.is_empty() ||
           dst.right > static_cast<int>(target->GetWidth()) ||
           dst.bottom > static_cast<int>(target->GetHeight()) ||
           src.get_width() != dst.get_width() ||
           src.get_height() != dst.get_height())
            return false;
        if(target->Owner != Owner || target->writeDepth ||
           !deferred->Composite(*Owner, *target, dst, src, opacity, op))
            return false;
        if(!dst.left && !dst.top && dst.right == target->Width &&
           dst.bottom == target->Height)
            target->MarkGpuModified();
        else
            target->MarkGpuModifiedRect(dst);
        return true;
    }

    HybridTexture::HybridTexture(Device &device, iTVPTexture2D *software) :
        iTVPTexture2D(static_cast<tjs_int>(software->GetWidth()),
                      static_cast<tjs_int>(software->GetHeight())),
        Owner(&device), Software(software) {
        Software->AddRef();
        NoteCpuMirror(!cpuMissing);
    }

    HybridTexture::~HybridTexture() {
        if(!cpuMissing)
            NoteCpuMirror(false);
        cpuNewer.Clear();
        gpuNewer.Clear();
        bracketRects.Clear();
        Software->Release();
    }

    namespace {
        // 上传统计：每 200 次打一行，进程退出时再打一行总计，方便同一构建
        // 内做 before/after 对比（不需要第三方的 tracy）。
        //
        // 上传/回读的次数、字节与尺寸直方图在 TransferStats
        // 里（无条件累加，见 NoteUpload / NoteReadback）；这里只剩快照
        // （双采样路径）的那部分。
        struct UploadStats {
            // 目标快照：次数、拷贝字节、CPU 侧提交耗时。
            long long snapshots = 0;
            long long snapshotBytes = 0;
            long long snapshotMicros = 0;
            // 其中"区域=整张"的那部分（整层合成，无法裁剪）。
            long long snapshotFullCount = 0;
            long long snapshotFullBytes = 0;
            // 快照纹理真正被创建（分配）的次数；复用后应远小于 snapshots。
            long long snapshotAllocs = 0;
            // 整目标混合走 ping-pong 目标、直接省掉的快照次数。
            long long pingPongBlends = 0;
        };
        UploadStats &Stats() {
            static UploadStats stats;
            return stats;
        }
        void PrintStatsSummary() {
            if(!krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_STATS", false))
                return;
            std::fprintf(stderr, "[gpu-stats] summary %s\n",
                         FormatGpuStats().c_str());
        }
        void NoteSnapshotAllocation() { ++Stats().snapshotAllocs; }

        void ArmStatsSummary() {
            static bool armed = false;
            if(armed || !krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_STATS", false))
                return;
            armed = true;
            std::atexit(PrintStatsSummary);
        }
    } // namespace

    namespace {
        // 分档上界（不含）：16KB / 64KB / 256KB / 1MB / 4MB，最后一档 >=4MB。
        constexpr long long kTransferBucketLimit[TransferStats::BucketCount -
                                                 1] = { 16 * 1024, 64 * 1024,
                                                        256 * 1024, 1024 * 1024,
                                                        4 * 1024 * 1024 };
        const char *const kTransferBucketNames[TransferStats::BucketCount] = {
            "lt16k", "16-64k", "64-256k", "256k-1m", "1m-4m", "ge4m"
        };
        int TransferBucketOf(long long bytes) {
            for(int i = 0; i < TransferStats::BucketCount - 1; ++i)
                if(bytes < kTransferBucketLimit[i])
                    return i;
            return TransferStats::BucketCount - 1;
        }
        std::string FormatBuckets(const long long *buckets) {
            std::string text;
            for(int i = 0; i < TransferStats::BucketCount; ++i) {
                if(i)
                    text += ',';
                text += kTransferBucketNames[i];
                text += ':';
                text += std::to_string(buckets[i]);
            }
            return text;
        }
        // 图层传输计数。**无条件**累加：一次搬运是 KB～MB 级操作，几次加法
        // 可以忽略；打印仍由 KRKR2_GPU_STATS 控制。放在这里的原因是上传
        // （EnsureGpu）与回读（SyncToSoftware / EnsureCpu）都在本文件，且要能
        // 被单测读到。
        TransferStats &Transfers() {
            static TransferStats stats;
            return stats;
        }
        void NoteUploadMicros(long long micros) {
            if(micros > 0)
                Transfers().uploadMicros += micros;
        }
        void NoteReadbackMicros(long long micros) {
            if(micros > 0)
                Transfers().readbackMicros += micros;
        }
        void NotePipelineBuildMicros(long long micros) {
            if(micros > 0)
                Transfers().pipelineBuildMicros += micros;
        }
        // 局部（子矩形）上传：与整层搬运分开记，界面上能看出"图集插入还剩下
        // 多少字节"。
        void NoteLocalUpload(long long bytes) {
            TransferStats &stats = Transfers();
            ++stats.localUploads;
            stats.localUploadBytes += bytes;
            const render::TransferSource source =
                render::CurrentTransferSource();
            const int index = static_cast<int>(source);
            if(index >= 0 && index < krkr::render::kTransferSourceCount) {
                ++stats.uploadSources[index];
                stats.uploadSourceBytes[index] += bytes;
            }
            if(source == render::TransferSource::DataSupply) {
                ++stats.supplyUploadRectCount;
                stats.supplyUploadRectBytes += bytes;
            }
        }
        // 一次上传（rect=true 表示只搬了脏矩形，不是整层）。
        void NoteUpload(long long bytes, bool isStatic, bool rect) {
            TransferStats &stats = Transfers();
            ++stats.uploads;
            stats.uploadBytes += bytes;
            ++stats.uploadBuckets[TransferBucketOf(bytes)];
            if(isStatic)
                ++stats.staticUploads;
            if(rect) {
                ++stats.rectUploads;
                stats.rectUploadBytes += bytes;
            }
            const int source =
                static_cast<int>(render::CurrentTransferSource());
            if(source >= 0 && source < krkr::render::kTransferSourceCount) {
                ++stats.uploadSources[source];
                stats.uploadSourceBytes[source] += bytes;
            }
        }
        // 按族的三个桶（t28）。与 Transfers() 同一做法：无条件累加，打印由
        // KRKR2_GPU_STATS 控制（关时只有几次加法，没有分支热路径）。
        FamilyStats &Families() {
            static FamilyStats stats;
            return stats;
        }
        // 族 → 桶下标（OpFamily::Count 落 Unknown 桶 = kOpFamilyCount）。
        int FamilyIndex(OpFamily family) {
            const int index = static_cast<int>(family);
            return index >= 0 && index < kOpFamilyCount ? index
                                                        : kOpFamilyCount;
        }
        // 当前软件回退族。thread_local：绘制在主线程，单测也可能分线程跑。
        thread_local OpFamily gCurrentFallbackFamily = OpFamily::Count;
        // 一组"CPU 改脏"的族位图 → 归因族：单族才归因，多族/无族落 Unknown。
        OpFamily FamilyFromDirtyMask(uint8_t mask) {
            if(mask == 0)
                return OpFamily::Count;
            const uint8_t lowest = static_cast<uint8_t>(mask & (~mask + 1u));
            if(mask != lowest)
                return OpFamily::Count; // 多族混在一次上传里：不假装精确
            int index = 0;
            while(index < kOpFamilyCount) {
                if(lowest == static_cast<uint8_t>(1u << index))
                    return static_cast<OpFamily>(index);
                ++index;
            }
            return OpFamily::Count;
        }
        // 一次"因 CPU 改像素而重传"（族 = 当初标脏它的族；不知道就 Unknown）。
        void NoteReupload(long long bytes, OpFamily family) {
            FamilyStats &families = Families();
            const int index = FamilyIndex(family);
            ++families.cpuMutationReuploads[index];
            families.cpuMutationReuploadBytes[index] += bytes;
        }
        // 一次回读（rect=true 表示只搬了脏矩形，不是整层）。
        void NoteReadback(long long bytes, bool rect) {
            TransferStats &stats = Transfers();
            ++stats.readbacks;
            stats.readbackBytes += bytes;
            ++stats.readbackBuckets[TransferBucketOf(bytes)];
            if(rect) {
                ++stats.rectReadbacks;
                stats.rectReadbackBytes += bytes;
            }
            const int source =
                static_cast<int>(render::CurrentTransferSource());
            if(source >= 0 && source < krkr::render::kTransferSourceCount) {
                ++stats.readbackSources[source];
                stats.readbackSourceBytes[source] += bytes;
            }
            // 归因到"触发它的软件回退族"；没有族上下文 = 数据消费（脚本读像素、
            // 截图/帧哈希、导入导出），落 Unknown 桶，绝不摊到族上。
            FamilyStats &families = Families();
            const int index = FamilyIndex(gCurrentFallbackFamily);
            ++families.substitutionReadbacks[index];
            families.substitutionReadbackBytes[index] += bytes;
        }
        // 一次整层上传的来源归因（t3）：与 NoteUpload 记的是同一批事件，只是
        // 按来源分类，便于把"资源供给首传"和"CPU 权威重传"分开看。
        void NoteWholeUpload(UploadOrigin origin, long long bytes) {
            const int index = static_cast<int>(origin);
            if(index < 0 || index >= kUploadOriginCount)
                return;
            TransferStats &stats = Transfers();
            ++stats.wholeUploadOrigins[index];
            stats.wholeUploadOriginBytes[index] += bytes;
        }
        // 一次供给上传的批量提交（t3）：items 块共享一个 transfer buffer。
        void NoteSupplyUploadBatch(long long items, long long bytes) {
            TransferStats &stats = Transfers();
            ++stats.supplyUploadBatches;
            stats.supplyUploadItems += items;
            stats.supplyUploadBytes += bytes;
            if(items > stats.supplyUploadMaxItems)
                stats.supplyUploadMaxItems = items;
        }
    } // namespace

    const char *OpFamilyName(OpFamily family) {
        switch(family) {
            case OpFamily::Fill:
                return "fill";
            case OpFamily::Copy:
                return "copy";
            case OpFamily::AlphaBlend:
                return "alphablend";
            case OpFamily::SD:
                return "sd";
            case OpFamily::Filter:
                return "filter";
            case OpFamily::ColorMap:
                return "colormap";
            case OpFamily::Ps:
                return "ps";
            case OpFamily::Warp:
                return "warp";
            default:
                return "unknown";
        }
    }

    FamilyStats SnapshotFamilyStats() { return Families(); }

    OpFamily CurrentFallbackFamily() { return gCurrentFallbackFamily; }

    void SetFallbackFamily(OpFamily family) { gCurrentFallbackFamily = family; }

    void NoteFallbackFamilyHit(OpFamily family) {
        ++Families().fallbackHits[FamilyIndex(family)];
    }

    void NoteOpFamilyCall(OpFamily family, long long cpuNs) {
        FamilyStats &stats = Families();
        const int index = FamilyIndex(family);
        ++stats.opCalls[index];
        if(cpuNs >= 0)
            stats.opCpuNs[index] += cpuNs;
    }

    std::string FormatFamilyStats() {
        const FamilyStats stats = SnapshotFamilyStats();
        std::string text;
        for(int i = 0; i < FamilyStats::Buckets; ++i) {
            if(i)
                text += ';';
            const OpFamily family =
                i < kOpFamilyCount ? static_cast<OpFamily>(i) : OpFamily::Count;
            text += OpFamilyName(family);
            text += ':' + std::to_string(stats.fallbackHits[i]) + ',' +
                std::to_string(stats.substitutionReadbacks[i]) + ',' +
                std::to_string(stats.substitutionReadbackBytes[i]) + ',' +
                std::to_string(stats.cpuMutationReuploads[i]) + ',' +
                std::to_string(stats.cpuMutationReuploadBytes[i]);
        }
        return text;
    }

    void NotePresentUpload() { ++Transfers().presentUploads; }

    const char *UploadOriginName(UploadOrigin origin) {
        switch(origin) {
            case UploadOrigin::FirstUse:
                return "firstuse";
            case UploadOrigin::CpuAuthority:
                return "cpuauthority";
            case UploadOrigin::Snapshot:
                return "snapshot";
            case UploadOrigin::Draw:
                return "draw";
            case UploadOrigin::RenderTarget:
                return "rendertarget";
            default:
                return "unknown";
        }
    }

    bool UploadBatchPending() { return !UploadBatchState().items.empty(); }

    void SetTestFailNextSupplyUpload(bool fail) {
        g_failNextSupplyUpload.store(fail);
    }

    // 显式刷新也覆盖已经编码进绘制批次的上传。
    void FlushPendingUploads() {
        if(draws.uploadCount)
            FlushDraws(krkr::render_metrics::FlushReason::PendingUpload);
        DrainPendingUploads(nullptr);
    }
    // 同设备的绘制批次可按原顺序插入上传。复制前须结束颜色 pass。
    static bool DrainPendingUploads(SDL_GPUDevice *nextDraw) {
        PendingUploadBatch &batch = UploadBatchState();
        if(batch.items.empty() || batch.flushing)
            return true;
        KRKR2_ZONE("render.gpu.supply_upload");
        SDL_GPUDevice *dev = batch.device;
        const bool append = nextDraw == dev && draws.depth && draws.pending &&
            draws.device == dev &&
            batch.items.size() <= std::size(draws.uploads) - draws.uploadCount;
        if(append)
            EndDrawPass();
        else
            FlushDraws(krkr::render_metrics::FlushReason::PendingUpload);
        const Uint32 totalBytes = static_cast<Uint32>(batch.staging.size());
        if(!dev || totalBytes == 0) {
            batch.items.clear();
            batch.staging.clear();
            batch.device = nullptr;
            return false;
        }
        batch.flushing = true;
        const long long itemCount = static_cast<long long>(batch.items.size());
        SDL_GPUTransferBufferCreateInfo bi{};
        bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        bi.size = totalBytes;
        SDL_GPUTransferBuffer *staging = SDL_CreateGPUTransferBuffer(dev, &bi);
        bool ok = staging != nullptr;
        if(ok) {
            void *mapped = SDL_MapGPUTransferBuffer(dev, staging, false);
            if(mapped) {
                std::memcpy(mapped, batch.staging.data(), totalBytes);
                SDL_UnmapGPUTransferBuffer(dev, staging);
            } else {
                ok = false;
            }
        }
        // t23/F5：测试注入的失败（否则走真实提交）。失败会落到下面的
        // FailBatchedUpload 分支，把受影响纹理的 GpuValid 清掉。
        if(ok && g_failNextSupplyUpload.exchange(false))
            ok = false;
        if(ok) {
            SDL_GPUCommandBuffer *cmd = append
                ? draws.pending
                : frame_stats::AcquireGPUCommandBuffer(dev);
            if(!cmd) {
                ok = false;
            } else {
                SDL_GPUCopyPass *copy = frame_stats::BeginGPUCopyPass(cmd);
                auto *renderMetrics = krkr::render_metrics::current;
                for(const auto &item : batch.items) {
                    SDL_GPUTextureTransferInfo src{};
                    src.transfer_buffer = staging;
                    src.offset = static_cast<Uint32>(item.offset);
                    src.pixels_per_row = static_cast<Uint32>(item.cols);
                    src.rows_per_layer = static_cast<Uint32>(item.rows);
                    SDL_GPUTextureRegion dst{};
                    dst.texture =
                        static_cast<SDL_GPUTexture *>(item.gpuTexture);
                    dst.x = static_cast<Uint32>(item.rc.left);
                    dst.y = static_cast<Uint32>(item.rc.top);
                    dst.w = static_cast<Uint32>(item.cols);
                    dst.h = static_cast<Uint32>(item.rows);
                    dst.d = 1;
                    if(auto *stats = frame_stats::current)
                        stats->gpu.uploadBytes += item.rowBytes * item.rows;
                    SDL_UploadToGPUTexture(copy, &src, &dst, false);
                    if(renderMetrics) {
                        krkr::render_metrics::AddUpload(
                            *renderMetrics,
                            krkr::render_metrics::TransferKind::Texture,
                            static_cast<std::uint64_t>(item.rowBytes) *
                                item.rows);
                    }
                }
                SDL_EndGPUCopyPass(copy);
                if(!append) {
                    // 原始提交：走包装会递归回本函数。
                    if(auto *stats = frame_stats::current)
                        ++stats->gpu.uploadBatchSubmits;
                    ok = krkr::render_metrics::MeasureSubmit(
                        krkr::render_metrics::SubmitReason::Upload, [&] {
                            return krkr::frame_stats::Measure(
                                       &krkr::frame_stats::Counters::submit,
                                       SDL_SubmitGPUCommandBuffer, cmd) != 0;
                        });
                }
            }
        }
        if(staging)
            SDL_ReleaseGPUTransferBuffer(dev, staging);
        if(ok) {
            for(const auto &item : batch.items)
                if(item.texture) {
                    if(append)
                        draws.uploads[draws.uploadCount++] = item.texture;
                    else
                        item.texture->CommitBatchedUpload();
                }
            NoteSupplyUploadBatch(itemCount,
                                  static_cast<long long>(totalBytes));
        } else {
            // 提交失败：这些块的 GPU 副本不能算最新（否则后续按"已同步"用旧
            // 内容）。清 GpuValid 让下一次 EnsureGpu 从镜像整层重传；设备级
            // 失败时整帧已经不可用，这里只保证不静默丢数据。
            for(const auto &item : batch.items)
                if(item.texture)
                    item.texture->FailBatchedUpload();
        }
        batch.items.clear();
        batch.staging.clear();
        batch.device = nullptr;
        batch.flushing = false;
        return ok;
    }

#if KRKR2_HAS_VULKAN_PREVIEW
    bool FlushForEditorPreview() {
        return FlushDraws() && DrainPendingUploads(nullptr);
    }
#endif

    bool SubmitWithPendingUploads(SDL_GPUCommandBuffer *cmd,
                                  render_metrics::SubmitReason reason) {
        FlushPendingUploads();
        // 呈现命令可能已经获取交换链图像，必须提交，不能取消。
        FlushDraws(render_metrics::FlushReason::Submit);
        if(!cmd)
            return false;
        return krkr::render_metrics::MeasureSubmit(reason, [&] {
            return krkr::frame_stats::Measure(
                &krkr::frame_stats::Counters::submit,
                SDL_SubmitGPUCommandBuffer, cmd);
        });
    }

    SDL_GPUFence *SubmitAndAcquireFenceWithPendingUploads(
        SDL_GPUCommandBuffer *cmd, render_metrics::SubmitReason reason) {
        FlushPendingUploads();
        // 呈现命令可能已经获取交换链图像，必须提交，不能取消。
        FlushDraws(render_metrics::FlushReason::Submit);
        if(!cmd)
            return nullptr;
        if(auto *stats = frame_stats::current)
            ++stats->gpu.fenceSubmits;
        return krkr::render_metrics::MeasureSubmit(reason, [&] {
            return krkr::frame_stats::Measure(
                &krkr::frame_stats::Counters::submit,
                SDL_SubmitGPUCommandBufferAndAcquireFence, cmd);
        });
    }

    TransferStats SnapshotTransferStats() {
        // 读快照时按值拷一份：调用方（单测/诊断）只做差值与打印，不需要看到
        // 后续的增量。
        return Transfers();
    }

    std::string FormatGpuStats() {
        krkr::render_metrics::SampleProcessRss(TVPGetSelfUsedMemoryBytes());
        const TransferStats transfer = SnapshotTransferStats();
        const UploadStats &stats = Stats();
        std::string text = "uploads=" + std::to_string(transfer.uploads) +
            " bytes=" + std::to_string(transfer.uploadBytes / (1024 * 1024)) +
            "MB" + " static=" + std::to_string(transfer.staticUploads) +
            " snapshots=" + std::to_string(stats.snapshots) +
            " snapshotKB=" + std::to_string(stats.snapshotBytes / 1024) +
            " snapshotUs=" + std::to_string(stats.snapshotMicros) +
            " fullSnapshots=" + std::to_string(stats.snapshotFullCount) +
            " fullSnapshotKB=" +
            std::to_string(stats.snapshotFullBytes / 1024) +
            " snapshotAllocs=" + std::to_string(stats.snapshotAllocs) +
            " pingPongBlends=" + std::to_string(stats.pingPongBlends);
        text += " areaHits=" + std::to_string(transfer.areaHits) +
            " areaMisses=" + std::to_string(transfer.areaMisses) +
            " batchDraws=" + std::to_string(transfer.batchDraws) +
            " batchSubmits=" + std::to_string(transfer.batchSubmits) +
            " passStarts=" + std::to_string(transfer.passStarts) +
            " passReuses=" + std::to_string(transfer.passReuses) +
            " pipelineHits=" + std::to_string(transfer.pipelineHits) +
            " pipelineBuilds=" + std::to_string(transfer.pipelineBuilds);
        text += " readbacks=" + std::to_string(transfer.readbacks);
        text += " readbackKB=" + std::to_string(transfer.readbackBytes / 1024);
        text += " presentUploads=" + std::to_string(transfer.presentUploads);
        text += " fenceWaits=" + std::to_string(transfer.fenceWaits);
        text += " cpuSyncRequests=" + std::to_string(transfer.cpuSyncRequests);
        text += " fallbackSyncRequests=" +
            std::to_string(transfer.fallbackSyncRequests);
        text += " localUploads=" + std::to_string(transfer.localUploads);
        text += " localKB=" + std::to_string(transfer.localUploadBytes / 1024);
        text += " uploadSizes=" + FormatBuckets(transfer.uploadBuckets);
        text += " readbackSizes=" + FormatBuckets(transfer.readbackBuckets);
        // 脏矩形部分：rectUploads/rectReadbacks 是"只搬了子矩形"的次数，字节
        // 已经包含在上面的 uploadBytes/readbackKB 里，两者相减就是整层搬运量。
        text += " rectUploads=" + std::to_string(transfer.rectUploads);
        text +=
            " rectUploadKB=" + std::to_string(transfer.rectUploadBytes / 1024);
        text += " rectReadbacks=" + std::to_string(transfer.rectReadbacks);
        text += " rectReadbackKB=" +
            std::to_string(transfer.rectReadbackBytes / 1024);
        // 整层上传来源（t3）：同一批 uploads 事件的分类视图。
        text += " wholeUploadOrigins=";
        for(int i = 0; i < kUploadOriginCount; ++i) {
            if(i)
                text += ',';
            text += UploadOriginName(static_cast<UploadOrigin>(i));
            text += ':' + std::to_string(transfer.wholeUploadOrigins[i]) + '/' +
                std::to_string(transfer.wholeUploadOriginBytes[i] / 1024) +
                "KB";
        }
        // 供给上传批（t3）：batches 是提交次数，items 是块数。
        text += " supplyUploadBatches=" +
            std::to_string(transfer.supplyUploadBatches);
        text +=
            " supplyUploadItems=" + std::to_string(transfer.supplyUploadItems);
        text += " supplyUploadKB=" +
            std::to_string(transfer.supplyUploadBytes / 1024);
        text += " supplyUploadMaxItems=" +
            std::to_string(transfer.supplyUploadMaxItems);
        // 按族三类指标（t28）：字段格式见 FormatFamilyStats 的注释。
        text += " families=" + FormatFamilyStats();
        // 传输来源归因（Phase 0）：与既有字段并列追加，不改变原有字段含义。
        auto appendSources = [&](const char *label, const long long *counts,
                                 const long long *bytes) {
            text += ' ';
            text += label;
            text += '=';
            for(int i = 0; i < krkr::render::kTransferSourceCount; ++i) {
                if(i)
                    text += ',';
                text += render::TransferSourceName(
                    static_cast<render::TransferSource>(i));
                text += ':' + std::to_string(counts[i]) + '/' +
                    std::to_string(bytes[i] / 1024) + "KB";
            }
        };
        appendSources("uploadSources", transfer.uploadSources,
                      transfer.uploadSourceBytes);
        appendSources("readbackSources", transfer.readbackSources,
                      transfer.readbackSourceBytes);
        text += " meshCacheHits=" + std::to_string(transfer.meshCacheHits) +
            " meshCacheMisses=" + std::to_string(transfer.meshCacheMisses) +
            " meshCacheEvictions=" +
            std::to_string(transfer.meshCacheEvictions) +
            " meshCachePromotions=" +
            std::to_string(transfer.meshCachePromotions) +
            " meshPartialUploads=" +
            std::to_string(transfer.meshPartialUploads) +
            " meshPartialBytes=" + std::to_string(transfer.meshPartialBytes) +
            " scratchReaps=" + std::to_string(transfer.scratchReaps) +
            " meshCacheKB=" + std::to_string(transfer.meshCacheBytes / 1024) +
            " meshCachePeakKB=" +
            std::to_string(transfer.meshCachePeakBytes / 1024) +
            " meshLastVertexKB=" +
            std::to_string(transfer.meshLastVertexBytes / 1024);
        // P1：每族入口调用/CPU 耗时、传输/管线构建耗时与内存峰值。全部追加在
        // 末尾，既有字段/顺序保持不变。
        const FamilyStats families = SnapshotFamilyStats();
        text += " opCalls=";
        for(int i = 0; i < FamilyStats::Buckets; ++i) {
            if(i)
                text += ',';
            const OpFamily family =
                i < kOpFamilyCount ? static_cast<OpFamily>(i) : OpFamily::Count;
            text += OpFamilyName(family);
            text += ':' + std::to_string(families.opCalls[i]);
        }
        text += " opUs=";
        for(int i = 0; i < FamilyStats::Buckets; ++i) {
            if(i)
                text += ',';
            const OpFamily family =
                i < kOpFamilyCount ? static_cast<OpFamily>(i) : OpFamily::Count;
            text += OpFamilyName(family);
            text += ':' + std::to_string(families.opCpuNs[i] / 1000);
        }
        text += " uploadUs=" + std::to_string(transfer.uploadMicros) +
            " readbackUs=" + std::to_string(transfer.readbackMicros) +
            " pipelineBuildUs=" + std::to_string(transfer.pipelineBuildMicros);
        const auto &mem = krkr::render_metrics::processMemory;
        text += " textureKB=" + std::to_string(mem.textureBytes / 1024) +
            " texturePeakKB=" + std::to_string(mem.texturePeakBytes / 1024) +
            " cpuMirrorKB=" + std::to_string(mem.cpuMirrorBytes / 1024) +
            " cpuMirrorPeakKB=" +
            std::to_string(mem.cpuMirrorPeakBytes / 1024) +
            " glyphAtlasKB=" + std::to_string(mem.glyphAtlasBytes / 1024) +
            " glyphAtlasPeakKB=" +
            std::to_string(mem.glyphAtlasPeakBytes / 1024) +
            " rawTextureKB=" + std::to_string(mem.rawTextureBytes / 1024) +
            " rawTexturePeakKB=" +
            std::to_string(mem.rawTexturePeakBytes / 1024) +
            " rssKB=" + std::to_string(mem.rssBytes / 1024) +
            " rssPeakKB=" + std::to_string(mem.rssPeakBytes / 1024);
        return text;
    }

    bool HybridTexture::ClipToTexture(const tTVPRect &rc, tTVPRect &out) const {
        int left = static_cast<int>(rc.left);
        int top = static_cast<int>(rc.top);
        int right = static_cast<int>(rc.right);
        int bottom = static_cast<int>(rc.bottom);
        if(right < left)
            std::swap(left, right);
        if(bottom < top)
            std::swap(top, bottom);
        left = std::max(0, left);
        top = std::max(0, top);
        right = std::min(static_cast<int>(Width), right);
        bottom = std::min(static_cast<int>(Height), bottom);
        if(left >= right || top >= bottom)
            return false;
        out = tTVPRect(left, top, right, bottom);
        return true;
    }

    const void *HybridTexture::GetScanLineForRead(tjs_uint l) {
        // 括号里：BeginCpuWrite 已经把"这次落笔会读的那块矩形"整块物化过，
        // 逐行再检查只会把一次传输拆成上千次。软件侧的三个派发入口保证读只
        // 发生在给定的源/目标矩形内，所以这里不再兜底。
        if(writeDepth <= 0) {
            render::TransferSourceScope scope(
                render::TransferSource::CpuPixelAccess, true);
            EnsureCpu();
        }
        return Software->GetScanLineForRead(l);
    }

    void *HybridTexture::GetScanLineForWrite(tjs_uint l) {
        if(writeDepth > 0) {
            // 括号里：只记"写过"，矩形在 EndCpuWrite 一次性标脏。
            writeTouched = true;
            bool inside = false;
            for(const auto &rc : bracketRects.Rects())
                if(static_cast<int>(l) >= rc.top &&
                   static_cast<int>(l) < rc.bottom) {
                    inside = true;
                    break;
                }
            if(!inside)
                writeOutOfRect = true;
        } else {
            // 括号外：调用方可能拿 GetScanLineForWrite(0) 的基址按 pitch 写整层
            // （LayerIntf 的
            // mainImageBufferForWrite、插件直写），只能按整层处理。
            render::TransferSourceScope scope(
                render::TransferSource::CpuPixelAccess, true);
            EnsureCpu();
            MarkCpuModified();
        }
        return Software->GetScanLineForWrite(l);
    }

    void HybridTexture::Update(const void *pixel, TVPTextureFormat::e format,
                               int pitch, const tTVPRect &rc) {
        render::TransferSourceScope scope(render::TransferSource::DataSupply,
                                          true);
        EnsureCpu();
        const bool sameFormat = format == Software->GetFormat();
        // 增量上传成功会直接返回，不经过 MarkCpuModifiedRect。
        clearColor.reset();
        // 供给数据先写软件副本，上传失败时据此重试。
        Software->Update(pixel, format, pitch, rc);
        if(!sameFormat) {
            MarkCpuModified();
            return;
        }
        tTVPRect clipped;
        if(!ClipToTexture(rc, clipped))
            return; // 空矩形：与软件侧 Update 一样是无操作
        // GPU 副本已经是最新且格式一致时，只把这块矩形增量传上去：这样
        // "往图集页里插一个字形"就不再触发整页重传（1024x1024 R8 = 1MB/次）。
        if(GpuTexture && cpuNewer.Empty() &&
           GpuTexture->GetFormat() == format) {
            // 资源供给（解码输出/插件位图）走批量提交：这块先进本帧共享的
            // staging buffer，真正的 GPU 拷贝由下一次提交前的 flush 一次完成
            // （P6/t3）。进不了批才退回同步的单块上传。
            const long long suppliedBytes =
                static_cast<long long>(clipped.get_width()) *
                static_cast<long long>(clipped.get_height()) * BytesPerPixel();
            if(GpuTexture->QueueSupplyUploadRect(clipped, pixel, pitch)) {
                NoteLocalUpload(suppliedBytes);
                return;
            }
            // 同步回退仍从镜像上传，正常入批无需分配整张纹理。
            GpuTexture->UpdateMirror(pixel, format, pitch, clipped);
            if(GpuTexture->UploadRect(clipped)) {
                NoteLocalUpload(suppliedBytes);
                return;
            }
        }
        // 走不通（还没有 GPU 副本 / 尺寸不符 / 上传失败）→ 只把这块标脏，
        // 下次 EnsureGpu 按矩形上传（不再整层重传）。
        MarkCpuModifiedRect(clipped);
    }

    void HybridTexture::MarkCpuModifiedRect(const tTVPRect &rc) {
        tTVPRect clipped;
        if(!ClipToTexture(rc, clipped))
            return;
        clearColor.reset();
        cpuNewer.Add(clipped);
        // CPU 已经覆盖了这块：GPU 的旧值不再需要回读。
        gpuNewer.Remove(clipped);
        // 这批脏是哪个族改的（t28 的重传归因）。没有族上下文时位图保持 0：
        // 那是脚本/插件的直接写入（数据供给），上传会记到 Unknown 桶。
        const OpFamily family = CurrentFallbackFamily();
        if(family != OpFamily::Count)
            cpuNewerFamilies |=
                static_cast<uint8_t>(1u << static_cast<int>(family));
    }

    void HybridTexture::MarkGpuModifiedRect(const tTVPRect &rc) {
        tTVPRect clipped;
        if(!ClipToTexture(rc, clipped))
            return;
        clearColor.reset();
        gpuNewer.Add(clipped);
        // GPU 覆盖了这块：CPU 侧的待上传内容已经过时。
        cpuNewer.Remove(clipped);
    }

    void HybridTexture::BeginCpuWrite(const tTVPRect &rc, bool materialize) {
        RequirePixels();
        ++writeDepth;
        if(writeDepth == 1) {
            writeTouched = false;
            writeOutOfRect = false;
            bracketRects.Clear();
        }
        tTVPRect clipped;
        if(!ClipToTexture(rc, clipped)) {
            // 矩形不成立（越界/空）：不知道这次落笔会碰哪儿，按整层处理。
            writeOutOfRect = true;
            return;
        }
        bracketRects.Add(clipped);
        if(materialize) {
            // 只物化这次落笔要读的那块（不再整层回读）。
            EnsureCpuRect(clipped);
            return;
        }
        // 纯覆写：目标那块旧内容马上被整块盖掉，不必下载；但 CPU 镜像本身
        // 必须存在（权威托管策略下可能被释放过），否则软件拿不到写指针。
        if(cpuMissing) {
            if(!Software->AllocCpuPixels()) {
                writeOutOfRect = true;
                return;
            }
            SetCpuMissing(false);
            gpuNewer.Add(0, 0, static_cast<int>(Width),
                         static_cast<int>(Height));
        }
    }

    void HybridTexture::EndCpuWrite() {
        if(writeDepth <= 0)
            return;
        --writeDepth;
        if(writeDepth > 0)
            return;
        const bool touched = writeTouched;
        const bool escaped = writeOutOfRect;
        if(touched && !escaped) {
            // 真正写过的矩形标脏（End 之后 EnsureGpu 只上传这几块）。
            for(const auto &rc : bracketRects.Rects())
                MarkCpuModifiedRect(rc);
        } else if(escaped) {
            // 矩形边界不可信：退回整层语义，宁可多传也不能少传。
            MarkCpuModified();
        }
        writeTouched = false;
        writeOutOfRect = false;
        bracketRects.Clear();
    }

    void HybridTexture::EnsureCpuRect(const tTVPRect &rc) {
        RequirePixels();
        tTVPRect clipped;
        if(!ClipToTexture(rc, clipped))
            return;
        if(cpuMissing) {
            if(!Software->AllocCpuPixels()) {
                writeOutOfRect = true; // 拿不到镜像：让 End 退回整层
                return;
            }
            SetCpuMissing(false);
        }
        if(!gpuNewer.Intersects(clipped))
            return;
        // 软件接下来要整块读 rc（混合/拷贝的源或目标矩形），所以直接按 rc
        // 一次回读：一次提交等一次 fence，比按碎片分几次便宜得多。唯一的前
        // 提是 rc 里没有"CPU 更新"的像素——用 GPU 的旧内容盖掉 CPU 的新值就是
        // 丢数据。
        if(!cpuNewer.Intersects(clipped)) {
            if(SyncRects(&clipped, 1)) {
                gpuNewer.Remove(clipped);
                return;
            }
        }
        std::vector<tTVPRect> todo;
        for(const auto &pending : gpuNewer.Rects()) {
            const int left = std::max(pending.left, clipped.left);
            const int top = std::max(pending.top, clipped.top);
            const int right = std::min(pending.right, clipped.right);
            const int bottom = std::min(pending.bottom, clipped.bottom);
            if(left < right && top < bottom)
                todo.push_back(tTVPRect(left, top, right, bottom));
        }
        // 同上：相邻的几块合成一次回读（回读要提交并等 fence，次数比字节
        // 更贵）。合成的包围盒里不能有"CPU 更新"的像素——那块的 CPU 侧是新
        // 值，用 GPU 的旧内容盖掉就是丢数据。
        if(todo.size() > 1) {
            tTVPRect bounds = todo.front();
            for(const auto &piece : todo) {
                bounds.left = std::min(bounds.left, piece.left);
                bounds.top = std::min(bounds.top, piece.top);
                bounds.right = std::max(bounds.right, piece.right);
                bounds.bottom = std::max(bounds.bottom, piece.bottom);
            }
            if(!cpuNewer.Intersects(bounds))
                todo.assign(1, bounds);
        }
        if(todo.empty())
            return;
        if(SyncRects(todo.data(), todo.size())) {
            for(const auto &piece : todo)
                gpuNewer.Remove(piece);
        } else {
            EnsureCpu();
            writeOutOfRect = true;
        }
    }

    bool HybridTexture::EnsureGpu() {
        if(deferred)
            return MaterializeDeferred();
        // GPU 副本已经是最新的（没有待上传的脏矩形，且内容有效）：不必搬运。
        // t23/F5：批量供给上传失败会把 GpuValid 清掉——此时不能早退，必须走下面
        // 的整层上传路径重新传一次。
        if(GpuTexture && GpuTexture->GpuUploadValid() && cpuNewer.Empty())
            return true;
        const TVPTextureFormat::e format = Software->GetFormat();
        if(format != TVPTextureFormat::RGBA && format != TVPTextureFormat::Gray)
            return false;

        const tjs_int width = static_cast<tjs_int>(Width);
        const tjs_int height = static_cast<tjs_int>(Height);
        const int bpp = format == TVPTextureFormat::Gray ? 1 : 4;
        const size_t rowBytes =
            static_cast<size_t>(width) * static_cast<size_t>(bpp);

        // 重传归因（t28）：这次搬运之前就有 GPU 副本、而待上传内容是 CPU 侧
        // 改脏的 → 记一次"因 CPU 修改而重传"。首次上传（还没有 GPU 副本）与
        // 数据供给路径（Update 的增量 localUploads）都不算。
        const bool reuploadPossible = GpuTexture != nullptr;
        const OpFamily reuploadFamily = FamilyFromDirtyMask(cpuNewerFamilies);

        // 有 GPU 副本、尺寸格式都对得上时只上传脏矩形：一帧只改几个像素
        // 不该付 3.5MB 的整层代价。
        if(GpuTexture && GpuTexture->GetFormat() == format &&
           static_cast<tjs_int>(GpuTexture->GetWidth()) == width &&
           static_cast<tjs_int>(GpuTexture->GetHeight()) == height &&
           !cpuMissing && !cpuNewer.Empty()) {
            std::vector<tTVPRect> dirty = cpuNewer.Rects();
            // 多块脏矩形挨在一起时合成一次搬运（一次上传要 map + 提交一次
            // command buffer，次数本身就是代价）。合成的前提：包围盒里那些
            // "不在脏区域"的像素不能是 GPU 更新的——那种像素的 CPU 侧是旧
            // 值，传上去会覆盖 GPU 的新内容。两边一致的像素随便传。
            tTVPRect bounds;
            if(dirty.size() > 1 && cpuNewer.Bounds(bounds) &&
               !gpuNewer.Intersects(bounds))
                dirty.assign(1, bounds);
            bool allOk = true;
            for(const auto &rc : dirty) {
                const long long bytes = static_cast<long long>(rc.get_width()) *
                    static_cast<long long>(rc.get_height()) * bpp;
                if(!UploadRectFromSoftware(rc)) {
                    allOk = false;
                    break;
                }
                cpuNewer.Remove(rc);
                if(reuploadPossible)
                    NoteReupload(bytes, reuploadFamily);
            }
            if(allOk) {
                cpuNewerFamilies = 0;
                if(gpuAuthority)
                    DropCpuPixels();
                return true;
            }
            // 子矩形上传失败 → 清空状态，走下面的整层上传。
            cpuNewer.Add(0, 0, width, height);
        }

        // 软件副本不新时先回读，否则上传的是旧内容。
        EnsureCpu();

        if(!GpuTexture || GpuTexture->GetFormat() != format ||
           static_cast<tjs_int>(GpuTexture->GetWidth()) != width ||
           static_cast<tjs_int>(GpuTexture->GetHeight()) != height) {
            GpuTexture =
                std::make_unique<Texture>(*Owner, width, height, nullptr, 0,
                                          Software->IsOpaque(), format);
        }
        if(!GpuTexture->EnsureAllocated() ||
           !GpuTexture->UploadRows(tTVPRect(0, 0, width, height), Software)) {
            GpuTexture.reset();
            return false;
        }
        NoteWholeUpload(reuploadPossible ? UploadOrigin::CpuAuthority
                                         : UploadOrigin::FirstUse,
                        static_cast<long long>(rowBytes) * height);
        const bool hadDirtyRects = !cpuNewer.Empty();
        cpuNewer.Clear();
        cpuNewerFamilies = 0;
        // 整层路径同样只算"因 CPU 修改而重传"：没有 GPU 副本的首传不算。
        if(reuploadPossible && hadDirtyRects)
            NoteReupload(static_cast<long long>(rowBytes) *
                             static_cast<long long>(height),
                         reuploadFamily);
        // 上传完成后 GPU 副本即权威：按策略释放 CPU 镜像，等真正需要时再物化。
        if(gpuAuthority)
            DropCpuPixels();
        // 计数无条件累加（见 NoteUpload 的注释），打印受开关控制。
        const long long uploadBytes =
            static_cast<long long>(rowBytes) * static_cast<long long>(height);
        NoteUpload(uploadBytes, Software->IsStatic(), false);
        if(krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_STATS", false)) {
            ArmStatsSummary();
            const TransferStats &transfer = Transfers();
            if(transfer.uploads % 200 == 0)
                std::fprintf(
                    stderr,
                    "[gpu-stats] uploads=%lld bytes=%lldMB static=%lld "
                    "%ux%u%s\n",
                    transfer.uploads, transfer.uploadBytes / (1024 * 1024),
                    transfer.staticUploads, static_cast<unsigned>(width),
                    static_cast<unsigned>(height),
                    format == TVPTextureFormat::Gray ? " gray" : "");
        }
        return true;
    }

    bool HybridTexture::UploadRectFromSoftware(const tTVPRect &rc) {
        if(!GpuTexture)
            return false;
        tTVPRect clipped;
        if(!ClipToTexture(rc, clipped))
            return true; // 空矩形：与软件侧一致，无操作
        if(!GpuTexture->GpuUploadValid() ||
           !GpuTexture->UploadRows(clipped, Software))
            return false;
        const int w = clipped.get_width();
        const int h = clipped.get_height();
        const size_t rowBytes = static_cast<size_t>(w) * BytesPerPixel();
        const long long bytes =
            static_cast<long long>(rowBytes) * static_cast<long long>(h);
        NoteUpload(bytes, Software->IsStatic(), true);
        if(krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_STATS", false)) {
            ArmStatsSummary();
            const TransferStats &transfer = Transfers();
            if(transfer.uploads % 200 == 0)
                std::fprintf(
                    stderr,
                    "[gpu-stats] uploads=%lld bytes=%lldMB static=%lld "
                    "rect %dx%d@(%d,%d)\n",
                    transfer.uploads, transfer.uploadBytes / (1024 * 1024),
                    transfer.staticUploads, w, h,
                    static_cast<int>(clipped.left),
                    static_cast<int>(clipped.top));
        }
        return true;
    }

    bool HybridTexture::SnapshotFrame(std::unique_ptr<Texture> &snapshot) {
        if(deferred && !MaterializeDeferred())
            return false;
        if(!GpuCurrent() || gpuNewer.Empty() ||
           GetFormat() != TVPTextureFormat::RGBA)
            return false;
        if(!snapshot || snapshot->GetWidth() != Width ||
           snapshot->GetHeight() != Height)
            snapshot = std::make_unique<Texture>(*Owner, Width, Height, nullptr,
                                                 Width * 4, false);
        return Owner->CopyOverlap(*snapshot, *GpuTexture);
    }

    bool Texture::DownloadFrame() {
        if(!Download())
            return false;
        ++Transfers().cpuSyncRequests;
        NoteReadback(static_cast<long long>(Pixels.size()), false);
        return true;
    }

    bool HybridTexture::FillWhole(uint32_t color) {
        // t19：RGBA 走清屏路径，Gray 走 FillRect 的 R8 管线；两者都要求没有
        // 模板测试（整幅写入不能绕过遮罩）。
        if(Owner->StencilActive())
            return false;
        // 失败时不留下只有分配、没有有效内容的 GPU 副本。
        const bool fresh = !GpuTexture;
        if(!AllocateStorage() ||
           !Owner->FillRect(*GpuTexture, 0, 0, Width, Height, color, true, 0)) {
            if(fresh)
                GpuTexture.reset();
            return false;
        }
        deferred.reset();
        MarkGpuModified();
        clearColor =
            GetFormat() == TVPTextureFormat::Gray ? color & 255u : color;
        cpuNewerFamilies = 0;
        return true;
    }

    bool HybridTexture::EnsureGpuAllocated() {
        return deferred ? MaterializeDeferred() : AllocateStorage();
    }

    bool HybridTexture::AllocateStorage() {
        if(!GpuTexture) {
            // t19：Gray（8bpp 覆盖率）位图也有 GPU 副本（R8_UNORM），
            // 填充/采样走 GPU；宽度按像素字节数（Gray=1B/px）。
            const bool gray = Software->GetFormat() == TVPTextureFormat::Gray;
            GpuTexture = std::make_unique<Texture>(
                *Owner, static_cast<int>(Width), static_cast<int>(Height),
                nullptr, static_cast<int>(Width) * (gray ? 1 : 4),
                Software->IsOpaque(),
                gray ? TVPTextureFormat::Gray : TVPTextureFormat::RGBA);
        }
        return GpuTexture->EnsureAllocated();
    }

    void HybridTexture::EnsureCpu() {
        RequirePixels();
        const bool rebuilding = cpuMissing;
        if(cpuMissing) {
            if(!Software->AllocCpuPixels())
                return;
            SetCpuMissing(false);
            // 刚分配出来的镜像是未定义内容：整层都要从 GPU 物化。
            gpuNewer.Add(0, 0, static_cast<int>(Width),
                         static_cast<int>(Height));
            if(rebuilding &&
               krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_STATS", false)) {
                static long long rebuilt = 0;
                ++rebuilt;
                if(rebuilt <= 5 || rebuilt % 1000 == 0)
                    std::fprintf(stderr,
                                 "[gpu-mirror] rebuilt %ux%u on demand "
                                 "(total=%lld)\n",
                                 static_cast<unsigned>(Width),
                                 static_cast<unsigned>(Height), rebuilt);
            }
        }
        if(gpuNewer.Empty())
            return;
        KRKR2_ZONE("render.gpu.readback");
        SyncToSoftware();
    }

    void *HybridTexture::BeginCpuWriteBase(const tTVPRect &rc,
                                           bool materialize) {
        BeginCpuWrite(rc, materialize);
        // 基址指针语义：调用方拿到整层基址后按 pitch 只写 rc 内像素，不经过
        // 逐行 GetScanLineForWrite 的越界判定，所以这里直接声明"这块会写"。
        writeTouched = true;
        if(cpuMissing)
            return nullptr;
        return Software->GetScanLineForWrite(0);
    }

    void HybridTexture::EndCpuWriteBase() { EndCpuWrite(); }

    void HybridTexture::MaterializeCpuReadRect(const tTVPRect &rc) {
        EnsureCpuRect(rc);
    }

    const void *HybridTexture::CpuReadBase() {
        return Software->GetScanLineForRead(0);
    }

    bool HybridTexture::DropCpuPixels() {
        if(!gpuAuthority || cpuMissing || (!GpuTexture && !deferred) ||
           !cpuNewer.Empty())
            return false;
        // 常驻模型：GPU 是像素权威，任何尺寸的纹理在 GPU 落笔后都释放 CPU
        // 镜像；需要 CPU 像素时再按矩形物化（不再有 1MB 阈值）。
        if(!Software->DropCpuPixels())
            return false;
        SetCpuMissing(true);
        // 镜像被释放了：每个像素都只能从 GPU 物化。
        gpuNewer.Add(0, 0, static_cast<int>(Width), static_cast<int>(Height));
        if(krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_STATS", false)) {
            static long long dropped = 0;
            ++dropped;
            if(dropped <= 5 || dropped % 1000 == 0)
                std::fprintf(
                    stderr, "[gpu-mirror] dropped %ux%u %zuKB (total=%lld)\n",
                    static_cast<unsigned>(Width), static_cast<unsigned>(Height),
                    static_cast<std::size_t>(Width) *
                        static_cast<std::size_t>(Height) * BytesPerPixel() /
                        1024u,
                    dropped);
        }
        return true;
    }

    bool HybridTexture::AllocCpuPixels() {
        if(!cpuMissing)
            return true;
        if(!Software->AllocCpuPixels())
            return false;
        SetCpuMissing(false);
        gpuNewer.Add(0, 0, static_cast<int>(Width), static_cast<int>(Height));
        return true;
    }

    bool HybridTexture::SyncRects(const tTVPRect *rects, size_t count) {
        if(!GpuTexture)
            return false;
        // 纯色清屏后首次按行写入也可能要求旧内容。只恢复请求的有效像素，
        // 保持原有脏区和 pitch 语义，不把本地重建计作 GPU 传输。
        if(clearColor && (BytesPerPixel() == 1 || BytesPerPixel() == 4)) {
            const auto bpp = static_cast<size_t>(BytesPerPixel());
            for(size_t i = 0; i < count; ++i) {
                const auto &rc = rects[i];
                for(int y = rc.top; y < rc.bottom; ++y) {
                    auto *row = static_cast<uint8_t *>(
                        Software->GetScanLineForWrite(y));
                    if(!row)
                        return false;
                    auto *dst = row + rc.left * bpp;
                    if(bpp == 1 || *clearColor == 0)
                        std::memset(dst, static_cast<uint8_t>(*clearColor),
                                    rc.get_width() * bpp);
                    else
                        for(int x = 0; x < rc.get_width(); ++x)
                            std::memcpy(dst + x * bpp, &*clearColor,
                                        sizeof(uint32_t));
                    if(auto *stats = frame_stats::current)
                        stats->clearRestoreBytes += rc.get_width() * bpp;
                }
            }
            return true;
        }
        ++Transfers().cpuSyncRequests;
        if(CurrentFallbackFamily() != OpFamily::Count)
            ++Transfers().fallbackSyncRequests;
        const bool batched =
            count > 1 && GpuTexture->DownloadRows(rects, count, Software);
        for(size_t i = 0; i < count; ++i) {
            const auto &rc = rects[i];
            if(!batched && !GpuTexture->DownloadRows(&rc, 1, Software))
                return false;
            const bool whole = rc.left == 0 && rc.top == 0 &&
                rc.right == static_cast<int>(Width) &&
                rc.bottom == static_cast<int>(Height);
            NoteReadback(static_cast<long long>(rc.get_width()) *
                             rc.get_height() * BytesPerPixel(),
                         !whole);
        }
        return true;
    }

    bool HybridTexture::SyncToSoftware() {
        if(deferred && !MaterializeDeferred())
            return false;
        if(cpuMissing) {
            if(!Software->AllocCpuPixels())
                return false;
            SetCpuMissing(false);
            gpuNewer.Add(0, 0, static_cast<int>(Width),
                         static_cast<int>(Height));
        }
        if(gpuNewer.Empty())
            return true; // 没有待回写的内容
        const auto &pending = gpuNewer.Rects();
        if(!SyncRects(pending.data(), pending.size()))
            return false;
        gpuNewer.Clear();
        return true;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    SDL_GPURenderPass *Device::BeginColorPass(SDL_GPUCommandBuffer *cmd,
                                              SDL_GPUColorTargetInfo &target,
                                              bool stencilOn) {
        SDL_GPUDepthStencilTargetInfo stencilInfo{};
        SDL_GPUDepthStencilTargetInfo *stencilPtr = nullptr;
        if(stencilOn) {
            stencilInfo.texture =
                static_cast<SDL_GPUTexture *>(StencilTarget());
            stencilInfo.load_op = SDL_GPU_LOADOP_LOAD;
            stencilInfo.store_op = SDL_GPU_STOREOP_STORE;
            stencilInfo.stencil_load_op = SDL_GPU_LOADOP_LOAD;
            stencilInfo.stencil_store_op = SDL_GPU_STOREOP_STORE;
            stencilPtr = &stencilInfo;
        }
        return frame_stats::BeginGPURenderPass(cmd, &target, 1, stencilPtr);
    }

    namespace {
        Texture *MakeSnapshot(Device &self, Texture &src,
                              const BlendRegion &region, std::string &lastError,
                              SDL_GPUCommandBuffer *externalCmd = nullptr,
                              SDL_GPUCopyPass **continueCopy = nullptr);
    }

    SDL_GPUSampler *Device::NearestSampler() {
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        if(!nearestSampler) {
            SDL_GPUSamplerCreateInfo si{};
            si.min_filter = SDL_GPU_FILTER_NEAREST;
            si.mag_filter = SDL_GPU_FILTER_NEAREST;
            si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
            si.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            si.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            nearestSampler = SDL_CreateGPUSampler(dev, &si);
        }
        return nearestSampler;
    }

    bool Device::CopyRect(Texture &dst, Texture &src, int sx, int sy, int sw,
                          int sh, int dx, int dy, int dw, int dh,
                          bool writeAlpha, bool flipX, bool flipY,
                          BlendMode blend) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(sw <= 0 || sh <= 0 || sw != dw || sh != dh) {
            lastError = "CopyRect needs equal non-zero sizes";
            return false;
        }
        if(sx < 0 || sy < 0 || sx + sw > static_cast<int>(src.GetWidth()) ||
           sy + sh > static_cast<int>(src.GetHeight()) || dx < 0 || dy < 0 ||
           dx + dw > static_cast<int>(dst.GetWidth()) ||
           dy + dh > static_cast<int>(dst.GetHeight())) {
            lastError = "CopyRect rect out of bounds";
            return false;
        }
        if(!StencilFits(dst))
            return false;
        if(!dst.Upload() || !src.Upload()) {
            lastError = "texture upload failed";
            return false;
        }
        if(writeAlpha && !flipX && !flipY && blend == BlendMode::None &&
           &src != &dst && src.GetFormat() == dst.GetFormat() &&
           !StencilActive())
            return CopyRegion(dst, src, sx, sy, dx, dy, sw, sh);
        // 自拷贝翻转（Layer.flipUD/flipLR）：不能边采样边写同一张纹理，先把
        // 源区域拍一份 GPU 快照（与双采样路径同一套 SnapshotScratch）。
        Texture *selfFlipSnapshot = nullptr;
        if(&src == &dst && (flipX || flipY)) {
            BlendRegion snapRegion;
            snapRegion.x = 0;
            snapRegion.y = 0;
            snapRegion.w = sw;
            snapRegion.h = sh;
            snapRegion.srcX = sx;
            snapRegion.srcY = sy;
            snapRegion.srcW = sw;
            snapRegion.srcH = sh;
            selfFlipSnapshot = MakeSnapshot(*this, dst, snapRegion, lastError);
            if(!selfFlipSnapshot)
                return false;
        }
        Texture &srcTex = selfFlipSnapshot ? *selfFlipSnapshot : src;
        const int srcRefX = selfFlipSnapshot ? 0 : sx;
        const int srcRefY = selfFlipSnapshot ? 0 : sy;
        auto *dev = static_cast<SDL_GPUDevice *>(device);

        const auto mode = static_cast<size_t>(blend);
        if(mode >= rectModes)
            return false;
        auto &cached = rectPipelines[mode][writeAlpha];
        const bool stencilOn = StencilActive() && stencilCompare;
        auto *pipeline = stencilOn ? nullptr : cached;
        if(!pipeline) {
            const ShaderBlob rectBlob = RectVertexBlob();
            SDL_GPUShaderCreateInfo vsInfo{};
            vsInfo.code_size = rectBlob.size;
            vsInfo.code = static_cast<const Uint8 *>(rectBlob.code);
            vsInfo.entrypoint = rectBlob.entrypoint;
            vsInfo.format = rectBlob.format;
            vsInfo.stage = SDL_GPU_SHADERSTAGE_VERTEX;
            vsInfo.num_uniform_buffers = 1;
            SDL_GPUShader *vs = SDL_CreateGPUShader(dev, &vsInfo);
            SDL_GPUShader *fs =
                CreateShader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT,
                             TextureFragmentBlob(), 1, lastError);
            if(!vs || !fs) {
                if(vs)
                    SDL_ReleaseGPUShader(dev, vs);
                if(fs)
                    SDL_ReleaseGPUShader(dev, fs);
                return false;
            }

            SDL_GPUGraphicsPipelineCreateInfo pipe{};
            pipe.vertex_shader = vs;
            pipe.fragment_shader = fs;
            pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            pipe.rasterizer_state.front_face =
                SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
            SDL_GPUColorTargetDescription color{};
            color.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            ApplyBlend(blend, &color.blend_state);
            color.blend_state.enable_color_write_mask = !writeAlpha;
            color.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R |
                SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;
            pipe.target_info.color_target_descriptions = &color;
            pipe.target_info.num_color_targets = 1;
            ApplyStencilState(pipe);
            pipeline = CreateGraphicsPipelineMeasured(dev, &pipe);
            SDL_ReleaseGPUShader(dev, vs);
            SDL_ReleaseGPUShader(dev, fs);
            if(!pipeline) {
                lastError =
                    std::string("pipeline(rect) failed: ") + SDL_GetError();
                return false;
            }

            if(!stencilOn) {
                cached = pipeline;
                ++Transfers().pipelineBuilds;
            }
        } else {
            ++Transfers().pipelineHits;
        }
        auto *sampler = NearestSampler();
        if(!sampler) {
            if(stencilOn)
                SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }

        const float invW = 1.0f / static_cast<float>(srcTex.GetWidth());
        const float invH = 1.0f / static_cast<float>(srcTex.GetHeight());
        const float u0 = static_cast<float>(srcRefX) * invW;
        const float u1 = static_cast<float>(srcRefX + sw) * invW;
        const float v0 = static_cast<float>(srcRefY) * invH;
        const float v1 = static_cast<float>(srcRefY + sh) * invH;
        // 翻转通过负的 UV 缩放表达，最近邻采样下与逐行反向读取等价。
        const float transform[4] = { flipX ? (u0 - u1) : (u1 - u0),
                                     flipY ? (v0 - v1) : (v1 - v0),
                                     flipX ? u1 : u0, flipY ? v1 : v0 };

        auto *targetTexture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        SDL_GPUCommandBuffer *cmd =
            AcquireDraw(dev, stencilOn ? nullptr : targetTexture);
        if(!cmd) {
            if(stencilOn)
                SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }
        SDL_PushGPUVertexUniformData(cmd, 0, transform, sizeof(transform));

        SDL_GPUTextureSamplerBinding binding{};
        binding.texture = static_cast<SDL_GPUTexture *>(srcTex.GpuHandle());
        binding.sampler = sampler;

        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = targetTexture;
        targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        auto *pass = stencilOn ? BeginColorPass(cmd, targetInfo, true)
                               : BeginDrawPass(cmd, targetInfo);
        SDL_GPUViewport viewport{ static_cast<float>(dx),
                                  static_cast<float>(dy),
                                  static_cast<float>(dw),
                                  static_cast<float>(dh),
                                  0.0f,
                                  1.0f };
        SDL_SetGPUViewport(pass, &viewport);
        SDL_Rect scissor{ dx, dy, dw, dh };
        SDL_SetGPUScissor(pass, &scissor);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        if(stencilOn)
            SDL_SetGPUStencilReference(pass,
                                       static_cast<Uint8>(CurrentStencilRef()));
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
        if(stencilOn)
            SDL_EndGPURenderPass(pass);

        const bool submitted = FinishDraw(cmd);
        if(!submitted)
            lastError = std::string("rect submit failed: ") + SDL_GetError();
        if(stencilOn)
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    namespace {
        // DstBlendOp → 着色器 u.op 的取值统一在 GpuOperatorRegistry。
        int BlendOpCode(DstBlendOp op) { return GpuDstBlendOpCode(op); }
    } // namespace

    // 双采样混合的公共绘制。src 为 nullptr 时是纯色修正
    // （ConstColorAlphaBlend 系列），此时两个采样器都绑目标快照，着色器
    // 不会读源值。快照可大于绘制区域，只在 (x,y,w,h) 矩形内绘制。
    bool Device::Blend2Draw(Texture &dst, Texture &snapshot, Texture *src,
                            int opCode, int opacity, uint32_t color,
                            const BlendRegion &region, uint32_t sourceColor,
                            int alphaThreshold,
                            SDL_GPUCommandBuffer *externalCmd,
                            bool sharedSnapshot) {
        const int x = region.x, y = region.y;
        const int w = region.w, h = region.h;
        auto *dev = static_cast<SDL_GPUDevice *>(Handle());
        if(!dev) {
            lastError = "device is not created";
            return false;
        }
        // 注意不要把 snapshot 再 Upload 一次：它由 GPU 侧拷贝生成，
        // CPU 镜像本来就是空的。
        if(!dst.Upload() || (src && !src->Upload())) {
            lastError = "texture upload failed";
            return false;
        }

        if(!EnsureLookupTables()) {
            lastError = "lookup tables unavailable";
            return false;
        }
        auto &batch = draws.instances;
        const uint32_t flags = (sourceColor != 0 ? 1u : 0u) |
            (alphaThreshold >= 0
                 ? (2u | (static_cast<uint32_t>(alphaThreshold & 0xff) << 8))
                 : 0u);
        const uint32_t ints[4] = { static_cast<uint32_t>(opCode),
                                   static_cast<uint32_t>(opacity),
                                   (flags & 1u) != 0u ? sourceColor : color,
                                   flags };
        const int width = dst.GetWidth(), height = dst.GetHeight();
        bool instance = sharedSnapshot && batch.copy && src &&
            batch.count < std::size(batch.bounds) &&
            src->GetFormat() == TVPTextureFormat::RGBA && region.srcX >= 0 &&
            region.srcY >= 0 &&
            region.srcX <= static_cast<int>(src->GetWidth()) - w &&
            region.srcY <= static_cast<int>(src->GetHeight()) - h &&
            (!batch.count ||
             std::memcmp(batch.params, ints, sizeof(ints)) == 0);
        if(instance) {
            if(!blendAtlas || blendAtlas->GetWidth() < width ||
               blendAtlas->GetHeight() < height)
                blendAtlas = std::make_unique<Texture>(
                    *this, width, height, nullptr, width * 4, false);
            blendAtlasUsed = scratchEpoch;
            instance = blendAtlas->EnsureAllocated();
        }
        if(!instance)
            FinishInstances();
        auto &cached = instance ? instancePipeline : blendPipeline;
        auto *pipeline = StencilActive() && stencilCompare ? nullptr : cached;
        bool stencilOn = false;
        if(!pipeline) {
            const auto vertex = instance
                ? Blend(kGpuBlendInstancesVertMsl, kGpuBlendInstancesVertSpirv,
                        kGpuBlendInstancesVertSpirvSize)
                : VertexBlob();
            SDL_GPUShader *vs =
                CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX, vertex, 0,
                             lastError, instance ? 1 : 0);
            const ShaderBlob fsBlob = Blend2FragmentBlob();
            SDL_GPUShaderCreateInfo fsInfo{};
            fsInfo.code_size = fsBlob.size;
            fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
            fsInfo.entrypoint = fsBlob.entrypoint;
            fsInfo.format = fsBlob.format;
            fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
            fsInfo.num_samplers = 4;
            // 槽 0 = {op, opa, color}，槽 1 = 矩形/源原点。
            fsInfo.num_uniform_buffers = 3;
            SDL_GPUShader *fs = SDL_CreateGPUShader(dev, &fsInfo);
            if(!vs || !fs) {
                if(vs)
                    SDL_ReleaseGPUShader(dev, vs);
                if(fs)
                    SDL_ReleaseGPUShader(dev, fs);
                return false;
            }
            SDL_GPUGraphicsPipelineCreateInfo pipe{};
            pipe.vertex_shader = vs;
            pipe.fragment_shader = fs;
            pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            pipe.rasterizer_state.front_face =
                SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
            SDL_GPUColorTargetDescription col{};
            col.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            // 着色器已经在整数域算好最终像素（含 alpha），这里不再做固定
            // 管线混合；ps 系列的"按源 alpha 合成"同样在着色器里完成。
            col.blend_state.enable_blend = false;
            pipe.target_info.color_target_descriptions = &col;
            pipe.target_info.num_color_targets = 1;
            // G7b：模板激活时把当前状态写进管线；不激活时完全不动 pipe。
            stencilOn = ApplyStencilState(pipe);
            pipeline = CreateGraphicsPipelineMeasured(dev, &pipe);
            SDL_ReleaseGPUShader(dev, vs);
            SDL_ReleaseGPUShader(dev, fs);
            if(!pipeline) {
                lastError =
                    std::string("pipeline(blend2) failed: ") + SDL_GetError();
                return false;
            }
            if(!stencilOn)
                cached = pipeline;
        }
        auto *sampler = NearestSampler();
        const bool ownCommand = externalCmd == nullptr;
        auto *cmd = externalCmd;
        if(ownCommand)
            cmd = sampler ? frame_stats::AcquireGPUCommandBuffer(dev) : nullptr;
        if(!cmd || !sampler) {
            if(stencilOn)
                SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }
        // 绑定顺序必须与 spirv-cross 生成的 MSL 一致：查表 helper 出现在
        // main 之前，所以两张表先拿到 texture(0)/(1)，uSrc/uDst 反而在
        // (2)/(3)（见构建产物 GpuShaders.h 的 main0 签名）。
        const Texture *opaTable = OpacityOnOpacityTable();
        const Texture *mulTable = NegativeMulTable();
        SDL_GPUTextureSamplerBinding bindings[4];
        bindings[0].texture =
            static_cast<SDL_GPUTexture *>(opaTable->GpuHandle());
        bindings[0].sampler = sampler;
        bindings[1].texture =
            static_cast<SDL_GPUTexture *>(mulTable->GpuHandle());
        bindings[1].sampler = sampler;
        bindings[2].texture = static_cast<SDL_GPUTexture *>(
            src ? src->GpuHandle() : snapshot.GpuHandle());
        bindings[2].sampler = sampler;
        bindings[3].texture =
            static_cast<SDL_GPUTexture *>(snapshot.GpuHandle());
        bindings[3].sampler = sampler;

        if(instance) {
            if(!batch.count) {
                batch.cmd = cmd;
                batch.target = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
                batch.pipeline = pipeline;
                std::memcpy(batch.params, ints, sizeof(ints));
                std::memcpy(batch.bindings, bindings, sizeof(bindings));
                batch.bindings[2].texture =
                    static_cast<SDL_GPUTexture *>(blendAtlas->GpuHandle());
                draws.target = batch.target;
            }
            SDL_GPUTextureLocation from{}, to{};
            from.texture = bindings[2].texture;
            from.x = region.srcX;
            from.y = region.srcY;
            to.texture = batch.bindings[2].texture;
            to.x = x;
            to.y = y;
            SDL_CopyGPUTextureToTexture(batch.copy, &from, &to, w, h, 1, false);
            if(auto *stats = frame_stats::current)
                stats->gpu.copyBytes +=
                    static_cast<unsigned long long>(w) * h * 4;
            auto &bounds = batch.bounds[batch.count++];
            bounds[0] = 2.f * x / width - 1.f;
            bounds[1] = 1.f - 2.f * y / height;
            bounds[2] = 2.f * (x + w) / width - 1.f;
            bounds[3] = 1.f - 2.f * (y + h) / height;
            return true;
        }

        // 三个片元 uniform 槽，各 ≤16 字节（单槽超过 16 字节时尾部读不到，
        // t13 实测）。槽序既要与生成的 MSL 一致（spirv-cross 按首次使用排：
        // Rect2、RectParams、Params → buffer(0/1/2)），也要与 Vulkan 的
        // binding 序一致，因此着色器里三者的 binding 反过来写成 0/1/2。
        // 改着色器声明或用法后务必看构建产物 GpuShaders.h 的 main0 签名，
        // "BlendWithDst draws a sub-rect region" 用例会立刻报错。
        // 槽 0 = 源矩形尺寸（负数表示该轴翻转）。直接构造 BlendRegion 的
        // 调用方（单测、默认区域）不填 srcW/srcH，按 1:1 处理。
        const int srcW = region.srcW > 0 ? region.srcW : region.w;
        const int srcH = region.srcH > 0 ? region.srcH : region.h;
        // 目标矩形尺寸（zw）也要传：快照纹理是"只增不减"复用的，可能比
        // 本次绘制的矩形大，着色器只用它换算源采样步长，不能用
        // textureSize(uDst) 代替。
        const int dstW =
            region.w > 0 ? region.w : static_cast<int>(dst.GetWidth());
        const int dstH =
            region.h > 0 ? region.h : static_cast<int>(dst.GetHeight());
        const float srcExtent[4] = {
            region.flipX ? -static_cast<float>(srcW) : static_cast<float>(srcW),
            region.flipY ? -static_cast<float>(srcH) : static_cast<float>(srcH),
            static_cast<float>(dstW), static_cast<float>(dstH)
        };
        // 共享快照从目标 (0,0) 开始。仅对未翻转的 1:1 采样平移源原点，
        // 使 uvSrcOf 的结果不变，uvDstOf 则直接使用目标片元坐标。
        const float rectParams[4] = {
            sharedSnapshot ? 0.0f : static_cast<float>(x),
            sharedSnapshot ? 0.0f : static_cast<float>(y),
            static_cast<float>(region.srcX) - (sharedSnapshot ? x : 0),
            static_cast<float>(region.srcY) - (sharedSnapshot ? y : 0)
        };
        // 显式按值捕获，包括数组内容。回放只需要当前设备与命令缓冲，
        // 不访问调用方的纹理对象、区域或脚本绑定。
        const auto replay =
            [srcExtent, rectParams, ints, bindings, pipeline,
             output = static_cast<SDL_GPUTexture *>(dst.GpuHandle()),
             sharedSnapshot, stencilOn, ref = CurrentStencilRef(), x, y, w, h,
             width, height](Device &device, SDL_GPUCommandBuffer *buffer) {
                frame_stats::Timer timer(&frame_stats::Counters::blendReplay);
                SDL_PushGPUFragmentUniformData(buffer, 0, srcExtent,
                                               sizeof(srcExtent));
                SDL_PushGPUFragmentUniformData(buffer, 1, rectParams,
                                               sizeof(rectParams));
                SDL_PushGPUFragmentUniformData(buffer, 2, ints, sizeof(ints));
                SDL_GPUColorTargetInfo targetInfo{};
                targetInfo.texture = output;
                targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
                targetInfo.store_op = SDL_GPU_STOREOP_STORE;
                auto *pass = sharedSnapshot
                    ? BeginDrawPass(buffer, targetInfo)
                    : device.BeginColorPass(buffer, targetInfo, stencilOn);
                if(w > 0 && h > 0 &&
                   (x != 0 || y != 0 || w != width || h != height)) {
                    // 只画一个矩形：viewport＋scissor，着色器按片元坐标取纹理，
                    // 所以采样位置仍然正确。
                    SDL_GPUViewport viewport{ static_cast<float>(x),
                                              static_cast<float>(y),
                                              static_cast<float>(w),
                                              static_cast<float>(h),
                                              0.0f,
                                              1.0f };
                    SDL_SetGPUViewport(pass, &viewport);
                    SDL_Rect scissor{ x, y, w, h };
                    SDL_SetGPUScissor(pass, &scissor);
                }
                SDL_BindGPUGraphicsPipeline(pass, pipeline);
                if(stencilOn)
                    SDL_SetGPUStencilReference(pass, static_cast<Uint8>(ref));
                SDL_BindGPUFragmentSamplers(pass, 0, bindings, 4);
                frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
                if(!sharedSnapshot)
                    SDL_EndGPURenderPass(pass);
            };
        replay(*this, cmd);

        bool submitted = true;
        if(ownCommand) {
            submitted = SubmitWithPendingUploads(
                cmd, krkr::render_metrics::SubmitReason::Draw);
            if(!submitted)
                lastError =
                    std::string("blend2 submit failed: ") + SDL_GetError();
        }
        if(stencilOn)
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
        if(ownCommand && submitted)
            dst.MarkGpuModified();
        return submitted;
    }

    namespace {
        // 快照纹理复用：同一张"只增不减"的纹理跨绘制复用，避免每次 draw 都
        // 分配一张（整层时约 3.7MB）。池挂在 Device 上：生命周期与设备一致，
        // 不存在跨设备误用的可能；设备销毁时 Handle() 变空，Texture 析构直接
        // 跳过释放（GPU 侧资源由 SDL_DestroyGPUDevice 回收）。
        //
        // 复用安全性：每次使用前都把绘制矩形整块 CopyRect 到左上角 (0,0)，
        // 着色器只采样 [0,rect.w)x[0,rect.h)（uv=(frag-rect)/size，frag 被
        // scissor 限制在矩形内），所以旧内容不会被读到。

        // 拍一份目标快照（着色器不能边采样边写同一张纹理）。
        //
        // 只拷绘制矩形（region.w/h；为 0 时退化成整张），因为所有双采样算子都是
        // 逐像素运算、不需要读远处的目标内容。文字路径一帧上百个字形，整层拷贝
        // 会把 t12 拿到的 upload 收益吃掉。返回新建的快照纹理；拷贝走 GPU 侧
        // CopyRect，不经过 CPU 回读。
        Texture *MakeSnapshot(Device &self, Texture &src,
                              const BlendRegion &region, std::string &lastError,
                              SDL_GPUCommandBuffer *externalCmd,
                              SDL_GPUCopyPass **continueCopy) {
            KRKR2_ZONE("render.gpu.snapshot");
            const auto started = std::chrono::steady_clock::now();
            int w = region.w;
            int h = region.h;
            int sx = region.x;
            int sy = region.y;
            if(w <= 0 || h <= 0) { // 整张
                w = static_cast<int>(src.GetWidth());
                h = static_cast<int>(src.GetHeight());
                sx = 0;
                sy = 0;
            }
            if(sx < 0 || sy < 0 || sx + w > static_cast<int>(src.GetWidth()) ||
               sy + h > static_cast<int>(src.GetHeight())) {
                lastError = "snapshot region out of bounds";
                return nullptr;
            }
            Texture *scratch = self.SnapshotScratch(w, h, src.GetFormat());
            if(!scratch || !scratch->EnsureAllocated()) {
                lastError = "snapshot alloc failed";
                return nullptr;
            }
            // 内容马上会被下面的拷贝覆盖，先标成"GPU 内容有效"，免得拷贝路径
            // 又把空的 CPU 镜像上传一遍。
            scratch->MarkGpuModified();
            if(externalCmd) {
                auto *pass = frame_stats::BeginGPUCopyPass(externalCmd);
                SDL_GPUTextureLocation from{}, to{};
                from.texture = static_cast<SDL_GPUTexture *>(src.GpuHandle());
                to.texture =
                    static_cast<SDL_GPUTexture *>(scratch->GpuHandle());
                from.x = sx;
                from.y = sy;
                to.x = 0;
                to.y = 0;
                if(auto *stats = frame_stats::current)
                    stats->gpu.copyBytes += static_cast<unsigned long long>(w) *
                        h * (src.GetFormat() == TVPTextureFormat::Gray ? 1 : 4);
                SDL_CopyGPUTextureToTexture(pass, &from, &to, w, h, 1, false);
                krkr::render_metrics::RecordTextureCopy(
                    static_cast<std::uint64_t>(w) * h *
                    (src.GetFormat() == TVPTextureFormat::Gray ? 1 : 4));
                // 同一通道内继续复制源图集，避免每批再开一个复制通道。
                if(continueCopy)
                    *continueCopy = pass;
                else
                    SDL_EndGPUCopyPass(pass);
            } else {
                if(!self.CopyRect(*scratch, src, sx, sy, w, h, 0, 0, w, h, true,
                                  false, false)) {
                    const std::string &err = self.LastError();
                    lastError = err.empty() ? "snapshot copy failed" : err;
                    return nullptr;
                }
            }
            const long long snapshotBytes = static_cast<long long>(w) *
                static_cast<long long>(h) *
                (src.GetFormat() == TVPTextureFormat::Gray ? 1 : 4);
            krkr::render_metrics::RecordSnapshot(
                static_cast<std::uint64_t>(snapshotBytes));
            // 计数无条件累加；CPU 耗时只在计时开关打开时读取时钟。
            UploadStats &stats = Stats();
            ++stats.snapshots;
            stats.snapshotBytes += snapshotBytes;
            if(w == static_cast<int>(src.GetWidth()) &&
               h == static_cast<int>(src.GetHeight())) {
                ++stats.snapshotFullCount;
                stats.snapshotFullBytes += snapshotBytes;
            }
            if(krkr::render_metrics::MetricsTimingEnabled()) {
                const long long micros =
                    std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now() - started)
                        .count();
                stats.snapshotMicros += micros;
                if(auto *metrics = krkr::render_metrics::current)
                    metrics->timing.snapshotCpuNs += micros * 1000;
            }
            return scratch;
        }
    } // namespace

    bool Device::EncodeAlphaCompute(SDL_GPUCommandBuffer *cmd, Texture &dst,
                                    Texture &src, DstBlendOp op, int opacity,
                                    const BlendRegion &region) {
        auto *sampler = NearestSampler();
        if(!sampler || !EnsureLookupTables())
            return false;
        return EncodeSingleAlpha(
            cmd, alphaCompute, static_cast<SDL_GPUTexture *>(dst.GpuHandle()),
            static_cast<SDL_GPUTexture *>(src.GpuHandle()),
            static_cast<SDL_GPUTexture *>(opacityOnOpacityTable->GpuHandle()),
            static_cast<SDL_GPUTexture *>(negativeMulTable->GpuHandle()),
            sampler,
            { region.x, region.y, region.srcX, region.srcY, region.w, region.h,
              opacity, op == DstBlendOp::AlphaBlendD });
    }

    bool Device::BlendWithDst(Texture &dst, Texture &src, DstBlendOp op,
                              int opacity, uint32_t color, Texture *over,
                              const BlendRegion &region, uint32_t sourceColor,
                              int alphaThreshold) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        // 源纹理可以与目标不同尺寸（局部 blit 的源常常只有一小块），但目标
        // 与"目标操作数"（over 或目标快照）必须同尺寸。
        Texture &dstSource = over ? *over : dst;
        if(dstSource.GetWidth() != dst.GetWidth() ||
           dstSource.GetHeight() != dst.GetHeight()) {
            lastError = "BlendWithDst needs equal sizes";
            return false;
        }
        if(!dst.Upload() || !src.Upload() || !dstSource.Upload()) {
            lastError = "texture upload failed";
            return false;
        }
        const int fullW = dst.GetWidth();
        const int fullH = dst.GetHeight();
        const int drawW = region.w > 0 ? region.w : fullW;
        const int drawH = region.h > 0 ? region.h : fullH;
        if(over == nullptr && dst.GetFormat() == TVPTextureFormat::RGBA &&
           region.x == 0 && region.y == 0 && drawW == fullW && drawH == fullH &&
           !StencilActive() && alphaThreshold < 0) {
            if(Texture *spare = PingPongScratch(fullW, fullH)) {
                auto *cmd = AcquireDraw(static_cast<SDL_GPUDevice *>(device));
                if(!cmd) {
                    lastError =
                        std::string("blend2 acquire failed: ") + SDL_GetError();
                    return false;
                }
                spare->MarkGpuModified();
                if(!Blend2Draw(*spare, dst, &src, BlendOpCode(op), opacity,
                               color, region, sourceColor, alphaThreshold,
                               cmd)) {
                    AbortDraw(cmd);
                    return false;
                }
                if(!FinishDraw(cmd)) {
                    lastError =
                        std::string("blend2 submit failed: ") + SDL_GetError();
                    return false;
                }
                spare->MarkGpuModified();
                std::swap(dst.GpuTexture, spare->GpuTexture);
                std::swap(dst.AlphaStorage, spare->AlphaStorage);
                dst.MarkGpuModified();
                spare->GpuValid = true;
                spare->CpuValid = false;
                ++Stats().pingPongBlends;
                return true;
            }
        }
        if(!StencilActive()) {
            auto *target = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
            const SDL_Rect rect{ region.x, region.y, region.w, region.h };
            const bool eligible = draws.depth && !over &&
                dst.GetFormat() == TVPTextureFormat::RGBA &&
                src.GpuHandle() != target && rect.w > 0 && rect.h > 0 &&
                rect.x >= 0 && rect.y >= 0 && rect.x <= fullW - rect.w &&
                rect.y <= fullH - rect.h &&
                (rect.w != fullW || rect.h != fullH) && !region.flipX &&
                !region.flipY && (!region.srcW || region.srcW == rect.w) &&
                (!region.srcH || region.srcH == rect.h);
            // 只在首行或首列起点预取，RGBA 快照最多 384 KiB。
            // 单批至多 32 笔，首笔面积过小时不值得预取整个目标。
            const auto area = static_cast<int64_t>(fullW) * fullH;
            const bool start = eligible && !rect.x && !rect.y &&
                (rect.w == fullW || rect.h == fullH) && area <= 96 * 1024 &&
                area <= static_cast<int64_t>(rect.w) * rect.h * MaxBatchDraws;
            // 共享范围达到 32 个时只关闭实例与快照，保留命令缓冲。
            bool reuse = eligible && draws.target == target &&
                draws.blendSnapshot && draws.CanAppendRegion(rect);

            auto *cmd = AcquireDraw(static_cast<SDL_GPUDevice *>(device),
                                    reuse ? target : nullptr, reuse);
            if(!cmd) {
                lastError =
                    std::string("blend2 acquire failed: ") + SDL_GetError();
                return false;
            }
            // AcquireDraw 可能因上传或换设备而关掉旧通道。
            reuse = reuse && draws.blendSnapshot;
            const bool shared = reuse || start;
            // 保留可共享快照的批次和不足一个工作组的零碎矩形。
            if(alphaCompute && dst.AlphaStorage && eligible && !shared &&
               (op == DstBlendOp::AlphaBlend ||
                op == DstBlendOp::AlphaBlendD) &&
               opacity >= 0 && opacity <= 255 && !sourceColor &&
               alphaThreshold < 0 &&
               src.GetFormat() == TVPTextureFormat::RGBA &&
               static_cast<int64_t>(rect.w) * rect.h >= 64 &&
               region.srcX >= 0 && region.srcY >= 0 &&
               region.srcX <= static_cast<int>(src.GetWidth()) - rect.w &&
               region.srcY <= static_cast<int>(src.GetHeight()) - rect.h &&
               EncodeAlphaCompute(cmd, dst, src, op, opacity, region)) {
                if(!FinishDraw(cmd)) {
                    lastError = std::string("alpha compute submit failed: ") +
                        SDL_GetError();
                    return false;
                }
                dst.MarkGpuModified();
                return true;
            }
            Texture *dstCopy = reuse
                ? draws.blendSnapshot
                : MakeSnapshot(*this, dstSource, start ? BlendRegion{} : region,
                               lastError, cmd,
                               start ? &draws.instances.copy : nullptr);
            if(!dstCopy ||
               !Blend2Draw(dst, *dstCopy, &src, BlendOpCode(op), opacity, color,
                           region, sourceColor, alphaThreshold, cmd, shared)) {
                FinishInstances();
                AbortDraw(cmd);
                return false;
            }
            if(shared) {
                draws.blendSnapshot = dstCopy;
                draws.written[draws.writtenCount++] = rect;
            }
            if(!FinishDraw(cmd)) {
                lastError =
                    std::string("blend2 submit failed: ") + SDL_GetError();
                return false;
            }
            dst.MarkGpuModified();
            return true;
        }
        // 快照只覆盖绘制矩形；region.w/h 为 0 时是整张。
        Texture *dstCopy = MakeSnapshot(*this, dstSource, region, lastError);
        if(!dstCopy)
            return false;
        return Blend2Draw(dst, *dstCopy, &src, BlendOpCode(op), opacity, color,
                          region, sourceColor, alphaThreshold);
    }

    // t27：SD 混合允许 over/src2 与 dst 纹理尺寸不同——按各自 rect 取源
    // （src1 由 region.srcX/srcY/srcW/srcH 指定，over 由 (overX, overY, w, h)
    // 指定；矩形必须等尺寸，与软件 TransBlt::DoRender 的"w/h 取 src1 尺寸、
    // 读 src1@rc1 与 over@rc2、写 dst@rctar"一致）。over 的那块先快照成与
    // 绘制矩形同尺寸的纹理，再走既有双采样着色器（uDst=快照）。
    bool Device::BlendWithOverRect(Texture &dst, Texture &src, DstBlendOp op,
                                   int opacity, uint32_t color, Texture &over,
                                   int overX, int overY,
                                   const BlendRegion &region,
                                   uint32_t sourceColor, int alphaThreshold) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        // t30 防御性格式检查：SD 混合是 RGBA（32bpp）管线，Gray(R8) 纹理不能
        // 直接进（管理器 TryGpuSdBlend 已在进入设备前按 NotHybrid 分类；这里
        // 兜住任何直接调用方）。
        if(dst.GetFormat() != TVPTextureFormat::RGBA ||
           src.GetFormat() != TVPTextureFormat::RGBA ||
           over.GetFormat() != TVPTextureFormat::RGBA) {
            lastError = "BlendWithOverRect requires RGBA textures";
            return false;
        }
        const int w =
            region.w > 0 ? region.w : static_cast<int>(dst.GetWidth());
        const int h =
            region.h > 0 ? region.h : static_cast<int>(dst.GetHeight());
        const int srcW = region.srcW > 0 ? region.srcW : w;
        const int srcH = region.srcH > 0 ? region.srcH : h;
        if(w <= 0 || h <= 0 || srcW != w || srcH != h || region.x < 0 ||
           region.y < 0 || region.x + w > static_cast<int>(dst.GetWidth()) ||
           region.y + h > static_cast<int>(dst.GetHeight()) ||
           region.srcX < 0 || region.srcY < 0 ||
           region.srcX + srcW > static_cast<int>(src.GetWidth()) ||
           region.srcY + srcH > static_cast<int>(src.GetHeight()) ||
           overX < 0 || overY < 0 ||
           overX + w > static_cast<int>(over.GetWidth()) ||
           overY + h > static_cast<int>(over.GetHeight())) {
            lastError = "BlendWithOverRect region out of bounds";
            return false;
        }
        if(!dst.Upload() || !src.Upload() || !over.Upload()) {
            lastError = "texture upload failed";
            return false;
        }
        BlendRegion overRegion = region;
        overRegion.x = overX;
        overRegion.y = overY;
        overRegion.w = w;
        overRegion.h = h;
        BlendRegion drawRegion = region;
        drawRegion.w = w;
        drawRegion.h = h;
        drawRegion.srcW = srcW;
        drawRegion.srcH = srcH;
        drawRegion.flipX = false;
        drawRegion.flipY = false;
        if(!StencilActive()) {
            auto *cmd = AcquireDraw(static_cast<SDL_GPUDevice *>(device));
            if(!cmd) {
                lastError =
                    std::string("blend2 acquire failed: ") + SDL_GetError();
                return false;
            }
            Texture *overCopy =
                MakeSnapshot(*this, over, overRegion, lastError, cmd);
            if(!overCopy) {
                AbortDraw(cmd);
                return false;
            }
            if(!Blend2Draw(dst, *overCopy, &src, BlendOpCode(op), opacity,
                           color, drawRegion, sourceColor, alphaThreshold,
                           cmd)) {
                AbortDraw(cmd);
                return false;
            }
            if(!FinishDraw(cmd)) {
                lastError =
                    std::string("blend2 submit failed: ") + SDL_GetError();
                return false;
            }
            dst.MarkGpuModified();
            return true;
        }
        Texture *overCopy = MakeSnapshot(*this, over, overRegion, lastError);
        if(!overCopy)
            return false;
        return Blend2Draw(dst, *overCopy, &src, BlendOpCode(op), opacity, color,
                          drawRegion, sourceColor, alphaThreshold);
    }

    bool Device::FillWithDstBlend(Texture &dst, int x, int y, int w, int h,
                                  DstBlendOp op, uint32_t color, int opacity) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(w <= 0 || h <= 0 || x < 0 || y < 0 ||
           x + w > static_cast<int>(dst.GetWidth()) ||
           y + h > static_cast<int>(dst.GetHeight())) {
            lastError = "FillWithDstBlend out of bounds";
            return false;
        }
        if(!dst.Upload()) {
            lastError = "texture upload failed";
            return false;
        }
        BlendRegion region;
        region.x = x;
        region.y = y;
        region.w = w;
        region.h = h;
        // 纯色算子不采样源纹理；uSrc 绑的是这张区域快照，源原点按快照自身算。
        region.srcX = 0;
        region.srcY = 0;
        if(dst.GetFormat() == TVPTextureFormat::RGBA && x == 0 && y == 0 &&
           w == static_cast<int>(dst.GetWidth()) &&
           h == static_cast<int>(dst.GetHeight()) && !StencilActive()) {
            if(Texture *spare = PingPongScratch(w, h)) {
                auto *cmd = AcquireDraw(static_cast<SDL_GPUDevice *>(device));
                if(!cmd) {
                    lastError =
                        std::string("blend2 acquire failed: ") + SDL_GetError();
                    return false;
                }
                spare->MarkGpuModified();
                if(!Blend2Draw(*spare, dst, nullptr, BlendOpCode(op), opacity,
                               color, region, 0, -1, cmd)) {
                    AbortDraw(cmd);
                    return false;
                }
                if(!FinishDraw(cmd)) {
                    lastError =
                        std::string("blend2 submit failed: ") + SDL_GetError();
                    return false;
                }
                spare->MarkGpuModified();
                std::swap(dst.GpuTexture, spare->GpuTexture);
                std::swap(dst.AlphaStorage, spare->AlphaStorage);
                dst.MarkGpuModified();
                spare->GpuValid = true;
                spare->CpuValid = false;
                ++Stats().pingPongBlends;
                return true;
            }
        }
        if(!StencilActive()) {
            auto *cmd = AcquireDraw(static_cast<SDL_GPUDevice *>(device));
            if(!cmd) {
                lastError =
                    std::string("blend2 acquire failed: ") + SDL_GetError();
                return false;
            }
            Texture *dstCopy = MakeSnapshot(*this, dst, region, lastError, cmd);
            if(!dstCopy) {
                AbortDraw(cmd);
                return false;
            }
            if(!Blend2Draw(dst, *dstCopy, nullptr, BlendOpCode(op), opacity,
                           color, region, 0, -1, cmd)) {
                AbortDraw(cmd);
                return false;
            }
            if(!FinishDraw(cmd)) {
                lastError =
                    std::string("blend2 submit failed: ") + SDL_GetError();
                return false;
            }
            dst.MarkGpuModified();
            return true;
        }
        Texture *dstCopy = MakeSnapshot(*this, dst, region, lastError);
        if(!dstCopy)
            return false;
        return Blend2Draw(dst, *dstCopy, nullptr, BlendOpCode(op), opacity,
                          color, region);
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    static SDL_FColor UnpackClearColor(uint32_t rgba) {
        return { (rgba & 255u) / 255.f, ((rgba >> 8) & 255u) / 255.f,
                 ((rgba >> 16) & 255u) / 255.f, (rgba >> 24) / 255.f };
    }

    bool Device::FillRect(Texture &dst, int x, int y, int w, int h,
                          uint32_t rgba, bool writeAlpha, int blendAlpha) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(w <= 0 || h <= 0 || x < 0 || y < 0 ||
           x + w > static_cast<int>(dst.GetWidth()) ||
           y + h > static_cast<int>(dst.GetHeight())) {
            lastError = "FillRect out of bounds";
            return false;
        }
        // t19：Gray（8bpp 覆盖率）位图也要能填充：目标是 R8_UNORM，着色器
        // 仍输出 float4，渲染目标只取 r 通道（调用方把 0xII 放在低字节）。
        const bool grayTarget = dst.GetFormat() == TVPTextureFormat::Gray;
        // 整幅 RGBA 覆写直接使用 render pass 的清屏值。模板测试开启时
        // 必须保留原来的绘制路径，避免写到遮罩之外。
        if(writeAlpha && blendAlpha == 0 && !StencilActive() && !x && !y &&
           w == static_cast<int>(dst.GetWidth()) &&
           h == static_cast<int>(dst.GetHeight()) &&
           dst.GetFormat() == TVPTextureFormat::RGBA) {
            if(!dst.EnsureAllocated())
                return false;
            auto *cmd = AcquireDraw(static_cast<SDL_GPUDevice *>(device));
            if(!cmd)
                return false;
            SDL_GPUColorTargetInfo target{};
            target.texture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
            target.load_op = SDL_GPU_LOADOP_CLEAR;
            target.store_op = SDL_GPU_STOREOP_STORE;
            target.clear_color = UnpackClearColor(rgba);
            BeginDrawPass(cmd, target);
            if(!FinishDraw(cmd))
                return false;
            dst.MarkGpuModified();
            return true;
        }
        if(!dst.Upload()) {
            lastError = "texture upload failed";
            return false;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);

        const bool blending = !grayTarget && blendAlpha > 0 && blendAlpha < 255;
        auto &cached = fillPipelines[grayTarget][blending][writeAlpha];
        const bool stencilOn = StencilActive() && stencilCompare;
        auto *pipeline = stencilOn ? nullptr : cached;
        if(!pipeline) {
            SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                             VertexBlob(), 0, lastError);
            const ShaderBlob fsBlob = FillFragmentBlob();
            SDL_GPUShaderCreateInfo fsInfo{};
            fsInfo.code_size = fsBlob.size;
            fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
            fsInfo.entrypoint = fsBlob.entrypoint;
            fsInfo.format = fsBlob.format;
            fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
            fsInfo.num_uniform_buffers = 1;
            SDL_GPUShader *fs = SDL_CreateGPUShader(dev, &fsInfo);
            if(!vs || !fs) {
                if(vs)
                    SDL_ReleaseGPUShader(dev, vs);
                if(fs)
                    SDL_ReleaseGPUShader(dev, fs);
                return false;
            }

            SDL_GPUGraphicsPipelineCreateInfo pipe{};
            pipe.vertex_shader = vs;
            pipe.fragment_shader = fs;
            pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            pipe.rasterizer_state.front_face =
                SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
            SDL_GPUColorTargetDescription color{};
            color.format = grayTarget ? SDL_GPU_TEXTUREFORMAT_R8_UNORM
                                      : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            // R8 目标没有可混合的 alpha/RGB 通道：清屏与混合都不适用。
            color.blend_state.enable_blend = blending;
            if(blending) {
                // ConstAlphaBlend：dst.rgb = dst.rgb*(1-a) + color.rgb*a
                color.blend_state.src_color_blendfactor =
                    SDL_GPU_BLENDFACTOR_SRC_ALPHA;
                color.blend_state.dst_color_blendfactor =
                    SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                color.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            }
            // 只写 RGB 时保留目标 alpha（Gray 目标不做写掩码）。
            color.blend_state.enable_color_write_mask =
                !grayTarget && !writeAlpha;
            color.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R |
                SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;
            pipe.target_info.color_target_descriptions = &color;
            pipe.target_info.num_color_targets = 1;
            // G7b：模板激活时把当前状态写进管线（不激活时完全不动
            // pipe，与旧行为 逐位相同）。
            ApplyStencilState(pipe);

            pipeline = CreateGraphicsPipelineMeasured(dev, &pipe);
            SDL_ReleaseGPUShader(dev, vs);
            SDL_ReleaseGPUShader(dev, fs);
            if(!pipeline) {
                std::fprintf(stderr, "[diag] fill pipeline FAILED: %s\n",
                             SDL_GetError());
                lastError =
                    std::string("pipeline(fill) failed: ") + SDL_GetError();
                return false;
            }

            if(!stencilOn) {
                cached = pipeline;
                ++Transfers().pipelineBuilds;
            }
        } else {
            ++Transfers().pipelineHits;
        }
        auto *targetTexture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        SDL_GPUCommandBuffer *cmd =
            AcquireDraw(dev, stencilOn ? nullptr : targetTexture);
        if(!cmd) {
            if(stencilOn)
                SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }
        // TVPFillARGB 直接写入 32 位值，含 alpha，所以这里按 RGBA8 顺序解开；
        // 混合模式下 alpha 改取 blendAlpha。
        const float alphaValue = blending
            ? static_cast<float>(blendAlpha) / 255.0f
            : static_cast<float>((rgba >> 24) & 0xff) / 255.0f;
        const float packed[4] = {
            static_cast<float>(rgba & 0xff) / 255.0f,
            static_cast<float>((rgba >> 8) & 0xff) / 255.0f,
            static_cast<float>((rgba >> 16) & 0xff) / 255.0f, alphaValue
        };
        SDL_PushGPUFragmentUniformData(cmd, 0, packed, sizeof(packed));

        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = targetTexture;
        targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        auto *pass = stencilOn ? BeginColorPass(cmd, targetInfo, true)
                               : BeginDrawPass(cmd, targetInfo);
        SDL_GPUViewport viewport{ static_cast<float>(x),
                                  static_cast<float>(y),
                                  static_cast<float>(w),
                                  static_cast<float>(h),
                                  0.0f,
                                  1.0f };
        SDL_SetGPUViewport(pass, &viewport);
        SDL_Rect scissor{ x, y, w, h };
        SDL_SetGPUScissor(pass, &scissor);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        // 参考值必须在绑定管线之后、绘制之前设置（SDL_GPU 的状态机按这个顺序
        // 把 vkCmdSetStencilReference 记进指令流）。
        if(stencilOn)
            SDL_SetGPUStencilReference(pass,
                                       static_cast<Uint8>(CurrentStencilRef()));
        frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);

        if(stencilOn)
            SDL_EndGPURenderPass(pass);

        const bool submitted = FinishDraw(cmd);
        if(!submitted)
            lastError = std::string("fill submit failed: ") + SDL_GetError();
        if(stencilOn)
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    bool Device::BlendAlphaD(Texture &dst, Texture &src, int opacity,
                             const BlendRegion &region) {
        // 软件侧 dest_alpha_op / dest_alpha_translucent_op 是单趟：用
        // sopa = 255*bt/(at+bt-at*bt) 混合 RGB，同时把目标 alpha 更新成
        // 255-(255-at)(255-bt)/255。bt 在 opa<255 时先乘成 (srcA*opa)>>8。
        // 两趟绘制＋固定管线混合表达不了这个，改为一次整数运算写完。
        return BlendWithDst(dst, src, DstBlendOp::AlphaBlendD, opacity, 0,
                            nullptr, region);
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    Texture *Device::SnapshotScratch(int w, int h, TVPTextureFormat::e format) {
        if(format == TVPTextureFormat::Gray) {
            if(!snapshotScratchGray || snapshotScratchGrayWidth < w ||
               snapshotScratchGrayHeight < h) {
                NoteSnapshotAllocation();
                snapshotScratchGray = std::make_unique<Texture>(
                    *this, w, h, nullptr, w, true, TVPTextureFormat::Gray);
                snapshotScratchGrayWidth = w;
                snapshotScratchGrayHeight = h;
            }
            snapshotScratchGrayUsed = scratchEpoch;
            return snapshotScratchGray.get();
        }
        if(!snapshotScratch || snapshotScratchWidth < w ||
           snapshotScratchHeight < h) {
            NoteSnapshotAllocation();
            snapshotScratch =
                std::make_unique<Texture>(*this, w, h, nullptr, w * 4, true);
            snapshotScratchWidth = w;
            snapshotScratchHeight = h;
        }
        snapshotScratchUsed = scratchEpoch;
        return snapshotScratch.get();
    }

    Texture *Device::PingPongScratch(int w, int h) {
        constexpr size_t kMaxPingPongScratch = 4;
        for(size_t i = 0; i < pingPongScratch.size(); ++i) {
            auto &entry = pingPongScratch[i];
            if(entry.width != w || entry.height != h)
                continue;
            if(i + 1 != pingPongScratch.size()) {
                auto selected = std::move(entry);
                pingPongScratch.erase(pingPongScratch.begin() +
                                      static_cast<std::ptrdiff_t>(i));
                pingPongScratch.push_back(std::move(selected));
            }
            pingPongScratch.back().lastUsed = scratchEpoch;
            return pingPongScratch.back().texture.get();
        }
        if(pingPongScratch.size() >= kMaxPingPongScratch)
            pingPongScratch.erase(pingPongScratch.begin());
        auto texture =
            std::make_unique<Texture>(*this, w, h, nullptr, w * 4, true);
        if(!texture->EnsureAllocated())
            return nullptr;
        Texture *raw = texture.get();
        pingPongScratch.push_back(
            PingPongScratchEntry{ w, h, std::move(texture), scratchEpoch });
        return raw;
    }

    bool MakeBlendRegion(const tTVPRect &rctar, const tTVPRect &rcsrc,
                         BlendRegion &region, bool allowScale, bool allowFlip) {
        if(rcsrc.right == rcsrc.left || rcsrc.bottom == rcsrc.top)
            return false;
        if(rctar.right <= rctar.left || rctar.bottom <= rctar.top)
            return false;
        const int dw = rctar.right - rctar.left;
        const int dh = rctar.bottom - rctar.top;
        const int sw = std::abs(rcsrc.right - rcsrc.left);
        const int sh = std::abs(rcsrc.bottom - rcsrc.top);
        if((sw != dw || sh != dh) && !allowScale)
            return false; // 缩放交给软件：只有最近邻与 GPU 采样器一致
        const bool flipX = rcsrc.right < rcsrc.left;
        const bool flipY = rcsrc.bottom < rcsrc.top;
        if((flipX || flipY) && !allowFlip)
            return false;
        region.x = rctar.left;
        region.y = rctar.top;
        region.w = dw;
        region.h = dh;
        region.srcX = std::min(rcsrc.left, rcsrc.right);
        region.srcY = std::min(rcsrc.top, rcsrc.bottom);
        region.srcW = sw;
        region.srcH = sh;
        region.flipX = flipX;
        region.flipY = flipY;
        return true;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    Texture *Device::ResampleScratch(int w, int h) {
        // 与快照池同样的"只增不减"复用；两者必须是不同的纹理，同一趟绘制里
        // 混合算子会用快照池装目标副本，共用会把重采样结果覆盖掉。
        if(!resampleScratch || resampleScratchWidth < w ||
           resampleScratchHeight < h) {
            resampleScratch =
                std::make_unique<Texture>(*this, w, h, nullptr, w * 4, true);
            resampleScratchWidth = w;
            resampleScratchHeight = h;
        }
        resampleScratchUsed = scratchEpoch;
        return resampleScratch.get();
    }

    void *Device::AreaScratchHandle(int w, int h) {
        if(!Valid() || w <= 0 || h <= 0)
            return nullptr;
        if(areaScratch && areaScratchWidth >= w && areaScratchHeight >= h) {
            areaScratchUsed = scratchEpoch;
            return areaScratch;
        }

        // 动画会逐帧增大目标宽度。仅扩张不足的轴，另一轴保留容量。
        // 宽条与高条交替时限制新分配面积，避免把两个极值拼成巨型纹理。
        auto grow = [](int capacity, int required) {
            if(capacity >= required)
                return capacity;
            const auto padded = static_cast<long long>(capacity) * 9 / 8;
            return padded > INT_MAX
                ? required
                : std::max(required, static_cast<int>(padded));
        };
        int width = grow(areaScratchWidth, w);
        int height = grow(areaScratchHeight, h);
        if(1LL * width * height > 2LL * w * h) {
            width = w;
            height = h;
        }

        // 水平趟保留浮点精度，垂直趟只采样本次写入的 dw × sh。
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
        info.usage =
            SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        info.width = static_cast<Uint32>(width);
        info.height = static_cast<Uint32>(height);
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        info.sample_count = SDL_GPU_SAMPLECOUNT_1;
        auto *fresh = SDL_CreateGPUTexture(dev, &info);
        // 预留容量可能超过设备尺寸或内存限制，按实际需求再试一次。
        if(!fresh && (width != w || height != h)) {
            info.width = static_cast<Uint32>(w);
            info.height = static_cast<Uint32>(h);
            fresh = SDL_CreateGPUTexture(dev, &info);
        }
        if(!fresh) {
            lastError =
                std::string("area scratch texture failed: ") + SDL_GetError();
            return nullptr;
        }

        // ResampleArea 在返回前已提交两趟命令。SDL 在在途引用结束后
        // 才销毁旧纹理，无需等待整个设备空闲。分配失败则保留旧缓存。
        if(areaScratch) {
            krkr::render_metrics::AdjustRawTextureBytes(
                -RawScratchBytes(areaScratchWidth, areaScratchHeight, 16));
            SDL_ReleaseGPUTexture(dev,
                                  static_cast<SDL_GPUTexture *>(areaScratch));
        }
        areaScratch = fresh;
        areaScratchWidth = static_cast<int>(info.width);
        areaScratchHeight = static_cast<int>(info.height);
        krkr::render_metrics::AdjustRawTextureBytes(
            RawScratchBytes(areaScratchWidth, areaScratchHeight, 16));
        if(auto *stats = frame_stats::current) {
            ++stats->gpu.areaAllocs;
            stats->gpu.areaAllocBytes += 16ULL * info.width * info.height;
        }
        areaScratchUsed = scratchEpoch;
        return areaScratch;
    }

    namespace {
        // 权重/偏移表的纹理格式。系数是 Q11 定点整数（cubic 的权重可为负），
        // 偏移是像素下标，两者都落在 32 位浮点可精确表示的整数范围内，因此
        // RGBA32F 只是搬运格式，取样器用 NEAREST 就不需要 filterable 支持。
        constexpr SDL_GPUTextureFormat kWeightFormat =
            SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
        // 4 行：0 = X 权重、1 = X 偏移、2 = Y 权重、3 = Y 偏移
        // （kWeightRows 在文件顶部定义，供记账与表布局共用）。

        // 把一维滤波表写进表数组的一行。offsets 为真时写偏移，否则写权重。
        // 偏移在这里按源尺寸钳制（软件在取样时钳制，等价）；Linear 的后两个
        // 抽头权重为 0，偏移留着也不会被读到。
        // 软件 ImageOps.cpp:resizeNearest 的最近邻映射（逐字复刻它的 double
        // 算式，不能换成整数比值：注释里明确 6->34 时输出 17 采样源 2 而不是
        // 整数比值的 3）：
        //   inverse = 1.0 / (to / from)
        //   index   = min(int(x * inverse), from - 1)
        krkr::imageops::AxisFilter MakeNearestAxisFilter(int from, int to) {
            krkr::imageops::AxisFilter filter;
            filter.taps.resize(static_cast<std::size_t>(to));
            const double inverse = 1.0 / (static_cast<double>(to) / from);
            const int last = std::max(from - 1, 0);
            for(int x = 0; x < to; ++x) {
                const int idx = std::min(static_cast<int>(x * inverse), last);
                filter.taps[x][0] = { idx, 2048 };
                filter.taps[x][1] = { idx, 0 };
                filter.taps[x][2] = { idx, 0 };
                filter.taps[x][3] = { idx, 0 };
            }
            return filter;
        }

        void WriteAxisRow(std::vector<float> &table, int width, int row,
                          const krkr::imageops::AxisFilter &filter, int from,
                          bool offsets) {
            const int last = std::max(from - 1, 0);
            for(std::size_t i = 0; i < filter.taps.size(); ++i) {
                const std::size_t base =
                    (static_cast<std::size_t>(row) * width + i) * 4;
                for(int k = 0; k < 4; ++k) {
                    const auto &tap = filter.taps[i][k];
                    table[base + k] = static_cast<float>(
                        offsets ? std::clamp(tap.offset, 0, last) : tap.weight);
                }
            }
        }

        // 上传权重表：纹理按宽度只增不减复用（宽 = max(dw,dh)，高固定 4）。
        bool UploadWeightTable(SDL_GPUDevice *dev,
                               const std::vector<float> &table, int width,
                               void *&texture, int &textureWidth,
                               std::string &lastError) {
            if(width <= 0 ||
               table.size() <
                   static_cast<std::size_t>(width) * kWeightRows * 4) {
                lastError = "invalid weight table";
                return false;
            }
            if(!texture || textureWidth < width) {
                if(texture) {
                    krkr::render_metrics::AdjustRawTextureBytes(
                        -RawScratchBytes(textureWidth, kWeightRows, 16));
                    SDL_ReleaseGPUTexture(
                        dev, static_cast<SDL_GPUTexture *>(texture));
                    texture = nullptr;
                    textureWidth = 0;
                }
                SDL_GPUTextureCreateInfo info{};
                info.type = SDL_GPU_TEXTURETYPE_2D;
                info.format = kWeightFormat;
                info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
                info.width = static_cast<Uint32>(width);
                info.height = static_cast<Uint32>(kWeightRows);
                info.layer_count_or_depth = 1;
                info.num_levels = 1;
                info.sample_count = SDL_GPU_SAMPLECOUNT_1;
                texture = SDL_CreateGPUTexture(dev, &info);
                if(!texture) {
                    lastError =
                        std::string("resample weight texture failed: ") +
                        SDL_GetError();
                    return false;
                }
                krkr::render_metrics::AdjustRawTextureBytes(
                    RawScratchBytes(width, kWeightRows, 16));
                textureWidth = width;
            }
            SDL_GPUTransferBufferCreateInfo bi{};
            bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
            bi.size = static_cast<Uint32>(table.size() * sizeof(float));
            SDL_GPUTransferBuffer *buffer =
                SDL_CreateGPUTransferBuffer(dev, &bi);
            if(!buffer) {
                lastError = std::string("weight transfer buffer failed: ") +
                    SDL_GetError();
                return false;
            }
            void *mapped = SDL_MapGPUTransferBuffer(dev, buffer, false);
            if(!mapped) {
                SDL_ReleaseGPUTransferBuffer(dev, buffer);
                lastError = std::string("weight map failed: ") + SDL_GetError();
                return false;
            }
            std::memcpy(mapped, table.data(), table.size() * sizeof(float));
            SDL_UnmapGPUTransferBuffer(dev, buffer);
            SDL_GPUCommandBuffer *cmd =
                frame_stats::AcquireGPUCommandBuffer(dev);
            if(!cmd) {
                SDL_ReleaseGPUTransferBuffer(dev, buffer);
                lastError = std::string("weight upload submit failed: ") +
                    SDL_GetError();
                return false;
            }
            SDL_GPUTextureTransferInfo source{};
            source.transfer_buffer = buffer;
            source.pixels_per_row = static_cast<Uint32>(width);
            source.rows_per_layer = static_cast<Uint32>(kWeightRows);
            SDL_GPUTextureRegion region{};
            region.texture = static_cast<SDL_GPUTexture *>(texture);
            region.w = static_cast<Uint32>(width);
            region.h = static_cast<Uint32>(kWeightRows);
            region.d = 1;
            SDL_GPUCopyPass *copy = frame_stats::BeginGPUCopyPass(cmd);
            if(auto *stats = frame_stats::current)
                stats->gpu.uploadBytes += bi.size;
            SDL_UploadToGPUTexture(copy, &source, &region, false);
            krkr::render_metrics::RecordUpload(
                krkr::render_metrics::TransferKind::Texture,
                static_cast<std::uint64_t>(table.size()) * sizeof(float));
            SDL_EndGPUCopyPass(copy);
            const bool ok = SubmitWithPendingUploads(
                cmd, krkr::render_metrics::SubmitReason::Upload);
            SDL_ReleaseGPUTransferBuffer(dev, buffer);
            if(!ok) {
                lastError =
                    std::string("weight upload failed: ") + SDL_GetError();
                return false;
            }
            return true;
        }
        // ---- Area（stFastLinear）缩放的抽头表 --------------------------
        //
        // 软件 resizeArea（cpp/core/imageops/ImageOps_native.cpp）有两条数值
        // 路径：
        //   1) 整数倍缩小（sw%dw==0 && sh%dh==0）：逐块整数累加，2x2 特例是
        //      (sum+2)>>2，其余是 rounded(float(sum) * 1/(sx*sy))；
        //   2) 其它（两个方向都不放大）：areaAxis 的变长权重，逐行做 Σx 后乘
        //      行权重再 Σy，最后 rounded()（四舍六入五取偶）。
        // areaAxis 在那边是匿名 namespace 里的函数，不能直接调用；这里按原
        // 算式逐行复刻（double 运算、最后 cast 成 float），单测用
        // krkr::imageops::Resize(Interpolation::Area) 当 oracle 逐字节兜底。
        struct AreaTap {
            int source;
            float weight;
        };
        using AreaAxisTable = std::vector<std::vector<AreaTap>>;

        AreaAxisTable BuildAreaAxis(int from, int to) {
            AreaAxisTable result(static_cast<std::size_t>(to));
            const double scale = 1. / (double(to) / from);
            for(int i = 0; i < to; ++i) {
                const double begin = i * scale, end = begin + scale,
                             cell = std::min(scale, from - begin);
                int first = static_cast<int>(std::ceil(begin)),
                    last = static_cast<int>(std::floor(end));
                last = std::min(last, from - 1);
                first = std::min(first, last);
                if(first - begin > 1e-3)
                    result[i].push_back(
                        { first - 1,
                          static_cast<float>((first - begin) / cell) });
                for(int j = first; j < last; ++j)
                    result[i].push_back({ j, static_cast<float>(1. / cell) });
                if(end - last > 1e-3)
                    result[i].push_back(
                        { last,
                          static_cast<float>(
                              std::min({ end - last, 1., cell }) / cell) });
            }
            return result;
        }

        // 抽头表排成 [抽头][目标列] 的 RGBA32F：R = 源下标、G = 权重。缺的
        // 抽头补 (0, 0.0f)——加 0 不改变浮点和，所以长度不必进表。
        void FillAreaWeightTable(const AreaAxisTable &axis, int count,
                                 std::vector<float> &table, int &width,
                                 int &height) {
            height = 1;
            for(const auto &list : axis)
                if(static_cast<int>(list.size()) > height)
                    height = static_cast<int>(list.size());
            width = count;
            table.assign(static_cast<std::size_t>(width) * height * 4, 0.0f);
            for(int i = 0; i < count; ++i)
                for(std::size_t t = 0; t < axis[i].size(); ++t) {
                    const std::size_t base =
                        (t * static_cast<std::size_t>(width) + i) * 4;
                    table[base] = static_cast<float>(axis[i][t].source);
                    table[base + 1] = axis[i][t].weight;
                }
        }

        // 整数倍缩小：把"块"表达成权重 1 的抽头表（下标 = i*kernel + t，与
        // 软件 resizeArea 的块布局一致），两趟都只做加法——浮点在这里只是
        // 搬运精确整数（≤ 255*kl*kh < 2^24）。
        void FillBlockWeightTable(int count, int kernel,
                                  std::vector<float> &table, int &width,
                                  int &height) {
            width = count;
            height = kernel;
            table.assign(static_cast<std::size_t>(width) * height * 4, 0.0f);
            for(int t = 0; t < kernel; ++t)
                for(int i = 0; i < count; ++i) {
                    const std::size_t base =
                        (static_cast<std::size_t>(t) * width + i) * 4;
                    table[base] = static_cast<float>(i * kernel + t);
                    table[base + 1] = 1.0f;
                }
        }

        // 软件 ImageOps_native.cpp 的 rounded()：四舍六入五取偶（输入是 float
        // 乘出来的 Q11 系数，先升成 double 再定平局）。
        int RoundTieEven(float v) {
            const double d = static_cast<double>(v);
            const double lo = std::floor(d);
            const int base = static_cast<int>(lo);
            const double frac = d - lo;
            return base + (frac > .5 || (frac == .5 && (base & 1)));
        }

        // Area 放大：软件 Resize(Area) 在有方向放大时走 ResizeFiltered 的
        // Linear 分支（FilterAxis），与 Resize(Linear) 的 resizeLinear /
        // LinearPlan 不是一套系数，必须单独复刻：
        //   origin = floor(i * scale)，t = ((i+1) - (origin+1) * inv)
        //   的小数部分， 水平方向 origin 越界时把 t 归零；系数是
        //   Q11（2048）定点。
        // 整数倍放大时 t 恰好是 0，权重退化成 (2048, 0)——软件行为如此
        // （stretch-matrix 里 up-2x 的 area 列与 nearest 列逐像素相同）。
        krkr::imageops::AxisFilter MakeAreaUpscaleAxis(int from, int to,
                                                       bool vertical) {
            krkr::imageops::AxisFilter filter;
            filter.taps.resize(static_cast<std::size_t>(to));
            const double scale = 1. / (double(to) / from);
            const double inv = double(to) / from;
            for(int i = 0; i < to; ++i) {
                int origin = static_cast<int>(std::floor(i * scale));
                float t = static_cast<float>((i + 1) - (origin + 1) * inv);
                t = t <= 0 ? 0.f : t - std::floor(t);
                if(!vertical && (origin < 0 || origin >= from - 1)) {
                    origin = std::clamp(origin, 0, from - 1);
                    t = 0;
                }
                const float w[2] = { 1.f - t, t };
                filter.taps[i][0] = { origin, RoundTieEven(w[0] * 2048.f) };
                filter.taps[i][1] = { origin + 1, RoundTieEven(w[1] * 2048.f) };
                filter.taps[i][2] = { origin + 1, 0 };
                filter.taps[i][3] = { origin + 1, 0 };
            }
            return filter;
        }

        // 上传一张 RGBA32F 抽头表：尺寸不变就复用纹理（只重传内容）。
        bool UploadAreaWeightTable(SDL_GPUDevice *dev,
                                   const std::vector<float> &table, int width,
                                   int height, SDL_GPUTexture *&texture,
                                   std::string &lastError) {
            if(width <= 0 || height <= 0 ||
               table.size() != static_cast<std::size_t>(width) * height * 4) {
                lastError = "invalid area weight table";
                return false;
            }
            SDL_GPUTextureCreateInfo info{};
            info.type = SDL_GPU_TEXTURETYPE_2D;
            info.format = kWeightFormat;
            info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
            info.width = static_cast<Uint32>(width);
            info.height = static_cast<Uint32>(height);
            info.layer_count_or_depth = 1;
            info.num_levels = 1;
            info.sample_count = SDL_GPU_SAMPLECOUNT_1;
            texture = SDL_CreateGPUTexture(dev, &info);
            if(!texture) {
                lastError = std::string("area weight texture failed: ") +
                    SDL_GetError();
                return false;
            }
            SDL_GPUTransferBufferCreateInfo bi{};
            bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
            bi.size = static_cast<Uint32>(table.size() * sizeof(float));
            SDL_GPUTransferBuffer *buffer =
                SDL_CreateGPUTransferBuffer(dev, &bi);
            if(!buffer) {
                lastError =
                    std::string("area weight transfer buffer failed: ") +
                    SDL_GetError();
                return false;
            }
            void *mapped = SDL_MapGPUTransferBuffer(dev, buffer, false);
            if(!mapped) {
                SDL_ReleaseGPUTransferBuffer(dev, buffer);
                lastError =
                    std::string("area weight map failed: ") + SDL_GetError();
                return false;
            }
            std::memcpy(mapped, table.data(), table.size() * sizeof(float));
            SDL_UnmapGPUTransferBuffer(dev, buffer);
            SDL_GPUCommandBuffer *cmd =
                frame_stats::AcquireGPUCommandBuffer(dev);
            if(!cmd) {
                SDL_ReleaseGPUTransferBuffer(dev, buffer);
                lastError = std::string("area weight upload submit failed: ") +
                    SDL_GetError();
                return false;
            }
            SDL_GPUTextureTransferInfo source{};
            source.transfer_buffer = buffer;
            source.pixels_per_row = static_cast<Uint32>(width);
            source.rows_per_layer = static_cast<Uint32>(height);
            SDL_GPUTextureRegion region{};
            region.texture = static_cast<SDL_GPUTexture *>(texture);
            region.w = static_cast<Uint32>(width);
            region.h = static_cast<Uint32>(height);
            region.d = 1;
            SDL_GPUCopyPass *copy = frame_stats::BeginGPUCopyPass(cmd);
            if(auto *stats = frame_stats::current)
                stats->gpu.uploadBytes += bi.size;
            SDL_UploadToGPUTexture(copy, &source, &region, false);
            krkr::render_metrics::RecordUpload(
                krkr::render_metrics::TransferKind::Texture,
                static_cast<std::uint64_t>(table.size()) * sizeof(float));
            SDL_EndGPUCopyPass(copy);
            const bool ok = SubmitWithPendingUploads(
                cmd, krkr::render_metrics::SubmitReason::Upload);
            SDL_ReleaseGPUTransferBuffer(dev, buffer);
            if(!ok) {
                lastError =
                    std::string("area weight upload failed: ") + SDL_GetError();
                return false;
            }
            return true;
        }
    } // namespace

    Device::AreaWeight *Device::GetAreaWeight(AreaCache &cache, int source,
                                              int target, bool integer) {
        // BuildAreaAxis 的坐标相对源矩形。原点由 shader 单独接收。
        for(auto &entry : cache.entries) {
            if(entry.texture && entry.source == source &&
               entry.target == target && entry.integer == integer) {
                ++Transfers().areaHits;
                return &entry;
            }
        }
        ++Transfers().areaMisses;
        std::vector<float> table;
        int width = 0, taps = 0;
        if(integer)
            FillBlockWeightTable(target, source / target, table, width, taps);
        else
            FillAreaWeightTable(BuildAreaAxis(source, target), target, table,
                                width, taps);
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        SDL_GPUTexture *texture = nullptr;
        if(!UploadAreaWeightTable(dev, table, width, taps, texture,
                                  lastError)) {
            if(texture)
                SDL_ReleaseGPUTexture(dev, texture);
            return nullptr;
        }
        // 只发布上传成功的不可变纹理。SDL 延迟销毁在途资源，无需等整个设备。
        auto &slot = cache.entries[cache.next];
        cache.next = (cache.next + 1) % cache.entries.size();
        if(slot.texture) {
            krkr::render_metrics::AdjustRawTextureBytes(
                -RawScratchBytes(slot.width, slot.taps, 16));
            SDL_ReleaseGPUTexture(dev, slot.texture);
        }
        slot = { texture, source, target, taps, integer, width };
        krkr::render_metrics::AdjustRawTextureBytes(
            RawScratchBytes(width, taps, 16));
        return &slot;
    }

    bool Device::ResampleWeighted(Texture &dst, Texture &src, int sx, int sy,
                                  int sw, int sh, int dw, int dh,
                                  ResampleMode mode) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(src.GetFormat() != TVPTextureFormat::RGBA ||
           dst.GetFormat() != TVPTextureFormat::RGBA) {
            lastError = "resample needs RGBA textures";
            return false;
        }
        if(sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) {
            lastError = "resample needs positive rect sizes";
            return false;
        }
        if(sx < 0 || sy < 0 || sx + sw > static_cast<int>(src.GetWidth()) ||
           sy + sh > static_cast<int>(src.GetHeight()) ||
           dw > static_cast<int>(dst.GetWidth()) ||
           dh > static_cast<int>(dst.GetHeight())) {
            lastError = "resample rect out of bounds";
            return false;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        // 权重表只由源/目标尺寸与模式决定。尺寸不变时跳过 CPU 系数生成与
        // 整表重传，避免逐帧重复创建暂存缓冲和独立提交。
        const int modeKey = static_cast<int>(mode);
        if(!resampleWeights || resampleWeightSw != sw ||
           resampleWeightSh != sh || resampleWeightDw != dw ||
           resampleWeightDh != dh || resampleWeightMode != modeKey) {
            // 系数生成与软件 krkr::imageops::Resize
            // 是同一份实现（MakeAxisFilter）。vertical 只影响 Linear
            // 的边界处理：水平按 OpenCV 的 xmin/xmax 钳制，
            // 垂直保留可为负的外推行号（行下标由 WriteAxisRow 钳制）。
            const auto interpolation = mode == ResampleMode::Cubic
                ? krkr::imageops::Interpolation::Cubic
                : krkr::imageops::Interpolation::Linear;
            // Area 放大用软件 ResizeFiltered 的 FilterAxis 系数；Linear/Cubic
            // 用 与 Resize(Linear)/Resize(Cubic) 共用的 MakeAxisFilter。
            const krkr::imageops::AxisFilter filterX =
                mode == ResampleMode::Nearest
                ? MakeNearestAxisFilter(sw, dw)
                : (mode == ResampleMode::AreaUpscale
                       ? MakeAreaUpscaleAxis(sw, dw, false)
                       : krkr::imageops::MakeAxisFilter(sw, dw, interpolation,
                                                        false));
            const krkr::imageops::AxisFilter filterY =
                mode == ResampleMode::Nearest
                ? MakeNearestAxisFilter(sh, dh)
                : (mode == ResampleMode::AreaUpscale
                       ? MakeAreaUpscaleAxis(sh, dh, true)
                       : krkr::imageops::MakeAxisFilter(sh, dh, interpolation,
                                                        true));
            const int width = std::max(dw, dh);
            std::vector<float> table(
                static_cast<std::size_t>(width) * kWeightRows * 4, 0.0f);
            WriteAxisRow(table, width, 0, filterX, sw, false);
            WriteAxisRow(table, width, 1, filterX, sw, true);
            WriteAxisRow(table, width, 2, filterY, sh, false);
            WriteAxisRow(table, width, 3, filterY, sh, true);
            if(!UploadWeightTable(dev, table, width, resampleWeights,
                                  resampleWeightsWidth, lastError))
                return false;
            resampleWeightSw = sw;
            resampleWeightSh = sh;
            resampleWeightDw = dw;
            resampleWeightDh = dh;
            resampleWeightMode = modeKey;
        }
        // dst 是 GPU 侧暂存纹理：只分配，不上传空镜像；src 走正常上传。
        if(!dst.EnsureAllocated()) {
            lastError = "resample scratch alloc failed";
            return false;
        }
        if(!src.Upload()) {
            lastError = "texture upload failed";
            return false;
        }

        if(!resizePipeline) {
            SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                             VertexBlob(), 0, lastError);
            const ShaderBlob fsBlob = ResizeFragmentBlob();
            SDL_GPUShaderCreateInfo fsInfo{};
            fsInfo.code_size = fsBlob.size;
            fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
            fsInfo.entrypoint = fsBlob.entrypoint;
            fsInfo.format = fsBlob.format;
            fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
            fsInfo.num_samplers = 2;
            // 槽 0 = 目标尺寸/源原点，槽 1 = 源尺寸/模式。
            fsInfo.num_uniform_buffers = 2;
            SDL_GPUShader *fs = SDL_CreateGPUShader(dev, &fsInfo);
            if(!vs || !fs) {
                if(vs)
                    SDL_ReleaseGPUShader(dev, vs);
                if(fs)
                    SDL_ReleaseGPUShader(dev, fs);
                return false;
            }
            SDL_GPUGraphicsPipelineCreateInfo pipe{};
            pipe.vertex_shader = vs;
            pipe.fragment_shader = fs;
            pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            pipe.rasterizer_state.front_face =
                SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
            SDL_GPUColorTargetDescription col{};
            col.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            // 着色器已算出最终像素，不再做固定管线混合。
            col.blend_state.enable_blend = false;
            pipe.target_info.color_target_descriptions = &col;
            pipe.target_info.num_color_targets = 1;
            resizePipeline = CreateGraphicsPipelineMeasured(dev, &pipe);
            SDL_ReleaseGPUShader(dev, vs);
            SDL_ReleaseGPUShader(dev, fs);
            if(!resizePipeline) {
                lastError =
                    std::string("pipeline(resize) failed: ") + SDL_GetError();
                return false;
            }
            ++Transfers().pipelineBuilds;
        } else {
            ++Transfers().pipelineHits;
        }
        auto *sampler = NearestSampler();
        if(!sampler)
            return false;
        SDL_GPUCommandBuffer *cmd = frame_stats::AcquireGPUCommandBuffer(dev);
        if(!cmd)
            return false;
        // 槽序必须与生成的 MSL 一致（gpu_resize.frag 先读 geom 再读 ext，
        // 且与 Vulkan 的 binding 0/1 相同）。
        const float geom[4] = { static_cast<float>(dw), static_cast<float>(dh),
                                static_cast<float>(sx),
                                static_cast<float>(sy) };
        SDL_PushGPUFragmentUniformData(cmd, 0, geom, sizeof(geom));
        const float ext[4] = { static_cast<float>(sw), static_cast<float>(sh),
                               mode == ResampleMode::Cubic ? 1.0f : 0.0f,
                               0.0f };
        SDL_PushGPUFragmentUniformData(cmd, 1, ext, sizeof(ext));

        // 绑定顺序与着色器里 texture 的首次使用顺序一致：权重表在前、源在后。
        SDL_GPUTextureSamplerBinding bindings[2];
        bindings[0].texture = static_cast<SDL_GPUTexture *>(resampleWeights);
        bindings[0].sampler = sampler;
        bindings[1].texture = static_cast<SDL_GPUTexture *>(src.GpuHandle());
        bindings[1].sampler = sampler;

        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        // 只写 [0,dw)×[0,dh)，暂存纹理更大部分保持原样（不会被读）。
        targetInfo.load_op = SDL_GPU_LOADOP_DONT_CARE;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass *pass =
            frame_stats::BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
        SDL_GPUViewport viewport{
            0.0f, 0.0f, static_cast<float>(dw), static_cast<float>(dh),
            0.0f, 1.0f
        };
        SDL_SetGPUViewport(pass, &viewport);
        SDL_Rect scissor{ 0, 0, dw, dh };
        SDL_SetGPUScissor(pass, &scissor);
        SDL_BindGPUGraphicsPipeline(pass, resizePipeline);
        SDL_BindGPUFragmentSamplers(pass, 0, bindings, 2);
        frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        const bool submitted = SubmitWithPendingUploads(
            cmd, krkr::render_metrics::SubmitReason::Draw);
        if(!submitted)
            lastError = std::string("resize submit failed: ") + SDL_GetError();
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }

    bool Device::WarpQuad(Texture &dst, Texture &src, WarpFilter filter,
                          WarpBlend blend, int clipX, int clipY, int clipW,
                          int clipH, const WarpCorner *corners,
                          const WarpTransform &transform, int sampleX,
                          int sampleY, int sampleW, int sampleH, int opacity,
                          bool finalTarget) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(src.GetFormat() != TVPTextureFormat::RGBA ||
           dst.GetFormat() != TVPTextureFormat::RGBA) {
            lastError = "warp needs RGBA textures";
            return false;
        }
        if(!corners) {
            lastError = "warp needs four corners";
            return false;
        }
        if(clipW <= 0 || clipH <= 0 || clipX < 0 || clipY < 0 ||
           clipX + clipW > static_cast<int>(dst.GetWidth()) ||
           clipY + clipH > static_cast<int>(dst.GetHeight())) {
            lastError = "warp clip out of bounds";
            return false;
        }
        // 透视权重在裁剪矩形内不能变号、不能为 0：否则映射里有无穷远点，
        // 逐像素反投影会发散（软件那边也是 garbage，如实回退软件）。
        for(int i = 0; i < 4; ++i) {
            if(!std::isfinite(corners[i].d) ||
               std::fabs(corners[i].d) < 1e-6f ||
               (corners[i].d > 0.0f) != (corners[0].d > 0.0f)) {
                lastError = "warp quad has a singular projective weight";
                return false;
            }
        }
        if(!src.Upload() || !dst.Upload()) {
            lastError = "texture upload failed";
            return false;
        }
        // 预乘 alpha 合成要读目标同像素的原内容，而着色器不能边采样边写同一张
        // 纹理：先按 clip 矩形拍一份目标快照（GPU 侧拷贝，不回读 CPU）。
        // 纯写入的两个 blend 不需要快照，第二个采样槽绑源纹理本身（着色器
        // 在那条分支里不读它）。
        Texture *dstSnapshot = nullptr;
        if(blend == WarpBlend::PremulAlphaA) {
            BlendRegion region;
            region.x = clipX;
            region.y = clipY;
            region.w = clipW;
            region.h = clipH;
            dstSnapshot = MakeSnapshot(*this, dst, region, lastError);
            if(!dstSnapshot)
                return false;
        }

        // 顶点：两个三角形 (LT,RT,RB)、(LT,RB,LB)，每个 5 个 float。
        constexpr int kStride = 5 * static_cast<int>(sizeof(float));
        constexpr int kVertexBytes = 6 * kStride;
        static const int kTriangle[6] = { 0, 1, 2, 0, 2, 3 };
        float vertices[6 * 5];
        for(int i = 0; i < 6; ++i) {
            const WarpCorner &c = corners[kTriangle[i]];
            float *v = vertices + i * 5;
            v[0] = c.x;
            v[1] = c.y;
            v[2] = c.u;
            v[3] = c.v;
            v[4] = c.d;
        }

        auto *dev = static_cast<SDL_GPUDevice *>(device);
        if(!warpVertices || warpVertexBytes < kVertexBytes) {
            if(warpVertices)
                SDL_ReleaseGPUBuffer(
                    dev, static_cast<SDL_GPUBuffer *>(warpVertices));
            SDL_GPUBufferCreateInfo bi{};
            bi.usage = SDL_GPU_BUFFERUSAGE_VERTEX |
                SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
            bi.size = static_cast<Uint32>(kVertexBytes);
            warpVertices = SDL_CreateGPUBuffer(dev, &bi);
            warpVertexBytes = warpVertices ? kVertexBytes : 0;
            if(!warpVertices) {
                lastError =
                    std::string("warp vertex buffer failed: ") + SDL_GetError();
                return false;
            }
        }
        if(!EnsureWarpUpload(static_cast<Uint32>(kVertexBytes))) {
            lastError =
                std::string("warp transfer buffer failed: ") + SDL_GetError();
            return false;
        }

        // 管线的唯一变体是颜色写掩码。混合公式与采样方式由 uniform 决定。
        // 每个 RGBA8 纹素以小端顺序保存两个带符号 Q15 权重。
        if(filter == WarpFilter::Cubic && !warpWeights) {
            const auto &table = krkr::imageops::CubicWarpTable();
            std::vector<uint8_t> bytes;
            bytes.reserve(32 * table.size());
            for(const auto &row : table)
                for(auto w : row) {
                    bytes.push_back(static_cast<uint8_t>(w));
                    bytes.push_back(
                        static_cast<uint8_t>(static_cast<uint16_t>(w) >> 8));
                }
            auto weights = std::make_unique<Texture>(*this, 8, 1024,
                                                     bytes.data(), 32, false);
            if(!weights->Upload())
                return false;
            warpWeights = std::move(weights);
        }
        const bool stencilOn = finalTarget && StencilActive() && stencilCompare;
        if(stencilOn && !StencilFits(dst))
            return false;
        auto &cached = warpPipelines[blend == WarpBlend::CopyRgb ? 1 : 0];
        auto *pipeline = stencilOn ? nullptr : cached;
        auto release = [dev](SDL_GPUGraphicsPipeline *value) {
            SDL_ReleaseGPUGraphicsPipeline(dev, value);
        };
        std::unique_ptr<SDL_GPUGraphicsPipeline, decltype(release)> temporary(
            nullptr, release);
        if(!pipeline) {
            // 顶点着色器有一个 uniform（目标像素尺寸），不能用只设 samplers 的
            // CreateShader：那样 num_uniform_buffers 是 0，push 的槽被丢掉，
            // 着色器读到 size = 0 → 顶点全部落到屏幕外、一笔都画不出来。
            const ShaderBlob vsBlob = WarpVertexBlob();
            SDL_GPUShaderCreateInfo vsInfo{};
            vsInfo.code_size = vsBlob.size;
            vsInfo.code = static_cast<const Uint8 *>(vsBlob.code);
            vsInfo.entrypoint = vsBlob.entrypoint;
            vsInfo.format = vsBlob.format;
            vsInfo.stage = SDL_GPU_SHADERSTAGE_VERTEX;
            vsInfo.num_samplers = 0;
            vsInfo.num_uniform_buffers = 1;
            SDL_GPUShader *vs = SDL_CreateGPUShader(dev, &vsInfo);
            if(!vs)
                lastError = std::string("SDL_CreateGPUShader failed: ") +
                    SDL_GetError();
            const ShaderBlob fsBlob = WarpFragmentBlob();
            SDL_GPUShaderCreateInfo fsInfo{};
            fsInfo.code_size = fsBlob.size;
            fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
            fsInfo.entrypoint = fsBlob.entrypoint;
            fsInfo.format = fsBlob.format;
            fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
            // 源、双三次权重、目标快照。
            fsInfo.num_samplers = 3;
            fsInfo.num_uniform_buffers = 3;
            SDL_GPUShader *fs = SDL_CreateGPUShader(dev, &fsInfo);
            if(!vs || !fs) {
                if(vs)
                    SDL_ReleaseGPUShader(dev, vs);
                if(fs)
                    SDL_ReleaseGPUShader(dev, fs);
                return false;
            }
            SDL_GPUGraphicsPipelineCreateInfo pipe{};
            pipe.vertex_shader = vs;
            pipe.fragment_shader = fs;
            pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            pipe.rasterizer_state.front_face =
                SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
            // 顶点布局：aPos(float2) + aUVW(float3)。
            SDL_GPUVertexBufferDescription vb{};
            vb.slot = 0;
            vb.pitch = static_cast<Uint32>(kStride);
            vb.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
            SDL_GPUVertexAttribute attrs[2]{};
            attrs[0].location = 0;
            attrs[0].buffer_slot = 0;
            attrs[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
            attrs[0].offset = 0;
            attrs[1].location = 1;
            attrs[1].buffer_slot = 0;
            attrs[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
            attrs[1].offset = 2 * sizeof(float);
            pipe.vertex_input_state.vertex_buffer_descriptions = &vb;
            pipe.vertex_input_state.num_vertex_buffers = 1;
            pipe.vertex_input_state.vertex_attributes = attrs;
            pipe.vertex_input_state.num_vertex_attributes = 2;
            SDL_GPUColorTargetDescription col{};
            col.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            if(blend == WarpBlend::CopyRgb) {
                // CopyColor：只写 RGB，保留目标 alpha。
                col.blend_state.enable_color_write_mask = true;
                col.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R |
                    SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;
            }
            pipe.target_info.color_target_descriptions = &col;
            pipe.target_info.num_color_targets = 1;
            if(stencilOn)
                ApplyStencilState(pipe);
            pipeline = CreateGraphicsPipelineMeasured(dev, &pipe);
            if(stencilOn)
                temporary.reset(pipeline);
            else
                cached = pipeline;
            SDL_ReleaseGPUShader(dev, vs);
            SDL_ReleaseGPUShader(dev, fs);
            if(!pipeline) {
                lastError =
                    std::string("pipeline(warp) failed: ") + SDL_GetError();
                return false;
            }
        }
        if(!warpSampler) {
            SDL_GPUSamplerCreateInfo si{};
            si.min_filter = SDL_GPU_FILTER_NEAREST;
            si.mag_filter = SDL_GPU_FILTER_NEAREST;
            si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
            si.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            si.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            warpSampler = SDL_CreateGPUSampler(dev, &si);
        }
        auto *sampler = warpSampler;
        auto *cmd = sampler ? AcquireDraw(dev) : nullptr;
        if(!cmd) {
            lastError = "warp command buffer failed";
            return false;
        }
        // 上一笔提交后 GPU 可能仍在读取，循环使用空闲缓冲，避免覆盖在途顶点。
        void *mapped = SDL_MapGPUTransferBuffer(
            dev, static_cast<SDL_GPUTransferBuffer *>(warpUpload), true);
        if(!mapped) {
            AbortDraw(cmd);
            lastError = "warp map failed";
            return false;
        }
        std::memcpy(mapped, vertices, sizeof(vertices));
        SDL_UnmapGPUTransferBuffer(
            dev, static_cast<SDL_GPUTransferBuffer *>(warpUpload));
        SDL_GPUTransferBufferLocation from{};
        from.transfer_buffer = static_cast<SDL_GPUTransferBuffer *>(warpUpload);
        from.offset = 0;
        SDL_GPUBufferRegion to{};
        to.buffer = static_cast<SDL_GPUBuffer *>(warpVertices);
        to.offset = 0;
        to.size = static_cast<Uint32>(kVertexBytes);
        SDL_GPUCopyPass *copy = frame_stats::BeginGPUCopyPass(cmd);
        if(auto *stats = frame_stats::current)
            stats->gpu.vertexBytes += to.size;
        SDL_UploadToGPUBuffer(copy, &from, &to, true);
        krkr::render_metrics::RecordUpload(
            krkr::render_metrics::TransferKind::Vertex,
            static_cast<std::uint64_t>(kVertexBytes));
        SDL_EndGPUCopyPass(copy);

        // 顶点槽：目标像素尺寸（窗口坐标 → NDC）。片元槽：采样边界 + clip
        // 原点、插值/混合/不透明度参数。
        const float target[4] = { static_cast<float>(dst.GetWidth()),
                                  static_cast<float>(dst.GetHeight()), 0.0f,
                                  0.0f };
        SDL_PushGPUVertexUniformData(cmd, 0, target, sizeof(target));
        // 槽序 = 着色器 binding = MSL buffer(N)：0 是采样边界与 clip 原点，1
        // 是矩阵，2 是 插值/混合参数（见 gpu_warp.frag
        // 的注释：必须跟首次使用顺序一致）。
        const int32_t warpBounds[8] = { sampleX,
                                        sampleY,
                                        sampleX + sampleW,
                                        sampleY + sampleH,
                                        clipX,
                                        clipY,
                                        0,
                                        0 };
        SDL_PushGPUFragmentUniformData(cmd, 0, warpBounds, sizeof(warpBounds));
        const float params[4] = { static_cast<float>(filter),
                                  static_cast<float>(blend),
                                  static_cast<float>(opacity), 0.0f };
        SDL_PushGPUFragmentUniformData(cmd, 1, &transform, sizeof(transform));
        SDL_PushGPUFragmentUniformData(cmd, 2, params, sizeof(params));

        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass *pass = BeginColorPass(cmd, targetInfo, stencilOn);
        SDL_GPUViewport viewport{ 0.0f,
                                  0.0f,
                                  static_cast<float>(dst.GetWidth()),
                                  static_cast<float>(dst.GetHeight()),
                                  0.0f,
                                  1.0f };
        SDL_SetGPUViewport(pass, &viewport);
        SDL_Rect scissor{ clipX, clipY, clipW, clipH };
        SDL_SetGPUScissor(pass, &scissor);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        if(stencilOn)
            SDL_SetGPUStencilReference(pass,
                                       static_cast<Uint8>(CurrentStencilRef()));
        SDL_GPUBufferBinding binding{};
        binding.buffer = static_cast<SDL_GPUBuffer *>(warpVertices);
        binding.offset = 0;
        SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
        SDL_GPUTextureSamplerBinding texel[3]{};
        texel[0].texture = static_cast<SDL_GPUTexture *>(src.GpuHandle());
        texel[1].texture = static_cast<SDL_GPUTexture *>(
            warpWeights ? warpWeights->GpuHandle() : src.GpuHandle());
        texel[2].texture = static_cast<SDL_GPUTexture *>(
            dstSnapshot ? dstSnapshot->GpuHandle() : src.GpuHandle());
        for(auto &slot : texel)
            slot.sampler = sampler;
        SDL_BindGPUFragmentSamplers(pass, 0, texel, 3);
        frame_stats::DrawGPUPrimitives(pass, 6, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        const bool submitted = FinishDraw(cmd);
        if(!submitted)
            lastError = std::string("warp submit failed: ") + SDL_GetError();
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }

    bool Device::EnsureWarpUpload(Uint32 bytes) {
        if(warpUpload && warpUploadBytes >= bytes)
            return true;
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = bytes;
        auto *next = SDL_CreateGPUTransferBuffer(dev, &info);
        if(!next)
            return false;
        if(warpUpload)
            SDL_ReleaseGPUTransferBuffer(
                dev, static_cast<SDL_GPUTransferBuffer *>(warpUpload));
        warpUpload = next;
        warpUploadBytes = bytes;
        return true;
    }

    // 只从已提交的只读缓存复制。目标是本次动态绘制轮换出的共享缓冲；
    // UV 和 w 按字节沿用原值，避免 CPU/GPU 浮点运算顺序差异。
    bool Device::PatchMeshPositions(SDL_GPUCommandBuffer *cmd,
                                    const MeshGeometryEntry &base,
                                    const tTVPPointD *points, Uint32 bytes) {
        constexpr Uint32 xyBytes = 2 * sizeof(float);
        constexpr Uint32 vertexStride = 5 * sizeof(float);
        constexpr int maxChanges = 2;
        struct Edit {
            Uint32 offset;
            std::array<float, 2> xy;
        };
        std::array<Edit, 6 * maxChanges> edits;
        int count = 0, changes = 0;
        const int cols = base.divX - 1;
        const int rows = base.divY - 1;
        for(int i = 0; i < base.divX * base.divY; ++i) {
            const std::array<float, 2> xy = { static_cast<float>(points[i].x),
                                              static_cast<float>(points[i].y) };
            if(std::memcmp(xy.data(), base.input.data() + 2 * i, xyBytes) == 0)
                continue;
            if(++changes > maxChanges)
                return false;
            // 与 gpu_motion_mesh.comp 相同的 TL TR BL TR BR BL 三角形序。
            const int x = i % base.divX, y = i / base.divX;
            auto add = [&](int cell, int slot) {
                edits[count++] = { (6 * cell + slot) * vertexStride, xy };
            };
            if(x < cols && y < rows)
                add(y * cols + x, 0);
            if(x && y < rows) {
                add(y * cols + x - 1, 1);
                add(y * cols + x - 1, 3);
            }
            if(y && x < cols) {
                add((y - 1) * cols + x, 2);
                add((y - 1) * cols + x, 5);
            }
            if(x && y)
                add((y - 1) * cols + x - 1, 4);
        }
        if(!count || !EnsureWarpUpload(xyBytes * edits.size()))
            return false;
        std::sort(
            edits.begin(), edits.begin() + count,
            [](const Edit &a, const Edit &b) { return a.offset < b.offset; });
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        auto *upload = static_cast<SDL_GPUTransferBuffer *>(warpUpload);
        auto *mapped =
            static_cast<Uint8 *>(SDL_MapGPUTransferBuffer(dev, upload, true));
        if(!mapped)
            return false;
        for(int i = 0; i < count; ++i)
            std::memcpy(mapped + i * xyBytes, edits[i].xy.data(), xyBytes);
        SDL_UnmapGPUTransferBuffer(dev, upload);

        auto *copy = frame_stats::BeginGPUCopyPass(cmd);
        if(!copy)
            return false;
        auto *target = static_cast<SDL_GPUBuffer *>(warpVertices);
        // 每块只写一次。首块写入时 cycle，后续写入同一版本；
        // 首个网格点变化时首块恰好是上传而非设备复制。
        Uint32 cursor = 0;
        auto copyUnchanged = [&](Uint32 end) {
            if(cursor == end)
                return;
            const SDL_GPUBufferLocation src{ base.buffer, cursor };
            const SDL_GPUBufferLocation dst{ target, cursor };
            SDL_CopyGPUBufferToBuffer(copy, &src, &dst, end - cursor,
                                      cursor == 0);
        };
        for(int i = 0; i < count; ++i) {
            const Uint32 offset = edits[i].offset;
            copyUnchanged(offset);
            const SDL_GPUTransferBufferLocation from{ upload, i * xyBytes };
            const SDL_GPUBufferRegion to{ target, offset, xyBytes };
            SDL_UploadToGPUBuffer(copy, &from, &to, offset == 0);
            cursor = offset + xyBytes;
        }
        copyUnchanged(bytes);
        SDL_EndGPUCopyPass(copy);
        const Uint32 uploaded = count * xyBytes;
        if(auto *stats = frame_stats::current) {
            stats->gpu.vertexBytes += uploaded;
            stats->gpu.copyBytes += bytes - uploaded;
        }
        krkr::render_metrics::RecordUpload(
            krkr::render_metrics::TransferKind::Vertex, uploaded);
        ++Transfers().meshPartialUploads;
        Transfers().meshPartialBytes += uploaded;
        return true;
    }

    bool Device::WarpMeshCopy(Texture &dst, Texture &src,
                              const tTVPRect &dstClip, const tTVPRect &srcRect,
                              const tTVPPointD *points, int divX, int divY,
                              bool linear, std::optional<uint32_t> clearColor) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(!points || divX < 2 || divY < 2 ||
           src.GetFormat() != TVPTextureFormat::RGBA ||
           dst.GetFormat() != TVPTextureFormat::RGBA) {
            return false;
        }
        const int dstW = static_cast<int>(dst.GetWidth());
        const int dstH = static_cast<int>(dst.GetHeight());
        const int srcW = static_cast<int>(src.GetWidth());
        const int srcH = static_cast<int>(src.GetHeight());
        if(dstW <= 0 || dstH <= 0 || srcW <= 0 || srcH <= 0) {
            return false;
        }
        // LOADOP_CLEAR 覆盖整个附件，不受后续 scissor 或模板测试限制。
        if(clearColor &&
           (&dst == &src || StencilActive() || dstClip.left || dstClip.top ||
            dstClip.right != dstW || dstClip.bottom != dstH))
            return false;
        const int clipX = std::max(0, dstClip.left);
        const int clipY = std::max(0, dstClip.top);
        const int clipR = std::min(dstW, dstClip.right);
        const int clipB = std::min(dstH, dstClip.bottom);
        if(clipR <= clipX || clipB <= clipY) {
            return true;
        }
        const int clipW = clipR - clipX;
        const int clipH = clipB - clipY;
        if(!src.Upload() ||
           !(clearColor ? dst.EnsureAllocated() : dst.Upload())) {
            lastError = "mesh texture upload failed";
            return false;
        }
        // This opt-in reduction belongs to the draw only. Match the exact
        // MotionPlayer scope so unrelated Layer.meshCopy calls stay untouched.
        // Use the selected positions for both the cache key and the upload.
        static const bool adaptiveLod =
            EnvSwitchEnabled("KRKR2_MOTION_ADAPTIVE_LOD", false);
        std::vector<tTVPPointD> reduced;
        const auto *scope = krkr::mesh::DrawScope::current;
        const bool motionDraw = scope && scope->points == points;
        if(adaptiveLod && motionDraw) {
            const int stride = krkr::mesh::motionGridStride(points, divX, divY);
            if(stride > 1) {
                const int cols = (divX - 1) / stride + 1;
                const int rows = (divY - 1) / stride + 1;
                reduced.reserve(static_cast<size_t>(cols) * rows);
                for(int y = 0; y < divY; y += stride)
                    for(int x = 0; x < divX; x += stride)
                        reduced.push_back(points[y * divX + x]);
                // This buffer no longer matches DrawScope::points: consume
                // the sampled grid verbatim instead of evaluating a patch.
                points = reduced.data();
                divX = cols;
                divY = rows;
            }
        }
        const int cellsX = divX - 1;
        const int cellsY = divY - 1;
        const size_t vertexCount =
            static_cast<size_t>(cellsX) * static_cast<size_t>(cellsY) * 6u;
        constexpr int kStride = 5 * static_cast<int>(sizeof(float));
        if(vertexCount == 0 || vertexCount > 6000000u) {
            return false;
        }
        const size_t vertexBytes = vertexCount * static_cast<size_t>(kStride);
        const size_t gridPoints =
            static_cast<size_t>(divX) * static_cast<size_t>(divY);
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        const auto props = SDL_GetGPUDeviceProperties(dev);
        const bool compute =
            SDL_GetBooleanProperty(props, "krkr.mesh.compute", false);
        const bool surface = compute && motionDraw && reduced.empty() &&
            scope->projection.surface;
        const auto origin = !compute
            ? MeshOrigin::Cpu
            : (surface ? MeshOrigin::Surface : MeshOrigin::Grid);
        MeshGeometryEntry pending;
        auto &input = pending.input;
        // Two CPU grids can round to the same positions even though their
        // float shader programs evaluate differently. Compare the actual GPU
        // inputs and never serve a surface buffer to a direct-grid request.
        if(surface) {
            const auto &projection = scope->projection;
            const auto &stages = projection.surface->stages;
            pending.depth = projection.surface->depth;
            input.reserve(stages.size() + 10);
            for(double value : stages)
                input.push_back(static_cast<float>(value));
            for(double value : projection.affine)
                input.push_back(static_cast<float>(value));
            input.push_back(static_cast<float>(projection.cameraX));
            input.push_back(static_cast<float>(projection.cameraY));
            input.push_back(static_cast<float>(scope->left));
            input.push_back(static_cast<float>(scope->top));
        } else {
            input.resize(gridPoints * 2u);
            for(size_t i = 0; i < gridPoints; ++i) {
                input[i * 2u] = static_cast<float>(points[i].x);
                input[i * 2u + 1u] = static_cast<float>(points[i].y);
            }
        }
        uint64_t hash = 1469598103934665603ULL;
        auto mixWord = [&hash](uint32_t value) {
            hash ^= value;
            hash *= 1099511628211ULL;
        };
        auto floatBits = [](float value) {
            uint32_t bits = 0;
            std::memcpy(&bits, &value, sizeof(bits));
            return bits;
        };
        for(float value : input)
            mixWord(floatBits(value));
        mixWord(static_cast<uint32_t>(pending.depth));
        mixWord(static_cast<uint32_t>(srcRect.left));
        mixWord(static_cast<uint32_t>(srcRect.top));
        mixWord(static_cast<uint32_t>(srcRect.right));
        mixWord(static_cast<uint32_t>(srcRect.bottom));
        mixWord(static_cast<uint32_t>(divX));
        mixWord(static_cast<uint32_t>(divY));
        const auto sameLayout = [&](const MeshGeometryEntry &entry) {
            return entry.divX == divX && entry.divY == divY &&
                entry.srcLeft == srcRect.left && entry.srcTop == srcRect.top &&
                entry.srcRight == srcRect.right &&
                entry.srcBottom == srcRect.bottom &&
                entry.input.size() == input.size();
        };
        MeshGeometryEntry *hitEntry = nullptr;
        const auto candidates = meshGeometryIndex.equal_range(hash);
        for(auto it = candidates.first; it != candidates.second; ++it) {
            auto &entry = *it->second;
            if(entry.origin != origin || !sameLayout(entry) ||
               entry.depth != pending.depth ||
               std::memcmp(entry.input.data(), input.data(),
                           input.size() * sizeof(float)) != 0)
                continue;
            hitEntry = &entry;
            meshGeometryCache.splice(meshGeometryCache.end(), meshGeometryCache,
                                     it->second);
            break;
        }
        if(hitEntry) {
            ++Transfers().meshCacheHits;
            krkr::render_metrics::RecordMeshHit();
        }

        auto &cached = warpPipelines[0];
        if(!cached) {
            const ShaderBlob vsBlob = WarpVertexBlob();
            SDL_GPUShaderCreateInfo vsInfo{};
            vsInfo.code_size = vsBlob.size;
            vsInfo.code = static_cast<const Uint8 *>(vsBlob.code);
            vsInfo.entrypoint = vsBlob.entrypoint;
            vsInfo.format = vsBlob.format;
            vsInfo.stage = SDL_GPU_SHADERSTAGE_VERTEX;
            vsInfo.num_samplers = 0;
            vsInfo.num_uniform_buffers = 1;
            SDL_GPUShader *vs = SDL_CreateGPUShader(dev, &vsInfo);
            const ShaderBlob fsBlob = WarpFragmentBlob();
            SDL_GPUShaderCreateInfo fsInfo{};
            fsInfo.code_size = fsBlob.size;
            fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
            fsInfo.entrypoint = fsBlob.entrypoint;
            fsInfo.format = fsBlob.format;
            fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
            fsInfo.num_samplers = 3;
            fsInfo.num_uniform_buffers = 3;
            SDL_GPUShader *fs = SDL_CreateGPUShader(dev, &fsInfo);
            if(!vs || !fs) {
                if(vs)
                    SDL_ReleaseGPUShader(dev, vs);
                if(fs)
                    SDL_ReleaseGPUShader(dev, fs);
                lastError =
                    std::string("mesh shader failed: ") + SDL_GetError();
                return false;
            }
            SDL_GPUGraphicsPipelineCreateInfo pipe{};
            pipe.vertex_shader = vs;
            pipe.fragment_shader = fs;
            pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            pipe.rasterizer_state.front_face =
                SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
            SDL_GPUVertexBufferDescription vb{};
            vb.slot = 0;
            vb.pitch = static_cast<Uint32>(kStride);
            vb.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
            SDL_GPUVertexAttribute attrs[2]{};
            attrs[0].location = 0;
            attrs[0].buffer_slot = 0;
            attrs[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
            attrs[0].offset = 0;
            attrs[1].location = 1;
            attrs[1].buffer_slot = 0;
            attrs[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
            attrs[1].offset = 2 * sizeof(float);
            pipe.vertex_input_state.vertex_buffer_descriptions = &vb;
            pipe.vertex_input_state.num_vertex_buffers = 1;
            pipe.vertex_input_state.vertex_attributes = attrs;
            pipe.vertex_input_state.num_vertex_attributes = 2;
            SDL_GPUColorTargetDescription col{};
            col.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            pipe.target_info.color_target_descriptions = &col;
            pipe.target_info.num_color_targets = 1;
            cached = CreateGraphicsPipelineMeasured(dev, &pipe);
            SDL_ReleaseGPUShader(dev, vs);
            SDL_ReleaseGPUShader(dev, fs);
            if(!cached) {
                lastError =
                    std::string("mesh pipeline failed: ") + SDL_GetError();
                return false;
            }
        }
        auto *sampler = NearestSampler();
        if(!sampler) {
            lastError = "mesh sampler failed";
            return false;
        }
        const float targetSize[4] = { static_cast<float>(dstW),
                                      static_cast<float>(dstH), 0.0f, 0.0f };
        const int32_t warpBounds[8] = { 0, 0, srcW, srcH, 0, 0, 0, 0 };
        WarpTransform zeroTransform{};
        const float params[4] = { linear ? 1.0f : 0.0f, 0.0f, 255.0f, 0.0f };
        auto *targetTexture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = targetTexture;
        targetInfo.load_op =
            clearColor ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
        if(clearColor)
            targetInfo.clear_color = UnpackClearColor(*clearColor);
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPUViewport viewport{
            0.0f, 0.0f, static_cast<float>(dstW), static_cast<float>(dstH),
            0.0f, 1.0f
        };
        SDL_Rect scissor{ clipX, clipY, clipW, clipH };
        auto bindAndDraw = [&](SDL_GPURenderPass *pass, SDL_GPUBuffer *buffer) {
            SDL_SetGPUViewport(pass, &viewport);
            SDL_SetGPUScissor(pass, &scissor);
            SDL_BindGPUGraphicsPipeline(pass, cached);
            SDL_GPUBufferBinding binding{};
            binding.buffer = buffer;
            binding.offset = 0;
            SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
            SDL_GPUTextureSamplerBinding texel[3]{};
            texel[0].texture = static_cast<SDL_GPUTexture *>(src.GpuHandle());
            texel[1].texture = texel[0].texture;
            texel[2].texture = texel[0].texture;
            for(auto &slot : texel)
                slot.sampler = sampler;
            SDL_BindGPUFragmentSamplers(pass, 0, texel, 3);
            frame_stats::DrawGPUPrimitives(
                pass, static_cast<Uint32>(vertexCount), 1, 0, 0);
        };

        if(hitEntry && hitEntry->buffer) {
            // 已有同目标 pass 不会再执行 load_op，清屏必须重新开始。
            SDL_GPUCommandBuffer *cmd =
                AcquireDraw(dev, clearColor ? nullptr : targetTexture);
            if(!cmd) {
                lastError = "mesh command buffer failed";
                return false;
            }
            SDL_PushGPUVertexUniformData(cmd, 0, targetSize,
                                         sizeof(targetSize));
            SDL_PushGPUFragmentUniformData(cmd, 0, warpBounds,
                                           sizeof(warpBounds));
            SDL_PushGPUFragmentUniformData(cmd, 1, &zeroTransform,
                                           sizeof(zeroTransform));
            SDL_PushGPUFragmentUniformData(cmd, 2, params, sizeof(params));
            SDL_GPURenderPass *pass = BeginDrawPass(cmd, targetInfo);
            bindAndDraw(pass, hitEntry->buffer);
            const bool submitted = FinishDraw(cmd);
            if(!submitted)
                lastError =
                    std::string("mesh submit failed: ") + SDL_GetError();
            if(submitted)
                dst.MarkGpuModified();
            return submitted;
        }

        const bool promote = hitEntry != nullptr;
        if(!promote) {
            ++Transfers().meshCacheMisses;
            krkr::render_metrics::RecordMeshMiss();
        }
        SDL_GPUBuffer *dedicated = nullptr;
        uint32_t dedicatedBytes = 0;
        bool dedicatedFromPool = false;
        if(promote) {
            // 优先复用淘汰进空闲池的缓冲，避免动画期间反复创建/延迟销毁
            // GPU 缓冲；没有足够容量时才新建。
            auto best = meshFreeBuffers.end();
            for(auto it = meshFreeBuffers.begin(); it != meshFreeBuffers.end();
                ++it) {
                if(it->bytes < vertexBytes)
                    continue;
                if(best == meshFreeBuffers.end() || it->bytes < best->bytes)
                    best = it;
            }
            if(best != meshFreeBuffers.end()) {
                dedicated = best->buffer;
                dedicatedBytes = best->bytes;
                dedicatedFromPool = true;
                meshFreeBytes -= best->bytes;
                meshFreeBuffers.erase(best);
            } else {
                SDL_GPUBufferCreateInfo bi{};
                bi.usage = SDL_GPU_BUFFERUSAGE_VERTEX |
                    SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
                bi.size = static_cast<Uint32>(vertexBytes);
                dedicated = SDL_CreateGPUBuffer(dev, &bi);
                if(!dedicated) {
                    lastError = std::string("mesh vertex buffer failed: ") +
                        SDL_GetError();
                    return false;
                }
                dedicatedBytes = static_cast<uint32_t>(vertexBytes);
            }
        } else if(!warpVertices || warpVertexBytes < vertexBytes) {
            if(warpVertices)
                SDL_ReleaseGPUBuffer(
                    dev, static_cast<SDL_GPUBuffer *>(warpVertices));
            SDL_GPUBufferCreateInfo bi{};
            bi.usage = SDL_GPU_BUFFERUSAGE_VERTEX |
                SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
            bi.size = static_cast<Uint32>(vertexBytes);
            warpVertices = SDL_CreateGPUBuffer(dev, &bi);
            warpVertexBytes =
                warpVertices ? static_cast<uint32_t>(vertexBytes) : 0;
            if(!warpVertices) {
                lastError =
                    std::string("mesh vertex buffer failed: ") + SDL_GetError();
                return false;
            }
        }
        SDL_GPUBuffer *buffer =
            promote ? dedicated : static_cast<SDL_GPUBuffer *>(warpVertices);
        auto abandonDedicated = [&]() {
            if(!dedicated)
                return;
            if(dedicatedFromPool) {
                meshFreeBuffers.push_back(MeshBufferSlot{
                    dedicated, dedicatedBytes, ++meshGeometryClock });
                meshFreeBytes += dedicatedBytes;
            } else {
                SDL_ReleaseGPUBuffer(dev, dedicated);
            }
            dedicated = nullptr;
        };
        // 专用缓冲必须提交成功后才能写入缓存。动态网格和普通变形一样，
        // 在批次内按顺序上传和绘制，上传时轮换共享缓冲。
        auto *cmd = promote ? frame_stats::AcquireGPUCommandBuffer(dev)
                            : AcquireDraw(dev);
        if(!cmd) {
            abandonDedicated();
            lastError = "mesh command buffer failed";
            return false;
        }
        bool patched = false;
        if(!promote && motionDraw && !surface && gridPoints >= 81) {
            if(SDL_GetBooleanProperty(props, "krkr.mesh.partial", false)) {
                // 只比较最近一份同源缓冲，避免逐份扫描整个缓存的点数组。
                for(auto base = meshGeometryCache.end();
                    base != meshGeometryCache.begin();) {
                    --base;
                    if(!base->buffer || base->origin != origin ||
                       !sameLayout(*base))
                        continue;
                    patched = PatchMeshPositions(
                        cmd, *base, points, static_cast<Uint32>(vertexBytes));
                    if(patched)
                        meshGeometryCache.splice(meshGeometryCache.end(),
                                                 meshGeometryCache, base);
                    break;
                }
            }
        }
        auto &geometry = promote ? *hitEntry : pending;
        const bool generated = !patched && compute &&
            ProduceMesh(meshCompute, dev, cmd, buffer,
                        static_cast<Uint32>(vertexBytes), !promote,
                        geometry.input, geometry.depth, divX, divY, srcRect);
        if(!patched && !generated) {
            std::vector<float> vertices;
            vertices.reserve(vertexCount * 5u);
            const double srcLeft = static_cast<double>(srcRect.left);
            const double srcTop = static_cast<double>(srcRect.top);
            const double srcWidth =
                static_cast<double>(srcRect.right - srcRect.left);
            const double srcHeight =
                static_cast<double>(srcRect.bottom - srcRect.top);
            auto point = [&](int gx, int gy) {
                return points[static_cast<size_t>(gy) * divX +
                              static_cast<size_t>(gx)];
            };
            auto sourceCoord = [&](int gx, int gy) {
                return std::pair<float, float>{
                    static_cast<float>(
                        srcLeft + srcWidth * static_cast<double>(gx) / cellsX),
                    static_cast<float>(
                        srcTop + srcHeight * static_cast<double>(gy) / cellsY)
                };
            };
            auto pushVertex = [&](int gx, int gy) {
                const auto p = point(gx, gy);
                const auto uv = sourceCoord(gx, gy);
                vertices.push_back(static_cast<float>(p.x));
                vertices.push_back(static_cast<float>(p.y));
                vertices.push_back(uv.first);
                vertices.push_back(uv.second);
                vertices.push_back(1.0f);
            };
            for(int gy = 0; gy < cellsY; ++gy) {
                for(int gx = 0; gx < cellsX; ++gx) {
                    pushVertex(gx, gy);
                    pushVertex(gx + 1, gy);
                    pushVertex(gx, gy + 1);
                    pushVertex(gx + 1, gy);
                    pushVertex(gx + 1, gy + 1);
                    pushVertex(gx, gy + 1);
                }
            }
            if(!EnsureWarpUpload(static_cast<Uint32>(vertexBytes))) {
                AbortDraw(cmd);
                abandonDedicated();
                lastError = std::string("mesh transfer buffer failed: ") +
                    SDL_GetError();
                return false;
            }
            void *mapped = SDL_MapGPUTransferBuffer(
                dev, static_cast<SDL_GPUTransferBuffer *>(warpUpload), true);
            if(!mapped) {
                AbortDraw(cmd);
                abandonDedicated();
                lastError = "mesh map failed";
                return false;
            }
            std::memcpy(mapped, vertices.data(), vertexBytes);
            SDL_UnmapGPUTransferBuffer(
                dev, static_cast<SDL_GPUTransferBuffer *>(warpUpload));
            SDL_GPUTransferBufferLocation from{};
            from.transfer_buffer =
                static_cast<SDL_GPUTransferBuffer *>(warpUpload);
            from.offset = 0;
            SDL_GPUBufferRegion to{};
            to.buffer = buffer;
            to.offset = 0;
            to.size = static_cast<Uint32>(vertexBytes);
            SDL_GPUCopyPass *copy = frame_stats::BeginGPUCopyPass(cmd);
            if(auto *stats = frame_stats::current)
                stats->gpu.vertexBytes += to.size;
            SDL_UploadToGPUBuffer(copy, &from, &to, !promote);
            krkr::render_metrics::RecordUpload(
                krkr::render_metrics::TransferKind::Vertex,
                static_cast<std::uint64_t>(vertexBytes));
            SDL_EndGPUCopyPass(copy);
        }
        SDL_PushGPUVertexUniformData(cmd, 0, targetSize, sizeof(targetSize));
        SDL_PushGPUFragmentUniformData(cmd, 0, warpBounds, sizeof(warpBounds));
        SDL_PushGPUFragmentUniformData(cmd, 1, &zeroTransform,
                                       sizeof(zeroTransform));
        SDL_PushGPUFragmentUniformData(cmd, 2, params, sizeof(params));
        SDL_GPURenderPass *pass = BeginColorPass(cmd, targetInfo, false);
        bindAndDraw(pass, buffer);
        SDL_EndGPURenderPass(pass);
        const bool submitted = promote
            ? SubmitWithPendingUploads(cmd,
                                       krkr::render_metrics::SubmitReason::Draw)
            : FinishDraw(cmd);
        if(!submitted) {
            lastError = std::string("mesh submit failed: ") + SDL_GetError();
            abandonDedicated();
            return false;
        }
        TransferStats &gauge = Transfers();
        gauge.meshLastVertexBytes = static_cast<long long>(vertexBytes);
        if(surface && !generated) {
            // 回退时上传的是 CPU 网格，不能以曲面程序作键保存这些顶点。
            abandonDedicated();
            dst.MarkGpuModified();
            return true;
        }
        geometry.origin = generated || patched ? origin : MeshOrigin::Cpu;
        if(promote) {
            // 第二次出现同一份几何才升级为专用 GPU 缓冲：逐帧变化的网格
            // 继续走共享缓冲，不占常驻 GPU 内存。
            hitEntry->buffer = dedicated;
            hitEntry->bytes = dedicatedBytes;
            meshGeometryBytes += dedicatedBytes;
            ++gauge.meshCachePromotions;
        } else {
            auto &entry = pending;
            entry.hash = hash;
            entry.srcLeft = srcRect.left;
            entry.srcTop = srcRect.top;
            entry.srcRight = srcRect.right;
            entry.srcBottom = srcRect.bottom;
            entry.divX = divX;
            entry.divY = divY;
            entry.buffer = nullptr;
            entry.bytes = 0;
            meshGeometryCache.push_back(std::move(entry));
            meshGeometryIndex.emplace(hash, std::prev(meshGeometryCache.end()));
        }
        if(static_cast<long long>(meshGeometryBytes + meshFreeBytes) >
           gauge.meshCachePeakBytes)
            gauge.meshCachePeakBytes =
                static_cast<long long>(meshGeometryBytes + meshFreeBytes);
        krkr::render_metrics::SetMeshCacheBytes(
            static_cast<long long>(meshGeometryBytes + meshFreeBytes));
        TrimMeshGeometryCache();
        dst.MarkGpuModified();
        return true;
    }

    void Device::TrimMeshGeometryCache() {
        constexpr uint64_t kByteLimit = 16ULL * 1024ULL * 1024ULL;
        constexpr size_t kEntryLimit = 1024;
        const uint64_t totalBytes = meshGeometryBytes + meshFreeBytes;
        if(totalBytes <= kByteLimit &&
           meshGeometryCache.size() <= kEntryLimit) {
            Transfers().meshCacheBytes = static_cast<long long>(totalBytes);
            krkr::render_metrics::SetMeshCacheBytes(
                static_cast<long long>(totalBytes));
            return;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        // 回池只减少在用字节数，合计要到下方释放空闲缓冲时才会下降。
        while((meshGeometryBytes > kByteLimit ||
               meshGeometryCache.size() > kEntryLimit) &&
              !meshGeometryCache.empty()) {
            auto oldest = meshGeometryCache.begin();
            if(oldest->buffer) {
                // 仅专用缓冲回池前需要提交。动态网格淘汰的只有 CPU 侧记录。
                FlushDraws(krkr::render_metrics::FlushReason::TrimCache);
                // 已提交的绘制结束前该缓冲仍可能被引用，先留在空闲池；
                // 空闲池超限时才真正释放。
                meshFreeBuffers.push_back(MeshBufferSlot{
                    oldest->buffer, oldest->bytes, ++meshGeometryClock });
                meshFreeBytes += oldest->bytes;
                meshGeometryBytes -= oldest->bytes;
            }
            const auto range = meshGeometryIndex.equal_range(oldest->hash);
            for(auto it = range.first; it != range.second; ++it) {
                if(it->second == oldest) {
                    meshGeometryIndex.erase(it);
                    break;
                }
            }
            meshGeometryCache.pop_front();
            ++Transfers().meshCacheEvictions;
        }
        while(meshGeometryBytes + meshFreeBytes > kByteLimit &&
              !meshFreeBuffers.empty()) {
            auto oldest = std::min_element(
                meshFreeBuffers.begin(), meshFreeBuffers.end(),
                [](const MeshBufferSlot &lhs, const MeshBufferSlot &rhs) {
                    return lhs.lastUsed < rhs.lastUsed;
                });
            if(oldest->buffer)
                SDL_ReleaseGPUBuffer(dev, oldest->buffer);
            meshFreeBytes -= oldest->bytes;
            meshFreeBuffers.erase(oldest);
        }
        Transfers().meshCacheBytes =
            static_cast<long long>(meshGeometryBytes + meshFreeBytes);
        krkr::render_metrics::SetMeshCacheBytes(
            static_cast<long long>(meshGeometryBytes + meshFreeBytes));
    }

    bool Device::ResampleArea(Texture &dst, Texture &src, int sx, int sy,
                              int sw, int sh, int dw, int dh) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(src.GetFormat() != TVPTextureFormat::RGBA ||
           dst.GetFormat() != TVPTextureFormat::RGBA) {
            lastError = "area resample needs RGBA textures";
            return false;
        }
        if(sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0 || sx < 0 || sy < 0) {
            lastError = "area resample needs positive rect sizes";
            return false;
        }
        // 软件只有"两个方向都不放大"才走 resizeArea；只要有一个方向放大就
        // 退化成 Linear 的 FilterAxis（调用方按这条判断派发到
        // ResampleWeighted(Linear)）。
        if(dw > sw || dh > sh) {
            lastError = "area resample only shrinks";
            return false;
        }
        if(sx + sw > static_cast<int>(src.GetWidth()) ||
           sy + sh > static_cast<int>(src.GetHeight()) ||
           dw > static_cast<int>(dst.GetWidth()) ||
           dh > static_cast<int>(dst.GetHeight())) {
            lastError = "area resample rect out of bounds";
            return false;
        }
        // 软件 resizeArea 的两条数值路径，必须分别复刻：整数倍走整数累加 +
        // 统一取整（2x2 特例 (sum+2)>>2），其余走 areaAxis 的浮点变长权重。
        const bool integer = sw % dw == 0 && sh % dh == 0;
        auto *x = GetAreaWeight(areaX, sw, dw, integer);
        if(!x)
            return false;
        auto *y = GetAreaWeight(areaY, sh, dh, integer);
        if(!y)
            return false;
        const int kx = sw / dw, ky = sh / dh;
        const int roundMode = !integer ? 0 : (kx == 2 && ky == 2 ? 2 : 1);
        const float scale = integer ? 1.f / (static_cast<float>(kx) * ky) : 1.f;
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        // 水平趟中间结果是浮点：垂直趟要先按行加权求和、再乘行权重累加，存
        // 成 8 位会把软件那一步的 float 结果截断。行数按源矩形高分配（垂直
        // 趟按源行号取）。
        void *scratch = AreaScratchHandle(dw, sh);
        if(!scratch) {
            if(lastError.empty())
                lastError = "area scratch unavailable";
            return false;
        }
        if(!src.Upload()) {
            lastError = "texture upload failed";
            return false;
        }
        // dst 是 GPU 侧暂存纹理（ResampleScratch）：只分配、不上传镜像。
        if(!dst.EnsureAllocated()) {
            lastError = "area dst alloc failed";
            return false;
        }

        if(!areaHorizontal) {
            SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                             VertexBlob(), 0, lastError);
            const ShaderBlob fsBlob = AreaFragmentBlob();
            SDL_GPUShaderCreateInfo fsInfo{};
            fsInfo.code_size = fsBlob.size;
            fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
            fsInfo.entrypoint = fsBlob.entrypoint;
            fsInfo.format = fsBlob.format;
            fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
            fsInfo.num_samplers = 2;
            // 槽 0 = 源原点，槽 1 = 抽头数/轴/取整模式/scale。
            fsInfo.num_uniform_buffers = 2;
            SDL_GPUShader *fs = SDL_CreateGPUShader(dev, &fsInfo);
            auto makePipeline = [&](SDL_GPUTextureFormat format) {
                SDL_GPUGraphicsPipelineCreateInfo pipe{};
                pipe.vertex_shader = vs;
                pipe.fragment_shader = fs;
                pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
                pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
                pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
                pipe.rasterizer_state.front_face =
                    SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
                SDL_GPUColorTargetDescription col{};
                col.format = format;
                col.blend_state.enable_blend = false;
                pipe.target_info.color_target_descriptions = &col;
                pipe.target_info.num_color_targets = 1;
                return CreateGraphicsPipelineMeasured(dev, &pipe);
            };
            SDL_GPUGraphicsPipeline *pipeF32 = (vs && fs)
                ? makePipeline(SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT)
                : nullptr;
            SDL_GPUGraphicsPipeline *pipeR8 = pipeF32
                ? makePipeline(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM)
                : nullptr;
            if(vs)
                SDL_ReleaseGPUShader(dev, vs);
            if(fs)
                SDL_ReleaseGPUShader(dev, fs);
            if(!pipeF32 || !pipeR8) {
                lastError =
                    std::string("pipeline(area) failed: ") + SDL_GetError();
                if(pipeF32)
                    SDL_ReleaseGPUGraphicsPipeline(dev, pipeF32);
                if(pipeR8)
                    SDL_ReleaseGPUGraphicsPipeline(dev, pipeR8);
                return false;
            }
            areaHorizontal = pipeF32;
            areaVertical = pipeR8;
            Transfers().pipelineBuilds += 2;
        } else {
            Transfers().pipelineHits += 2;
        }
        auto *sampler = NearestSampler();
        SDL_GPUCommandBuffer *cmd =
            sampler ? frame_stats::AcquireGPUCommandBuffer(dev) : nullptr;
        if(!sampler || !cmd) {
            lastError = "area command buffer failed";
            return false;
        }
        // 一趟绘制：push 槽 0（抽头数/轴/取整模式/scale）与槽 1（源原点），
        // 绑定 2 个采样器（抽头表、源）。槽序 = binding 号 = MSL buffer(N) /
        // texture(N)，见 gpu_area.frag 与 GpuShaders.h 的 main0 签名。
        auto drawPass = [&](SDL_GPUTexture *target,
                            SDL_GPUGraphicsPipeline *pipe, int w, int h,
                            float originX, float originY, int taps,
                            int vertical, int mode, float scaleValue,
                            SDL_GPUTexture *weights,
                            SDL_GPUTexture *srcTexture) {
            SDL_GPUColorTargetInfo targetInfo{};
            targetInfo.texture = target;
            targetInfo.load_op = SDL_GPU_LOADOP_DONT_CARE;
            targetInfo.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass *pass =
                frame_stats::BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
            const float params[4] = { static_cast<float>(taps),
                                      vertical ? 1.0f : 0.0f,
                                      static_cast<float>(mode), scaleValue };
            SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params));
            const float origin[4] = { originX, originY, 0.0f, 0.0f };
            SDL_PushGPUFragmentUniformData(cmd, 1, origin, sizeof(origin));
            SDL_GPUTextureSamplerBinding bindings[2];
            bindings[0].texture = weights;
            bindings[0].sampler = sampler;
            bindings[1].texture = srcTexture;
            bindings[1].sampler = sampler;
            SDL_GPUViewport viewport{
                0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h),
                0.0f, 1.0f
            };
            SDL_SetGPUViewport(pass, &viewport);
            SDL_Rect scissor{ 0, 0, w, h };
            SDL_SetGPUScissor(pass, &scissor);
            SDL_BindGPUGraphicsPipeline(pass, pipe);
            SDL_BindGPUFragmentSamplers(pass, 0, bindings, 2);
            frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
            SDL_EndGPURenderPass(pass);
        };
        auto *srcHandle = static_cast<SDL_GPUTexture *>(src.GpuHandle());
        // 水平趟：中间纹理 (dw, sh)，源从图层纹理的 (sx,sy) 起，不做取整。
        drawPass(static_cast<SDL_GPUTexture *>(scratch), areaHorizontal, dw, sh,
                 static_cast<float>(sx), static_cast<float>(sy), x->taps, 0,
                 roundMode, 1.0f, x->texture, srcHandle);
        // 垂直趟：目标 (dw, dh)，源是中间纹理（行号即源行号，不加原点）。
        drawPass(static_cast<SDL_GPUTexture *>(dst.GpuHandle()), areaVertical,
                 dw, dh, 0.0f, 0.0f, y->taps, 1, roundMode, scale, y->texture,
                 static_cast<SDL_GPUTexture *>(scratch));

        const bool submitted = SubmitWithPendingUploads(
            cmd, krkr::render_metrics::SubmitReason::Draw);
        if(!submitted)
            lastError = std::string("area submit failed: ") + SDL_GetError();
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    namespace {
        constexpr int kLutSize = 256;
    } // namespace
    bool Device::EnsureLookupTables() {
        if(opacityOnOpacityTable && negativeMulTable)
            return true;
        if(!Valid())
            return false;
        // 原样上传 tvpgl.cpp 生成的两张 256x256 表（R8，不做任何重算）。
        if(!opacityOnOpacityTable) {
            opacityOnOpacityTable = std::make_unique<Texture>(
                *this, kLutSize, kLutSize, TVPOpacityOnOpacityTable, kLutSize,
                false, TVPTextureFormat::Gray);
            ++lookupTableAllocs;
            if(!opacityOnOpacityTable->Upload()) {
                opacityOnOpacityTable.reset();
                lastError = "opacity-on-opacity table upload failed";
                return false;
            }
        }
        if(!negativeMulTable) {
            negativeMulTable = std::make_unique<Texture>(
                *this, kLutSize, kLutSize, TVPNegativeMulTable, kLutSize, false,
                TVPTextureFormat::Gray);
            ++lookupTableAllocs;
            if(!negativeMulTable->Upload()) {
                negativeMulTable.reset();
                lastError = "negative-mul table upload failed";
                return false;
            }
        }
        return true;
    }

    const Texture *Device::OpacityOnOpacityTable() {
        if(!EnsureLookupTables())
            return nullptr;
        return opacityOnOpacityTable.get();
    }

    const Texture *Device::NegativeMulTable() {
        if(!EnsureLookupTables())
            return nullptr;
        return negativeMulTable.get();
    }

    // ------------------------------------------------------------------
    // G7b：模板（深度/模板附件，格式见 DepthStencilFormat()）
    // ------------------------------------------------------------------
    // 一次性探针：建 2x2 的 RGBA 目标 + 深度/模板附件，用"stencil 比较 NEVER"
    // 画一笔满屏三角形。stencil 生效时一个像素都不该被写；被写说明整段
    // depth-stencil 是惰性的（SDL 3.4.x + Vulkan 实测如此），此时必须如实
    // 报告"没有模板能力"，让调用方走不依赖模板的路径。
    bool Device::StencilCapable() {
        if(stencilProbed)
            return stencilCapable;
        stencilProbed = true;
        stencilCapable = false;
        if(!Valid())
            return false;
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        constexpr int kProbeSize = 2;
        // 颜色目标与模板附件：都用一次性纹理，探完即释放。
        Texture probeColor(*this, kProbeSize, kProbeSize, nullptr,
                           kProbeSize * 4, true);
        if(!probeColor.EnsureAllocated())
            return false;
        auto *color = static_cast<SDL_GPUTexture *>(probeColor.GpuHandle());
        SDL_GPUTextureCreateInfo dsInfo{};
        dsInfo.type = SDL_GPU_TEXTURETYPE_2D;
        dsInfo.format = DepthStencilFormat();
        dsInfo.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
        dsInfo.width = kProbeSize;
        dsInfo.height = kProbeSize;
        dsInfo.layer_count_or_depth = 1;
        dsInfo.num_levels = 1;
        dsInfo.sample_count = SDL_GPU_SAMPLECOUNT_1;
        SDL_GPUTexture *ds = SDL_CreateGPUTexture(dev, &dsInfo);
        if(!ds)
            return false;
        // 着色器与管线：与 FillRect 同源（纯色片元 + 满屏三角形）。
        SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                         VertexBlob(), 0, lastError);
        const ShaderBlob fsBlob = FillFragmentBlob();
        SDL_GPUShaderCreateInfo fsInfo{};
        fsInfo.code_size = fsBlob.size;
        fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
        fsInfo.entrypoint = fsBlob.entrypoint;
        fsInfo.format = fsBlob.format;
        fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        fsInfo.num_uniform_buffers = 1;
        SDL_GPUShader *fs = SDL_CreateGPUShader(dev, &fsInfo);
        bool drawn = false;
        if(vs && fs) {
            SDL_GPUGraphicsPipelineCreateInfo pipe{};
            pipe.vertex_shader = vs;
            pipe.fragment_shader = fs;
            pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            pipe.rasterizer_state.front_face =
                SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
            pipe.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
            SDL_GPUColorTargetDescription col{};
            col.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            pipe.target_info.color_target_descriptions = &col;
            pipe.target_info.num_color_targets = 1;
            auto &dsState = pipe.depth_stencil_state;
            dsState.compare_op = SDL_GPU_COMPAREOP_ALWAYS;
            dsState.enable_depth_test = false;
            dsState.enable_depth_write = false;
            dsState.enable_stencil_test = true;
            dsState.compare_mask = 0xff;
            dsState.write_mask = 0xff;
            // NEVER：模板测试真的生效时，一个像素都不通过。
            auto &front = dsState.front_stencil_state;
            front.compare_op = SDL_GPU_COMPAREOP_NEVER;
            front.fail_op = SDL_GPU_STENCILOP_KEEP;
            front.pass_op = SDL_GPU_STENCILOP_KEEP;
            front.depth_fail_op = SDL_GPU_STENCILOP_KEEP;
            dsState.back_stencil_state = front;
            pipe.target_info.has_depth_stencil_target = true;
            pipe.target_info.depth_stencil_format = DepthStencilFormat();
            SDL_GPUGraphicsPipeline *pipeline =
                CreateGraphicsPipelineMeasured(dev, &pipe);
            if(pipeline) {
                SDL_GPUCommandBuffer *cmd =
                    frame_stats::AcquireGPUCommandBuffer(dev);
                if(cmd) {
                    SDL_GPUColorTargetInfo target{};
                    target.texture = color;
                    target.clear_color = SDL_FColor{ 0.0f, 0.0f, 0.0f, 1.0f };
                    target.load_op = SDL_GPU_LOADOP_CLEAR;
                    target.store_op = SDL_GPU_STOREOP_STORE;
                    SDL_GPUDepthStencilTargetInfo dsTarget{};
                    dsTarget.texture = ds;
                    dsTarget.clear_depth = 1.0f;
                    dsTarget.clear_stencil = 0;
                    dsTarget.load_op = SDL_GPU_LOADOP_CLEAR;
                    dsTarget.store_op = SDL_GPU_STOREOP_STORE;
                    dsTarget.stencil_load_op = SDL_GPU_LOADOP_CLEAR;
                    dsTarget.stencil_store_op = SDL_GPU_STOREOP_STORE;
                    SDL_GPURenderPass *pass = frame_stats::BeginGPURenderPass(
                        cmd, &target, 1, &dsTarget);
                    if(pass) {
                        const float green[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
                        SDL_PushGPUFragmentUniformData(cmd, 0, green,
                                                       sizeof(green));
                        SDL_GPUViewport viewport{
                            0.0f, 0.0f, float(kProbeSize), float(kProbeSize),
                            0.0f, 1.0f
                        };
                        SDL_SetGPUViewport(pass, &viewport);
                        SDL_Rect scissor{ 0, 0, kProbeSize, kProbeSize };
                        SDL_SetGPUScissor(pass, &scissor);
                        SDL_BindGPUGraphicsPipeline(pass, pipeline);
                        SDL_SetGPUStencilReference(pass, 0xff);
                        frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
                        SDL_EndGPURenderPass(pass);
                        drawn =
                            SubmitWithPendingUploads(
                                cmd,
                                krkr::render_metrics::SubmitReason::Draw) != 0;
                    } else {
                        SubmitWithPendingUploads(
                            cmd, krkr::render_metrics::SubmitReason::Draw);
                    }
                }
                SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            }
        }
        if(vs)
            SDL_ReleaseGPUShader(dev, vs);
        if(fs)
            SDL_ReleaseGPUShader(dev, fs);
        if(drawn) {
            // 读回一个像素：绿色 = 模板没挡住 → 惰性。
            probeColor.MarkGpuModified();
            if(probeColor.Download()) {
                const auto *row = static_cast<const uint8_t *>(
                    probeColor.GetScanLineForRead(0));
                if(row) {
                    const bool unchanged = row[0] == 0 && row[1] == 0 &&
                        row[2] == 0 && row[3] == 255;
                    stencilCapable = unchanged;
                }
            }
        }
        SDL_ReleaseGPUTexture(dev, ds);
        return stencilCapable;
    }
    bool Device::BeginStencil(int width, int height) {
        if(!Valid() || width <= 0 || height <= 0) {
            lastError = "stencil needs a positive target size";
            return false;
        }
        if(!StencilCapable()) {
            lastError = "this device cannot do depth-stencil attachments";
            return false;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        stencilTextureUsed = scratchEpoch;
        // 与 SnapshotScratch / 重采样 scratch 同一套策略：只增不减地复用，尺寸
        // 不够才重建。单独持有一块附件，不与其它 cache 共用句柄（避免两套缓存
        // 各持一份同尺寸附件）。
        if(!stencilTexture || stencilWidth < width || stencilHeight < height) {
            const SDL_GPUTextureFormat format = DepthStencilFormat();
            if(stencilTexture) {
                krkr::render_metrics::AdjustRawTextureBytes(
                    -RawTexelTextureBytes(format, stencilWidth, stencilHeight));
                SDL_ReleaseGPUTexture(
                    dev, static_cast<SDL_GPUTexture *>(stencilTexture));
                stencilTexture = nullptr;
                stencilWidth = stencilHeight = 0;
            }
            SDL_GPUTextureCreateInfo info{};
            info.type = SDL_GPU_TEXTURETYPE_2D;
            info.format = format;
            info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
            info.width = static_cast<Uint32>(width);
            info.height = static_cast<Uint32>(height);
            info.layer_count_or_depth = 1;
            info.num_levels = 1;
            info.sample_count = SDL_GPU_SAMPLECOUNT_1;
            stencilTexture = SDL_CreateGPUTexture(dev, &info);
            if(!stencilTexture) {
                lastError =
                    std::string("stencil attachment failed: ") + SDL_GetError();
                return false;
            }
            krkr::render_metrics::AdjustRawTextureBytes(
                RawTexelTextureBytes(format, width, height));
            stencilWidth = width;
            stencilHeight = height;
            ++stencilAllocs;
        }
        // 清 0：一次只有深度/模板附件的 render pass（load_op=CLEAR）。
        SDL_GPUCommandBuffer *cmd = frame_stats::AcquireGPUCommandBuffer(dev);
        if(!cmd) {
            lastError = "stencil command buffer failed";
            return false;
        }
        SDL_GPUDepthStencilTargetInfo ds{};
        ds.texture = static_cast<SDL_GPUTexture *>(stencilTexture);
        ds.clear_depth = 1.0f;
        ds.clear_stencil = 0;
        ds.load_op = SDL_GPU_LOADOP_CLEAR;
        ds.store_op = SDL_GPU_STOREOP_STORE;
        ds.stencil_load_op = SDL_GPU_LOADOP_CLEAR;
        ds.stencil_store_op = SDL_GPU_STOREOP_STORE;
        ds.cycle = false;
        SDL_GPURenderPass *pass =
            frame_stats::BeginGPURenderPass(cmd, nullptr, 0, &ds);
        if(!pass) {
            SubmitWithPendingUploads(cmd,
                                     krkr::render_metrics::SubmitReason::Draw);
            lastError = "stencil clear pass failed";
            return false;
        }
        SDL_EndGPURenderPass(pass);
        if(!SubmitWithPendingUploads(
               cmd, krkr::render_metrics::SubmitReason::Draw)) {
            lastError = "stencil clear submit failed";
            return false;
        }
        SetStencilState(0, 0, 0);
        stencilActive = true;
        return true;
    }

    void Device::EndStencil() { stencilActive = false; }

    void Device::SetStencilState(int compare, int ref, int writeMask) {
        // compare 与 SDL_GPUCompareOp 的数值对齐（0 表示不启用模板测试）。
        stencilCompare = compare < 0 || compare > 8 ? 0 : compare;
        stencilRef = ref < 0 ? 0 : (ref > 255 ? 255 : ref);
        stencilWriteMask =
            writeMask < 0 ? 0 : (writeMask > 255 ? 255 : writeMask);
    }

    bool
    Device::ApplyStencilState(SDL_GPUGraphicsPipelineCreateInfo &pipe) const {
        const bool useStencil = stencilActive && stencilCompare != 0;
        if(!useStencil)
            return false;
        auto &ds = pipe.depth_stencil_state;
        // 深度测试关掉，但 compare_op 必须是个合法枚举：填 INVALID(0) 时实测
        // SDL 会把整段深度/模板状态一起丢掉（模板测试静默失效，ALWAYS/NEVER
        // 都画得出来）。
        ds.compare_op = SDL_GPU_COMPAREOP_ALWAYS;
        ds.enable_depth_test = false;
        ds.enable_depth_write = false;
        // 附件样本数是 1：管线的多重采样状态必须一致（否则 Vulkan 认为深度/模板
        // 附件与管线不匹配）。
        pipe.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        ds.enable_stencil_test = true;
        ds.compare_mask = 0xff;
        ds.write_mask = static_cast<Uint8>(stencilWriteMask);
        // GL 的 (KEEP, REPLACE, REPLACE)：测试失败保持，通过或深度失败写 ref。
        // depth test 关闭，所以 depth_fail 实际不会发生，保持与 GL 同一张表。
        ds.front_stencil_state.compare_op =
            static_cast<SDL_GPUCompareOp>(stencilCompare);
        ds.front_stencil_state.fail_op = SDL_GPU_STENCILOP_KEEP;
        ds.front_stencil_state.pass_op = SDL_GPU_STENCILOP_REPLACE;
        ds.front_stencil_state.depth_fail_op = SDL_GPU_STENCILOP_REPLACE;
        ds.back_stencil_state = ds.front_stencil_state;
        // 绑定模板附件的管线必须声明附件格式，否则 SDL_GPU/Vulkan 拒绝。
        pipe.target_info.has_depth_stencil_target = true;
        pipe.target_info.depth_stencil_format = DepthStencilFormat();
        return true;
    }

    bool Device::StencilFits(const Texture &dst) {
        if(!stencilActive)
            return true;
        if(static_cast<int>(dst.GetWidth()) > stencilWidth ||
           static_cast<int>(dst.GetHeight()) > stencilHeight) {
            lastError = "stencil attachment is smaller than the target";
            return false;
        }
        return true;
    }

    bool Device::ColorMap(Texture &dst, Texture &mask, ColorMapOp op,
                          uint32_t color, int opacity,
                          const BlendRegion &region) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(mask.GetFormat() != TVPTextureFormat::Gray ||
           dst.GetFormat() != TVPTextureFormat::RGBA) {
            lastError = "ColorMap needs a Gray mask and an RGBA target";
            return false;
        }
        if(!EnsureLookupTables())
            return false;
        if(!dst.Upload() || !mask.Upload()) {
            lastError = "texture upload failed";
            return false;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        if(!colorMapPipeline) {
            SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                             VertexBlob(), 0, lastError);
            const ShaderBlob fsBlob = ColorMapFragmentBlob();
            SDL_GPUShaderCreateInfo fsInfo{};
            fsInfo.code_size = fsBlob.size;
            fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
            fsInfo.entrypoint = fsBlob.entrypoint;
            fsInfo.format = fsBlob.format;
            fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
            fsInfo.num_samplers = 4;
            fsInfo.num_uniform_buffers = 2;
            SDL_GPUShader *fs = SDL_CreateGPUShader(dev, &fsInfo);
            if(!vs || !fs) {
                if(vs)
                    SDL_ReleaseGPUShader(dev, vs);
                if(fs)
                    SDL_ReleaseGPUShader(dev, fs);
                return false;
            }
            SDL_GPUGraphicsPipelineCreateInfo pipe{};
            pipe.vertex_shader = vs;
            pipe.fragment_shader = fs;
            pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            pipe.rasterizer_state.front_face =
                SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
            SDL_GPUColorTargetDescription col{};
            col.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            // 着色器已经算出最终像素（含 alpha），不开固定管线混合。
            col.blend_state.enable_blend = false;
            pipe.target_info.color_target_descriptions = &col;
            pipe.target_info.num_color_targets = 1;
            colorMapPipeline = CreateGraphicsPipelineMeasured(dev, &pipe);
            SDL_ReleaseGPUShader(dev, vs);
            SDL_ReleaseGPUShader(dev, fs);
            if(!colorMapPipeline) {
                lastError =
                    std::string("pipeline(colormap) failed: ") + SDL_GetError();
                return false;
            }
            ++Transfers().pipelineBuilds;
        } else {
            ++Transfers().pipelineHits;
        }
        auto *sampler = NearestSampler();
        if(!sampler)
            return false;
        // 先编码目标快照，再在同一命令缓冲里采样。重叠字形也必须逐笔
        // 读取前一笔的结果，不能把所有快照提到批次开头。
        auto *cmd = AcquireDraw(dev);
        if(!cmd)
            return false;
        Texture *snapshot = MakeSnapshot(*this, dst, region, lastError, cmd);
        if(!snapshot) {
            AbortDraw(cmd);
            return false;
        }
        // 槽序与生成的 MSL 一致（RectParams 在前、Params 在后；见
        // gpu_colormap.frag 的注释与单测）。字形合成保持 1:1 契约。
        const float rectParams[4] = { static_cast<float>(region.x),
                                      static_cast<float>(region.y),
                                      static_cast<float>(region.srcX),
                                      static_cast<float>(region.srcY) };
        SDL_PushGPUFragmentUniformData(cmd, 0, rectParams, sizeof(rectParams));
        const uint32_t params[3] = { static_cast<uint32_t>(op),
                                     static_cast<uint32_t>(opacity), color };
        SDL_PushGPUFragmentUniformData(cmd, 1, params, sizeof(params));

        // 绑定顺序必须与生成的 MSL 一致：spirv-cross 按首次使用分配 texture
        // 索引，而查表助手函数写在 main 之前，于是顺序是
        //   uOpacityOnOpacity(0), uNegativeMul(1), uMask(2), uDst(3)。
        // 改着色器后务必看 GpuShaders.h 的 main0 签名；ApplyColorMap 单测会
        // 在顺序错时立刻失败。
        SDL_GPUTextureSamplerBinding bindings[4];
        bindings[0].texture =
            static_cast<SDL_GPUTexture *>(opacityOnOpacityTable->GpuHandle());
        bindings[0].sampler = sampler;
        bindings[1].texture =
            static_cast<SDL_GPUTexture *>(negativeMulTable->GpuHandle());
        bindings[1].sampler = sampler;
        bindings[2].texture = static_cast<SDL_GPUTexture *>(mask.GpuHandle());
        bindings[2].sampler = sampler;
        bindings[3].texture =
            static_cast<SDL_GPUTexture *>(snapshot->GpuHandle());
        bindings[3].sampler = sampler;

        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass *pass =
            frame_stats::BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
        if(region.w > 0 && region.h > 0 &&
           (region.x != 0 || region.y != 0 ||
            region.w != static_cast<int>(dst.GetWidth()) ||
            region.h != static_cast<int>(dst.GetHeight()))) {
            SDL_GPUViewport viewport{ static_cast<float>(region.x),
                                      static_cast<float>(region.y),
                                      static_cast<float>(region.w),
                                      static_cast<float>(region.h),
                                      0.0f,
                                      1.0f };
            SDL_SetGPUViewport(pass, &viewport);
            SDL_Rect scissor{ region.x, region.y, region.w, region.h };
            SDL_SetGPUScissor(pass, &scissor);
        }
        SDL_BindGPUGraphicsPipeline(pass, colorMapPipeline);
        SDL_BindGPUFragmentSamplers(pass, 0, bindings, 4);
        frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        const bool submitted = FinishDraw(cmd);
        if(!submitted)
            lastError =
                std::string("colormap submit failed: ") + SDL_GetError();
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }

    bool Device::UnivTransBlend(Texture &dst, Texture &src1, Texture &src2,
                                Texture &rule, const tjs_uint8 *blendTable,
                                int variant, bool switchPath, int src1lv,
                                int src2lv, int dx, int dy, int s1x, int s1y,
                                int s2x, int s2y, int rx, int ry, int w,
                                int h) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(dst.GetFormat() != TVPTextureFormat::RGBA ||
           src1.GetFormat() != TVPTextureFormat::RGBA ||
           src2.GetFormat() != TVPTextureFormat::RGBA ||
           rule.GetFormat() != TVPTextureFormat::Gray) {
            lastError = "UnivTransBlend needs RGBA operands and a Gray rule";
            return false;
        }
        if(!blendTable) {
            lastError = "UnivTransBlend needs the software BlendTable";
            return false;
        }
        if(variant < 0 || variant > 2) {
            lastError = "UnivTransBlend variant out of range";
            return false;
        }
        // _d 的两张查表（TVPOpacityOnOpacityTable / TVPNegativeMulTable）由
        // Device 常驻上传；_c/_a 用不到，但绑定槽固定，一并准备。
        if(variant == 1 && !EnsureLookupTables())
            return false;
        if(w <= 0 || h <= 0 || dx < 0 || dy < 0 ||
           dx + w > static_cast<int>(dst.GetWidth()) ||
           dy + h > static_cast<int>(dst.GetHeight()) || s1x < 0 || s1y < 0 ||
           s1x + w > static_cast<int>(src1.GetWidth()) ||
           s1y + h > static_cast<int>(src1.GetHeight()) || s2x < 0 || s2y < 0 ||
           s2x + w > static_cast<int>(src2.GetWidth()) ||
           s2y + h > static_cast<int>(src2.GetHeight()) || rx < 0 || ry < 0 ||
           rx + w > static_cast<int>(rule.GetWidth()) ||
           ry + h > static_cast<int>(rule.GetHeight())) {
            lastError = "UnivTransBlend out of bounds";
            return false;
        }
        // 表：软件在写 phase 时用 TVPInitUnivTransBlendTable 生成后留在方法类
        // 里，这里原样上传成 R8 256x1（按内容缓存，phase 不变就不重建纹理）。
        // 绝不在这里按 (phase, vague) 重算：软件写 vague 时不重算表，重算会在
        // "写完 phase 又改 vague"的帧上与软件取到不同的表。
        if(!univTransTableValid ||
           std::memcmp(univTransTableBytes, blendTable,
                       sizeof(univTransTableBytes)) != 0) {
            std::memcpy(univTransTableBytes, blendTable,
                        sizeof(univTransTableBytes));
            univTransTable.reset();
            univTransTable =
                std::make_unique<Texture>(*this, 256, 1, univTransTableBytes,
                                          256, false, TVPTextureFormat::Gray);
            univTransTableValid = univTransTable->Upload();
            if(!univTransTableValid) {
                univTransTable.reset();
                lastError = "UnivTransBlend table upload failed";
                return false;
            }
        }
        if(!dst.Upload() || !src1.Upload() || !src2.Upload() ||
           !rule.Upload()) {
            lastError = "texture upload failed";
            return false;
        }

        auto *dev = static_cast<SDL_GPUDevice *>(device);
        SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                         VertexBlob(), 0, lastError);
        const ShaderBlob fsBlob = UnivTransFragmentBlob();
        SDL_GPUShaderCreateInfo fsInfo{};
        fsInfo.code_size = fsBlob.size;
        fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
        fsInfo.entrypoint = fsBlob.entrypoint;
        fsInfo.format = fsBlob.format;
        fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        fsInfo.num_samplers = 6;
        fsInfo.num_uniform_buffers = 3;
        SDL_GPUShader *fs = SDL_CreateGPUShader(dev, &fsInfo);
        if(!vs || !fs) {
            if(vs)
                SDL_ReleaseGPUShader(dev, vs);
            if(fs)
                SDL_ReleaseGPUShader(dev, fs);
            return false;
        }
        SDL_GPUGraphicsPipelineCreateInfo pipe{};
        pipe.vertex_shader = vs;
        pipe.fragment_shader = fs;
        pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pipe.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        SDL_GPUColorTargetDescription col{};
        col.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        // 着色器已经算出最终像素，不开固定管线混合；目标其余像素用 LOAD 保留。
        col.blend_state.enable_blend = false;
        pipe.target_info.color_target_descriptions = &col;
        pipe.target_info.num_color_targets = 1;
        SDL_GPUGraphicsPipeline *pipeline =
            CreateGraphicsPipelineMeasured(dev, &pipe);
        SDL_ReleaseGPUShader(dev, vs);
        SDL_ReleaseGPUShader(dev, fs);
        if(!pipeline) {
            lastError =
                std::string("pipeline(univtrans) failed: ") + SDL_GetError();
            return false;
        }
        SDL_GPUSamplerCreateInfo si{};
        si.min_filter = SDL_GPU_FILTER_NEAREST;
        si.mag_filter = SDL_GPU_FILTER_NEAREST;
        si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        si.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        si.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        SDL_GPUSampler *sampler = SDL_CreateGPUSampler(dev, &si);
        if(!sampler) {
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }
        SDL_GPUCommandBuffer *cmd = frame_stats::AcquireGPUCommandBuffer(dev);
        if(!cmd) {
            SDL_ReleaseGPUSampler(dev, sampler);
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }
        // 槽 0：目标原点与 src1 原点；槽 1：src2 原点与规则掩码原点。每槽
        // 16 字节，槽序与 gpu_univtrans.frag 的 RectA/RectB 一致。
        const float rectA[4] = { static_cast<float>(dx), static_cast<float>(dy),
                                 static_cast<float>(s1x),
                                 static_cast<float>(s1y) };
        SDL_PushGPUFragmentUniformData(cmd, 0, rectA, sizeof(rectA));
        const float rectB[4] = { static_cast<float>(s2x),
                                 static_cast<float>(s2y),
                                 static_cast<float>(rx),
                                 static_cast<float>(ry) };
        SDL_PushGPUFragmentUniformData(cmd, 1, rectB, sizeof(rectB));
        const int32_t params[4] = { variant, switchPath ? 1 : 0, src1lv,
                                    src2lv };
        SDL_PushGPUFragmentUniformData(cmd, 2, params, sizeof(params));

        // 绑定顺序必须与生成的 MSL/SPIR-V 一致：binding 号就是 texture 槽号
        // （spirv-cross 把 set 2 的 binding N 映射成 texture(N)）。
        SDL_GPUTextureSamplerBinding bindings[6];
        bindings[0].texture = static_cast<SDL_GPUTexture *>(src1.GpuHandle());
        bindings[0].sampler = sampler;
        bindings[1].texture = static_cast<SDL_GPUTexture *>(src2.GpuHandle());
        bindings[1].sampler = sampler;
        bindings[2].texture = static_cast<SDL_GPUTexture *>(rule.GpuHandle());
        bindings[2].sampler = sampler;
        bindings[3].texture =
            static_cast<SDL_GPUTexture *>(univTransTable->GpuHandle());
        bindings[3].sampler = sampler;
        // _d 的两张常驻表；_c/_a 不读，但绑定顺序必须与 binding 号一致。
        const Texture *opacityTable = OpacityOnOpacityTable();
        const Texture *negativeTable = NegativeMulTable();
        bindings[4].texture = static_cast<SDL_GPUTexture *>(
            opacityTable ? opacityTable->GpuHandle()
                         : univTransTable->GpuHandle());
        bindings[4].sampler = sampler;
        bindings[5].texture = static_cast<SDL_GPUTexture *>(
            negativeTable ? negativeTable->GpuHandle()
                          : univTransTable->GpuHandle());
        bindings[5].sampler = sampler;

        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass *pass =
            frame_stats::BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
        if(dx != 0 || dy != 0 || w != static_cast<int>(dst.GetWidth()) ||
           h != static_cast<int>(dst.GetHeight())) {
            SDL_GPUViewport viewport{ static_cast<float>(dx),
                                      static_cast<float>(dy),
                                      static_cast<float>(w),
                                      static_cast<float>(h),
                                      0.0f,
                                      1.0f };
            SDL_SetGPUViewport(pass, &viewport);
            SDL_Rect scissor{ dx, dy, w, h };
            SDL_SetGPUScissor(pass, &scissor);
        }
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_BindGPUFragmentSamplers(pass, 0, bindings, 6);
        frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        const bool submitted = SubmitWithPendingUploads(
            cmd, krkr::render_metrics::SubmitReason::Draw);
        if(!submitted)
            lastError =
                std::string("univtrans submit failed: ") + SDL_GetError();
        SDL_ReleaseGPUSampler(dev, sampler);
        SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    namespace {
        // 把一张 R8 表按 (width,height) 原样上传成常驻纹理。
        bool UploadR8Table(Device &device, std::unique_ptr<Texture> &slot,
                           const uint8_t *bytes, int width, int height,
                           const char *what, std::string &lastError) {
            if(slot)
                return true;
            slot =
                std::make_unique<Texture>(device, width, height, bytes, width,
                                          false, TVPTextureFormat::Gray);
            if(!slot->Upload()) {
                slot.reset();
                lastError = std::string(what) + " table upload failed";
                return false;
            }
            return true;
        }

        // 软件 ImageOps_native.cpp 的 rounded()：四舍六入五取偶，输入是
        // 软件 double 运算的结果。这里只用于 CPU 侧预先算平局取向。
        int RoundedLikeSoftware(double v) {
            const double lo = std::floor(v), fraction = v - lo;
            const int base = static_cast<int>(lo);
            return base + (fraction > .5 || (fraction == .5 && (base & 1)));
        }

        // 软件 boxBlur 的除法参数：area 在 (1, 256] 时
        //   quotient = (1<<23)/area（double），divScale = floor(quotient)，
        //   divDelta = area/2；quotient - divScale < .5 则 ++divDelta，否则
        //   ++divScale。
        void BlurDivParams(int area, int &divScale, int &divDelta) {
            const double quotient = (1 << 23) / static_cast<double>(area);
            divScale = static_cast<int>(std::floor(quotient));
            divDelta = area / 2;
            if(quotient - divScale < .5)
                ++divDelta;
            else
                ++divScale;
        }

        // area > 256 时软件用 double 算 rounded(sum * (1.0/area))。平局
        // （sum = (2k+1)*area/2，k = 0..255）只可能出现在 area 为偶数时；
        // 按同一份 double 运算算出每个 k 的取向：字节 k = 1 表示取 k+1。
        // 结果原样上传成 256x1 R8 表（uAux），着色器只查表。
        void BlurEvenBytes(int area, uint8_t bytes[256]) {
            for(int k = 0; k < 256; ++k)
                bytes[k] = 0;
            if(area % 2 != 0)
                return;
            const double scale = 1.0 / static_cast<double>(area);
            for(int k = 0; k < 256; ++k) {
                const int sum = (2 * k + 1) * area / 2;
                const int rounded =
                    RoundedLikeSoftware(static_cast<double>(sum) * scale);
                bytes[k] = rounded == k + 1 ? 1 : 0;
            }
        }
    } // namespace

    const Texture *Device::DivTable() {
        if(!Valid())
            return nullptr;
        if(!UploadR8Table(*this, divTable, TVPDivTable, 256, 256, "div",
                          lastError))
            return nullptr;
        return divTable.get();
    }

    const Texture *Device::RecipTable() {
        if(!Valid())
            return nullptr;
        // TVPRecipTable256_16 是 256 个 16 位值；软件按 [alpha] 整字读取。
        // 着色器分两次取字节，所以这里拆成 256x2：行 0 = 低字节、行 1 =
        // 高字节。
        if(!recipTable) {
            uint8_t bytes[256 * 2];
            for(int i = 0; i < 256; ++i) {
                bytes[i] = static_cast<uint8_t>(TVPRecipTable256_16[i] & 0xff);
                bytes[256 + i] =
                    static_cast<uint8_t>(TVPRecipTable256_16[i] >> 8);
            }
            if(!UploadR8Table(*this, recipTable, bytes, 256, 2, "recip",
                              lastError))
                return nullptr;
        }
        return recipTable.get();
    }

    bool Device::Filter(Texture &dst, FilterOp op, int x, int y, int w, int h,
                        const uint8_t *gammaTables, int strength) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(w <= 0 || h <= 0 || x < 0 || y < 0 ||
           x + w > static_cast<int>(dst.GetWidth()) ||
           y + h > static_cast<int>(dst.GetHeight())) {
            lastError = "Filter out of bounds";
            return false;
        }
        const bool grayTarget = dst.GetFormat() == TVPTextureFormat::Gray;
        const bool grayOp = op == FilterOp::GrayConstColorAlphaBlend ||
            op == FilterOp::GrayConstColorAlphaBlendD ||
            op == FilterOp::GrayConstColorAlphaBlendA;
        if(grayTarget != grayOp) {
            lastError = grayTarget ? "Filter op needs an RGBA target"
                                   : "Filter needs an RGBA target";
            return false;
        }
        if(!dst.Upload() || !DivTable() || !RecipTable()) {
            lastError = lastError.empty() ? "texture upload failed" : lastError;
            return false;
        }
        // gamma 表：tTVPGLGammaAdjustTempData 是 B[256]、G[256]、R[256]，着色器
        // 按行 0 = R、1 = G、2 = B 取，所以这里重排行序、字节本身不重算。
        std::unique_ptr<Texture> gamma;
        if(op == FilterOp::AdjustGamma || op == FilterOp::AdjustGammaA ||
           op == FilterOp::LightContrast) {
            if(!gammaTables) {
                lastError = "gamma tables missing";
                return false;
            }
            uint8_t rows[3 * 256];
            std::memcpy(rows, gammaTables + 2 * 256, 256); // R
            std::memcpy(rows + 256, gammaTables + 256, 256); // G
            std::memcpy(rows + 2 * 256, gammaTables, 256); // B
            gamma = std::make_unique<Texture>(*this, 256, 3, rows, 256, false,
                                              TVPTextureFormat::Gray);
            if(!gamma->Upload()) {
                lastError = "gamma table upload failed";
                return false;
            }
        }
        Texture *snapshot =
            MakeSnapshot(*this, dst, BlendRegion{ x, y, w, h }, lastError);
        if(!snapshot)
            return false;

        auto *dev = static_cast<SDL_GPUDevice *>(device);
        const bool stencilOn = stencilActive && stencilCompare != 0;
        auto **cached = &filterPipelines[grayTarget ? 1 : 0];
        SDL_GPUGraphicsPipeline *pipeline = stencilOn ? nullptr : *cached;
        auto releasePipeline = [dev](SDL_GPUGraphicsPipeline *value) {
            SDL_ReleaseGPUGraphicsPipeline(dev, value);
        };
        std::unique_ptr<SDL_GPUGraphicsPipeline, decltype(releasePipeline)>
            temporary(nullptr, releasePipeline);
        if(!pipeline) {
            SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                             VertexBlob(), 0, lastError);
            const ShaderBlob fsBlob = FilterFragmentBlob();
            SDL_GPUShaderCreateInfo fsInfo{};
            fsInfo.code_size = fsBlob.size;
            fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
            fsInfo.entrypoint = fsBlob.entrypoint;
            fsInfo.format = fsBlob.format;
            fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
            fsInfo.num_samplers = 5;
            fsInfo.num_uniform_buffers = 4;
            SDL_GPUShader *fs = SDL_CreateGPUShader(dev, &fsInfo);
            if(!vs || !fs) {
                if(vs)
                    SDL_ReleaseGPUShader(dev, vs);
                if(fs)
                    SDL_ReleaseGPUShader(dev, fs);
                return false;
            }
            SDL_GPUGraphicsPipelineCreateInfo pipe{};
            pipe.vertex_shader = vs;
            pipe.fragment_shader = fs;
            pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            pipe.rasterizer_state.front_face =
                SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
            SDL_GPUColorTargetDescription col{};
            col.format = grayTarget ? SDL_GPU_TEXTUREFORMAT_R8_UNORM
                                    : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            col.blend_state.enable_blend = false;
            pipe.target_info.color_target_descriptions = &col;
            pipe.target_info.num_color_targets = 1;
            // G7b：模板激活时把当前状态写进管线。
            ApplyStencilState(pipe);
            pipeline = CreateGraphicsPipelineMeasured(dev, &pipe);
            SDL_ReleaseGPUShader(dev, vs);
            SDL_ReleaseGPUShader(dev, fs);
            if(!pipeline) {
                lastError =
                    std::string("pipeline(filter) failed: ") + SDL_GetError();
                return false;
            }
            if(stencilOn)
                temporary.reset(pipeline);
            else {
                *cached = pipeline;
                ++Transfers().pipelineBuilds;
            }
        } else {
            ++Transfers().pipelineHits;
        }
        auto *sampler = NearestSampler();
        if(!sampler)
            return false;
        SDL_GPUCommandBuffer *cmd = frame_stats::AcquireGPUCommandBuffer(dev);
        if(!cmd)
            return false;
        // 槽序 = 着色器 binding = MSL buffer(N)：0 b(Blur)、1 u(Params)、
        // 2 r(Rect)、3 s(Src)。只占 4 个槽：Vulkan 每阶段只保证 4 个 uniform
        // buffer，第 5 个起在部分驱动上静默读 0（实测）。
        const uint32_t zero4[4] = { 0, 0, 0, 0 };
        SDL_PushGPUFragmentUniformData(cmd, 0, zero4, sizeof(zero4));
        const uint32_t params[4] = { static_cast<uint32_t>(op),
                                     static_cast<uint32_t>(strength), 0, 0 };
        SDL_PushGPUFragmentUniformData(cmd, 1, params, sizeof(params));
        const float rect[4] = { static_cast<float>(x), static_cast<float>(y),
                                static_cast<float>(w), static_cast<float>(h) };
        SDL_PushGPUFragmentUniformData(cmd, 2, rect, sizeof(rect));
        // s.src.zw = 快照纹理的真实尺寸（只增不减复用，可能比矩形大），
        // 着色器用它归一化目标快照的 UV。
        const float src[4] = { 0.0f, 0.0f,
                               static_cast<float>(snapshot->GetWidth()),
                               static_cast<float>(snapshot->GetHeight()) };
        SDL_PushGPUFragmentUniformData(cmd, 3, src, sizeof(src));

        // 采样器槽序 = 着色器 binding = MSL texture(N)：
        // 0 uDivTable、1 uRecipTable、2 uAux、3 uDst、4 uSrc。Filter 不读源，
        // uSrc 绑快照即可。
        SDL_GPUTextureSamplerBinding bindings[5];
        bindings[0].texture =
            static_cast<SDL_GPUTexture *>(divTable->GpuHandle());
        bindings[1].texture =
            static_cast<SDL_GPUTexture *>(recipTable->GpuHandle());
        // uAux 只在 AdjustGamma* 用（gamma
        // 表）；其他算子绑到查表纹理上（不读）。
        bindings[2].texture = gamma
            ? static_cast<SDL_GPUTexture *>(gamma->GpuHandle())
            : static_cast<SDL_GPUTexture *>(divTable->GpuHandle());
        bindings[3].texture =
            static_cast<SDL_GPUTexture *>(snapshot->GpuHandle());
        bindings[4].texture =
            static_cast<SDL_GPUTexture *>(snapshot->GpuHandle());
        for(auto &binding : bindings)
            binding.sampler = sampler;

        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPUDepthStencilTargetInfo stencilInfo{};
        SDL_GPUDepthStencilTargetInfo *stencilPtr = nullptr;
        if(stencilOn) {
            stencilInfo.texture =
                static_cast<SDL_GPUTexture *>(StencilTarget());
            stencilInfo.load_op = SDL_GPU_LOADOP_LOAD;
            stencilInfo.store_op = SDL_GPU_STOREOP_STORE;
            stencilInfo.stencil_load_op = SDL_GPU_LOADOP_LOAD;
            stencilInfo.stencil_store_op = SDL_GPU_STOREOP_STORE;
            stencilPtr = &stencilInfo;
        }
        SDL_GPURenderPass *pass =
            frame_stats::BeginGPURenderPass(cmd, &targetInfo, 1, stencilPtr);
        SDL_GPUViewport viewport{ static_cast<float>(x),
                                  static_cast<float>(y),
                                  static_cast<float>(w),
                                  static_cast<float>(h),
                                  0.0f,
                                  1.0f };
        SDL_SetGPUViewport(pass, &viewport);
        SDL_Rect scissor{ x, y, w, h };
        SDL_SetGPUScissor(pass, &scissor);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_BindGPUFragmentSamplers(pass, 0, bindings, 5);
        frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        const bool submitted = SubmitWithPendingUploads(
            cmd, krkr::render_metrics::SubmitReason::Draw);
        if(!submitted)
            lastError = std::string("filter submit failed: ") + SDL_GetError();
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }

    bool Device::BoxBlur(Texture &dst, Texture &src, int sx, int sy, int sw,
                         int sh, int dx, int dy, int kw, int kh) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(sw <= 0 || sh <= 0 || kw <= 0 || kh <= 0 || sx < 0 || sy < 0 ||
           dx < 0 || dy < 0 || sx + sw > static_cast<int>(src.GetWidth()) ||
           sy + sh > static_cast<int>(src.GetHeight()) ||
           dx + sw > static_cast<int>(dst.GetWidth()) ||
           dy + sh > static_cast<int>(dst.GetHeight())) {
            lastError = "BoxBlur out of bounds";
            return false;
        }
        // 软件面积上限与 ImageOps::BoxBlur 相同（uint32 和不溢出的范围）。
        const int area = kw * kh;
        if(area <= 1 || area > (1 << 23)) {
            lastError = "BoxBlur kernel area out of range";
            return false;
        }
        if(dst.GetFormat() != TVPTextureFormat::RGBA ||
           src.GetFormat() != TVPTextureFormat::RGBA) {
            lastError = "BoxBlur needs RGBA textures";
            return false;
        }
        if(!dst.Upload() || !src.Upload() || !DivTable() || !RecipTable()) {
            lastError = lastError.empty() ? "texture upload failed" : lastError;
            return false;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        // 水平趟结果：每通道一个精确整数（≤ 255*kw < 2^24），用 RGBA32F 搬运。
        // 暂存纹理按尺寸只增不减复用，挂在 Device 上随 Reset() 释放。
        if(!blurScratch || blurScratchWidth < sw || blurScratchHeight < sh) {
            if(blurScratch) {
                krkr::render_metrics::AdjustRawTextureBytes(
                    -RawScratchBytes(blurScratchWidth, blurScratchHeight, 16));
                SDL_ReleaseGPUTexture(
                    dev, static_cast<SDL_GPUTexture *>(blurScratch));
                blurScratch = nullptr;
            }
            SDL_GPUTextureCreateInfo info{};
            info.type = SDL_GPU_TEXTURETYPE_2D;
            info.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
            info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER |
                SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
            info.width = static_cast<Uint32>(sw);
            info.height = static_cast<Uint32>(sh);
            info.layer_count_or_depth = 1;
            info.num_levels = 1;
            info.sample_count = SDL_GPU_SAMPLECOUNT_1;
            blurScratch = SDL_CreateGPUTexture(dev, &info);
            if(!blurScratch) {
                lastError = "box blur scratch texture failed";
                return false;
            }
            krkr::render_metrics::AdjustRawTextureBytes(
                RawScratchBytes(sw, sh, 16));
            blurScratchWidth = sw;
            blurScratchHeight = sh;
        }
        blurScratchUsed = scratchEpoch;
        SDL_GPUTexture *scratchHandle =
            static_cast<SDL_GPUTexture *>(blurScratch);

        if(!boxBlurPipelineF32 || !boxBlurPipelineR8) {
            SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                             VertexBlob(), 0, lastError);
            const ShaderBlob fsBlob = FilterFragmentBlob();
            SDL_GPUShaderCreateInfo fsInfo{};
            fsInfo.code_size = fsBlob.size;
            fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
            fsInfo.entrypoint = fsBlob.entrypoint;
            fsInfo.format = fsBlob.format;
            fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
            fsInfo.num_samplers = 5;
            fsInfo.num_uniform_buffers = 4;
            SDL_GPUShader *fs = SDL_CreateGPUShader(dev, &fsInfo);
            auto makePipeline =
                [&](SDL_GPUTextureFormat format) -> SDL_GPUGraphicsPipeline * {
                SDL_GPUGraphicsPipelineCreateInfo pipe{};
                pipe.vertex_shader = vs;
                pipe.fragment_shader = fs;
                pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
                pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
                pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
                pipe.rasterizer_state.front_face =
                    SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
                SDL_GPUColorTargetDescription col{};
                col.format = format;
                col.blend_state.enable_blend = false;
                pipe.target_info.color_target_descriptions = &col;
                pipe.target_info.num_color_targets = 1;
                return CreateGraphicsPipelineMeasured(dev, &pipe);
            };
            SDL_GPUGraphicsPipeline *pipeF32 = (vs && fs)
                ? makePipeline(SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT)
                : nullptr;
            SDL_GPUGraphicsPipeline *pipeR8 = pipeF32
                ? makePipeline(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM)
                : nullptr;
            if(vs)
                SDL_ReleaseGPUShader(dev, vs);
            if(fs)
                SDL_ReleaseGPUShader(dev, fs);
            if(!pipeF32 || !pipeR8) {
                lastError =
                    std::string("pipeline(box blur) failed: ") + SDL_GetError();
                if(pipeF32)
                    SDL_ReleaseGPUGraphicsPipeline(dev, pipeF32);
                if(pipeR8)
                    SDL_ReleaseGPUGraphicsPipeline(dev, pipeR8);
                return false;
            }
            boxBlurPipelineF32 = pipeF32;
            boxBlurPipelineR8 = pipeR8;
            Transfers().pipelineBuilds += 2;
        } else {
            Transfers().pipelineHits += 2;
        }
        auto *sampler = NearestSampler();
        if(!sampler)
            return false;
        int divScale = 0, divDelta = 0;
        if(area <= 256)
            BlurDivParams(area, divScale, divDelta);
        // 平局取向表：256x1 R8，按 area 缓存在 Device 上（一次调用里核固定）。
        if(!evenTable || evenTableArea != area) {
            uint8_t bytes[256];
            BlurEvenBytes(area, bytes);
            evenTable = std::make_unique<Texture>(
                *this, 256, 1, bytes, 256, false, TVPTextureFormat::Gray);
            if(!evenTable->Upload()) {
                evenTable.reset();
                lastError = "box blur tie-break table upload failed";
                return false;
            }
            evenTableArea = area;
        }
        SDL_GPUCommandBuffer *cmd = frame_stats::AcquireGPUCommandBuffer(dev);
        if(!cmd) {
            lastError = "box blur command buffer failed";
            return false;
        }
        SDL_GPUTexture *evenHandle =
            static_cast<SDL_GPUTexture *>(evenTable->GpuHandle());
        const uint32_t blur[4] = { static_cast<uint32_t>(area),
                                   static_cast<uint32_t>(sw * 4 / 16 * 16), 0,
                                   0 };
        auto *srcHandle = static_cast<SDL_GPUTexture *>(src.GpuHandle());
        auto *dstHandle = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        auto *divHandle = static_cast<SDL_GPUTexture *>(divTable->GpuHandle());
        auto *recipHandle =
            static_cast<SDL_GPUTexture *>(recipTable->GpuHandle());

        // 一趟绘制：push 槽 0..5（Params、Rect、Src、Blur、EvenLo、EvenHi），
        // 绑定 5 个采样器（uDivTable、uRecipTable、uAux、uDst、uSrc）。
        auto drawPass = [&](SDL_GPUTexture *target,
                            SDL_GPUGraphicsPipeline *pipe, int op, int p0,
                            int p1, int kernel, const float rectParams[4],
                            const float srcParams[4],
                            SDL_GPUTexture *uSrcTexture,
                            SDL_GPUTexture *evenHandle) {
            SDL_GPUColorTargetInfo targetInfo{};
            targetInfo.texture = target;
            targetInfo.load_op = SDL_GPU_LOADOP_DONT_CARE;
            targetInfo.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass *pass =
                frame_stats::BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
            // 槽序 = 着色器 binding = MSL buffer(N)：0 b(Blur)、1
            // u(Params)、
            // 2 r(Rect)、3 s(Src)（见 GpuShaders.h 的 main0 签名）。
            SDL_PushGPUFragmentUniformData(cmd, 0, blur, sizeof(blur));
            const uint32_t params[4] = { static_cast<uint32_t>(op),
                                         static_cast<uint32_t>(p0),
                                         static_cast<uint32_t>(p1),
                                         static_cast<uint32_t>(kernel) };
            SDL_PushGPUFragmentUniformData(cmd, 1, params, sizeof(params));
            SDL_PushGPUFragmentUniformData(cmd, 2, rectParams,
                                           4 * sizeof(float));
            SDL_PushGPUFragmentUniformData(cmd, 3, srcParams,
                                           4 * sizeof(float));
            // 采样器槽序 = 着色器 binding = MSL texture(N)：0 uDivTable、
            // 1 uRecipTable、2 uAux（平局表）、3 uDst、4 uSrc。两趟都不读
            // uDst，绑到源纹理上无害。
            SDL_GPUTextureSamplerBinding bindings[5];
            bindings[0].texture = divHandle;
            bindings[1].texture = recipHandle;
            bindings[2].texture = evenHandle;
            bindings[3].texture = uSrcTexture;
            bindings[4].texture = uSrcTexture;
            for(auto &binding : bindings)
                binding.sampler = sampler;
            SDL_GPUViewport viewport{ rectParams[0], rectParams[1],
                                      rectParams[2], rectParams[3],
                                      0.0f,          1.0f };
            SDL_SetGPUViewport(pass, &viewport);
            SDL_Rect scissor{ static_cast<int>(rectParams[0]),
                              static_cast<int>(rectParams[1]),
                              static_cast<int>(rectParams[2]),
                              static_cast<int>(rectParams[3]) };
            SDL_SetGPUScissor(pass, &scissor);
            SDL_BindGPUGraphicsPipeline(pass, pipe);
            SDL_BindGPUFragmentSamplers(pass, 0, bindings, 5);
            frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
            SDL_EndGPURenderPass(pass);
        };
        // 水平趟：暂存纹理坐标从 (0,0) 起，源从图层纹理的 (sx,sy) 起。
        const float rectH[4] = { 0.0f, 0.0f, static_cast<float>(sw),
                                 static_cast<float>(sh) };
        const float srcH[4] = { static_cast<float>(sx), static_cast<float>(sy),
                                static_cast<float>(src.GetWidth()),
                                static_cast<float>(src.GetHeight()) };
        const float rectV[4] = { static_cast<float>(dx), static_cast<float>(dy),
                                 static_cast<float>(sw),
                                 static_cast<float>(sh) };
        // 垂直趟的源是暂存纹理：它按尺寸只增不减复用，可能比本次矩形大，
        // UV 必须按暂存纹理的真实尺寸归一化（否则读到的纹素会偏大）。
        const float srcV[4] = { 0.0f, 0.0f,
                                static_cast<float>(blurScratchWidth),
                                static_cast<float>(blurScratchHeight) };
        drawPass(scratchHandle, boxBlurPipelineF32, 6, 0, 0, kw, rectH, srcH,
                 srcHandle, evenHandle);
        drawPass(dstHandle, boxBlurPipelineR8, 7, divScale, divDelta, kh, rectV,
                 srcV, scratchHandle, evenHandle);

        const bool submitted = SubmitWithPendingUploads(
            cmd, krkr::render_metrics::SubmitReason::Draw);
        if(!submitted)
            lastError =
                std::string("box blur submit failed: ") + SDL_GetError();
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    bool Device::FillAlphaRect(Texture &dst, int x, int y, int w, int h,
                               int alpha) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(w <= 0 || h <= 0 || x < 0 || y < 0 ||
           x + w > static_cast<int>(dst.GetWidth()) ||
           y + h > static_cast<int>(dst.GetHeight())) {
            lastError = "FillAlphaRect out of bounds";
            return false;
        }
        if(!dst.Upload()) {
            lastError = "texture upload failed";
            return false;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);

        SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                         VertexBlob(), 0, lastError);
        const ShaderBlob fsBlob = FillFragmentBlob();
        SDL_GPUShaderCreateInfo fsInfo{};
        fsInfo.code_size = fsBlob.size;
        fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
        fsInfo.entrypoint = fsBlob.entrypoint;
        fsInfo.format = fsBlob.format;
        fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        fsInfo.num_uniform_buffers = 1;
        SDL_GPUShader *fs = SDL_CreateGPUShader(dev, &fsInfo);
        if(!vs || !fs) {
            if(vs)
                SDL_ReleaseGPUShader(dev, vs);
            if(fs)
                SDL_ReleaseGPUShader(dev, fs);
            return false;
        }

        SDL_GPUGraphicsPipelineCreateInfo pipe{};
        pipe.vertex_shader = vs;
        pipe.fragment_shader = fs;
        pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pipe.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        SDL_GPUColorTargetDescription color{};
        color.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        // FillMask 只写 alpha 通道，RGB 保持不变。
        color.blend_state.enable_blend = false;
        color.blend_state.enable_color_write_mask = true;
        color.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_A;
        pipe.target_info.color_target_descriptions = &color;
        pipe.target_info.num_color_targets = 1;
        // G7b：模板激活时把当前状态写进管线。
        const bool stencilOn = ApplyStencilState(pipe);
        SDL_GPUGraphicsPipeline *pipeline =
            CreateGraphicsPipelineMeasured(dev, &pipe);
        SDL_ReleaseGPUShader(dev, vs);
        SDL_ReleaseGPUShader(dev, fs);
        if(!pipeline) {
            lastError =
                std::string("pipeline(fill alpha) failed: ") + SDL_GetError();
            return false;
        }

        SDL_GPUCommandBuffer *cmd = frame_stats::AcquireGPUCommandBuffer(dev);
        if(!cmd) {
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }
        const float packed[4] = { 0.0f, 0.0f, 0.0f,
                                  static_cast<float>(alpha & 0xff) / 255.0f };
        SDL_PushGPUFragmentUniformData(cmd, 0, packed, sizeof(packed));

        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPUDepthStencilTargetInfo stencilInfo{};
        SDL_GPUDepthStencilTargetInfo *stencilPtr = nullptr;
        if(stencilOn) {
            stencilInfo.texture =
                static_cast<SDL_GPUTexture *>(StencilTarget());
            stencilInfo.load_op = SDL_GPU_LOADOP_LOAD;
            stencilInfo.store_op = SDL_GPU_STOREOP_STORE;
            stencilInfo.stencil_load_op = SDL_GPU_LOADOP_LOAD;
            stencilInfo.stencil_store_op = SDL_GPU_STOREOP_STORE;
            stencilPtr = &stencilInfo;
        }
        SDL_GPURenderPass *pass =
            frame_stats::BeginGPURenderPass(cmd, &targetInfo, 1, stencilPtr);
        SDL_GPUViewport viewport{ static_cast<float>(x),
                                  static_cast<float>(y),
                                  static_cast<float>(w),
                                  static_cast<float>(h),
                                  0.0f,
                                  1.0f };
        SDL_SetGPUViewport(pass, &viewport);
        SDL_Rect scissor{ x, y, w, h };
        SDL_SetGPUScissor(pass, &scissor);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        const bool submitted = SubmitWithPendingUploads(
            cmd, krkr::render_metrics::SubmitReason::Draw);
        if(!submitted)
            lastError =
                std::string("fill alpha submit failed: ") + SDL_GetError();
        SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }
    namespace {
        // 9-patch 每个目标坐标在某一轴上的重采样抽头（BilinearWeight、tap=1）。
        // 9-patch 只放大不缩小（dst_center >= src_center 由 Copy9Patch
        // 几何保证）， 因此抽头数恒为 1 或 2。
        struct Patch9AxisTap {
            float w0 = 0.0f;
            float w1 = 0.0f;
            int start = 0;
            int len = 0;
        };

        // 与 cpp/core/visual/render/blend/ResampleImage.cpp 的
        // AxisParamCalculateAxis<BilinearWeight> + AxisParamCalculateWeight
        // 同一 算式（tap
        // = 1.0f）：抽头权重与归一化必须逐位一致，所以权重在这里用 float
        // 生成后上传给着色器，不在 shader 里重算。
        bool BuildPatch9Axis(int srclength, int dstlength, int srcstart,
                             int srcend, std::vector<Patch9AxisTap> &taps) {
            taps.clear();
            if(srclength <= 0 || dstlength <= 0 || srcend <= srcstart ||
               dstlength < srclength)
                return false;
            taps.reserve(static_cast<size_t>(dstlength));
            const float rangex = 1.0f;
            std::vector<float> work(4, 0.0f);
            for(int x = 0; x < dstlength; ++x) {
                std::fill(work.begin(), work.end(), 0.0f);
                const float cx = (static_cast<float>(x) + 0.5f) *
                        static_cast<float>(srclength) /
                        static_cast<float>(dstlength) +
                    static_cast<float>(srcstart);
                const int left = static_cast<int>(std::floor(cx - rangex));
                const int right = static_cast<int>(std::floor(cx + rangex));
                int start = left;
                int leftedge = 0;
                if(left < srcstart) {
                    leftedge = srcstart - left;
                    start = srcstart;
                }
                int rightedge = 0;
                if(right >= srcend)
                    rightedge = right - srcend;
                const int len = right - left;
                if(len <= 0 || len + 2 > static_cast<int>(work.size()))
                    return false;
                float dist = static_cast<float>(left) + 0.5f - cx;
                for(int sx = 0; sx < len; ++sx) {
                    const float ad = std::abs(dist);
                    work[static_cast<size_t>(sx)] =
                        ad < 1.0f ? 1.0f - ad : 0.0f;
                    dist += 1.0f;
                }
                int trimmed = len;
                if(leftedge) {
                    int i = 1;
                    for(; i <= leftedge; ++i)
                        work[0] += work[static_cast<size_t>(i)];
                    for(int j = 1; i < trimmed; ++i, ++j)
                        work[static_cast<size_t>(j)] =
                            work[static_cast<size_t>(i)];
                    trimmed -= leftedge;
                }
                if(rightedge) {
                    int i = trimmed - rightedge;
                    int r = i - 1;
                    for(; i < trimmed; ++i)
                        work[static_cast<size_t>(r)] +=
                            work[static_cast<size_t>(i)];
                    trimmed -= rightedge;
                }
                if(trimmed < 1 || trimmed > 2)
                    return false;
                float sum = 0.0f;
                for(int i = 0; i < trimmed; ++i)
                    sum += work[static_cast<size_t>(i)];
                const float rcp = sum < FLT_EPSILON ? 0.0f : 1.0f / sum;
                Patch9AxisTap tap;
                tap.start = start;
                tap.len = trimmed;
                tap.w0 = work[0] * rcp;
                if(trimmed >= 2)
                    tap.w1 = work[1] * rcp;
                taps.push_back(tap);
            }
            return true;
        }

        // 把 RGBA32F 浮点表原样上传成 width x height 纹理（采样用）。
        SDL_GPUTexture *UploadRGBA32FTexture(SDL_GPUDevice *dev,
                                             const std::vector<float> &data,
                                             int width, int height,
                                             std::string &lastError) {
            if(width <= 0 || height <= 0 ||
               data.size() < static_cast<std::size_t>(width) *
                       static_cast<std::size_t>(height) * 4u) {
                lastError = "invalid float table";
                return nullptr;
            }
            SDL_GPUTextureCreateInfo info{};
            info.type = SDL_GPU_TEXTURETYPE_2D;
            info.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
            info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
            info.width = static_cast<Uint32>(width);
            info.height = static_cast<Uint32>(height);
            info.layer_count_or_depth = 1;
            info.num_levels = 1;
            info.sample_count = SDL_GPU_SAMPLECOUNT_1;
            SDL_GPUTexture *texture = SDL_CreateGPUTexture(dev, &info);
            if(!texture) {
                lastError = std::string("float table texture failed: ") +
                    SDL_GetError();
                return nullptr;
            }
            const std::size_t bytes = static_cast<std::size_t>(width) *
                static_cast<std::size_t>(height) * 4u * sizeof(float);
            SDL_GPUTransferBufferCreateInfo bi{};
            bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
            bi.size = static_cast<Uint32>(bytes);
            SDL_GPUTransferBuffer *buffer =
                SDL_CreateGPUTransferBuffer(dev, &bi);
            if(!buffer) {
                SDL_ReleaseGPUTexture(dev, texture);
                lastError =
                    std::string("float table buffer failed: ") + SDL_GetError();
                return nullptr;
            }
            void *mapped = SDL_MapGPUTransferBuffer(dev, buffer, false);
            if(!mapped) {
                SDL_ReleaseGPUTransferBuffer(dev, buffer);
                SDL_ReleaseGPUTexture(dev, texture);
                lastError = "float table map failed";
                return nullptr;
            }
            std::memcpy(mapped, data.data(), bytes);
            SDL_UnmapGPUTransferBuffer(dev, buffer);
            SDL_GPUCommandBuffer *cmd =
                frame_stats::AcquireGPUCommandBuffer(dev);
            if(!cmd) {
                SDL_ReleaseGPUTransferBuffer(dev, buffer);
                SDL_ReleaseGPUTexture(dev, texture);
                lastError = "float table submit failed";
                return nullptr;
            }
            SDL_GPUTextureTransferInfo source{};
            source.transfer_buffer = buffer;
            source.pixels_per_row = static_cast<Uint32>(width);
            source.rows_per_layer = static_cast<Uint32>(height);
            SDL_GPUTextureRegion region{};
            region.texture = texture;
            region.w = static_cast<Uint32>(width);
            region.h = static_cast<Uint32>(height);
            region.d = 1;
            SDL_GPUCopyPass *copy = frame_stats::BeginGPUCopyPass(cmd);
            if(auto *stats = frame_stats::current)
                stats->gpu.uploadBytes += bi.size;
            SDL_UploadToGPUTexture(copy, &source, &region, false);
            krkr::render_metrics::RecordUpload(
                krkr::render_metrics::TransferKind::Texture, bytes);
            SDL_EndGPUCopyPass(copy);
            const bool ok = SubmitWithPendingUploads(
                cmd, krkr::render_metrics::SubmitReason::Upload);
            SDL_ReleaseGPUTransferBuffer(dev, buffer);
            if(!ok) {
                SDL_ReleaseGPUTexture(dev, texture);
                lastError =
                    std::string("float table upload failed: ") + SDL_GetError();
                return nullptr;
            }
            return texture;
        }

        // 把抽头表上传成 1 行 RGBA32F 纹理：texel = (w0, w1, start, len)。
        SDL_GPUTexture *
        UploadPatch9Weights(SDL_GPUDevice *dev,
                            const std::vector<Patch9AxisTap> &taps,
                            std::string &lastError) {
            if(taps.empty()) {
                lastError = "empty patch9 weight table";
                return nullptr;
            }
            const int width = static_cast<int>(taps.size());
            std::vector<float> data(static_cast<size_t>(width) * 4u, 0.0f);
            for(int i = 0; i < width; ++i) {
                data[static_cast<size_t>(i) * 4u + 0] = taps[i].w0;
                data[static_cast<size_t>(i) * 4u + 1] = taps[i].w1;
                data[static_cast<size_t>(i) * 4u + 2] =
                    static_cast<float>(taps[i].start);
                data[static_cast<size_t>(i) * 4u + 3] =
                    static_cast<float>(taps[i].len);
            }
            return UploadRGBA32FTexture(dev, data, width, 1, lastError);
        }
    } // namespace

    bool Device::Patch9(Texture &dst, Texture &src, const Patch9Geometry &g) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(src.GetFormat() != TVPTextureFormat::RGBA ||
           dst.GetFormat() != TVPTextureFormat::RGBA) {
            lastError = "Patch9 needs RGBA textures";
            return false;
        }
        const int sw = g.SrcWidth, sh = g.SrcHeight;
        const int dw = g.DstWidth, dh = g.DstHeight;
        if(sw < 11 || sh < 11 || dw < sw - 2 || dh < sh - 2 ||
           g.ScaleLeft < 1 || g.ScaleTop < 1 || g.ScaleRight > sw - 1 ||
           g.ScaleBottom > sh - 1 || g.ScaleRight <= g.ScaleLeft ||
           g.ScaleBottom <= g.ScaleTop ||
           dw > static_cast<int>(dst.GetWidth()) ||
           dh > static_cast<int>(dst.GetHeight()) ||
           sw > static_cast<int>(src.GetWidth()) ||
           sh > static_cast<int>(src.GetHeight())) {
            lastError = "Patch9 geometry out of range";
            return false;
        }
        const int leftW = g.ScaleLeft - 1;
        const int rightW = sw - 1 - g.ScaleRight;
        const int centerW = g.ScaleRight - g.ScaleLeft;
        const int dstCenterW = dw - leftW - rightW;
        const int topH = g.ScaleTop - 1;
        const int bottomH = sh - 1 - g.ScaleBottom;
        const int centerH = g.ScaleBottom - g.ScaleTop;
        const int dstCenterH = dh - topH - bottomH;
        if(leftW < 0 || rightW < 0 || centerW <= 0 || dstCenterW <= 0 ||
           topH < 0 || bottomH < 0 || centerH <= 0 || dstCenterH <= 0 ||
           dstCenterW < centerW || dstCenterH < centerH) {
            lastError = "Patch9 derived geometry invalid";
            return false;
        }
        if(!dst.Upload() || !src.Upload()) {
            lastError = "Patch9 texture upload failed";
            return false;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);

        std::vector<Patch9AxisTap> yTaps, xCenterTaps;
        SDL_GPUTexture *yTable = nullptr;
        SDL_GPUTexture *xCenterTable = nullptr;
        if(centerH > 1) {
            if(!BuildPatch9Axis(centerH, dstCenterH, g.ScaleTop, g.ScaleBottom,
                                yTaps) ||
               yTaps.size() != static_cast<size_t>(dstCenterH)) {
                lastError = "Patch9 vertical weight generation failed";
                return false;
            }
            yTable = UploadPatch9Weights(dev, yTaps, lastError);
            if(!yTable)
                return false;
            if(!BuildPatch9Axis(centerW, dstCenterW, 0, centerW, xCenterTaps) ||
               xCenterTaps.size() != static_cast<size_t>(dstCenterW)) {
                SDL_ReleaseGPUTexture(dev, yTable);
                lastError = "Patch9 horizontal weight generation failed";
                return false;
            }
            xCenterTable = UploadPatch9Weights(dev, xCenterTaps, lastError);
            if(!xCenterTable) {
                SDL_ReleaseGPUTexture(dev, yTable);
                return false;
            }
        }
        auto releaseTables = [&]() {
            if(xCenterTable) {
                SDL_ReleaseGPUTexture(dev, xCenterTable);
                xCenterTable = nullptr;
            }
            if(yTable) {
                SDL_ReleaseGPUTexture(dev, yTable);
                yTable = nullptr;
            }
        };

        struct Region {
            int mode = 0; // 0 = 行拉伸/1:1，1 = BilinearWeight 重采样
            int srcX = 0;
            int srcY = 0;
            int srcW = 0;
            int srcH = 0;
            int dstX = 0;
            int dstY = 0;
            int dstW = 0;
            int dstH = 0;
            int srcStep = 0;
            int repeatRow = 0;
            int identityX = 0;
            SDL_GPUTexture *wx = nullptr;
            SDL_GPUTexture *wy = nullptr;
        };
        std::vector<Region> regions;
        auto addRow = [&](int srcX, int srcY, int srcW, int dstX, int dstY,
                          int dstW, int dstH, int step, int repeatRow) {
            if(dstW <= 0 || dstH <= 0)
                return;
            Region r;
            r.mode = 0;
            r.srcX = srcX;
            r.srcY = srcY;
            r.srcW = srcW;
            r.dstX = dstX;
            r.dstY = dstY;
            r.dstW = dstW;
            r.dstH = dstH;
            r.srcStep = step;
            r.repeatRow = repeatRow;
            regions.push_back(r);
        };
        auto addBilinear = [&](int srcX, int srcY, int srcW, int dstX, int dstY,
                               int dstW, int dstH, int identityX,
                               SDL_GPUTexture *wx) {
            if(dstW <= 0 || dstH <= 0)
                return;
            Region r;
            r.mode = 1;
            r.srcX = srcX;
            r.srcY = srcY;
            r.srcW = srcW;
            r.srcH = centerH;
            r.dstX = dstX;
            r.dstY = dstY;
            r.dstW = dstW;
            r.dstH = dstH;
            r.identityX = identityX;
            r.wx = wx;
            r.wy = yTable;
            regions.push_back(r);
        };
        const int centerStep = (centerW << 16) / dstCenterW;
        addRow(1, 1, leftW, 0, 0, leftW, topH, 65536, 0);
        addRow(g.ScaleRight, 1, rightW, dw - rightW, 0, rightW, topH, 65536, 0);
        addRow(1, g.ScaleBottom, leftW, 0, dh - bottomH, leftW, bottomH, 65536,
               0);
        addRow(g.ScaleRight, g.ScaleBottom, rightW, dw - rightW, dh - bottomH,
               rightW, bottomH, 65536, 0);
        addRow(g.ScaleLeft, 1, centerW, leftW, 0, dstCenterW, topH,
               centerW <= 1 ? 0 : centerStep, 0);
        addRow(g.ScaleLeft, g.ScaleBottom, centerW, leftW, dh - bottomH,
               dstCenterW, bottomH, centerW <= 1 ? 0 : centerStep, 0);
        if(centerH == 1) {
            addRow(1, g.ScaleTop, leftW, 0, topH, leftW, dstCenterH, 65536, 1);
            addRow(g.ScaleRight, g.ScaleTop, rightW, dw - rightW, topH, rightW,
                   dstCenterH, 65536, 1);
            addRow(g.ScaleLeft, g.ScaleTop, centerW, leftW, topH, dstCenterW,
                   dstCenterH, centerW <= 1 ? 0 : centerStep, 1);
        } else {
            addBilinear(1, g.ScaleTop, leftW, 0, topH, leftW, dstCenterH, 1,
                        nullptr);
            addBilinear(g.ScaleLeft, g.ScaleTop, centerW, leftW, topH,
                        dstCenterW, dstCenterH, 0, xCenterTable);
            addBilinear(g.ScaleRight, g.ScaleTop, rightW, dw - rightW, topH,
                        rightW, dstCenterH, 1, nullptr);
        }

        SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                         VertexBlob(), 0, lastError);
        const ShaderBlob fsBlob = Patch9FragmentBlob();
        SDL_GPUShaderCreateInfo fsInfo{};
        fsInfo.num_samplers = 3;
        fsInfo.num_uniform_buffers = 3;
        fsInfo.code_size = fsBlob.size;
        fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
        fsInfo.entrypoint = fsBlob.entrypoint;
        fsInfo.format = fsBlob.format;
        fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        SDL_GPUShader *fs = SDL_CreateGPUShader(dev, &fsInfo);
        if(!vs || !fs) {
            if(vs)
                SDL_ReleaseGPUShader(dev, vs);
            if(fs)
                SDL_ReleaseGPUShader(dev, fs);
            releaseTables();
            return false;
        }
        SDL_GPUGraphicsPipelineCreateInfo pipe{};
        pipe.vertex_shader = vs;
        pipe.fragment_shader = fs;
        pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pipe.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        SDL_GPUColorTargetDescription color{};
        color.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        color.blend_state.enable_blend = false;
        pipe.target_info.color_target_descriptions = &color;
        pipe.target_info.num_color_targets = 1;
        const bool stencilOn = ApplyStencilState(pipe);
        SDL_GPUGraphicsPipeline *pipeline =
            CreateGraphicsPipelineMeasured(dev, &pipe);
        SDL_ReleaseGPUShader(dev, vs);
        SDL_ReleaseGPUShader(dev, fs);
        if(!pipeline) {
            lastError =
                std::string("pipeline(patch9) failed: ") + SDL_GetError();
            releaseTables();
            return false;
        }
        SDL_GPUSamplerCreateInfo si{};
        si.min_filter = SDL_GPU_FILTER_NEAREST;
        si.mag_filter = SDL_GPU_FILTER_NEAREST;
        si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        si.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        si.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        SDL_GPUSampler *sampler = SDL_CreateGPUSampler(dev, &si);
        if(!sampler) {
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            releaseTables();
            return false;
        }
        SDL_GPUCommandBuffer *cmd = frame_stats::AcquireGPUCommandBuffer(dev);
        if(!cmd) {
            SDL_ReleaseGPUSampler(dev, sampler);
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            releaseTables();
            return false;
        }
        SDL_GPUTexture *srcTexture =
            static_cast<SDL_GPUTexture *>(src.GpuHandle());
        for(const Region &r : regions) {
            const int g0[4] = { r.dstX, r.dstY, r.dstW, r.dstH };
            const int g1[4] = { r.srcX, r.srcY, r.srcW,
                                r.mode == 0 ? r.dstH : r.srcH };
            const int g2[4] = { r.mode, r.srcStep, r.repeatRow, r.identityX };
            SDL_PushGPUFragmentUniformData(cmd, 0, g0, sizeof(g0));
            SDL_PushGPUFragmentUniformData(cmd, 1, g1, sizeof(g1));
            SDL_PushGPUFragmentUniformData(cmd, 2, g2, sizeof(g2));
            SDL_GPUTextureSamplerBinding bindings[3];
            bindings[0].texture = srcTexture;
            bindings[0].sampler = sampler;
            bindings[1].texture = r.wx ? r.wx : srcTexture;
            bindings[1].sampler = sampler;
            bindings[2].texture = r.wy ? r.wy : srcTexture;
            bindings[2].sampler = sampler;
            SDL_GPUColorTargetInfo targetInfo{};
            targetInfo.texture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
            targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
            targetInfo.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass *pass =
                BeginColorPass(cmd, targetInfo, stencilOn);
            SDL_GPUViewport viewport{ static_cast<float>(r.dstX),
                                      static_cast<float>(r.dstY),
                                      static_cast<float>(r.dstW),
                                      static_cast<float>(r.dstH),
                                      0.0f,
                                      1.0f };
            SDL_SetGPUViewport(pass, &viewport);
            SDL_Rect scissor{ r.dstX, r.dstY, r.dstW, r.dstH };
            SDL_SetGPUScissor(pass, &scissor);
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            if(stencilOn)
                SDL_SetGPUStencilReference(
                    pass, static_cast<Uint8>(CurrentStencilRef()));
            SDL_BindGPUFragmentSamplers(pass, 0, bindings, 3);
            frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
            SDL_EndGPURenderPass(pass);
        }
        const bool submitted = SubmitWithPendingUploads(
            cmd, krkr::render_metrics::SubmitReason::Draw);
        if(!submitted)
            lastError = std::string("patch9 submit failed: ") + SDL_GetError();
        SDL_ReleaseGPUSampler(dev, sampler);
        SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
        releaseTables();
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }

    bool Device::GaussianBlur(Texture &dst, int radius, const float *weights) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(dst.GetFormat() != TVPTextureFormat::RGBA) {
            lastError = "GaussianBlur needs an RGBA target";
            return false;
        }
        if(radius <= 0 || !weights) {
            lastError = "GaussianBlur needs a positive radius and weights";
            return false;
        }
        const int width = dst.GetWidth();
        const int height = dst.GetHeight();
        if(width <= 0 || height <= 0) {
            lastError = "GaussianBlur needs a non-empty target";
            return false;
        }
        if(!dst.Upload()) {
            lastError = "texture upload failed";
            return false;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        const int count = 2 * radius + 1;
        std::vector<float> weightData(static_cast<size_t>(count) * 4u, 0.0f);
        for(int i = 0; i < count; ++i)
            weightData[static_cast<size_t>(i) * 4u] = weights[i];
        // 权重表宽度必须是 2*radius+1（着色器按 count 归一化 UV）。
        if(!gaussianWeights || gaussianWeightsWidth != count) {
            if(gaussianWeights) {
                krkr::render_metrics::AdjustRawTextureBytes(
                    -RawScratchBytes(gaussianWeightsWidth, 1, 16));
                SDL_ReleaseGPUTexture(dev, gaussianWeights);
                gaussianWeights = nullptr;
            }
            SDL_GPUTextureCreateInfo info{};
            info.type = SDL_GPU_TEXTURETYPE_2D;
            info.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
            info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
            info.width = static_cast<Uint32>(count);
            info.height = 1;
            info.layer_count_or_depth = 1;
            info.num_levels = 1;
            info.sample_count = SDL_GPU_SAMPLECOUNT_1;
            gaussianWeights = SDL_CreateGPUTexture(dev, &info);
            if(!gaussianWeights) {
                gaussianWeightsWidth = 0;
                gaussianWeightsData.clear();
                lastError = std::string("gaussian weights texture failed: ") +
                    SDL_GetError();
                return false;
            }
            krkr::render_metrics::AdjustRawTextureBytes(
                RawScratchBytes(count, 1, 16));
            gaussianWeightsWidth = count;
            gaussianWeightsData.clear();
        }
        if(gaussianWeightsData != weightData) {
            const std::size_t bytes = weightData.size() * sizeof(float);
            SDL_GPUTransferBufferCreateInfo bi{};
            bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
            bi.size = static_cast<Uint32>(bytes);
            SDL_GPUTransferBuffer *buffer =
                SDL_CreateGPUTransferBuffer(dev, &bi);
            if(!buffer) {
                lastError = std::string("gaussian weight buffer failed: ") +
                    SDL_GetError();
                return false;
            }
            void *mapped = SDL_MapGPUTransferBuffer(dev, buffer, false);
            if(!mapped) {
                SDL_ReleaseGPUTransferBuffer(dev, buffer);
                lastError = "gaussian weight map failed";
                return false;
            }
            std::memcpy(mapped, weightData.data(), bytes);
            SDL_UnmapGPUTransferBuffer(dev, buffer);
            SDL_GPUCommandBuffer *upload =
                frame_stats::AcquireGPUCommandBuffer(dev);
            if(!upload) {
                SDL_ReleaseGPUTransferBuffer(dev, buffer);
                lastError = "gaussian weight upload acquire failed";
                return false;
            }
            SDL_GPUTextureTransferInfo source{};
            source.transfer_buffer = buffer;
            source.pixels_per_row = static_cast<Uint32>(count);
            source.rows_per_layer = 1;
            SDL_GPUTextureRegion region{};
            region.texture = gaussianWeights;
            region.w = static_cast<Uint32>(count);
            region.h = 1;
            region.d = 1;
            SDL_GPUCopyPass *copy = frame_stats::BeginGPUCopyPass(upload);
            if(auto *stats = frame_stats::current)
                stats->gpu.uploadBytes += bi.size;
            SDL_UploadToGPUTexture(copy, &source, &region, false);
            krkr::render_metrics::RecordUpload(
                krkr::render_metrics::TransferKind::Texture, bytes);
            SDL_EndGPUCopyPass(copy);
            const bool uploaded = SubmitWithPendingUploads(
                upload, krkr::render_metrics::SubmitReason::Upload);
            SDL_ReleaseGPUTransferBuffer(dev, buffer);
            if(!uploaded) {
                lastError = "gaussian weight upload failed";
                return false;
            }
            gaussianWeightsData = weightData;
        }
        gaussianWeightsUsed = scratchEpoch;
        // 中间纹理按尺寸复用；旧的大尺寸纹理在尺寸变化时交给 SDL 延迟释放。
        if(!gaussianScratch || gaussianScratchWidth < width ||
           gaussianScratchHeight < height) {
            if(gaussianScratch) {
                krkr::render_metrics::AdjustRawTextureBytes(-RawScratchBytes(
                    gaussianScratchWidth, gaussianScratchHeight, 4));
                SDL_ReleaseGPUTexture(dev, gaussianScratch);
                gaussianScratch = nullptr;
            }
            SDL_GPUTextureCreateInfo tempInfo{};
            tempInfo.type = SDL_GPU_TEXTURETYPE_2D;
            tempInfo.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            tempInfo.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER |
                SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
            tempInfo.width = static_cast<Uint32>(width);
            tempInfo.height = static_cast<Uint32>(height);
            tempInfo.layer_count_or_depth = 1;
            tempInfo.num_levels = 1;
            tempInfo.sample_count = SDL_GPU_SAMPLECOUNT_1;
            gaussianScratch = SDL_CreateGPUTexture(dev, &tempInfo);
            if(!gaussianScratch) {
                gaussianScratchWidth = 0;
                gaussianScratchHeight = 0;
                lastError = std::string("gaussian temp texture failed: ") +
                    SDL_GetError();
                return false;
            }
            krkr::render_metrics::AdjustRawTextureBytes(
                RawScratchBytes(width, height, 4));
            gaussianScratchWidth = width;
            gaussianScratchHeight = height;
        }
        gaussianScratchUsed = scratchEpoch;
        if(!gaussianPipeline) {
            SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                             VertexBlob(), 0, lastError);
            const ShaderBlob fsBlob = GaussFragmentBlob();
            SDL_GPUShaderCreateInfo fsInfo{};
            fsInfo.num_samplers = 2;
            fsInfo.num_uniform_buffers = 1;
            fsInfo.code_size = fsBlob.size;
            fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
            fsInfo.entrypoint = fsBlob.entrypoint;
            fsInfo.format = fsBlob.format;
            fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
            SDL_GPUShader *fs = SDL_CreateGPUShader(dev, &fsInfo);
            if(!vs || !fs) {
                if(vs)
                    SDL_ReleaseGPUShader(dev, vs);
                if(fs)
                    SDL_ReleaseGPUShader(dev, fs);
                return false;
            }
            SDL_GPUGraphicsPipelineCreateInfo pipe{};
            pipe.vertex_shader = vs;
            pipe.fragment_shader = fs;
            pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            pipe.rasterizer_state.front_face =
                SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
            SDL_GPUColorTargetDescription color{};
            color.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            color.blend_state.enable_blend = false;
            pipe.target_info.color_target_descriptions = &color;
            pipe.target_info.num_color_targets = 1;
            gaussianPipeline = CreateGraphicsPipelineMeasured(dev, &pipe);
            SDL_ReleaseGPUShader(dev, vs);
            SDL_ReleaseGPUShader(dev, fs);
            if(!gaussianPipeline) {
                lastError =
                    std::string("pipeline(gaussian) failed: ") + SDL_GetError();
                return false;
            }
            ++Transfers().pipelineBuilds;
        } else {
            ++Transfers().pipelineHits;
        }
        auto *sampler = NearestSampler();
        if(!sampler)
            return false;
        SDL_GPUCommandBuffer *cmd = frame_stats::AcquireGPUCommandBuffer(dev);
        if(!cmd)
            return false;
        auto drawPass = [&](SDL_GPUTexture *target, int vertical,
                            SDL_GPUTexture *source) {
            const int params[4] = { radius, vertical, width, height };
            SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params));
            SDL_GPUTextureSamplerBinding bindings[2];
            bindings[0].texture = source;
            bindings[0].sampler = sampler;
            bindings[1].texture = gaussianWeights;
            bindings[1].sampler = sampler;
            SDL_GPUColorTargetInfo targetInfo{};
            targetInfo.texture = target;
            targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
            targetInfo.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass *pass =
                frame_stats::BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
            SDL_GPUViewport viewport{ 0.0f,
                                      0.0f,
                                      static_cast<float>(width),
                                      static_cast<float>(height),
                                      0.0f,
                                      1.0f };
            SDL_SetGPUViewport(pass, &viewport);
            SDL_Rect scissor{ 0, 0, width, height };
            SDL_SetGPUScissor(pass, &scissor);
            SDL_BindGPUGraphicsPipeline(pass, gaussianPipeline);
            SDL_BindGPUFragmentSamplers(pass, 0, bindings, 2);
            frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
            SDL_EndGPURenderPass(pass);
        };
        drawPass(gaussianScratch, 0,
                 static_cast<SDL_GPUTexture *>(dst.GpuHandle()));
        drawPass(static_cast<SDL_GPUTexture *>(dst.GpuHandle()), 1,
                 gaussianScratch);
        const bool submitted = SubmitWithPendingUploads(
            cmd, krkr::render_metrics::SubmitReason::Draw);
        if(!submitted)
            lastError =
                std::string("gaussian submit failed: ") + SDL_GetError();
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }

    bool Device::MaskAlpha(Texture &dst, Texture &src, int dstX, int dstY,
                           int srcX, int srcY, int width, int height,
                           int threshold, int flags, int stencilType) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(dst.Owner != this || src.Owner != this) {
            lastError = "MaskAlpha needs textures on the same device";
            return false;
        }
        if(dst.GetFormat() != TVPTextureFormat::RGBA ||
           src.GetFormat() != TVPTextureFormat::RGBA) {
            lastError = "MaskAlpha needs RGBA textures";
            return false;
        }
        if(width <= 0 || height <= 0) {
            lastError = "MaskAlpha needs a non-empty rect";
            return false;
        }
        if(dstX < 0 || dstY < 0 || srcX < 0 || srcY < 0 ||
           int64_t(dstX) + width > dst.GetWidth() ||
           int64_t(dstY) + height > dst.GetHeight() ||
           int64_t(srcX) + width > src.GetWidth() ||
           int64_t(srcY) + height > src.GetHeight()) {
            lastError = "MaskAlpha rect out of bounds";
            return false;
        }
        if(!dst.Upload() || !src.Upload()) {
            lastError = "MaskAlpha texture upload failed";
            return false;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);

        // 复合遮罩只需选择保留原像素或将 alpha 置零。源和目标重叠时
        // 必须采样修改前的源，仍使用整图快照。
        const bool selfMask = &src == &dst;
        auto getPipeline = [&](SDL_GPUGraphicsPipeline *&cached,
                               MotionPass mode) {
            if(cached) {
                ++Transfers().pipelineHits;
            } else {
                cached = CreateMotionPipeline(dev, mode, lastError);
                if(cached)
                    ++Transfers().pipelineBuilds;
            }
            return cached;
        };
        SDL_GPUGraphicsPipeline *pipeline = nullptr;
        if((flags & 4) && !selfMask && !StencilActive())
            pipeline = getPipeline(motionCutPipeline, MotionPass::Cut);
        const bool cut = pipeline != nullptr;
        if(!cut)
            pipeline = getPipeline(maskAlphaPipeline, MotionPass::Mask);
        if(!pipeline)
            return false;
        auto *sampler = NearestSampler();
        if(!sampler)
            return false;
        // 每笔快照紧邻遮罩绘制，后续重叠区域必须看到前一笔的结果。
        // 自遮罩的源和目标偏移可以不同，两者都从同一张整图快照取样。
        const auto region =
            selfMask ? BlendRegion{} : BlendRegion{ dstX, dstY, width, height };
        Texture *dstSnapshot = nullptr;
        if(StencilActive()) {
            // 模板开启时保留 CopyRect 的附件检查和模板测试。
            dstSnapshot = MakeSnapshot(*this, dst, region, lastError);
            if(!dstSnapshot)
                return false;
        }
        // 二值裁剪无需复制，可以接续同一目标的网格或上一笔二值裁剪。
        auto *target = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        auto *cmd = AcquireDraw(dev, cut ? target : nullptr);
        if(!cmd) {
            lastError =
                std::string("motionmask acquire failed: ") + SDL_GetError();
            return false;
        }
        if(!cut && !dstSnapshot) {
            dstSnapshot = MakeSnapshot(*this, dst, region, lastError, cmd);
            if(!dstSnapshot) {
                AbortDraw(cmd);
                return false;
            }
        }
        auto *srcTexture = selfMask ? dstSnapshot : &src;
        const int params0[4] = { dstX, dstY, srcX, srcY };
        SDL_PushGPUFragmentUniformData(cmd, 0, params0, sizeof(params0));
        SDL_GPUTextureSamplerBinding bindings[2]{};
        bindings[0].texture =
            static_cast<SDL_GPUTexture *>(srcTexture->GpuHandle());
        bindings[0].sampler = sampler;
        if(!cut) {
            const int params1[4] = { selfMask ? dstX : 0, selfMask ? dstY : 0,
                                     threshold, flags | (stencilType << 8) };
            SDL_PushGPUFragmentUniformData(cmd, 1, params1, sizeof(params1));
            bindings[1].texture =
                static_cast<SDL_GPUTexture *>(dstSnapshot->GpuHandle());
            bindings[1].sampler = sampler;
        }
        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = target;
        targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        auto *pass = cut
            ? BeginDrawPass(cmd, targetInfo)
            : frame_stats::BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
        if(!pass) {
            lastError =
                std::string("motionmask pass failed: ") + SDL_GetError();
            AbortDraw(cmd);
            return false;
        }
        SDL_GPUViewport viewport{ static_cast<float>(dstX),
                                  static_cast<float>(dstY),
                                  static_cast<float>(width),
                                  static_cast<float>(height),
                                  0.0f,
                                  1.0f };
        SDL_SetGPUViewport(pass, &viewport);
        SDL_Rect scissor{ dstX, dstY, width, height };
        SDL_SetGPUScissor(pass, &scissor);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_BindGPUFragmentSamplers(pass, 0, bindings, cut ? 1 : 2);
        frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
        if(!cut)
            SDL_EndGPURenderPass(pass);
        const bool submitted = FinishDraw(cmd);
        if(!submitted)
            lastError =
                std::string("motionmask submit failed: ") + SDL_GetError();
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }

} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    bool Device::PresentScaled(Texture &src, void *targetTexture, int dstX,
                               int dstY, int dstW, int dstH) {
        if(!Valid() || !targetTexture) {
            lastError = "PresentScaled needs a device and a target";
            return false;
        }
        if(dstW <= 0 || dstH <= 0) {
            lastError = "PresentScaled needs a positive destination size";
            return false;
        }
        if(!src.Upload()) {
            lastError = "texture upload failed";
            return false;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);

        SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                         VertexBlob(), 0, lastError);
        SDL_GPUShader *fs = CreateShader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT,
                                         TextureFragmentBlob(), 1, lastError);
        if(!vs || !fs) {
            if(vs)
                SDL_ReleaseGPUShader(dev, vs);
            if(fs)
                SDL_ReleaseGPUShader(dev, fs);
            return false;
        }

        SDL_GPUGraphicsPipelineCreateInfo pipe{};
        pipe.vertex_shader = vs;
        pipe.fragment_shader = fs;
        pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pipe.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        SDL_GPUColorTargetDescription color{};
        color.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        color.blend_state.enable_blend = false;
        pipe.target_info.color_target_descriptions = &color;
        pipe.target_info.num_color_targets = 1;
        SDL_GPUGraphicsPipeline *pipeline =
            CreateGraphicsPipelineMeasured(dev, &pipe);
        SDL_ReleaseGPUShader(dev, vs);
        SDL_ReleaseGPUShader(dev, fs);
        if(!pipeline) {
            lastError =
                std::string("pipeline(present) failed: ") + SDL_GetError();
            return false;
        }

        // 引擎主画面呈现使用最近邻采样，不引入插值。
        SDL_GPUSamplerCreateInfo si{};
        si.min_filter = SDL_GPU_FILTER_NEAREST;
        si.mag_filter = SDL_GPU_FILTER_NEAREST;
        si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        si.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        si.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        SDL_GPUSampler *sampler = SDL_CreateGPUSampler(dev, &si);
        if(!sampler) {
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }

        SDL_GPUCommandBuffer *cmd = frame_stats::AcquireGPUCommandBuffer(dev);
        if(!cmd) {
            lastError = std::string("SDL_AcquireGPUCommandBuffer failed: ") +
                SDL_GetError();
            SDL_ReleaseGPUSampler(dev, sampler);
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }

        SDL_GPUTextureSamplerBinding binding{};
        binding.texture = static_cast<SDL_GPUTexture *>(src.GpuHandle());
        binding.sampler = sampler;

        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = static_cast<SDL_GPUTexture *>(targetTexture);
        targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass *pass =
            frame_stats::BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
        SDL_GPUViewport viewport{ static_cast<float>(dstX),
                                  static_cast<float>(dstY),
                                  static_cast<float>(dstW),
                                  static_cast<float>(dstH),
                                  0.0f,
                                  1.0f };
        SDL_SetGPUViewport(pass, &viewport);
        SDL_Rect scissor{ dstX, dstY, dstW, dstH };
        SDL_SetGPUScissor(pass, &scissor);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        frame_stats::DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        // 必须等 GPU 执行完才能释放 pipeline/sampler。
        SDL_GPUFence *fence = SubmitAndAcquireFenceWithPendingUploads(
            cmd, krkr::render_metrics::SubmitReason::Present);
        bool ok = false;
        if(fence) {
            ++Transfers().fenceWaits;
            krkr::render_metrics::MeasureFenceWait(
                krkr::render_metrics::FenceReason::Present, [&] {
                    return krkr::frame_stats::Measure(
                        &krkr::frame_stats::Counters::wait,
                        SDL_WaitForGPUFences, dev, true, &fence, 1);
                });
            SDL_ReleaseGPUFence(dev, fence);
            ok = true;
        } else {
            lastError = std::string("present submit failed: ") + SDL_GetError();
        }
        SDL_ReleaseGPUSampler(dev, sampler);
        SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
        return ok;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    bool Device::EnsurePresentResources(unsigned format, bool blend) {
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        if(!dev)
            return false;
        if(!format) {
            lastError = "present target format is unknown";
            return false;
        }
        for(const auto &entry : presentPipelines)
            if(entry.format == format && entry.blend == blend)
                return true;

        SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                         PresentVertexBlob(), 0, lastError);
        SDL_GPUShader *fs = CreateShader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT,
                                         TextureFragmentBlob(), 1, lastError);
        if(!vs || !fs) {
            if(vs)
                SDL_ReleaseGPUShader(dev, vs);
            if(fs)
                SDL_ReleaseGPUShader(dev, fs);
            return false;
        }
        SDL_GPUGraphicsPipelineCreateInfo pipe{};
        pipe.vertex_shader = vs;
        pipe.fragment_shader = fs;
        pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pipe.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        SDL_GPUColorTargetDescription color{};
        // 目标格式不能写死：Metal 的 swapchain 是 B8G8R8A8，离屏截帧目标是
        // R8G8B8A8，两者需要各自的管线。
        color.format = static_cast<SDL_GPUTextureFormat>(format);
        if(blend)
            ApplyBlend(BlendMode::Alpha, &color.blend_state);
        else
            color.blend_state.enable_blend = false;
        pipe.target_info.color_target_descriptions = &color;
        pipe.target_info.num_color_targets = 1;
        SDL_GPUGraphicsPipeline *pipeline =
            CreateGraphicsPipelineMeasured(dev, &pipe);
        SDL_ReleaseGPUShader(dev, vs);
        SDL_ReleaseGPUShader(dev, fs);
        if(!pipeline) {
            lastError =
                std::string("pipeline(present) failed: ") + SDL_GetError();
            return false;
        }
        if(!EnsurePresentSamplers()) {
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }
        presentPipelines.push_back(PresentPipeline{ format, blend, pipeline });
        return true;
    }

    bool Device::EnsurePresentSamplers() {
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        if(!dev)
            return false;
        if(presentSampler && presentLinearSampler)
            return true;
        const auto makeSampler = [dev](SDL_GPUFilter filter) {
            SDL_GPUSamplerCreateInfo si{};
            si.min_filter = filter;
            si.mag_filter = filter;
            si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
            si.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            si.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            return SDL_CreateGPUSampler(dev, &si);
        };
        if(!presentSampler)
            presentSampler = makeSampler(SDL_GPU_FILTER_NEAREST);
        if(!presentLinearSampler)
            presentLinearSampler = makeSampler(SDL_GPU_FILTER_LINEAR);
        if(!presentSampler || !presentLinearSampler) {
            if(presentSampler)
                SDL_ReleaseGPUSampler(
                    dev, static_cast<SDL_GPUSampler *>(presentSampler));
            if(presentLinearSampler)
                SDL_ReleaseGPUSampler(
                    dev, static_cast<SDL_GPUSampler *>(presentLinearSampler));
            presentSampler = nullptr;
            presentLinearSampler = nullptr;
            return false;
        }
        return true;
    }

    bool Device::EnsurePostPipeline(unsigned format, int kind) {
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        if(!dev || !format) {
            lastError = "post process target format is unknown";
            return false;
        }
        for(const auto &entry : postPipelines)
            if(entry.format == format && entry.kind == kind)
                return true;
        if(!EnsurePresentSamplers())
            return false;
        ShaderBlob fsBlob{};
        Uint32 samplers = 1;
        Uint32 uniforms = 1;
        switch(kind) {
            case 0:
                fsBlob = SrEasuFragmentBlob();
                break;
            case 1:
                fsBlob = SrRcasFragmentBlob();
                break;
            case 2:
                fsBlob = SrLanczosFragmentBlob();
                uniforms = 2;
                break;
            case 3:
                fsBlob = FiBlendFragmentBlob();
                samplers = 2;
                break;
            case 4:
                fsBlob = FiFlowFieldFragmentBlob();
                samplers = 2;
                break;
            case 5:
                fsBlob = FiFlowWarpFragmentBlob();
                samplers = 3;
                break;
            default:
                lastError = "unknown post process pipeline kind";
                return false;
        }
        SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                         PresentVertexBlob(), 0, lastError);
        SDL_GPUShader *fs = CreateShader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT,
                                         fsBlob, samplers, lastError, uniforms);
        if(!vs || !fs) {
            if(vs)
                SDL_ReleaseGPUShader(dev, vs);
            if(fs)
                SDL_ReleaseGPUShader(dev, fs);
            return false;
        }
        SDL_GPUGraphicsPipelineCreateInfo pipe{};
        pipe.vertex_shader = vs;
        pipe.fragment_shader = fs;
        pipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pipe.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        SDL_GPUColorTargetDescription color{};
        color.format = static_cast<SDL_GPUTextureFormat>(format);
        color.blend_state.enable_blend = false;
        pipe.target_info.color_target_descriptions = &color;
        pipe.target_info.num_color_targets = 1;
        SDL_GPUGraphicsPipeline *pipeline =
            CreateGraphicsPipelineMeasured(dev, &pipe);
        SDL_ReleaseGPUShader(dev, vs);
        SDL_ReleaseGPUShader(dev, fs);
        if(!pipeline) {
            lastError = std::string("pipeline(post) failed: ") + SDL_GetError();
            return false;
        }
        postPipelines.push_back(PostPipeline{ format, kind, pipeline });
        return true;
    }

    bool Device::PresentInto(void *commandBuffer, void *sourceTexture,
                             const PresentTarget &target,
                             const PresentRect &dst, const PresentRect &clip,
                             PresentFilter filter, bool blend) {
        if(!Valid() || !commandBuffer || !sourceTexture || !target.texture)
            return false;
        if(dst.w <= 0 || dst.h <= 0)
            return false;
        if(!EnsurePresentResources(target.format, blend))
            return false;
        auto *cmd = static_cast<SDL_GPUCommandBuffer *>(commandBuffer);
        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = static_cast<SDL_GPUTexture *>(target.texture);
        targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass *pass =
            frame_stats::BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
        if(!pass)
            return false;
        const bool drawn = PresentIntoPass(pass, sourceTexture, target, dst,
                                           clip, filter, blend);
        SDL_EndGPURenderPass(pass);
        return drawn;
    }

    bool Device::PresentIntoPass(void *renderPass, void *sourceTexture,
                                 const PresentTarget &target,
                                 const PresentRect &dst,
                                 const PresentRect &clip, PresentFilter filter,
                                 bool blend) {
        if(!Valid() || !renderPass || !sourceTexture)
            return false;
        if(dst.w <= 0 || dst.h <= 0)
            return false;
        if(!EnsurePresentResources(target.format, blend))
            return false;
        void *pipeline = nullptr;
        for(const auto &entry : presentPipelines)
            if(entry.format == target.format && entry.blend == blend)
                pipeline = entry.pipeline;
        if(!pipeline)
            return false;

        auto *pass = static_cast<SDL_GPURenderPass *>(renderPass);
        SDL_GPUTextureSamplerBinding binding{};
        binding.texture = static_cast<SDL_GPUTexture *>(sourceTexture);
        binding.sampler = static_cast<SDL_GPUSampler *>(
            filter == PresentFilter::Linear ? presentLinearSampler
                                            : presentSampler);
        const SDL_GPUViewport viewport{ static_cast<float>(dst.x),
                                        static_cast<float>(dst.y),
                                        static_cast<float>(dst.w),
                                        static_cast<float>(dst.h),
                                        0.0f,
                                        1.0f };
        SDL_SetGPUViewport(pass, &viewport);
        SDL_Rect scissor{ clip.x, clip.y, clip.w, clip.h };
        if(clip.w <= 0 || clip.h <= 0) {
            scissor.x = dst.x;
            scissor.y = dst.y;
            scissor.w = dst.w;
            scissor.h = dst.h;
        }
        SDL_SetGPUScissor(pass, &scissor);
        SDL_BindGPUGraphicsPipeline(
            pass, static_cast<SDL_GPUGraphicsPipeline *>(pipeline));
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        frame_stats::DrawGPUPrimitives(pass, 6, 1, 0, 0);
        return true;
    }

    bool Device::PresentHandleInto(void *commandBuffer, void *sourceTexture,
                                   void *targetTexture, int dstX, int dstY,
                                   int dstW, int dstH) {
        const PresentTarget target{ targetTexture,
                                    static_cast<unsigned>(
                                        SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM) };
        const PresentRect rect{ dstX, dstY, dstW, dstH };
        return PresentInto(commandBuffer, sourceTexture, target, rect, rect,
                           PresentFilter::Linear, false);
    }

    bool Device::SuperResolution(void *commandBuffer, void *sourceTexture,
                                 int srcW, int srcH, void *scratchTexture,
                                 void *outputTexture, int dstW, int dstH,
                                 SuperResolutionMode mode, float sharpness) {
        if(!Valid() || !commandBuffer || !sourceTexture || !scratchTexture ||
           !outputTexture || srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0)
            return false;
        auto *cmd = static_cast<SDL_GPUCommandBuffer *>(commandBuffer);
        if(!EnsurePresentSamplers())
            return false;
        const auto nearest = static_cast<SDL_GPUSampler *>(presentSampler);
        const auto linear = static_cast<SDL_GPUSampler *>(presentLinearSampler);
        (void)linear;
        const unsigned rgba = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        const auto encode = [&](int kind, void *target, int viewW, int viewH,
                                SDL_GPUTextureSamplerBinding *bindings,
                                Uint32 bindingCount, const float *params0,
                                const float *params1) {
            if(!EnsurePostPipeline(rgba, kind))
                return false;
            void *pipeline = nullptr;
            for(const auto &entry : postPipelines)
                if(entry.format == rgba && entry.kind == kind)
                    pipeline = entry.pipeline;
            if(!pipeline)
                return false;
            SDL_PushGPUFragmentUniformData(cmd, 0, params0, 16);
            if(params1)
                SDL_PushGPUFragmentUniformData(cmd, 1, params1, 16);
            SDL_GPUColorTargetInfo info{};
            info.texture = static_cast<SDL_GPUTexture *>(target);
            info.load_op = SDL_GPU_LOADOP_DONT_CARE;
            info.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass *pass =
                frame_stats::BeginGPURenderPass(cmd, &info, 1, nullptr);
            if(!pass)
                return false;
            SDL_GPUViewport viewport{ 0.0f,
                                      0.0f,
                                      static_cast<float>(viewW),
                                      static_cast<float>(viewH),
                                      0.0f,
                                      1.0f };
            SDL_SetGPUViewport(pass, &viewport);
            SDL_Rect scissor{ 0, 0, viewW, viewH };
            SDL_SetGPUScissor(pass, &scissor);
            SDL_BindGPUGraphicsPipeline(
                pass, static_cast<SDL_GPUGraphicsPipeline *>(pipeline));
            SDL_BindGPUFragmentSamplers(pass, 0, bindings, bindingCount);
            frame_stats::DrawGPUPrimitives(pass, 6, 1, 0, 0);
            SDL_EndGPURenderPass(pass);
            return true;
        };
        if(mode == SuperResolutionMode::Fsr1) {
            const bool sharpen = sharpness > 0.0f;
            void *easuTarget = sharpen ? scratchTexture : outputTexture;
            SDL_GPUTextureSamplerBinding bindings[1] = {
                { static_cast<SDL_GPUTexture *>(sourceTexture), nearest }
            };
            const float easuParams[4] = { static_cast<float>(srcW),
                                          static_cast<float>(srcH),
                                          static_cast<float>(dstW),
                                          static_cast<float>(dstH) };
            if(!encode(0, easuTarget, dstW, dstH, bindings, 1, easuParams,
                       nullptr))
                return false;
            if(!sharpen)
                return true;
            SDL_GPUTextureSamplerBinding rcasBindings[1] = {
                { static_cast<SDL_GPUTexture *>(scratchTexture), nearest }
            };
            const float factor = sharpness >= 1.0f
                ? 1.0f
                : std::exp2(-(2.0f * (1.0f - sharpness)));
            const float rcasParams[4] = { factor, 0.0f, 0.0f, 0.0f };
            return encode(1, outputTexture, dstW, dstH, rcasBindings, 1,
                          rcasParams, nullptr);
        }
        // Lanczos2：水平趟写到 scratch 的 dstW x srcH，再垂直趟写到 output。
        SDL_GPUTextureSamplerBinding horizontal[1] = {
            { static_cast<SDL_GPUTexture *>(sourceTexture), nearest }
        };
        const float hSize[4] = { static_cast<float>(srcW),
                                 static_cast<float>(srcH),
                                 static_cast<float>(dstW),
                                 static_cast<float>(srcH) };
        const float hDir[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        if(!encode(2, scratchTexture, dstW, srcH, horizontal, 1, hSize, hDir))
            return false;
        SDL_GPUTextureSamplerBinding vertical[1] = {
            { static_cast<SDL_GPUTexture *>(scratchTexture), nearest }
        };
        const float vSize[4] = { static_cast<float>(dstW),
                                 static_cast<float>(srcH),
                                 static_cast<float>(dstW),
                                 static_cast<float>(dstH) };
        const float vDir[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
        return encode(2, outputTexture, dstW, dstH, vertical, 1, vSize, vDir);
    }

    bool Device::FrameInterpolation(void *commandBuffer, void *prevTexture,
                                    void *nextTexture, void *dstTexture,
                                    void *motionTexture, int width, int height,
                                    float phase, bool flow) {
        if(!Valid() || !commandBuffer || !prevTexture || !nextTexture ||
           !dstTexture || width <= 0 || height <= 0 || !EnsurePresentSamplers())
            return false;
        auto *cmd = static_cast<SDL_GPUCommandBuffer *>(commandBuffer);
        const auto nearest = static_cast<SDL_GPUSampler *>(presentSampler);
        const auto linear = static_cast<SDL_GPUSampler *>(presentLinearSampler);
        const unsigned rgba8 = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        if(flow) {
            constexpr int blockSize = 16;
            constexpr int searchRadius = 12;
            if(!motionTexture || !EnsurePostPipeline(rgba8, 4))
                return false;
            const int motionW = (width + blockSize - 1) / blockSize;
            const int motionH = (height + blockSize - 1) / blockSize;
            {
                void *pipeline = nullptr;
                for(const auto &entry : postPipelines)
                    if(entry.format == rgba8 && entry.kind == 4)
                        pipeline = entry.pipeline;
                if(!pipeline)
                    return false;
                const float params[4] = { static_cast<float>(width),
                                          static_cast<float>(height),
                                          static_cast<float>(blockSize),
                                          static_cast<float>(searchRadius) };
                SDL_PushGPUFragmentUniformData(cmd, 0, params, 16);
                SDL_GPUColorTargetInfo info{};
                info.texture = static_cast<SDL_GPUTexture *>(motionTexture);
                info.load_op = SDL_GPU_LOADOP_DONT_CARE;
                info.store_op = SDL_GPU_STOREOP_STORE;
                SDL_GPURenderPass *pass =
                    frame_stats::BeginGPURenderPass(cmd, &info, 1, nullptr);
                if(!pass)
                    return false;
                SDL_GPUViewport viewport{ 0.0f,
                                          0.0f,
                                          static_cast<float>(motionW),
                                          static_cast<float>(motionH),
                                          0.0f,
                                          1.0f };
                SDL_SetGPUViewport(pass, &viewport);
                SDL_Rect scissor{ 0, 0, motionW, motionH };
                SDL_SetGPUScissor(pass, &scissor);
                SDL_BindGPUGraphicsPipeline(
                    pass, static_cast<SDL_GPUGraphicsPipeline *>(pipeline));
                SDL_GPUTextureSamplerBinding bindings[2] = {
                    { static_cast<SDL_GPUTexture *>(prevTexture), nearest },
                    { static_cast<SDL_GPUTexture *>(nextTexture), nearest }
                };
                SDL_BindGPUFragmentSamplers(pass, 0, bindings, 2);
                frame_stats::DrawGPUPrimitives(pass, 6, 1, 0, 0);
                SDL_EndGPURenderPass(pass);
            }
            if(!EnsurePostPipeline(rgba8, 5))
                return false;
            void *pipeline = nullptr;
            for(const auto &entry : postPipelines)
                if(entry.format == rgba8 && entry.kind == 5)
                    pipeline = entry.pipeline;
            if(!pipeline)
                return false;
            const float params[4] = { phase, 0.0f, 0.0f, 0.0f };
            SDL_PushGPUFragmentUniformData(cmd, 0, params, 16);
            SDL_GPUColorTargetInfo info{};
            info.texture = static_cast<SDL_GPUTexture *>(dstTexture);
            info.load_op = SDL_GPU_LOADOP_DONT_CARE;
            info.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass *pass =
                frame_stats::BeginGPURenderPass(cmd, &info, 1, nullptr);
            if(!pass)
                return false;
            SDL_GPUViewport viewport{ 0.0f,
                                      0.0f,
                                      static_cast<float>(width),
                                      static_cast<float>(height),
                                      0.0f,
                                      1.0f };
            SDL_SetGPUViewport(pass, &viewport);
            SDL_Rect scissor{ 0, 0, width, height };
            SDL_SetGPUScissor(pass, &scissor);
            SDL_BindGPUGraphicsPipeline(
                pass, static_cast<SDL_GPUGraphicsPipeline *>(pipeline));
            SDL_GPUTextureSamplerBinding bindings[3] = {
                { static_cast<SDL_GPUTexture *>(prevTexture), linear },
                { static_cast<SDL_GPUTexture *>(nextTexture), linear },
                { static_cast<SDL_GPUTexture *>(motionTexture), linear }
            };
            SDL_BindGPUFragmentSamplers(pass, 0, bindings, 3);
            frame_stats::DrawGPUPrimitives(pass, 6, 1, 0, 0);
            SDL_EndGPURenderPass(pass);
            return true;
        }
        if(!EnsurePostPipeline(rgba8, 3))
            return false;
        void *pipeline = nullptr;
        for(const auto &entry : postPipelines)
            if(entry.format == rgba8 && entry.kind == 3)
                pipeline = entry.pipeline;
        if(!pipeline)
            return false;
        const float params[4] = { phase, 0.0f, 0.0f, 0.0f };
        SDL_PushGPUFragmentUniformData(cmd, 0, params, 16);
        SDL_GPUColorTargetInfo info{};
        info.texture = static_cast<SDL_GPUTexture *>(dstTexture);
        info.load_op = SDL_GPU_LOADOP_DONT_CARE;
        info.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass *pass =
            frame_stats::BeginGPURenderPass(cmd, &info, 1, nullptr);
        if(!pass)
            return false;
        SDL_GPUViewport viewport{
            0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height),
            0.0f, 1.0f
        };
        SDL_SetGPUViewport(pass, &viewport);
        SDL_Rect scissor{ 0, 0, width, height };
        SDL_SetGPUScissor(pass, &scissor);
        SDL_BindGPUGraphicsPipeline(
            pass, static_cast<SDL_GPUGraphicsPipeline *>(pipeline));
        SDL_GPUTextureSamplerBinding bindings[2] = {
            { static_cast<SDL_GPUTexture *>(prevTexture), linear },
            { static_cast<SDL_GPUTexture *>(nextTexture), linear }
        };
        SDL_BindGPUFragmentSamplers(pass, 0, bindings, 2);
        frame_stats::DrawGPUPrimitives(pass, 6, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        return true;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    krkr::render::TextureFrame HybridTexture::GetPresentationFrame() {
        RequirePixels();
        render::TransferSourceScope scope(render::TransferSource::FrameCapture,
                                          true);
        if(GetFormat() != TVPTextureFormat::RGBA) {
            // Gray（文字覆盖率）纹理不是可呈现的帧，交回软件帧。
            EnsureCpu();
            return Software->GetPresentationFrame();
        }
        void *handle = nullptr;
        if(GpuPresentationHandle(handle)) {
            return krkr::render::SdlGpuFrame{ handle, Owner->Handle(),
                                              static_cast<unsigned>(Width),
                                              static_cast<unsigned>(Height) };
        }
        EnsureCpu();
        return Software->GetPresentationFrame();
    }

    bool HybridTexture::GpuPresentationHandle(void *&texture) const {
        if(deferred || !GpuTexture || !GpuTexture->GpuUploadValid())
            return false;
        texture = GpuTexture->GpuHandle();
        return texture != nullptr;
    }
} // namespace krkr::sdl::gpu
