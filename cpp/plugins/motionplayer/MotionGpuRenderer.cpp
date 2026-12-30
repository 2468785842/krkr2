#include "MotionGpuRenderer.h"
#include "MotionGpuBatch.h"
#include "GpuDiagnostics.h"
#include "EnvSwitch.h"

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_properties.h>
#include <algorithm>
#include <cstdint>
#include <cstring>

// tvpgl.cpp 初始化的字节表。保留其中按 float 截断的权重，避免在 GPU 上重算。
extern "C" {
extern unsigned char TVPOpacityOnOpacityTable[256 * 256];
extern unsigned char TVPNegativeMulTable[256 * 256];
}

namespace motion::gpu {
    namespace {
        namespace stats = krkr::frame_stats;
        namespace metrics = krkr::render_metrics;
        constexpr int TableBytes = 256 * 256 * 2;

        SDL_GPUTexture *handle(Texture &texture) {
            return static_cast<SDL_GPUTexture *>(texture.GpuHandle());
        }

        bool compatible(Device &device, Texture &dst, Texture &src) {
            return &dst != &src && dst.DeviceHandle() == device.Handle() &&
                src.DeviceHandle() == device.Handle() &&
                dst.GetFormat() == TVPTextureFormat::RGBA &&
                src.GetFormat() == TVPTextureFormat::RGBA;
        }

        bool validGrid(const tTVPPointD *points, int cols, int rows) {
            return points && FitsDirectGrid(cols, rows);
        }

        // 与 gpu_motion_grid.vert 的 std140 布局一致。只写入并推送实际使用的
        // vec4，延迟图层重绘时也不再遍历 double 点列。
        struct Grid {
            int32_t dims[4];
            float sizes[4];
            float xy[2 * MaxGridPoints];

            void pack(const tTVPPointD *points, int cols, int rows, int width,
                      int height, int sw, int sh) {
                dims[0] = cols;
                dims[1] = rows;
                dims[2] = dims[3] = 0;
                sizes[0] = static_cast<float>(width);
                sizes[1] = static_cast<float>(height);
                sizes[2] = static_cast<float>(sw);
                sizes[3] = static_cast<float>(sh);
                const int count = cols * rows;
                for(int i = 0; i < count; ++i) {
                    xy[2 * i] = static_cast<float>(points[i].x);
                    xy[2 * i + 1] = static_cast<float>(points[i].y);
                }
                if(count & 1)
                    xy[2 * count] = xy[2 * count + 1] = 0.f;
            }
        };
        static_assert(sizeof(Grid) == 32 + 256 * 16 && sizeof(Grid) <= 16384);

        SDL_GPUShader *shader(SDL_GPUDevice *dev, SDL_GPUShaderStage stage,
                              const unsigned char *code, size_t size,
                              Uint32 uniforms) {
            SDL_GPUShaderCreateInfo info{};
            info.stage = stage;
            info.code = code;
            info.code_size = size;
#if defined(TVP_PLATFORM_MACOS)
            info.entrypoint = "main0";
            info.format = SDL_GPU_SHADERFORMAT_MSL;
#else
            info.entrypoint = "main";
            info.format = SDL_GPU_SHADERFORMAT_SPIRV;
#endif
            info.num_samplers = stage == SDL_GPU_SHADERSTAGE_FRAGMENT ? 1 : 0;
            info.num_uniform_buffers = uniforms;
            return SDL_CreateGPUShader(dev, &info);
        }

