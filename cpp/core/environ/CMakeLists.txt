cmake_minimum_required(VERSION 3.19)
project(core_environ_module LANGUAGES CXX)

set(ENVIRON_PATH ${CMAKE_CURRENT_LIST_DIR})

add_subdirectory(resources)
add_subdirectory(settings)
add_subdirectory(locale)
add_subdirectory(host)
add_subdirectory(launch)

add_library(${PROJECT_NAME} STATIC
    RenderHost.cpp
    HostFrame.cpp
    Application.cpp
    EnvironFileBackendInit.cpp
    DialogBackend.cpp
    ClipboardBackend.cpp
    DetectCPU.cpp
    XP3ArchiveRepack.cpp
    HostPaths.cpp
    impl/SystemControl.cpp
    launch/DesktopLaunch.cpp
    control/ControlChannel.cpp
    control/ControlCommands.cpp
    control/ControlState.cpp
    headless/HeadlessHost.cpp
    sdl3/NativeServices.cpp
    sdl3/SdlHost.cpp
    sdl3/SdlGpu.cpp
    sdl3/SdlGpuRenderManager.cpp
    sdl3/SdlGamepads.cpp
)

if(ANDROID)
    target_sources(${PROJECT_NAME} PRIVATE
        platform/Platform_android.cpp
        sdl3/android/NativeHost.cpp
    )
    target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_SOURCE_DIR}/platforms/android/cpp)
elseif(WIN32)
    target_sources(${PROJECT_NAME} PRIVATE
        platform/Platform_windows.cpp
        sdl3/windows/HostServices.cpp
        sdl3/windows/NativeHost.cpp
    )
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(${PROJECT_NAME} PRIVATE
        platform/Platform_linux.cpp
        sdl3/linux/HostServices.cpp
        sdl3/linux/NativeDialogs.cpp
        sdl3/linux/NativeHost.cpp
    )
