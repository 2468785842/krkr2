#pragma once

#include "FrameDiagnostics.h"
#include <SDL3/SDL_gpu.h>

// Count encoded commands, including passes in command buffers later cancelled.
// Keep the command stream unchanged: no extra fences or waits for diagnostics.
namespace krkr::frame_stats {
    inline SDL_GPUCommandBuffer *AcquireGPUCommandBuffer(SDL_GPUDevice *dev) {
        return Measure(&Counters::commandAcquire, SDL_AcquireGPUCommandBuffer,
                       dev);
    }

    inline SDL_GPURenderPass *
    BeginGPURenderPass(SDL_GPUCommandBuffer *cmd,
                       const SDL_GPUColorTargetInfo *targets, Uint32 count,
                       const SDL_GPUDepthStencilTargetInfo *depth,
                       bool batch = false) {
        auto begin = [&] {
            return SDL_BeginGPURenderPass(cmd, targets, count, depth);
        };
        auto *pass = batch ? render_metrics::MeasureBatchRenderPassStart(begin)
                           : render_metrics::MeasureRenderPass(begin);
        if(current && pass)
            ++current->gpu.renderPasses;
        return pass;
    }

    inline SDL_GPUCopyPass *BeginGPUCopyPass(SDL_GPUCommandBuffer *cmd) {
        auto *pass = SDL_BeginGPUCopyPass(cmd);
        if(current && pass)
            ++current->gpu.copyPasses;
        return pass;
    }

    inline void DrawGPUPrimitives(SDL_GPURenderPass *pass, Uint32 vertices,
                                  Uint32 instances, Uint32 firstVertex,
                                  Uint32 firstInstance) {
        if(current) {
            ++current->gpu.draws;
            if(instances > 1) {
                ++current->gpu.instancedDraws;
                current->gpu.instances += instances;
            }
        }
        render_metrics::RecordDraw(vertices, instances);
        SDL_DrawGPUPrimitives(pass, vertices, instances, firstVertex,
                              firstInstance);
    }
} // namespace krkr::frame_stats
