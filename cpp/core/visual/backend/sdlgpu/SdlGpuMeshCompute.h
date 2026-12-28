#pragma once

#include <SDL3/SDL.h>
#include "SdlGpu.h"

namespace krkr::sdl::gpu {
    struct MeshCompute;
    void ReleaseMeshCompute(MeshCompute *&state);
    bool ProduceMesh(MeshCompute *&state, SDL_GPUDevice *device,
                     SDL_GPUCommandBuffer *cmd, SDL_GPUBuffer *target,
                     Uint32 bytes, bool cycle, const std::vector<float> &input,
                     int depth, int width, int height, const tTVPRect &src);
} // namespace krkr::sdl::gpu
