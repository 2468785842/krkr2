#pragma once

#include <SDL3/SDL_gpu.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Static Windows x64 only. Use Vulkan 1.1 with VK_KHR_external_memory_win32
 * and VK_KHR_win32_keyed_mutex. The caller retains the NT handle. */
void *KRKR_CreateVulkanPreview(SDL_GPUDevice *device, void *ntHandle,
                               Uint64 luid, Uint32 width, Uint32 height);

/* Serialize on the rendering thread. Submit all writes to the same-device
 * RGBA8 texture first. On error check SDL_GetError() and discard the preview.
 */
bool KRKR_CopyVulkanPreview(void *preview, SDL_GPUTexture *source);

/* Release before destroying the SDL GPU device. */
void KRKR_DestroyVulkanPreview(void *preview);

#ifdef __cplusplus
}
#endif
