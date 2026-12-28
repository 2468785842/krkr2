#include "SdlGpuMeshCompute.h"
#include "GpuDiagnostics.h"

#include "GpuShaders.h"
#include "MotionMesh.h"
#include "TVPPlatform.h"

#include <SDL3/SDL.h>
#include <climits>
#include <cstdint>
#include <cstring>
#include <new>
#include <vector>

namespace krkr::sdl::gpu {
    struct MeshCompute {
        SDL_GPUDevice *device = nullptr;
        SDL_GPUComputePipeline *pipeline = nullptr;
        SDL_GPUComputePipeline *uniformPipeline = nullptr;
        SDL_GPUBuffer *input = nullptr;
        SDL_GPUTransferBuffer *transfer = nullptr;
        Uint32 capacity = 0;
    };

    namespace {
        struct ShaderBlob {
            const void *code;
            size_t size;
            SDL_GPUShaderFormat format;
            const char *entrypoint;
        };

        ShaderBlob MotionMeshCompBlob() {
#if defined(TVP_PLATFORM_MACOS)
            const void *msl = kGpuMotionMeshCompMsl;
            return { msl, std::strlen(static_cast<const char *>(msl)),
                     SDL_GPU_SHADERFORMAT_MSL, "main0" };
#else
            return { kGpuMotionMeshCompSpirv, kGpuMotionMeshCompSpirvSize,
                     SDL_GPU_SHADERFORMAT_SPIRV, "main" };
#endif
        }

        bool EnsurePipeline(MeshCompute &state, bool compact) {
            auto &pipeline = compact ? state.uniformPipeline : state.pipeline;
            if(pipeline)
                return true;
            const ShaderBlob blob = compact
                ? ShaderBlob{ kGpuMotionMeshUniformCompSpirv,
                              kGpuMotionMeshUniformCompSpirvSize,
                              SDL_GPU_SHADERFORMAT_SPIRV, "main" }
                : MotionMeshCompBlob();
            if(!blob.code || !blob.size)
                return false;
            SDL_GPUComputePipelineCreateInfo info{};
            info.code_size = blob.size;
            info.code = static_cast<const Uint8 *>(blob.code);
            info.entrypoint = blob.entrypoint;
            info.format = blob.format;
            info.num_readonly_storage_buffers = compact ? 0 : 1;
            info.num_readwrite_storage_buffers = 1;
            info.num_uniform_buffers = 1;
            info.threadcount_x = 64;
            info.threadcount_y = 1;
            info.threadcount_z = 1;
            pipeline = SDL_CreateGPUComputePipeline(state.device, &info);
            return pipeline != nullptr;
        }

        bool EnsureInput(MeshCompute &state, Uint32 required) {
            if(state.input && state.transfer && state.capacity >= required)
                return true;
            Uint32 capacity = required;
            const Uint64 rounded =
                (static_cast<Uint64>(required) + 4095ull) & ~4095ull;
            if(rounded <= UINT32_MAX)
                capacity = static_cast<Uint32>(rounded);
            if(state.capacity && state.capacity <= UINT32_MAX / 2) {
                const Uint32 doubled = state.capacity * 2;
                if(doubled > capacity)
                    capacity = doubled;
            }
            if(capacity < required)
                capacity = required;

            SDL_GPUBufferCreateInfo bufferInfo{};
            bufferInfo.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ;
            bufferInfo.size = capacity;
            SDL_GPUBuffer *input =
                SDL_CreateGPUBuffer(state.device, &bufferInfo);
            if(!input)
                return false;

            SDL_GPUTransferBufferCreateInfo transferInfo{};
            transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
            transferInfo.size = capacity;
            SDL_GPUTransferBuffer *transfer =
                SDL_CreateGPUTransferBuffer(state.device, &transferInfo);
            if(!transfer) {
                SDL_ReleaseGPUBuffer(state.device, input);
                return false;
            }

            if(state.input)
                SDL_ReleaseGPUBuffer(state.device, state.input);
            if(state.transfer)
                SDL_ReleaseGPUTransferBuffer(state.device, state.transfer);
            state.input = input;
            state.transfer = transfer;
            state.capacity = capacity;
            return true;
        }

        void IncrementNumberProperty(SDL_PropertiesID props, const char *name) {
            SDL_SetNumberProperty(props, name,
                                  SDL_GetNumberProperty(props, name, 0) + 1);
        }
    } // namespace

    void ReleaseMeshCompute(MeshCompute *&state) {
        if(!state)
            return;
        if(state->device) {
            if(state->pipeline)
                SDL_ReleaseGPUComputePipeline(state->device, state->pipeline);
            if(state->uniformPipeline)
                SDL_ReleaseGPUComputePipeline(state->device,
                                              state->uniformPipeline);
            if(state->input)
                SDL_ReleaseGPUBuffer(state->device, state->input);
            if(state->transfer)
                SDL_ReleaseGPUTransferBuffer(state->device, state->transfer);
        }
        delete state;
        state = nullptr;
    }

