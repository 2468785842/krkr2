#pragma once

#if defined(_WIN64) && __has_include(<SDL3/SDL_krkr_preview.h>)
#include <SDL3/SDL_krkr_preview.h>
#define KRKR2_HAS_VULKAN_PREVIEW 1

namespace krkr::sdl::gpu {
    inline constexpr char PreviewProperty[] = "krkr.editor.vulkan-preview";
    bool FlushForEditorPreview();
} // namespace krkr::sdl::gpu
#endif
