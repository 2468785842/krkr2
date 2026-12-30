#include "MotionGpuSurface.h"
#include "MotionGpuRenderer.h"
#include "GpuDiagnostics.h"
#include "GpuShaders.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <memory>

namespace motion::gpu {
    namespace {
        namespace stats = krkr::frame_stats;
        constexpr uint32_t Fill = 9, FillRgb = 10, EraseAlpha = 11,
                           ApplyMask = 12;
        static_assert(static_cast<int>(SurfaceOp::PsScreen) == 8);

        SDL_GPUTexture *handle(Texture &texture) {
            return static_cast<SDL_GPUTexture *>(texture.GpuHandle());
        }

        bool validRect(iTVPTexture2D &texture, const tTVPRect &rect) {
            return rect.left >= 0 && rect.top >= 0 && !rect.is_empty() &&
                static_cast<unsigned>(rect.right) <= texture.GetWidth() &&
                static_cast<unsigned>(rect.bottom) <= texture.GetHeight() &&
                texture.GetFormat() == TVPTextureFormat::RGBA;
        }

        bool whole(iTVPTexture2D &texture, const tTVPRect &rect) {
            return !rect.left && !rect.top &&
                static_cast<unsigned>(rect.right) == texture.GetWidth() &&
                static_cast<unsigned>(rect.bottom) == texture.GetHeight();
        }

        // std140。等尺寸时只推送前 64 字节。缩放只附带发生变化的轴，
        // 每个坐标打包为一个 16 位起点和一个 Q11 权重。
        struct Params {
            int32_t dx, dy, sx, sy;
            int32_t w, h, sw, sh;
            uint32_t op, opacity, color, filter;
            int32_t threshold, flags, stencilType, unused;
            static constexpr int MaxTaps = 1008 * 4;

            Params(const tTVPRect &dst, const tTVPRect &src, uint32_t mode) :
                dx(dst.left), dy(dst.top), sx(src.left), sy(src.top),
                w(dst.get_width()), h(dst.get_height()), sw(src.get_width()),
                sh(src.get_height()), op(mode), opacity(255), color(0),
                filter(0), threshold(0), flags(0), stencilType(0), unused(0) {}

            bool prepare(bool linear) {
                if(w == sw && h == sh)
                    return true;
                // TryGpuAlphaD 的最近邻直接在像素中心采样；其余矩形混合
                // 按软件 resizeNearest 的左上角映射建立抽头表。
                if(!linear && op == uint32_t(SurfaceOp::AlphaOnAlpha)) {
                    filter = 3;
                    return true;
                }
                // 双轴都不放大时 stFastLinear 是面积重采样，保留原路径。
                if((linear && w <= sw && h <= sh) || sw > 65535 || sh > 65535 ||
                   (w != sw ? int64_t(w) : 0) + (h != sh ? h : 0) > MaxTaps)
                    return false;
                filter = linear ? 2 : 1;
                return true;
            }

            // 仅缩放时才为抽头表分配栈空间，常用的等尺寸路径只需 64 字节。
            void pushScaled(SDL_GPUCommandBuffer *cmd) const {
                struct Uniforms {
                    Params params;
                    uint32_t taps[MaxTaps];
                    explicit Uniforms(const Params &p) : params(p) {}
                } uniforms(*this);
                static_assert(offsetof(Uniforms, taps) == 64 &&
                              sizeof(Uniforms) <= 16384);
                Uint32 used = 0;
                auto axis = [&](int from, int to) {
                    if(from == to)
                        return;
                    const double ratio = static_cast<double>(to) / from;
                    const double scale = 1.0 / ratio;
                    for(int i = 0; i < to; ++i) {
                        const int index =
                            std::min(static_cast<int>(i * scale), from - 1);
                        unsigned weight = 0;
                        if(filter == 2 && index + 1 < from) {
                            const auto fraction = static_cast<float>(
                                (i + 1) - (index + 1) * ratio);
                            if(fraction > 0.f)
                                weight = static_cast<unsigned>(std::nearbyint(
                                    (fraction - std::floor(fraction)) *
                                    2048.f));
                        }
                        uniforms.taps[used++] = index | (weight << 16);
                    }
                };
                axis(sw, w);
                axis(sh, h);
                while(used % 4)
                    uniforms.taps[used++] = 0;
                SDL_PushGPUComputeUniformData(cmd, 0, &uniforms,
                                              sizeof(Params) + used * 4);
            }
        };

        class Surface final : public krkr::sdl::gpu::DeviceClient {
            SDL_GPUDevice *dev;
            SDL_GPUComputePipeline *pipeline = nullptr;
            SDL_GPUSampler *sampler = nullptr;
            std::unique_ptr<Texture> snapshot;

