#pragma once

#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_properties.h>

namespace krkr::sdl::gpu {
    // 所有后端共享同一份能力契约。仅着色器格式随实际编译产物变化。
    inline bool ConfigureDeviceProperties(SDL_PropertiesID props,
                                          SDL_GPUShaderFormat formats,
                                          bool debugMode) {
        return SDL_SetBooleanProperty(
                   props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN,
                   debugMode) &&
            SDL_SetBooleanProperty(
                   props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_PRIVATE_BOOLEAN,
                   (formats & SDL_GPU_SHADERFORMAT_PRIVATE) != 0) &&
            SDL_SetBooleanProperty(
                   props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN,
                   (formats & SDL_GPU_SHADERFORMAT_SPIRV) != 0) &&
            SDL_SetBooleanProperty(
                   props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_DXBC_BOOLEAN,
                   (formats & SDL_GPU_SHADERFORMAT_DXBC) != 0) &&
            SDL_SetBooleanProperty(
                   props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_DXIL_BOOLEAN,
                   (formats & SDL_GPU_SHADERFORMAT_DXIL) != 0) &&
            SDL_SetBooleanProperty(
                   props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN,
                   (formats & SDL_GPU_SHADERFORMAT_MSL) != 0) &&
            SDL_SetBooleanProperty(
                   props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_METALLIB_BOOLEAN,
                   (formats & SDL_GPU_SHADERFORMAT_METALLIB) != 0) &&
            // 2D 后端不使用这些特性；不让 SDL 把它们作为设备门槛。
            SDL_SetBooleanProperty(
                   props,
                   SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN,
                   false) &&
            SDL_SetBooleanProperty(
                   props,
                   SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN,
                   false) &&
            SDL_SetBooleanProperty(
                   props,
                   SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN,
                   false) &&
            SDL_SetBooleanProperty(
                   props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN,
                   false);
    }

    inline SDL_GPUGraphicsPipelineCreateInfo
    WithDevicePipelineContract(SDL_GPUGraphicsPipelineCreateInfo info) {
        // depthClamp 已统一关闭；2D 顶点输出 z=0,w=1，裁剪不改变画面。
        info.rasterizer_state.enable_depth_clip = true;
        return info;
    }
} // namespace krkr::sdl::gpu