        SDL_GPUGraphicsPipeline *pipeline(SDL_GPUDevice *dev, bool cut) {
#if defined(TVP_PLATFORM_MACOS)
            auto *vs =
                shader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                       reinterpret_cast<const unsigned char *>(
                           cut ? kGpuVertMsl : kGpuMotionGridVertMsl),
                       std::strlen(cut ? kGpuVertMsl : kGpuMotionGridVertMsl),
                       cut ? 0 : 1);
#else
            auto *vs =
                shader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                       cut ? kGpuVertSpirv : kGpuMotionGridVertSpirv,
                       cut ? kGpuVertSpirvSize : kGpuMotionGridVertSpirvSize,
                       cut ? 0 : 1);
#endif
            if(!vs)
                return nullptr;
#if defined(TVP_PLATFORM_MACOS)
            auto *fs = shader(
                dev, SDL_GPU_SHADERSTAGE_FRAGMENT,
                reinterpret_cast<const unsigned char *>(
                    cut ? kGpuMotionCutFragMsl : kGpuMotionGridFragMsl),
                std::strlen(cut ? kGpuMotionCutFragMsl : kGpuMotionGridFragMsl),
                1);
#else
            auto *fs = shader(
                dev, SDL_GPU_SHADERSTAGE_FRAGMENT,
                cut ? kGpuMotionCutFragSpirv : kGpuMotionGridFragSpirv,
                cut ? kGpuMotionCutFragSpirvSize : kGpuMotionGridFragSpirvSize,
                1);
#endif
            SDL_GPUGraphicsPipeline *result = nullptr;
            if(fs) {
                SDL_GPUColorTargetDescription color{};
                color.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
                if(cut) {
                    color.blend_state.enable_color_write_mask = true;
                    color.blend_state.color_write_mask =
                        SDL_GPU_COLORCOMPONENT_A;
                }
                SDL_GPUGraphicsPipelineCreateInfo info{};
                info.vertex_shader = vs;
                info.fragment_shader = fs;
                info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
                info.rasterizer_state.enable_depth_clip = true;
                info.target_info.color_target_descriptions = &color;
                info.target_info.num_color_targets = 1;
                result = SDL_CreateGPUGraphicsPipeline(dev, &info);
                SDL_ReleaseGPUShader(dev, fs);
            }
            SDL_ReleaseGPUShader(dev, vs);
            return result;
        }

        class Renderer final : public krkr::sdl::gpu::DeviceClient {
            SDL_GPUDevice *dev;
            SDL_GPUGraphicsPipeline *gridPipeline = nullptr,
                                    *cutPipeline = nullptr;
            SDL_GPUComputePipeline *blendPipeline = nullptr;
            SDL_GPUSampler *sampler = nullptr;
            SDL_GPUTexture *table = nullptr;

            SDL_GPUCommandBuffer *cmd = nullptr;
            SDL_GPURenderPass *pass = nullptr;
            SDL_GPUTexture *output = nullptr;
            // 每次 Push 都复制本笔参数，复用 CPU 暂存区可避免大网格的栈探测。
            Grid gridInput;
            MotionBlend layers[MaxMotionBlends];
            SDL_GPUTexture *sources[MaxMotionBlends];
            int count = 0;

            bool prepare(SDL_GPUGraphicsPipeline *&cached, bool cut) {
                if(!sampler) {
                    SDL_GPUSamplerCreateInfo info{};
                    sampler = SDL_CreateGPUSampler(dev, &info);
                    if(!sampler)
                        return false;
                }
                if(!cached)
                    cached = pipeline(dev, cut);
                return cached != nullptr;
            }

            SDL_GPUTexture *makeTexture(int size, SDL_GPUTextureFormat format,
                                        SDL_GPUTextureUsageFlags usage,
                                        int bytes) {
                SDL_GPUTextureCreateInfo info{};
                info.type = SDL_GPU_TEXTURETYPE_2D;
                info.format = format;
                info.usage = usage;
                info.width = info.height = size;
                info.layer_count_or_depth = info.num_levels = 1;
                auto *texture = SDL_CreateGPUTexture(dev, &info);
                if(texture)
                    metrics::AdjustRawTextureBytes(bytes);
                return texture;
            }

            // 两张字节表打包为 RG8。上传成功后才缓存。
            bool uploadTable() {
                SDL_GPUTransferBufferCreateInfo info{};
                info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
                info.size = TableBytes;
                auto *upload = SDL_CreateGPUTransferBuffer(dev, &info);
                if(!upload)
                    return false;
                auto *bytes = static_cast<uint8_t *>(
                    SDL_MapGPUTransferBuffer(dev, upload, false));
                if(!bytes) {
                    SDL_ReleaseGPUTransferBuffer(dev, upload);
                    return false;
                }
                for(int i = 0; i < 256 * 256; ++i) {
                    bytes[2 * i] = TVPOpacityOnOpacityTable[i];
                    bytes[2 * i + 1] = TVPNegativeMulTable[i];
                }
                SDL_UnmapGPUTransferBuffer(dev, upload);
                auto *uploadCmd = stats::AcquireGPUCommandBuffer(dev);
                auto *copy =
                    uploadCmd ? stats::BeginGPUCopyPass(uploadCmd) : nullptr;
                if(copy) {
                    SDL_GPUTextureTransferInfo src{};
                    src.transfer_buffer = upload;
                    SDL_GPUTextureRegion dst{};
                    dst.texture = table;
                    dst.w = dst.h = 256;
                    dst.d = 1;
                    SDL_UploadToGPUTexture(copy, &src, &dst, false);
                    SDL_EndGPUCopyPass(copy);
                    metrics::RecordUpload(metrics::TransferKind::Texture,
                                          TableBytes);
                    if(stats::current)
                        stats::current->gpu.uploadBytes += TableBytes;
                }
                SDL_ReleaseGPUTransferBuffer(dev, upload);
                if(!copy) {
                    if(uploadCmd)
                        SDL_CancelGPUCommandBuffer(uploadCmd);
                    return false;
                }
                return krkr::sdl::gpu::SubmitWithPendingUploads(
                    uploadCmd, metrics::SubmitReason::Upload);
            }

            bool open(SDL_GPUTexture *target, bool load, uint32_t clear) {
                if(pass) {
                    metrics::RecordRenderPassReuse();
                    return true;
                }
                SDL_GPUColorTargetInfo info{};
                info.texture = target;
                info.load_op =
                    load ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
                info.clear_color = { (clear & 255u) / 255.f,
                                     ((clear >> 8) & 255u) / 255.f,
                                     ((clear >> 16) & 255u) / 255.f,
                                     (clear >> 24) / 255.f };
                info.store_op = SDL_GPU_STOREOP_STORE;
                pass = stats::BeginGPURenderPass(cmd, &info, 1, nullptr, true);
                return pass != nullptr;
            }

            void clip(int left, int top, int width, int height,
                      const SDL_Rect &rect) {
                SDL_GPUViewport viewport{ static_cast<float>(left),
                                          static_cast<float>(top),
                                          static_cast<float>(width),
                                          static_cast<float>(height),
                                          0.f,
                                          1.f };
                SDL_SetGPUViewport(pass, &viewport);
                SDL_SetGPUScissor(pass, &rect);
            }

            void draw(SDL_GPUGraphicsPipeline *program, Texture &src,
                      Uint32 vertices) {
                SDL_GPUTextureSamplerBinding binding{ handle(src), sampler };
                SDL_BindGPUGraphicsPipeline(pass, program);
                SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
                stats::DrawGPUPrimitives(pass, vertices, 1, 0, 0);
            }

            void release(SDL_GPUTexture *&texture, int bytes) {
                if(texture) {
                    SDL_ReleaseGPUTexture(dev, texture);
                    metrics::AdjustRawTextureBytes(-bytes);
                    texture = nullptr;
                }
            }

        public:
            const bool supported;
            explicit Renderer(SDL_GPUDevice *device) :
                dev(device), supported([device] {
                    const char *driver = SDL_GetGPUDeviceDriver(device);
                    return SDL_GetBooleanProperty(
                               SDL_GetGPUDeviceProperties(device),
                               "krkr.mesh.uniform", false) ||
                        (driver && std::strcmp(driver, "metal") == 0 &&
                         krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_MESH_UNIFORM",
                                                     true));
                }()) {}
            ~Renderer() override {
                release(table, TableBytes);
                if(sampler)
                    SDL_ReleaseGPUSampler(dev, sampler);
                if(gridPipeline)
                    SDL_ReleaseGPUGraphicsPipeline(dev, gridPipeline);
                if(cutPipeline)
                    SDL_ReleaseGPUGraphicsPipeline(dev, cutPipeline);
                if(blendPipeline)
                    SDL_ReleaseGPUComputePipeline(dev, blendPipeline);
            }

            bool prepareBatch() {
                if(!prepare(gridPipeline, false))
                    return false;
                if(!blendPipeline)
                    blendPipeline = CreateMotionBlendPipeline(dev);
                if(!blendPipeline)
                    return false;
                return lookup() != nullptr;
            }

            SDL_GPUTexture *lookup() {
                if(!table) {
                    table =
                        makeTexture(256, SDL_GPU_TEXTUREFORMAT_R8G8_UNORM,
                                    SDL_GPU_TEXTUREUSAGE_SAMPLER, TableBytes);
                    if(!table || !uploadTable()) {
                        release(table, TableBytes);
                        return nullptr;
                    }
                }
                return table;
            }

            bool References(SDL_GPUTexture *texture) const noexcept override {
                return std::find(sources, sources + count, texture) !=
                    sources + count;
            }

            void EndPass() noexcept override {
                if(pass)
                    SDL_EndGPURenderPass(pass);
                if(count) {
                    if(EncodeMotionBlends(cmd, blendPipeline, output, sources,
                                          table, sampler, layers, count)) {
                        if(auto *s = stats::current) {
                            ++s->motionBatches;
                            s->motionBatchLayers += count;
                        }
                    } else {
                        // 只有在派发前才可能失败。逐笔重试，不能重复已合成的层。
                        for(int i = 0; i < count; ++i)
                            if(!EncodeMotionBlends(cmd, blendPipeline, output,
                                                   sources + i, table, sampler,
                                                   layers + i, 1)) {
                                SDL_LogError(SDL_LOG_CATEGORY_GPU,
                                             "MotionPlayer blend failed: %s",
                                             SDL_GetError());
                                break;
                            }
                    }
                }
                pass = nullptr;
                output = nullptr;
                cmd = nullptr;
                count = 0;
            }

            bool compose(Texture &dst, Texture &src, const MotionBlend &layer) {
                if(!dst.SupportsStorageReadWrite() || !prepareBatch())
                    return false;
                // 一次合成派发只占一笔设备命令。首层登记通道，后续图层仅
                // 追加参数，任何提交、读回、换目标和纹理释放都先经 EndPass
                // 清空 count。尚未录制的供给上传仍须经过 BeginCommands 排序。
                auto *target = handle(dst);
                const bool append = count && count < MaxMotionBlends &&
                    output == target && !krkr::sdl::gpu::UploadBatchPending();
                if(!append) {
                    cmd = BeginCommands(dev, target, false);
                    if(!cmd)
                        return false;
                    output = target;
                }
                sources[count] = handle(src);
                layers[count++] = layer;
                if(!append && !FinishCommands(cmd, true))
                    return false;
                dst.MarkGpuModified();
                return true;
            }

            bool grid(Texture &dst, Texture &src, const tTVPPointD *points,
                      int cols, int rows, bool linear, uint32_t clear) {
                if(!prepare(gridPipeline, false))
                    return false;
                cmd = BeginCommands(dev, handle(dst), false);
                if(!cmd)
                    return false;
                if(!open(handle(dst), false, clear)) {
                    AbortCommands(cmd);
                    return false;
                }
                gridInput.pack(points, cols, rows, dst.GetWidth(),
                               dst.GetHeight(), src.GetWidth(),
                               src.GetHeight());
                const int n = cols * rows;
                const Uint32 pushBytes = 32 + ((n + 1) / 2) * 16;
                // Metal 的 setVertexBytes 上限为 4 KiB；超过时回退计算网格。
                const char *driver = SDL_GetGPUDeviceDriver(dev);
                if(pushBytes > 4096 && driver &&
                   std::strcmp(driver, "metal") == 0) {
                    AbortCommands(cmd);
                    return false;
                }
                SDL_PushGPUVertexUniformData(cmd, 0, &gridInput, pushBytes);
                const int32_t params[4] = {
                    static_cast<int32_t>(src.GetWidth()),
                    static_cast<int32_t>(src.GetHeight()), linear, 0
                };
                SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params));
                draw(gridPipeline, src, (cols - 1) * (rows - 1) * 6);
                if(!FinishCommands(cmd, true))
                    return false;
                dst.MarkGpuModified();
                return true;
            }

            bool cut(Texture &dst, Texture &src, int dx, int dy, int sx, int sy,
                     int w, int h) {
                if(!prepare(cutPipeline, true))
                    return false;
                cmd = BeginCommands(dev, handle(dst), !count);
                if(!cmd)
                    return false;
                if(!open(handle(dst), true, 0)) {
                    AbortCommands(cmd);
                    return false;
                }
                const int32_t params[4] = { dx, dy, sx, sy };
                SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params));
                clip(dx, dy, w, h, { dx, dy, w, h });
                draw(cutPipeline, src, 3);
                if(!FinishCommands(cmd))
                    return false;
                dst.MarkGpuModified();
                return true;
            }
        };

        struct DeferredGrid final : HybridTexture::DeferredContent {
            HybridTexture *source = nullptr;
            // 像素由图层持有。窗口合成不再偏移网格、重绘或复制。
            Texture *pixels = nullptr;
            ~DeferredGrid() override {
                if(source)
                    source->Release();
            }

            bool Materialize(Device &, Texture &dst) override {
                if(pixels != &dst)
                    return false;
                if(auto *s = stats::current)
                    ++s->motionMaterialized;
                return true;
            }

            bool Composite(Device &device, HybridTexture &target,
                           const tTVPRect &dst, const tTVPRect &src,
                           int opacity,
                           HybridTexture::CompositeOp op) override {
                if(&target == source || !target.EnsureGpu())
                    return false;
                const MotionBlend blend{
                    dst.left,        dst.top,
                    src.left,        src.top,
                    src.get_width(), src.get_height(),
                    opacity,         static_cast<int>(op)
                };
                return device.Client<Renderer>().compose(*target.Gpu(), *pixels,
                                                         blend);
            }
        };
    } // namespace

    SDL_GPUTexture *GetBlendTable(Device &device) {
        return device.Valid() ? device.Client<Renderer>().lookup() : nullptr;
    }

    bool CanDrawGrid(Device &device) {
        if(!device.Valid() || device.StencilActive())
            return false;
        return device.Client<Renderer>().supported;
    }

    bool CanBatch(Device &device) {
        return device.SupportsStorageTargets() && CanDrawGrid(device);
    }

    bool DrawGrid(Device &device, Texture &dst, Texture &src,
                  const tTVPPointD *points, int cols, int rows, bool linear,
                  uint32_t clear) {
        if(!validGrid(points, cols, rows) || !CanDrawGrid(device) ||
           !compatible(device, dst, src) || !dst.GetWidth() ||
           !dst.GetHeight() || !src.GetWidth() || !src.GetHeight() ||
           !dst.EnsureAllocated() || !src.Upload())
            return false;
        return device.Client<Renderer>().grid(dst, src, points, cols, rows,
                                              linear, clear);
    }

    bool DeferGrid(HybridTexture &dst, HybridTexture &src,
                   const tTVPPointD *points, int cols, int rows, bool linear,
                   uint32_t clear) {
        auto *device = dst.OwnerDevice();
        if(!validGrid(points, cols, rows) || !device || !CanBatch(*device) ||
           device != src.OwnerDevice() || &src == &dst ||
           src.HasDeferredContent() || src.CpuWriteActive() ||
           !dst.GetWidth() || !dst.GetHeight() || !src.GetWidth() ||
           !src.GetHeight() || src.GetFormat() != TVPTextureFormat::RGBA ||
           dst.GetFormat() != TVPTextureFormat::RGBA ||
           !device->Client<Renderer>().prepareBatch() || !src.EnsureGpu())
            return false;
        // 只在网格有变化时绘制一次。后续合成与脚本读取使用同一份像素。
        auto *pixels = dst.PrepareReplacement();
        if(!pixels ||
           !DrawGrid(*device, *pixels, *src.Gpu(), points, cols, rows, linear,
                     clear))
            return false;
        auto *content = dst.ReplaceContent<DeferredGrid>();
        if(!content)
            return false;
        // 引用源纹理让下一次脚本写入走 Independ，禁止延迟图层互相引用。
        if(content->source != &src) {
            src.AddRef();
            if(content->source)
                content->source->Release();
            content->source = &src;
        }
        content->pixels = pixels;
        if(auto *s = stats::current)
            ++s->motionDeferred;
        return true;
    }

    bool CutMask(Device &device, Texture &dst, Texture &src, int dx, int dy,
                 int sx, int sy, int w, int h) {
        if(!CanDrawGrid(device) || !compatible(device, dst, src) || dx < 0 ||
           dy < 0 || sx < 0 || sy < 0 || w <= 0 || h <= 0 ||
           int64_t(dx) + w > dst.GetWidth() ||
           int64_t(dy) + h > dst.GetHeight() ||
           int64_t(sx) + w > src.GetWidth() ||
           int64_t(sy) + h > src.GetHeight() || !dst.Upload() || !src.Upload())
            return false;
        return device.Client<Renderer>().cut(dst, src, dx, dy, sx, sy, w, h);
    }

    bool CutMask(iTVPTexture2D *dst, iTVPTexture2D *src,
                 const tTVPRect &dstRect, const tTVPRect &srcRect) {
        auto *target = dynamic_cast<HybridTexture *>(dst);
        auto *source = dynamic_cast<HybridTexture *>(src);
        if(!target || !source || target == source || !target->OwnerDevice() ||
           target->OwnerDevice() != source->OwnerDevice() ||
           !target->EnsureGpu() || !source->EnsureGpu() ||
           !CutMask(*target->OwnerDevice(), *target->Gpu(), *source->Gpu(),
                    dstRect.left, dstRect.top, srcRect.left, srcRect.top,
                    dstRect.get_width(), dstRect.get_height()))
            return false;
        if(!dstRect.left && !dstRect.top &&
           dstRect.right == target->GetWidth() &&
           dstRect.bottom == target->GetHeight())
            target->MarkGpuModified();
        else
            target->MarkGpuModifiedRect(dstRect);
        return true;
    }
} // namespace motion::gpu