            bool preparePipeline() {
                if(!sampler) {
                    SDL_GPUSamplerCreateInfo info{};
                    sampler = SDL_CreateGPUSampler(dev, &info);
                    if(!sampler)
                        return false;
                }
                if(!pipeline) {
                    SDL_GPUComputePipelineCreateInfo info{};
#if defined(TVP_PLATFORM_MACOS)
                    info.code = reinterpret_cast<const Uint8 *>(
                        kGpuMotionSurfaceCompMsl);
                    info.code_size = std::strlen(kGpuMotionSurfaceCompMsl);
                    info.entrypoint = "main0";
                    info.format = SDL_GPU_SHADERFORMAT_MSL;
#else
                    info.code = kGpuMotionSurfaceCompSpirv;
                    info.code_size = kGpuMotionSurfaceCompSpirvSize;
                    info.entrypoint = "main";
                    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
#endif
                    info.num_samplers = 2;
                    info.num_readwrite_storage_textures = 1;
                    info.num_uniform_buffers = 1;
                    info.threadcount_x = info.threadcount_y = 8;
                    info.threadcount_z = 1;
                    pipeline = SDL_CreateGPUComputePipeline(dev, &info);
                }
                return pipeline != nullptr;
            }

            bool copy(SDL_GPUCommandBuffer *cmd, Texture &dst, Texture &src,
                      int dx, int dy, int sx, int sy, int w, int h) {
                auto *pass = stats::BeginGPUCopyPass(cmd);
                if(!pass)
                    return false;
                SDL_GPUTextureLocation from{}, to{};
                from.texture = handle(src);
                from.x = sx;
                from.y = sy;
                to.texture = handle(dst);
                to.x = dx;
                to.y = dy;
                SDL_CopyGPUTextureToTexture(pass, &from, &to, w, h, 1, false);
                SDL_EndGPUCopyPass(pass);
                const uint64_t bytes = static_cast<uint64_t>(w) * h * 4;
                if(stats::current)
                    stats::current->gpu.copyBytes += bytes;
                krkr::render_metrics::RecordTextureCopy(bytes);
                return true;
            }

            bool clear(SDL_GPUCommandBuffer *cmd, Texture &dst,
                       uint32_t color) {
                SDL_GPUColorTargetInfo info{};
                info.texture = handle(dst);
                info.load_op = SDL_GPU_LOADOP_CLEAR;
                info.clear_color = { (color & 255u) / 255.f,
                                     ((color >> 8) & 255u) / 255.f,
                                     ((color >> 16) & 255u) / 255.f,
                                     (color >> 24) / 255.f };
                info.store_op = SDL_GPU_STOREOP_STORE;
                auto *pass = stats::BeginGPURenderPass(cmd, &info, 1, nullptr);
                if(!pass)
                    return false;
                SDL_EndGPURenderPass(pass);
                return true;
            }

            bool compute(SDL_GPUCommandBuffer *cmd, Texture &dst, Texture *src,
                         SDL_GPUTexture *table, const Params &p) {
                SDL_GPUStorageTextureReadWriteBinding output{};
                output.texture = handle(dst);
                auto *pass =
                    SDL_BeginGPUComputePass(cmd, &output, 1, nullptr, 0);
                if(!pass)
                    return false;
                SDL_GPUTextureSamplerBinding inputs[] = {
                    { src ? handle(*src) : table, sampler }, { table, sampler }
                };
                SDL_BindGPUComputePipeline(pass, pipeline);
                SDL_BindGPUComputeSamplers(pass, 0, inputs, 2);
                if(p.filter == 1 || p.filter == 2)
                    p.pushScaled(cmd);
                else
                    SDL_PushGPUComputeUniformData(cmd, 0, &p, sizeof(p));
                SDL_DispatchGPUCompute(pass, (p.w + 7u) / 8u, (p.h + 7u) / 8u,
                                       1);
                SDL_EndGPUComputePass(pass);
                return true;
            }

        public:
            explicit Surface(SDL_GPUDevice *device) : dev(device) {}
            ~Surface() override {
                if(sampler)
                    SDL_ReleaseGPUSampler(dev, sampler);
                if(pipeline)
                    SDL_ReleaseGPUComputePipeline(dev, pipeline);
            }
            // 所有复制、清屏与计算通道都在本次编码内结束。
            void EndPass() noexcept override {}

