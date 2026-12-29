#pragma once

#include "GpuShaders.h"

#include <SDL3/SDL_gpu.h>
#include <algorithm>
#include <climits>
#include <cstddef>
#include <cstring>

namespace krkr::sdl::gpu {
    inline constexpr int MaxMotionBlends = 32;

    // 已裁剪的 1:1 区域。srcX/Y 是图集内坐标，op 对应 HybridTexture::MotionOp。
    struct MotionBlend {
        int dstX, dstY, srcX, srcY;
        int width, height, opacity, op;
    };

    inline SDL_GPUComputePipeline *
    CreateMotionBlendPipeline(SDL_GPUDevice *device) {
        const char *driver = device ? SDL_GetGPUDeviceDriver(device) : nullptr;
        if(!driver || std::strcmp(driver, "vulkan") != 0)
            return nullptr;
        SDL_GPUComputePipelineCreateInfo info{};
        info.code = kGpuMotionBatchCompSpirv;
        info.code_size = kGpuMotionBatchCompSpirvSize;
        info.entrypoint = "main";
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        info.num_samplers = 3;
        info.num_readwrite_storage_textures = 1;
        info.num_uniform_buffers = 1;
        info.threadcount_x = info.threadcount_y = 8;
        info.threadcount_z = 1;
        return SDL_CreateGPUComputePipeline(device, &info);
    }

    // 调用方保证源、目标矩形均在纹理内，目标支持同时读写，图集复制已结束。
    inline bool EncodeMotionBlends(SDL_GPUCommandBuffer *cmd,
                                   SDL_GPUComputePipeline *pipeline,
                                   SDL_GPUTexture *dst, SDL_GPUTexture *atlas,
                                   SDL_GPUTexture *opacityTable,
                                   SDL_GPUTexture *negativeMulTable,
                                   SDL_GPUSampler *sampler,
                                   const MotionBlend *layers, int count) {
        if(!cmd || !pipeline || !dst || !atlas || !opacityTable ||
           !negativeMulTable || !sampler || !layers || count <= 0 ||
           count > MaxMotionBlends || dst == atlas || dst == opacityTable ||
           dst == negativeMulTable)
            return false;

        int left = INT_MAX, top = INT_MAX, right = 0, bottom = 0;
        for(int i = 0; i < count; ++i) {
            const auto &r = layers[i];
            if(r.width <= 0 || r.height <= 0 || r.dstX < 0 || r.dstY < 0 ||
               r.srcX < 0 || r.srcY < 0 || r.dstX > INT_MAX - r.width ||
               r.dstY > INT_MAX - r.height || r.opacity < 0 || r.opacity > 255)
                return false;
            left = std::min(left, r.dstX);
            top = std::min(top, r.dstY);
            right = std::max(right, r.dstX + r.width);
            bottom = std::max(bottom, r.dstY + r.height);
        }

        // 只调度外接矩形。每轴至多 32 段，每段是 8 像素工作组的整数倍，
        // 同组调用共享候选图层。两轴位集相交即可跳过未覆盖该块的图层。
        const auto shift = [](int extent) {
            int bits = 3;
            while(((extent - 1) >> bits) >= 32)
                ++bits;
            return bits;
        };
        const int w = right - left, h = bottom - top;
        struct Batch {
            int x, y, shiftX, shiftY;
            Uint32 columns[32], rows[32];
            MotionBlend layers[MaxMotionBlends];
        } batch{ left, top, shift(w), shift(h), {}, {}, {} };
        static_assert(sizeof(MotionBlend) == 32 &&
                      offsetof(Batch, layers) == 272);
        for(int i = 0; i < count; ++i) {
            const auto &r = layers[i];
            batch.layers[i] = r;
            const int x = r.dstX - left, y = r.dstY - top;
            const Uint32 bit = 1u << i;
            for(int j = x >> batch.shiftX;
                j <= (x + r.width - 1) >> batch.shiftX; ++j)
                batch.columns[j] |= bit;
            for(int j = y >> batch.shiftY;
                j <= (y + r.height - 1) >> batch.shiftY; ++j)
                batch.rows[j] |= bit;
        }

        SDL_GPUStorageTextureReadWriteBinding output{};
        output.texture = dst;
        auto *pass = SDL_BeginGPUComputePass(cmd, &output, 1, nullptr, 0);
        if(!pass)
            return false;
        SDL_GPUTextureSamplerBinding inputs[3] = { { atlas, sampler },
                                                   { opacityTable, sampler },
                                                   { negativeMulTable,
                                                     sampler } };
        const Uint32 bytes = static_cast<Uint32>(offsetof(Batch, layers) +
                                                 count * sizeof(MotionBlend));
        SDL_PushGPUComputeUniformData(cmd, 0, &batch, bytes);
        SDL_BindGPUComputePipeline(pass, pipeline);
        SDL_BindGPUComputeSamplers(pass, 0, inputs, 3);
        SDL_DispatchGPUCompute(pass, (w + 7u) / 8u, (h + 7u) / 8u, 1);
        SDL_EndGPUComputePass(pass);
        return true;
    }
} // namespace krkr::sdl::gpu
