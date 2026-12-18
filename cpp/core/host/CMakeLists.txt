cmake_minimum_required(VERSION 3.19)
project(core_environ_module LANGUAGES CXX)

set(HOST_PATH ${CMAKE_CURRENT_LIST_DIR})
set(SDLGPU_PATH ${KRKR2_CORE_DIR}/visual/backend/sdlgpu)

add_subdirectory(settings)
add_subdirectory(services)
add_subdirectory(launch)

add_library(${PROJECT_NAME} STATIC
    app/RenderHost.cpp
    app/HostFrame.cpp
    app/Application.cpp
    app/HostPaths.cpp
    platform/DialogBackend.cpp
    platform/ClipboardBackend.cpp
    app/SystemControl.cpp
    launch/GameProbe.cpp
    launch/ProbeTitle.cpp
    launch/LauncherEvents.cpp
    launch/DesktopLaunch.cpp
    control/ControlChannel.cpp
    control/ControlCommands.cpp
    control/ControlState.cpp
    headless/HeadlessHost.cpp
    sdl3/NativeServices.cpp
    sdl3/SdlHost.cpp
    sdl3/SdlGamepads.cpp
    ${KRKR2_CORE_DIR}/archive/xp3/XP3ArchiveRepack.cpp
    ${SDLGPU_PATH}/SdlGpu.cpp
    ${SDLGPU_PATH}/SdlGpuRenderManager.cpp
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
    message(FATAL_ERROR "Unsupported host platform: ${CMAKE_SYSTEM_NAME}")
endif()

if(KRKR2_ENABLE_UI_TEST_DRIVER)
    target_sources(${PROJECT_NAME} PRIVATE
        ${CMAKE_SOURCE_DIR}/tests/smoke/drivers/SdlGamepadContractDriver.cpp
        ${CMAKE_SOURCE_DIR}/tests/smoke/drivers/SdlTouchContractDriver.cpp
    )
    set_property(SOURCE sdl3/SdlHost.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS KRKR2_ENABLE_UI_TEST_DRIVER=1
    )
endif()

# ---------------------------------------------------------------------------
# 着色器：构建期把 GLSL 编成 SPIR-V（Vulkan）与 MSL（Metal）并内嵌，
# 运行时不依赖 glslang / dxc / shadercross。
# 着色器与生成脚本位于 visual/backend/sdlgpu，但在 Wave 2 仍由 host 目标编译，
# 以保留 SDL3 / SDLGPU 依赖与生成规则；独立 sdlgpu 目标留待后续。
# ---------------------------------------------------------------------------
set(SDLGPU_GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/gen/sdlgpu)
set(VCPKG_HOST_TOOLS
    ${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools
    ${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools)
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
    ${SDLGPU_PATH}/shaders/gpu.vert
    ${SDLGPU_PATH}/shaders/gpu_present.vert
    ${SDLGPU_PATH}/shaders/gpu_solid.frag
    ${SDLGPU_PATH}/shaders/gpu_texture.frag
    ${SDLGPU_PATH}/shaders/gpu_rect.vert
    ${SDLGPU_PATH}/shaders/gpu_blend2.frag
    ${SDLGPU_PATH}/shaders/gpu_fill.frag
    ${SDLGPU_PATH}/shaders/gpu_colormap.frag
    ${SDLGPU_PATH}/shaders/gpu_resize.frag
    ${SDLGPU_PATH}/shaders/gpu_filter.frag
    ${SDLGPU_PATH}/shaders/gpu_univtrans.frag
    ${SDLGPU_PATH}/shaders/gpu_area.frag
    ${SDLGPU_PATH}/shaders/gpu_warp.vert
    ${SDLGPU_PATH}/shaders/gpu_warp.frag
    ${SDLGPU_PATH}/shaders/gpu_patch9.frag
    ${SDLGPU_PATH}/shaders/gpu_gauss.frag
    ${SDLGPU_PATH}/shaders/gpu_motionmask.frag)
if(KRKR2_SDLGPU_SHADERS)
add_custom_command(
    OUTPUT ${SDLGPU_GEN_DIR}/GpuShaders.h
    COMMAND ${Python3_EXECUTABLE}
            ${SDLGPU_PATH}/gen_shaders.py
            --glslang ${GLSLANG_VALIDATOR}
            --spirv-cross ${SPIRV_CROSS}
            --source ${SDLGPU_PATH}/shaders
            --workdir ${SDLGPU_GEN_DIR}/work
            --output ${SDLGPU_GEN_DIR}/GpuShaders.h
    DEPENDS ${SDLGPU_SHADER_SOURCES}
            ${SDLGPU_PATH}/gen_shaders.py
    COMMENT "Generating sdlgpu shader blobs")
add_custom_target(sdlgpu_shaders DEPENDS ${SDLGPU_GEN_DIR}/GpuShaders.h)
add_dependencies(${PROJECT_NAME} sdlgpu_shaders)
else()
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
        ${HOST_PATH}
        ${SDLGPU_PATH}
)
krkr2_target_include_base_headers(${PROJECT_NAME})
krkr2_target_include_environ_headers(${PROJECT_NAME})
target_link_libraries(${PROJECT_NAME} PRIVATE
    core_input
    core_settings
    core_host_services
    core_launch
    # GPU 权重重采样与软件 Resize 共用同一份系数生成（krkr::imageops::
    # MakeAxisFilter），必须在同一编译单元集合里，不能各写一套。
    core_imageops
)

find_package(Git QUIET)
set(log_revision "unknown")
if(Git_FOUND AND EXISTS "${CMAKE_SOURCE_DIR}/.git")
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short HEAD
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" OUTPUT_VARIABLE log_revision
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
set_source_files_properties(launch/DesktopLaunch.cpp PROPERTIES COMPILE_DEFINITIONS
    "KRKR2_LOG_BUILD=\"$<CONFIG>\";KRKR2_LOG_ARCH=\"${CMAKE_SYSTEM_PROCESSOR}\";KRKR2_LOG_REVISION=\"${log_revision}\"")
find_package(ZLIB REQUIRED)
find_package(Boost COMPONENTS locale REQUIRED NO_MODULE)
find_path(PICOSHA2_INCLUDE_DIR picosha2.h REQUIRED)
target_include_directories(${PROJECT_NAME} PRIVATE ${PICOSHA2_INCLUDE_DIR})
target_link_libraries(${PROJECT_NAME} PRIVATE ZLIB::ZLIB Boost::locale)
find_package(nlohmann_json CONFIG REQUIRED)
target_link_libraries(${PROJECT_NAME} PRIVATE nlohmann_json::nlohmann_json)
krkr2_target_link_foundation(${PROJECT_NAME} PUBLIC)
target_link_libraries(${PROJECT_NAME} PUBLIC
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
