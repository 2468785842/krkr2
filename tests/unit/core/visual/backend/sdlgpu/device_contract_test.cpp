#include <catch2/catch_test_macros.hpp>
#include "SdlGpuDeviceContract.h"
#include <initializer_list>

using namespace krkr::sdl::gpu;

TEST_CASE("SDL GPU creation uses one 2D feature contract", "[sdlgpu]") {
    struct Properties {
        SDL_PropertiesID id = SDL_CreateProperties();
        ~Properties() { SDL_DestroyProperties(id); }
    };

    for(const auto format :
        { SDL_GPU_SHADERFORMAT_SPIRV, SDL_GPU_SHADERFORMAT_MSL }) {
        Properties props;
        REQUIRE(props.id != 0);
        // Use true as the default: missing a property must fail this test.
        REQUIRE(ConfigureDeviceProperties(props.id, format, false));
        REQUIRE_FALSE(SDL_GetBooleanProperty(
            props.id, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, true));
        REQUIRE(SDL_GetBooleanProperty(
                    props.id, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN,
                    false) == (format == SDL_GPU_SHADERFORMAT_SPIRV));
        REQUIRE(SDL_GetBooleanProperty(
                    props.id, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN,
                    false) == (format == SDL_GPU_SHADERFORMAT_MSL));
        for(const auto unusedFormat :
            { SDL_PROP_GPU_DEVICE_CREATE_SHADERS_PRIVATE_BOOLEAN,
              SDL_PROP_GPU_DEVICE_CREATE_SHADERS_DXBC_BOOLEAN,
              SDL_PROP_GPU_DEVICE_CREATE_SHADERS_DXIL_BOOLEAN,
              SDL_PROP_GPU_DEVICE_CREATE_SHADERS_METALLIB_BOOLEAN }) {
            REQUIRE_FALSE(SDL_GetBooleanProperty(props.id, unusedFormat, true));
        }
        REQUIRE_FALSE(SDL_GetBooleanProperty(
            props.id, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN,
            true));
        REQUIRE_FALSE(SDL_GetBooleanProperty(
            props.id, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN,
            true));
        REQUIRE_FALSE(SDL_GetBooleanProperty(
            props.id,
            SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN,
            true));
        REQUIRE_FALSE(SDL_GetBooleanProperty(
            props.id, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN,
            true));
        REQUIRE(ConfigureDeviceProperties(props.id, format, true));
        REQUIRE(SDL_GetBooleanProperty(
            props.id, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, false));
    }

    SDL_GPUGraphicsPipelineCreateInfo pipeline{};
    pipeline.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
    const auto compatible = WithDevicePipelineContract(pipeline);
    REQUIRE(compatible.rasterizer_state.enable_depth_clip);
    REQUIRE(compatible.rasterizer_state.cull_mode == SDL_GPU_CULLMODE_BACK);
    REQUIRE_FALSE(pipeline.rasterizer_state.enable_depth_clip);
}
