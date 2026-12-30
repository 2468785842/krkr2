cmake_minimum_required(VERSION 3.19)
project(motionplayer)

add_library(${PROJECT_NAME} STATIC)

target_sources(${PROJECT_NAME}
    PRIVATE
        main.cpp
        EmotePlayer.cpp
        PlayerCore.cpp
        PlayerFrameProgress.cpp
        PlayerResource.cpp
        PlayerMotionLoad.cpp
        PlayerVariable.cpp
        PlayerTimeline.cpp
        PlayerTimelineControl.cpp
        PlayerLayerQuery.cpp
        PlayerDrawDispatch.cpp
        PlayerRender.cpp
        PlayerRenderInternal.cpp
        PlayerRenderItems.cpp
        PlayerRenderExecute.cpp
        PlayerRenderTargets.cpp
        PlayerUpdateLayers.cpp
        PlayerUpdateLayerEval.cpp
        PlayerUpdateGeometry.cpp
        PlayerUpdateChildMotion.cpp
        PlayerUpdateParticles.cpp
        PlayerUpdateAnchor.cpp
        D3DAdaptor.cpp
        ResourceManager.cpp
        SourceCache.cpp
        RuntimeSupport.cpp
        MotionTimeline.cpp
        BlinkControl.cpp
        PhysicsControl.cpp
        MotionCompute.cpp
        MotionGpuRenderer.cpp
        MotionGpuSurface.cpp
        MotionGpuGeometry.cpp
        BezierPatch.cpp
        BezierPatchTjs.cpp
        LayerSetter.cpp
        NodeTree.cpp
        MotionNodeBridge.cpp
        PrivateMotionGLL.cpp
        SeparateLayerAdaptor.cpp
)

find_package(SDL3 3.4 CONFIG REQUIRED)
find_package(xxHash CONFIG REQUIRED)
target_link_libraries(${PROJECT_NAME} PRIVATE krkr2plugin_api SDL3::SDL3 xxHash::xxhash)
add_dependencies(${PROJECT_NAME} sdlgpu_shaders)
target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_BINARY_DIR}/cpp/core/host/gen/sdlgpu)

# G8：模板能力与 StencilCompare 由 sdl3 后端的**声明型**头提供（不拉 SDL 头），
# 所以把 host/ 加进 include 路径。非 SDL3 宿主没有该实现，HasStencil 恒 false。
target_include_directories(${PROJECT_NAME} PRIVATE ${KRKR2CORE_PATH}/host ${KRKR2CORE_PATH}/host/sdl3 ${KRKR2CORE_PATH}/visual/backend/sdlgpu)

# common/ is not on the plugin include path; the profile header lives there.
target_include_directories(${PROJECT_NAME} PRIVATE ${KRKR2CORE_PATH}/common)
if(TARGET krkr2_profile)
    target_link_libraries(${PROJECT_NAME} PRIVATE krkr2_profile)
endif()
