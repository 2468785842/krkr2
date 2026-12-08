#include "SdlGpu.h"

#include "GpuShaders.h"

#include "Krkr2Profile.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace krkr::sdl::gpu {
    namespace {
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
#if defined(__APPLE__)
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
        ShaderBlob VertexBlob() {
            return Blend(kGpuVertMsl, kGpuVertSpirv, kGpuVertSpirvSize);
        }
        ShaderBlob SolidFragmentBlob() {
            return Blend(kGpuSolidFragMsl, kGpuSolidFragSpirv,
                         kGpuSolidFragSpirvSize);
        }
        ShaderBlob TextureFragmentBlob() {
            return Blend(kGpuTextureFragMsl, kGpuTextureFragSpirv,
                         kGpuTextureFragSpirvSize);
        }

        SDL_GPUShaderFormat DeviceShaderFormats() {
#if defined(__APPLE__)
            return SDL_GPU_SHADERFORMAT_MSL;
#else
            return SDL_GPU_SHADERFORMAT_SPIRV;
#endif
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
                                    std::string &error) {
            SDL_GPUShaderCreateInfo info{};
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
    } // namespace

    bool Supported() {
#if KRKR2_SDLGPU_SHADERS
        return true;
#else
        // 构建机没有 glslang/spirv-cross，着色器没能生成，GPU 后端整体不可用。
        return false;
#endif
    }

    Device::~Device() { Reset(); }

    void Device::Reset() {
        if(device) {
            auto *dev = static_cast<SDL_GPUDevice *>(device);
            if(presentSampler)
                SDL_ReleaseGPUSampler(
                    dev, static_cast<SDL_GPUSampler *>(presentSampler));
            if(presentPipeline)
                SDL_ReleaseGPUGraphicsPipeline(
                    dev,
                    static_cast<SDL_GPUGraphicsPipeline *>(presentPipeline));
            presentSampler = nullptr;
            presentPipeline = nullptr;
            SDL_DestroyGPUDevice(static_cast<SDL_GPUDevice *>(device));
            device = nullptr;
        }
    }

    bool Device::Create() {
        Reset();
        lastError.clear();
        if(!Supported()) {
            lastError = "shader toolchain was unavailable at build time";
            return false;
        }
        if(!Supported()) {
            lastError =
                "no shader binary available for this platform's GPU backend";
            return false;
        }
        // 调试模式会打开后端验证层，诊断时用 KRKR2_GPU_DEBUG=1 启用。
        const bool debugMode = std::getenv("KRKR2_GPU_DEBUG") != nullptr;
        device = SDL_CreateGPUDevice(DeviceShaderFormats(), debugMode, nullptr);
        if(!device) {
            lastError =
                std::string("SDL_CreateGPUDevice failed: ") + SDL_GetError();
            return false;
        }
        return true;
    }

    const char *Device::DriverName() const {
        if(!device)
            return nullptr;
        return SDL_GetGPUDeviceDriver(static_cast<SDL_GPUDevice *>(device));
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
            SDL_CreateGPUGraphicsPipeline(dev, &pipe);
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

        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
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
            SDL_BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureRegion region{};
        region.texture = target;
        region.w = width;
        region.h = height;
        region.d = 1;
        SDL_GPUTextureTransferInfo dst{};
        dst.transfer_buffer = readback;
        dst.pixels_per_row = width;
        dst.rows_per_layer = height;
        SDL_DownloadFromGPUTexture(copy, &region, &dst);
        SDL_EndGPUCopyPass(copy);

        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        if(!fence) {
            lastError = std::string("SDL_SubmitGPUCommandBuffer failed: ") +
                SDL_GetError();
            SDL_ReleaseGPUTransferBuffer(dev, readback);
            SDL_ReleaseGPUTexture(dev, target);
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }
        SDL_WaitForGPUFences(dev, true, &fence, 1);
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
// Texture：CPU 镜像为权威数据，GPU 纹理惰性上传。
// ---------------------------------------------------------------------------
namespace krkr::sdl::gpu {
    Texture::Texture(Device &device, int width, int height, const void *pixels,
                     int pitch, bool opaque) :
        iTVPTexture2D(width, height), Owner(&device),
        Pixels(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u,
               0),
        Opaque(opaque) {
        if(pixels && pitch > 0) {
            const size_t rowBytes = static_cast<size_t>(width) * 4u;
            for(int y = 0; y < height; ++y) {
                std::memcpy(Pixels.data() + static_cast<size_t>(y) * rowBytes,
                            static_cast<const uint8_t *>(pixels) +
                                static_cast<size_t>(y) *
                                    static_cast<size_t>(pitch),
                            rowBytes);
            }
        }
    }

    Texture::~Texture() {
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
        return Pixels.data() + static_cast<size_t>(l) * Width * 4u;
    }

    void *Texture::GetScanLineForWrite(tjs_uint l) {
        if(l >= static_cast<tjs_uint>(Height))
            return nullptr;
        MarkCpuModified();
        return Pixels.data() + static_cast<size_t>(l) * Width * 4u;
    }

    uint32_t Texture::GetPoint(int x, int y) {
        if(x < 0 || y < 0 || x >= Width || y >= Height)
            return 0;
        uint32_t value = 0;
        std::memcpy(&value,
                    Pixels.data() + (static_cast<size_t>(y) * Width + x) * 4u,
                    4);
        return value;
    }

    void Texture::SetPoint(int x, int y, uint32_t clr) {
        if(x < 0 || y < 0 || x >= Width || y >= Height)
            return;
        MarkCpuModified();
        std::memcpy(Pixels.data() + (static_cast<size_t>(y) * Width + x) * 4u,
                    &clr, 4);
    }

    void Texture::Update(const void *pixel, TVPTextureFormat::e format,
                         int pitch, const tTVPRect &rc) {
        if(!pixel || format != TVPTextureFormat::RGBA)
            return;
        const int left = std::max(0, static_cast<int>(rc.left));
        const int top = std::max(0, static_cast<int>(rc.top));
        const int right = std::min(Width, static_cast<int>(rc.right));
        const int bottom = std::min(Height, static_cast<int>(rc.bottom));
        if(left >= right || top >= bottom)
            return;
        MarkCpuModified();
        const size_t rowBytes = static_cast<size_t>(right - left) * 4u;
        for(int y = top; y < bottom; ++y) {
            const auto *src = static_cast<const uint8_t *>(pixel) +
                static_cast<size_t>(y - top) * static_cast<size_t>(pitch) +
                static_cast<size_t>(left) * 4u;
            std::memcpy(Pixels.data() +
                            (static_cast<size_t>(y) * Width + left) * 4u,
                        src, rowBytes);
        }
    }

    krkr::render::TextureFrame Texture::GetPresentationFrame() {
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
        info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        info.usage =
            SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        info.width = static_cast<Uint32>(Width);
        info.height = static_cast<Uint32>(Height);
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        info.sample_count = SDL_GPU_SAMPLECOUNT_1;
        GpuTexture = SDL_CreateGPUTexture(dev, &info);
        return GpuTexture != nullptr;
    }

    bool Texture::Upload() {
        auto *dev = static_cast<SDL_GPUDevice *>(Owner->Handle());
        if(!dev)
            return false;
        if(GpuTexture && GpuValid)
            return true;

        if(!GpuTexture) {
            SDL_GPUTextureCreateInfo info{};
            info.type = SDL_GPU_TEXTURETYPE_2D;
            info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER |
                SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
            info.width = static_cast<Uint32>(Width);
            info.height = static_cast<Uint32>(Height);
            info.layer_count_or_depth = 1;
            info.num_levels = 1;
            info.sample_count = SDL_GPU_SAMPLECOUNT_1;
            GpuTexture = SDL_CreateGPUTexture(dev, &info);
            if(!GpuTexture)
                return false;
        }

        const Uint32 bytesPerRow = static_cast<Uint32>(Width) * 4u;
        if(!UploadBuffer) {
            SDL_GPUTransferBufferCreateInfo bi{};
            bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
            bi.size = static_cast<Uint32>(Pixels.size());
            UploadBuffer = SDL_CreateGPUTransferBuffer(dev, &bi);
            if(!UploadBuffer)
                return false;
        }

        void *mapped = SDL_MapGPUTransferBuffer(
            dev, static_cast<SDL_GPUTransferBuffer *>(UploadBuffer), true);
        if(!mapped)
            return false;
        std::memcpy(mapped, Pixels.data(), Pixels.size());
        SDL_UnmapGPUTransferBuffer(
            dev, static_cast<SDL_GPUTransferBuffer *>(UploadBuffer));

        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
        if(!cmd)
            return false;
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureTransferInfo src{};
        src.transfer_buffer =
            static_cast<SDL_GPUTransferBuffer *>(UploadBuffer);
        src.pixels_per_row = static_cast<Uint32>(Width);
        src.rows_per_layer = static_cast<Uint32>(Height);
        SDL_GPUTextureRegion dst{};
        dst.texture = static_cast<SDL_GPUTexture *>(GpuTexture);
        dst.w = static_cast<Uint32>(Width);
        dst.h = static_cast<Uint32>(Height);
        dst.d = 1;
        SDL_UploadToGPUTexture(copy, &src, &dst, false);
        SDL_EndGPUCopyPass(copy);
        if(!SDL_SubmitGPUCommandBuffer(cmd))
            return false;
        GpuValid = true;
        return true;
    }

    bool Texture::Download() {
        auto *dev = static_cast<SDL_GPUDevice *>(Owner->Handle());
        if(!dev || !GpuTexture)
            return false;
        const Uint32 bytesPerRow = static_cast<Uint32>(Width) * 4u;

        SDL_GPUTransferBufferCreateInfo bi{};
        bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        bi.size = static_cast<Uint32>(Pixels.size());
        SDL_GPUTransferBuffer *readback = SDL_CreateGPUTransferBuffer(dev, &bi);
        if(!readback)
            return false;

        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
        if(!cmd) {
            SDL_ReleaseGPUTransferBuffer(dev, readback);
            return false;
        }
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureRegion src{};
        src.texture = static_cast<SDL_GPUTexture *>(GpuTexture);
        src.w = static_cast<Uint32>(Width);
        src.h = static_cast<Uint32>(Height);
        src.d = 1;
        SDL_GPUTextureTransferInfo dst{};
        dst.transfer_buffer = readback;
        dst.pixels_per_row = static_cast<Uint32>(Width);
        dst.rows_per_layer = static_cast<Uint32>(Height);
        SDL_DownloadFromGPUTexture(copy, &src, &dst);
        SDL_EndGPUCopyPass(copy);

        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        bool ok = false;
        if(fence) {
            SDL_WaitForGPUFences(dev, true, &fence, 1);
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
        if(!texture.Upload()) {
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
            SDL_CreateGPUGraphicsPipeline(dev, &pipe);
        SDL_ReleaseGPUShader(dev, vs);
        SDL_ReleaseGPUShader(dev, fs);
        if(!pipeline) {
            lastError = std::string("SDL_CreateGPUGraphicsPipeline(textured) "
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

        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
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
            SDL_BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureRegion region{};
        region.texture = target;
        region.w = width;
        region.h = height;
        region.d = 1;
        SDL_GPUTextureTransferInfo dst{};
        dst.transfer_buffer = readback;
        dst.pixels_per_row = width;
        dst.rows_per_layer = height;
        SDL_DownloadFromGPUTexture(copy, &region, &dst);
        SDL_EndGPUCopyPass(copy);

        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        bool ok = false;
        if(fence) {
            SDL_WaitForGPUFences(dev, true, &fence, 1);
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
            if(!dst.Upload() || !src.Upload()) {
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
            // 普通 alpha 混合：src*srcA + dst*(1-srcA)。
            ApplyBlend(blend, &color.blend_state);
            // CopyRgb 只写 RGB；不开启掩码时 SDL_GPU 会写全部通道。
            color.blend_state.enable_color_write_mask = !writeAlpha;
            color.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R |
                SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;
            color.blend_state.src_color_blendfactor =
                SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            color.blend_state.dst_color_blendfactor =
                SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            color.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            color.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            color.blend_state.dst_alpha_blendfactor =
                SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            color.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            pipe.target_info.color_target_descriptions = &color;
            pipe.target_info.num_color_targets = 1;

            SDL_GPUGraphicsPipeline *pipeline =
                SDL_CreateGPUGraphicsPipeline(dev, &pipe);
            SDL_ReleaseGPUShader(dev, vs);
            SDL_ReleaseGPUShader(dev, fs);
            if(!pipeline) {
                lastError = std::string("SDL_CreateGPUGraphicsPipeline(blit) "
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

            SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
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
                SDL_BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
            SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
            SDL_EndGPURenderPass(pass);

            const bool submitted = SDL_SubmitGPUCommandBuffer(cmd);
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
// HybridTexture：软件副本权威，GPU 副本按需生成。
// ---------------------------------------------------------------------------
namespace krkr::sdl::gpu {
    HybridTexture::HybridTexture(Device &device, iTVPTexture2D *software) :
        iTVPTexture2D(static_cast<tjs_int>(software->GetWidth()),
                      static_cast<tjs_int>(software->GetHeight())),
        Owner(&device), Software(software) {
        Software->AddRef();
    }

    HybridTexture::~HybridTexture() { Software->Release(); }

    namespace {
        struct UploadStats {
            long long full = 0;
            long long bytes = 0;
        };
    } // namespace

    bool HybridTexture::EnsureGpu() {
        if(GpuTexture && GpuDirty)
            return true;
        if(Software->GetFormat() != TVPTextureFormat::RGBA)
            return false;

        const tjs_int width = static_cast<tjs_int>(Width);
        const tjs_int height = static_cast<tjs_int>(Height);
        const size_t rowBytes = static_cast<size_t>(width) * 4u;
        std::vector<uint8_t> buffer(rowBytes * static_cast<size_t>(height));
        for(tjs_int y = 0; y < height; ++y) {
            const void *row = Software->GetScanLineForRead(y);
            if(!row)
                return false;
            std::memcpy(buffer.data() + static_cast<size_t>(y) * rowBytes, row,
                        rowBytes);
        }

        GpuTexture = std::make_unique<Texture>(
            *Owner, width, height, buffer.data(), static_cast<int>(rowBytes),
            Software->IsOpaque());
        if(!GpuTexture->Upload()) {
            GpuTexture.reset();
            return false;
        }
        GpuDirty = true;
        if(std::getenv("KRKR2_GPU_STATS")) {
            static UploadStats stats;
            ++stats.full;
            stats.bytes += static_cast<long long>(rowBytes) *
                static_cast<long long>(height);
            static long long staticCount = 0;
            if(Software->IsStatic())
                ++staticCount;
            if(stats.full % 200 == 0)
                std::fprintf(
                    stderr,
                    "[gpu-stats] uploads=%lld bytes=%lldMB static=%lld "
                    "%ux%u\n",
                    stats.full, stats.bytes / (1024 * 1024), staticCount,
                    static_cast<unsigned>(width),
                    static_cast<unsigned>(height));
        }
        return true;
    }

    bool HybridTexture::EnsureGpuAllocated() {
        if(!GpuTexture)
            GpuTexture = std::make_unique<Texture>(
                *Owner, static_cast<int>(Width), static_cast<int>(Height),
                nullptr, static_cast<int>(Width) * 4, Software->IsOpaque());
        return GpuTexture->EnsureAllocated();
    }

    void HybridTexture::EnsureCpu() {
        if(GpuDirty) {
            KRKR2_ZONE("render.gpu.readback");
            SyncToSoftware();
        }
    }

    bool HybridTexture::SyncToSoftware() {
        if(!GpuTexture || !GpuDirty)
            return true; // 没有待回写的内容
        if(!GpuTexture->Download())
            return false;
        const size_t rowBytes = static_cast<size_t>(Width) * 4u;
        for(tjs_int y = 0; y < static_cast<tjs_int>(Height); ++y) {
            void *row = Software->GetScanLineForWrite(y);
            if(!row)
                return false;
            const void *src = GpuTexture->GetScanLineForRead(y);
            if(!src)
                return false;
            std::memcpy(row, src, rowBytes);
        }
        GpuDirty = false;
        return true;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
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
        if(!dst.Upload() || !src.Upload()) {
            lastError = "texture upload failed";
            return false;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);

        const ShaderBlob rectBlob = RectVertexBlob();
        SDL_GPUShaderCreateInfo vsInfo{};
        vsInfo.code_size = rectBlob.size;
        vsInfo.code = static_cast<const Uint8 *>(rectBlob.code);
        vsInfo.entrypoint = rectBlob.entrypoint;
        vsInfo.format = rectBlob.format;
        vsInfo.stage = SDL_GPU_SHADERSTAGE_VERTEX;
        vsInfo.num_uniform_buffers = 1;
        SDL_GPUShader *vs = SDL_CreateGPUShader(dev, &vsInfo);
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
        ApplyBlend(blend, &color.blend_state);
        color.blend_state.enable_color_write_mask = !writeAlpha;
        color.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R |
            SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;
        pipe.target_info.color_target_descriptions = &color;
        pipe.target_info.num_color_targets = 1;
        SDL_GPUGraphicsPipeline *pipeline =
            SDL_CreateGPUGraphicsPipeline(dev, &pipe);
        SDL_ReleaseGPUShader(dev, vs);
        SDL_ReleaseGPUShader(dev, fs);
        if(!pipeline) {
            lastError = std::string("pipeline(rect) failed: ") + SDL_GetError();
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

        const float invW = 1.0f / static_cast<float>(src.GetWidth());
        const float invH = 1.0f / static_cast<float>(src.GetHeight());
        const float u0 = static_cast<float>(sx) * invW;
        const float u1 = static_cast<float>(sx + sw) * invW;
        const float v0 = static_cast<float>(sy) * invH;
        const float v1 = static_cast<float>(sy + sh) * invH;
        // 翻转通过负的 UV 缩放表达，最近邻采样下与逐行反向读取等价。
        const float transform[4] = { flipX ? (u0 - u1) : (u1 - u0),
                                     flipY ? (v0 - v1) : (v1 - v0),
                                     flipX ? u1 : u0, flipY ? v1 : v0 };

        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
        if(!cmd) {
            SDL_ReleaseGPUSampler(dev, sampler);
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }
        SDL_PushGPUVertexUniformData(cmd, 0, transform, sizeof(transform));

        SDL_GPUTextureSamplerBinding binding{};
        binding.texture = static_cast<SDL_GPUTexture *>(src.GpuHandle());
        binding.sampler = sampler;

        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass *pass =
            SDL_BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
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
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        const bool submitted = SDL_SubmitGPUCommandBuffer(cmd);
        if(!submitted)
            lastError = std::string("rect submit failed: ") + SDL_GetError();
        SDL_ReleaseGPUSampler(dev, sampler);
        SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    bool Device::BlendWithDst(Texture &dst, Texture &src, DstBlendOp op) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(dst.GetWidth() != src.GetWidth() ||
           dst.GetHeight() != src.GetHeight()) {
            lastError = "BlendWithDst needs equal sizes";
            return false;
        }
        if(!dst.Upload() || !src.Upload()) {
            lastError = "texture upload failed";
            return false;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);

        // 不能边采样边写同一张纹理，先把目标拍一份快照。
        const int w = static_cast<int>(dst.GetWidth());
        const int h = static_cast<int>(dst.GetHeight());
        const size_t bytesPerRow = static_cast<size_t>(w) * 4u;
        std::vector<uint8_t> snapshot(bytesPerRow * static_cast<size_t>(h));
        for(int y = 0; y < h; ++y) {
            const void *row = dst.GetScanLineForRead(y);
            if(!row) {
                lastError = "snapshot read failed";
                return false;
            }
            std::memcpy(snapshot.data() + static_cast<size_t>(y) * bytesPerRow,
                        row, bytesPerRow);
        }
        Texture dstCopy(*this, w, h, snapshot.data(),
                        static_cast<int>(bytesPerRow), true);
        if(!dstCopy.Upload()) {
            lastError = "snapshot upload failed";
            return false;
        }

        SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                         VertexBlob(), 0, lastError);
        const ShaderBlob fsBlob = Blend2FragmentBlob();
        SDL_GPUShaderCreateInfo fsInfo{};
        fsInfo.code_size = fsBlob.size;
        fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
        fsInfo.entrypoint = fsBlob.entrypoint;
        fsInfo.format = fsBlob.format;
        fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        fsInfo.num_samplers = 2;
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
        // Ps* 系列先算混合色、再按源 alpha 合成；Screen/Multiply 直接写结果。
        const bool psStyle = op == DstBlendOp::PsAdd ||
            op == DstBlendOp::PsMul || op == DstBlendOp::PsScreen ||
            op == DstBlendOp::PsLighten || op == DstBlendOp::PsDarken ||
            op == DstBlendOp::PsDiff || op == DstBlendOp::PsSoftLight ||
            op == DstBlendOp::PsColorDodge || op == DstBlendOp::PsColorBurn;
        color.blend_state.enable_blend = psStyle;
        if(psStyle) {
            color.blend_state.src_color_blendfactor =
                SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            color.blend_state.dst_color_blendfactor =
                SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            color.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        }
        // 只写 RGB，保留目标 alpha，与软件侧一致。
        color.blend_state.enable_color_write_mask = true;
        color.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R |
            SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;
        pipe.target_info.color_target_descriptions = &color;
        pipe.target_info.num_color_targets = 1;
        SDL_GPUGraphicsPipeline *pipeline =
            SDL_CreateGPUGraphicsPipeline(dev, &pipe);
        SDL_ReleaseGPUShader(dev, vs);
        SDL_ReleaseGPUShader(dev, fs);
        if(!pipeline) {
            lastError =
                std::string("pipeline(blend2) failed: ") + SDL_GetError();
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

        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
        if(!cmd) {
            SDL_ReleaseGPUSampler(dev, sampler);
            SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
            return false;
        }
        int opValue = 0;
        switch(op) {
            case DstBlendOp::Screen:
                opValue = 0;
                break;
            case DstBlendOp::Multiply:
                opValue = 1;
                break;
            case DstBlendOp::PsAdd:
                opValue = 2;
                break;
            case DstBlendOp::PsMul:
                opValue = 3;
                break;
            case DstBlendOp::PsScreen:
                opValue = 4;
                break;
            case DstBlendOp::PsLighten:
                opValue = 5;
                break;
            case DstBlendOp::PsDarken:
                opValue = 6;
                break;
            case DstBlendOp::PsDiff:
                opValue = 7;
                break;
            case DstBlendOp::PsSoftLight:
                opValue = 8;
                break;
            case DstBlendOp::PsColorDodge:
                opValue = 9;
                break;
            case DstBlendOp::PsColorBurn:
                opValue = 10;
                break;
            case DstBlendOp::AlphaD:
                opValue = 11;
                break;
        }
        SDL_PushGPUFragmentUniformData(cmd, 0, &opValue, sizeof(opValue));

        SDL_GPUTextureSamplerBinding bindings[2];
        bindings[0].texture = static_cast<SDL_GPUTexture *>(src.GpuHandle());
        bindings[0].sampler = sampler;
        bindings[1].texture =
            static_cast<SDL_GPUTexture *>(dstCopy.GpuHandle());
        bindings[1].sampler = sampler;

        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass *pass =
            SDL_BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_BindGPUFragmentSamplers(pass, 0, bindings, 2);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        const bool submitted = SDL_SubmitGPUCommandBuffer(cmd);
        if(!submitted)
            lastError = std::string("blend2 submit failed: ") + SDL_GetError();
        SDL_ReleaseGPUSampler(dev, sampler);
        SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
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
        const bool blending = blendAlpha > 0 && blendAlpha < 255;
        color.blend_state.enable_blend = blending;
        if(blending) {
            // ConstAlphaBlend：dst.rgb = dst.rgb*(1-a) + color.rgb*a
            color.blend_state.src_color_blendfactor =
                SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            color.blend_state.dst_color_blendfactor =
                SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            color.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        }
        // 只写 RGB 时保留目标 alpha。
        color.blend_state.enable_color_write_mask = !writeAlpha;
        color.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R |
            SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;
        pipe.target_info.color_target_descriptions = &color;
        pipe.target_info.num_color_targets = 1;
        SDL_GPUGraphicsPipeline *pipeline =
            SDL_CreateGPUGraphicsPipeline(dev, &pipe);
        SDL_ReleaseGPUShader(dev, vs);
        SDL_ReleaseGPUShader(dev, fs);
        if(!pipeline) {
            lastError = std::string("pipeline(fill) failed: ") + SDL_GetError();
            return false;
        }

        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
        if(!cmd) {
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
        targetInfo.texture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass *pass =
            SDL_BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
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
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        const bool submitted = SDL_SubmitGPUCommandBuffer(cmd);
        if(!submitted)
            lastError = std::string("fill submit failed: ") + SDL_GetError();
        SDL_ReleaseGPUGraphicsPipeline(dev, pipeline);
        if(submitted)
            dst.MarkGpuModified();
        return submitted;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    bool Device::BlendAlphaD(Texture &dst, Texture &src) {
        if(!Valid()) {
            lastError = "device is not created";
            return false;
        }
        if(dst.GetWidth() != src.GetWidth() ||
           dst.GetHeight() != src.GetHeight()) {
            lastError = "BlendAlphaD needs equal sizes";
            return false;
        }
        if(!dst.Upload() || !src.Upload()) {
            lastError = "texture upload failed";
            return false;
        }
        auto *dev = static_cast<SDL_GPUDevice *>(device);

        const int w = static_cast<int>(dst.GetWidth());
        const int h = static_cast<int>(dst.GetHeight());
        const size_t bytesPerRow = static_cast<size_t>(w) * 4u;
        std::vector<uint8_t> snapshot(bytesPerRow * static_cast<size_t>(h));
        for(int y = 0; y < h; ++y) {
            const void *row = dst.GetScanLineForRead(y);
            if(!row) {
                lastError = "snapshot read failed";
                return false;
            }
            std::memcpy(snapshot.data() + static_cast<size_t>(y) * bytesPerRow,
                        row, bytesPerRow);
        }
        Texture dstCopy(*this, w, h, snapshot.data(),
                        static_cast<int>(bytesPerRow), true);
        if(!dstCopy.Upload()) {
            lastError = "snapshot upload failed";
            return false;
        }

        SDL_GPUShader *vs = CreateShader(dev, SDL_GPU_SHADERSTAGE_VERTEX,
                                         VertexBlob(), 0, lastError);
        if(!vs)
            return false;
        const ShaderBlob fsBlob = Blend2FragmentBlob();

        auto makePipeline = [&](bool writeAlphaOnly, DstBlendOp op) {
            SDL_GPUShaderCreateInfo fsInfo{};
            fsInfo.code_size = fsBlob.size;
            fsInfo.code = static_cast<const Uint8 *>(fsBlob.code);
            fsInfo.entrypoint = fsBlob.entrypoint;
            fsInfo.format = fsBlob.format;
            fsInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
            fsInfo.num_samplers = 2;
            fsInfo.num_uniform_buffers = 1;
            SDL_GPUShader *fs = SDL_CreateGPUShader(dev, &fsInfo);
            if(!fs)
                return static_cast<SDL_GPUGraphicsPipeline *>(nullptr);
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
            color.blend_state.enable_color_write_mask = true;
            if(writeAlphaOnly) {
                color.blend_state.enable_blend = false;
                color.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_A;
            } else {
                color.blend_state.enable_blend = true;
                color.blend_state.src_color_blendfactor =
                    SDL_GPU_BLENDFACTOR_SRC_ALPHA;
                color.blend_state.dst_color_blendfactor =
                    SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                color.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
                color.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R |
                    SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;
            }
            pipe.target_info.color_target_descriptions = &color;
            pipe.target_info.num_color_targets = 1;
            SDL_GPUGraphicsPipeline *pipeline =
                SDL_CreateGPUGraphicsPipeline(dev, &pipe);
            SDL_ReleaseGPUShader(dev, fs);
            if(!pipeline)
                lastError =
                    std::string("pipeline(alphaD) failed: ") + SDL_GetError();
            (void)op;
            return pipeline;
        };

        SDL_GPUGraphicsPipeline *rgbPipeline =
            makePipeline(false, DstBlendOp::AlphaD);
        SDL_GPUGraphicsPipeline *alphaPipeline =
            makePipeline(true, DstBlendOp::AlphaD);
        if(!rgbPipeline || !alphaPipeline) {
            if(rgbPipeline)
                SDL_ReleaseGPUGraphicsPipeline(dev, rgbPipeline);
            if(alphaPipeline)
                SDL_ReleaseGPUGraphicsPipeline(dev, alphaPipeline);
            SDL_ReleaseGPUShader(dev, vs);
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
            SDL_ReleaseGPUGraphicsPipeline(dev, rgbPipeline);
            SDL_ReleaseGPUGraphicsPipeline(dev, alphaPipeline);
            SDL_ReleaseGPUShader(dev, vs);
            return false;
        }

        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
        if(!cmd) {
            SDL_ReleaseGPUSampler(dev, sampler);
            SDL_ReleaseGPUGraphicsPipeline(dev, rgbPipeline);
            SDL_ReleaseGPUGraphicsPipeline(dev, alphaPipeline);
            SDL_ReleaseGPUShader(dev, vs);
            return false;
        }
        SDL_GPUTextureSamplerBinding bindings[2];
        bindings[0].texture = static_cast<SDL_GPUTexture *>(src.GpuHandle());
        bindings[0].sampler = sampler;
        bindings[1].texture =
            static_cast<SDL_GPUTexture *>(dstCopy.GpuHandle());
        bindings[1].sampler = sampler;
        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = static_cast<SDL_GPUTexture *>(dst.GpuHandle());
        targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;

        for(int pass = 0; pass < 2; ++pass) {
            const int opValue = pass == 0 ? 11 : 12;
            SDL_PushGPUFragmentUniformData(cmd, 0, &opValue, sizeof(opValue));
            SDL_GPURenderPass *rp =
                SDL_BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
            SDL_BindGPUGraphicsPipeline(
                rp, pass == 0 ? rgbPipeline : alphaPipeline);
            SDL_BindGPUFragmentSamplers(rp, 0, bindings, 2);
            SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
            SDL_EndGPURenderPass(rp);
        }

        const bool submitted = SDL_SubmitGPUCommandBuffer(cmd);
        if(!submitted)
            lastError = std::string("alphaD submit failed: ") + SDL_GetError();
        SDL_ReleaseGPUSampler(dev, sampler);
        SDL_ReleaseGPUGraphicsPipeline(dev, rgbPipeline);
        SDL_ReleaseGPUGraphicsPipeline(dev, alphaPipeline);
        SDL_ReleaseGPUShader(dev, vs);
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
            SDL_CreateGPUGraphicsPipeline(dev, &pipe);
        SDL_ReleaseGPUShader(dev, vs);
        SDL_ReleaseGPUShader(dev, fs);
        if(!pipeline) {
            lastError =
                std::string("pipeline(present) failed: ") + SDL_GetError();
            return false;
        }

        // 呈现不引入插值，与既有 SDL_Renderer 路径的 NEAREST 一致。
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

        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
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
            SDL_BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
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
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        // 必须等 GPU 执行完才能释放 pipeline/sampler。
        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        bool ok = false;
        if(fence) {
            SDL_WaitForGPUFences(dev, true, &fence, 1);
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
    bool Device::EnsurePresentResources() {
        auto *dev = static_cast<SDL_GPUDevice *>(device);
        if(!dev)
            return false;
        if(presentPipeline && presentSampler)
            return true;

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
            SDL_CreateGPUGraphicsPipeline(dev, &pipe);
        SDL_ReleaseGPUShader(dev, vs);
        SDL_ReleaseGPUShader(dev, fs);
        if(!pipeline) {
            lastError =
                std::string("pipeline(present) failed: ") + SDL_GetError();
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
        presentPipeline = pipeline;
        presentSampler = sampler;
        return true;
    }

    bool Device::PresentHandleInto(void *commandBuffer, void *sourceTexture,
                                   void *targetTexture, int dstX, int dstY,
                                   int dstW, int dstH) {
        if(!Valid() || !commandBuffer || !sourceTexture || !targetTexture)
            return false;
        if(!EnsurePresentResources())
            return false;
        auto *cmd = static_cast<SDL_GPUCommandBuffer *>(commandBuffer);
        SDL_GPUTextureSamplerBinding binding{};
        binding.texture = static_cast<SDL_GPUTexture *>(sourceTexture);
        binding.sampler = static_cast<SDL_GPUSampler *>(presentSampler);
        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture = static_cast<SDL_GPUTexture *>(targetTexture);
        targetInfo.load_op = SDL_GPU_LOADOP_LOAD;
        targetInfo.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass *pass =
            SDL_BeginGPURenderPass(cmd, &targetInfo, 1, nullptr);
        if(dstW > 0 && dstH > 0) {
            SDL_GPUViewport viewport{ static_cast<float>(dstX),
                                      static_cast<float>(dstY),
                                      static_cast<float>(dstW),
                                      static_cast<float>(dstH),
                                      0.0f,
                                      1.0f };
            SDL_SetGPUViewport(pass, &viewport);
            SDL_Rect scissor{ dstX, dstY, dstW, dstH };
            SDL_SetGPUScissor(pass, &scissor);
        }
        SDL_BindGPUGraphicsPipeline(
            pass, static_cast<SDL_GPUGraphicsPipeline *>(presentPipeline));
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        return true;
    }
} // namespace krkr::sdl::gpu

namespace krkr::sdl::gpu {
    krkr::render::TextureFrame HybridTexture::GetPresentationFrame() {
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
        if(!GpuTexture)
            return false;
        texture = GpuTexture->GpuHandle();
        return texture != nullptr;
    }
} // namespace krkr::sdl::gpu