elseif(APPLE)
    target_sources(${PROJECT_NAME} PRIVATE
        platform/Platform_macos.mm
        sdl3/macos/HostServices.mm
        sdl3/macos/NativeHost.mm
    )
    target_compile_options(${PROJECT_NAME} PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
    find_library(KRKR2_COCOA_FRAMEWORK Cocoa REQUIRED)
    target_link_libraries(${PROJECT_NAME} PRIVATE ${KRKR2_COCOA_FRAMEWORK})
else()
    message(FATAL_ERROR "Unsupported environ platform: ${CMAKE_SYSTEM_NAME}")
endif()

if(KRKR2_ENABLE_UI_TEST_DRIVER)
    target_sources(${PROJECT_NAME} PRIVATE
        ${CMAKE_SOURCE_DIR}/tools/game-smoke/drivers/SdlGamepadContractDriver.cpp
        ${CMAKE_SOURCE_DIR}/tools/game-smoke/drivers/SdlTouchContractDriver.cpp
    )
    set_property(SOURCE sdl3/SdlHost.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS KRKR2_ENABLE_UI_TEST_DRIVER=1
    )
endif()

# ---------------------------------------------------------------------------
# 着色器：构建期把 GLSL 编成 SPIR-V（Vulkan）与 MSL（Metal）并内嵌，
# 运行时不依赖 glslang / dxc / shadercross。
# ---------------------------------------------------------------------------
set(SDLGPU_GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/gen/sdlgpu)
set(VCPKG_HOST_TOOLS
    ${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools
    ${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools)
# manifest 模式不设置 VCPKG_HOST_TRIPLET，宿主工具仍落在默认宿主三元组目录里；
# 不补这段就会退化成 vcpkg_installed//tools，工具装了也搜不到。
if(VCPKG_INSTALLED_DIR)
    file(GLOB SDLGPU_TOOL_ROOTS LIST_DIRECTORIES true CONFIGURE_DEPENDS
        ${VCPKG_INSTALLED_DIR}/*/tools)
    list(APPEND VCPKG_HOST_TOOLS ${SDLGPU_TOOL_ROOTS})
endif()
find_program(GLSLANG_VALIDATOR
    NAMES glslangValidator glslangValidator.exe
    HINTS ${VCPKG_HOST_TOOLS} PATH_SUFFIXES glslang)
find_program(SPIRV_CROSS
    NAMES spirv-cross spirv-cross.exe
    HINTS ${VCPKG_HOST_TOOLS} PATH_SUFFIXES spirv-cross)
# 工具链缺失时不能让配置失败：GPU 后端只是可选路径，缺着色器就整体禁用，
# 由 software 后端承担全部合成。
if(GLSLANG_VALIDATOR AND SPIRV_CROSS AND EXISTS "${GLSLANG_VALIDATOR}"
   AND EXISTS "${SPIRV_CROSS}")
    set(KRKR2_SDLGPU_SHADERS 1)
else()
    set(KRKR2_SDLGPU_SHADERS 0)
endif()
target_compile_definitions(${PROJECT_NAME}
    PRIVATE KRKR2_SDLGPU_SHADERS=${KRKR2_SDLGPU_SHADERS})

find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(SDLGPU_SHADER_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu.vert
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_present.vert
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_solid.frag
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_texture.frag
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_rect.vert
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_blend2.frag
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_fill.frag
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_colormap.frag
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_resize.frag
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_filter.frag
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_univtrans.frag
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_area.frag
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_warp.vert
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_warp.frag
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_patch9.frag
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_gauss.frag
    ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders/gpu_motionmask.frag)
if(KRKR2_SDLGPU_SHADERS)
add_custom_command(
    OUTPUT ${SDLGPU_GEN_DIR}/GpuShaders.h
    COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_LIST_DIR}/sdl3/gen_shaders.py
            --glslang ${GLSLANG_VALIDATOR}
            --spirv-cross ${SPIRV_CROSS}
            --source ${CMAKE_CURRENT_LIST_DIR}/sdl3/shaders
            --workdir ${SDLGPU_GEN_DIR}/work
            --output ${SDLGPU_GEN_DIR}/GpuShaders.h
    DEPENDS ${SDLGPU_SHADER_SOURCES}
            ${CMAKE_CURRENT_LIST_DIR}/sdl3/gen_shaders.py
    COMMENT "Generating sdlgpu shader blobs")
add_custom_target(sdlgpu_shaders DEPENDS ${SDLGPU_GEN_DIR}/GpuShaders.h)
add_dependencies(${PROJECT_NAME} sdlgpu_shaders)
else()
    # 占位头：符号存在但内容为空，编译照常，运行期由 Supported() 拦截。
    set(SDLGPU_STUB "")
    foreach(prefix kGpuVert kGpuSolidFrag kGpuTextureFrag kGpuRectVert
            kGpuBlend2Frag kGpuFillFrag kGpuColorMapFrag kGpuResizeFrag
            kGpuFilterFrag kGpuUnivTransFrag kGpuAreaFrag kGpuWarpVert
            kGpuWarpFrag)
        string(APPEND SDLGPU_STUB
            "static const unsigned char ${prefix}Spirv[1] = {0};\n"
            "static const unsigned long ${prefix}SpirvSize = 0;\n"
            "static const char ${prefix}Msl[] = \"\";\n")
    endforeach()
    file(WRITE ${SDLGPU_GEN_DIR}/GpuShaders.h
         "// generated stub: shader toolchain unavailable\n#pragma once\n"
         "#define KRKR2_SDLGPU_SHADERS_AVAILABLE 0\n${SDLGPU_STUB}")
endif()
target_include_directories(${PROJECT_NAME} PRIVATE ${SDLGPU_GEN_DIR})

target_include_directories(${PROJECT_NAME}
    PUBLIC
        ${ENVIRON_PATH}
        ${ENVIRON_PATH}/impl
        ${ENVIRON_PATH}/headless
    PRIVATE
        ${ENVIRON_PATH}/sdl3
)
target_link_libraries(${PROJECT_NAME} PRIVATE
    core_input
    core_host_assets
    core_settings
    core_locale
    core_host_services
    core_launch
    # GPU 权重重采样与软件 Resize 共用同一份系数生成（TVPImageOps::
    # MakeAxisFilter），必须在同一编译单元集合里，不能各写一套。
    core_imageops
)

find_package(nlohmann_json CONFIG REQUIRED)
target_link_libraries(${PROJECT_NAME} PRIVATE nlohmann_json::nlohmann_json)
krkr2_target_link_foundation(${PROJECT_NAME} PUBLIC)
target_link_libraries(${PROJECT_NAME} PUBLIC
    core_base_module
    core_visual_module
    core_sound_module
    core_plugin_module
    core_movie_module
    core_utils_module
)

find_package(SDL3 3.4 CONFIG REQUIRED)
target_compile_definitions(${PROJECT_NAME} PRIVATE KRKR2_ENABLE_SDL3_HOST=1)
target_link_libraries(${PROJECT_NAME} PRIVATE SDL3::SDL3)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(NATIVE_GTK REQUIRED IMPORTED_TARGET gtk+-3.0)
    target_link_libraries(${PROJECT_NAME} PRIVATE PkgConfig::NATIVE_GTK)
endif()

find_package(7zip CONFIG REQUIRED)
target_link_libraries(${PROJECT_NAME} PRIVATE 7zip::7zip)

if(WIN32)
    target_link_libraries(${PROJECT_NAME} PRIVATE
        winmm
        comdlg32
        shell32
        ole32
    )
endif()

if(TARGET krkr2_profile)
    target_link_libraries(${PROJECT_NAME} PRIVATE krkr2_profile)
endif()