            bool encode(Device &device, Texture &dst, Texture *src, Params &p,
                        bool full) {
                const bool copyOnly =
                    p.op == uint32_t(SurfaceOp::Copy) && !p.filter;
                const bool clearOnly = p.op == Fill && full;
                SDL_GPUTexture *table = nullptr;
                if(!copyOnly && !clearOnly) {
                    if(!dst.SupportsStorageReadWrite() || !preparePipeline())
                        return false;
                    table = GetBlendTable(device);
                    if(!table)
                        return false;
                }
                // 自遮罩可能源、目标错位且重叠。只冻结本笔实际读取的源矩形；
                // 目标在计算通道内原位读写，每次调用独占一个像素。
                const bool overlap = src && handle(*src) == handle(dst);
                if(overlap) {
                    if(!snapshot || snapshot->GetWidth() < unsigned(p.sw) ||
                       snapshot->GetHeight() < unsigned(p.sh))
                        snapshot = std::make_unique<Texture>(device, p.sw, p.sh,
                                                             nullptr, 0, false);
                    if(!snapshot->EnsureAllocated())
                        return false;
                }
                auto *cmd = BeginCommands(dev, handle(dst), false);
                if(!cmd)
                    return false;
                if(overlap) {
                    if(!copy(cmd, *snapshot, *src, 0, 0, p.sx, p.sy, p.sw,
                             p.sh)) {
                        AbortCommands(cmd);
                        return false;
                    }
                    p.sx = p.sy = 0;
                    src = snapshot.get();
                    src->MarkGpuModified();
                }
                const bool ok = copyOnly
                    ? copy(cmd, dst, *src, p.dx, p.dy, p.sx, p.sy, p.w, p.h)
                    : clearOnly ? clear(cmd, dst, p.color)
                                : compute(cmd, dst, src, table, p);
                if(!ok) {
                    AbortCommands(cmd);
                    return false;
                }
                if(!FinishCommands(cmd))
                    return false;
                dst.MarkGpuModified();
                return true;
            }
        };

        bool run(iTVPTexture2D *dst, iTVPTexture2D *src, const tTVPRect &rect,
                 const tTVPRect &source, Params &params, bool linear = false) {
            auto *target = dynamic_cast<HybridTexture *>(dst);
            if(!target || !validRect(*target, rect) ||
               target->CpuWriteActive() || (src && !validRect(*src, source)))
                return false;
            auto *device = target->OwnerDevice();
            if(!device || !device->Valid() || device->StencilActive())
                return false;
            if(!params.prepare(linear))
                return false;
            auto *input = dynamic_cast<Texture *>(src);
            if(auto *hybrid = dynamic_cast<HybridTexture *>(src)) {
                if(hybrid->OwnerDevice() != device ||
                   hybrid->CpuWriteActive() || !hybrid->EnsureGpu())
                    return false;
                input = hybrid->Gpu();
            }
            if(src &&
               (!input || input->DeviceHandle() != device->Handle() ||
                !input->Upload()))
                return false;
            const bool full = whole(*target, rect);
            const bool replace = full && src != dst &&
                (params.op == Fill || params.op == uint32_t(SurfaceOp::Copy));
            if(!(replace ? target->EnsureGpuAllocated() : target->EnsureGpu()))
                return false;
            if(!device->Client<Surface>().encode(*device, *target->Gpu(), input,
                                                 params, full))
                return false;
            if(full)
                target->MarkGpuModified();
            else
                target->MarkGpuModifiedRect(rect);
            return true;
        }
    } // namespace

    bool Composite(iTVPTexture2D *dst, iTVPTexture2D *src, const tTVPRect &rect,
                   const tTVPRect &source, SurfaceOp op, int opacity,
                   bool linear, bool holdAlpha) {
        if(!src || opacity < 0 || opacity > 255 ||
           (opacity != 255 &&
            (op == SurfaceOp::Copy || op == SurfaceOp::CopyColor)))
            return false;
        if(holdAlpha && op == SurfaceOp::Copy)
            op = SurfaceOp::CopyColor;
        Params params(rect, source, static_cast<uint32_t>(op));
        params.opacity = opacity;
        return run(dst, src, rect, source, params, linear);
    }

    bool Clear(iTVPTexture2D *dst, const tTVPRect &rect, uint32_t rgba,
               bool holdAlpha) {
        Params params(rect, rect, holdAlpha ? FillRgb : Fill);
        params.color = rgba;
        return run(dst, nullptr, rect, rect, params);
    }

    bool ClearAlpha(iTVPTexture2D *dst, const tTVPRect &rect) {
        Params params(rect, rect, EraseAlpha);
        return run(dst, nullptr, rect, rect, params);
    }

    bool Mask(iTVPTexture2D *dst, iTVPTexture2D *src, const tTVPRect &rect,
              const tTVPRect &source, int threshold, int flags,
              int stencilType) {
        if(!src || rect.get_width() != source.get_width() ||
           rect.get_height() != source.get_height())
            return false;
        if((flags & 4) && dst != src && CutMask(dst, src, rect, source))
            return true;
        Params params(rect, source, ApplyMask);
        params.threshold = threshold;
        params.flags = flags;
        params.stencilType = stencilType;
        return run(dst, src, rect, source, params);
    }
} // namespace motion::gpu