    bool ProduceMesh(MeshCompute *&state, SDL_GPUDevice *device,
                     SDL_GPUCommandBuffer *cmd, SDL_GPUBuffer *target,
                     Uint32 bytes, bool cycle, const std::vector<float> &input,
                     int depth, int width, int height, const tTVPRect &src) {
        frame_stats::Timer timer(&frame_stats::Counters::meshCompute);
        if(!device || !cmd || !target)
            return false;
        const SDL_PropertiesID props = SDL_GetGPUDeviceProperties(device);
        if(width < 2 || height < 2)
            return false;

        const Uint64 cells =
            static_cast<Uint64>(width - 1) * static_cast<Uint64>(height - 1);
        constexpr Uint64 bytesPerCell = 6ull * 5ull * sizeof(float);
        if(cells > static_cast<Uint64>(UINT32_MAX) / bytesPerCell)
            return false;
        const Uint64 outputBytes = cells * bytesPerCell;
        const Uint64 pointCount = static_cast<Uint64>(width) * height;
        if(pointCount > static_cast<Uint64>(INT_MAX) || outputBytes > bytes)
            return false;

        const bool surface = depth != 0;
        if(input.empty() || depth < 0 ||
           static_cast<size_t>(depth) > krkr::mesh::Surface::maxDepth ||
           (!surface && input.size() != 2 * pointCount))
            return false;
        const Uint64 inputBytes64 =
            static_cast<Uint64>(input.size()) * sizeof(float);
        if(inputBytes64 > UINT32_MAX)
            return false;
        const Uint32 inputBytes = static_cast<Uint32>(inputBytes64);

        if(!state || state->device != device) {
            if(state)
                ReleaseMeshCompute(state);
            state = new(std::nothrow) MeshCompute();
            if(!state)
                return false;
            state->device = device;
        }
        struct Uniforms {
            int cols;
            int rows;
            int depth;
            int gridPointCount;
            float left;
            float top;
            float width;
            float height;
        } uniforms{
            width,
            height,
            depth,
            static_cast<int>(pointCount),
            static_cast<float>(src.left),
            static_cast<float>(src.top),
            static_cast<float>(static_cast<double>(src.right) -
                               static_cast<double>(src.left)),
            static_cast<float>(static_cast<double>(src.bottom) -
                               static_cast<double>(src.top)),
        };
        static_assert(sizeof(Uniforms) == 32, "Mesh uniform size");

        // Keep this Vulkan-only block below 4 KiB. The shader reads 192
        // std140 vec4s at most. Larger programs retain the storage path.
        struct CompactInput {
            Uniforms uniforms;
            float data[192 * 4];
        };
        static_assert(sizeof(CompactInput) == 32 + 192 * 16);
        bool compact = inputBytes <= sizeof(CompactInput::data) &&
            SDL_GetBooleanProperty(props, "krkr.mesh.uniform", false);
        if(compact && !EnsurePipeline(*state, true)) {
            SDL_SetBooleanProperty(props, "krkr.mesh.uniform", false);
            compact = false;
        }
        if(compact) {
            CompactInput block;
            block.uniforms = uniforms;
            std::memcpy(block.data, input.data(), inputBytes);
            // A final partial vec4 still needs a complete std140 slot.
            const Uint32 padded = (inputBytes + 15u) & ~15u;
            if(padded != inputBytes)
                std::memset(block.data + input.size(), 0, padded - inputBytes);
            SDL_PushGPUComputeUniformData(
                cmd, 0, &block, static_cast<Uint32>(sizeof(Uniforms)) + padded);
        } else {
            if(!EnsurePipeline(*state, false) ||
               !EnsureInput(*state, inputBytes))
                return false;
            void *mapped =
                SDL_MapGPUTransferBuffer(device, state->transfer, true);
            if(!mapped)
                return false;
            std::memcpy(mapped, input.data(), inputBytes);
            SDL_UnmapGPUTransferBuffer(device, state->transfer);

            SDL_GPUCopyPass *copy = frame_stats::BeginGPUCopyPass(cmd);
            if(!copy)
                return false;
            const SDL_GPUTransferBufferLocation source{ state->transfer, 0 };
            const SDL_GPUBufferRegion destination{ state->input, 0,
                                                   inputBytes };
            SDL_UploadToGPUBuffer(copy, &source, &destination, true);
            SDL_EndGPUCopyPass(copy);
            SDL_PushGPUComputeUniformData(cmd, 0, &uniforms, sizeof(uniforms));
        }
        SDL_GPUStorageBufferReadWriteBinding output{};
        output.buffer = target;
        output.cycle = cycle;
        SDL_GPUComputePass *pass =
            SDL_BeginGPUComputePass(cmd, nullptr, 0, &output, 1);
        if(!pass)
            return false;
        SDL_BindGPUComputePipeline(
            pass, compact ? state->uniformPipeline : state->pipeline);
        if(!compact)
            SDL_BindGPUComputeStorageBuffers(pass, 0, &state->input, 1);
        const Uint32 groups = (static_cast<Uint32>(pointCount) + 63u) / 64u;
        // Keep both dimensions within Vulkan's guaranteed workgroup limits.
        const Uint32 rows = (groups + 65534u) / 65535u;
        SDL_DispatchGPUCompute(pass, (groups + rows - 1) / rows, rows, 1);
        SDL_EndGPUComputePass(pass);

        if(surface)
            IncrementNumberProperty(props, "krkr.surface.dispatches");
        IncrementNumberProperty(props, "krkr.mesh.dispatches");
        return true;
    }
} // namespace krkr::sdl::gpu
