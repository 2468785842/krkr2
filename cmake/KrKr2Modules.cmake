# KrKr2 模块 CMake 辅助（foundation 层与头文件路径）
set(KRKR2_CORE_DIR ${CMAKE_SOURCE_DIR}/cpp/core CACHE INTERNAL "")

set(KRKR2_FOUNDATION_LIBS
    core_log
    tjs2
    core_io
    core_msg
    core_sysinit
    core_script
    core_event
    core_kag
    core_storage_engine
    archive_xp3
    archive_zip
    archive_7z
    archive_tar
)

function(krkr2_target_link_foundation target visibility)
    target_link_libraries(${target} ${visibility} ${KRKR2_FOUNDATION_LIBS})
endfunction()

# Core 公共头文件路径（Wave 2 结构迁移后的兼容集合）。
# 说明：host/settings 不放入此列表，避免 host/settings/RenderSettings.h 与
# visual/render/RenderSettings.h 重名选择依赖 include 顺序；调用方使用
# "settings/Settings.h" 等带 host 根前缀的路径。
set(KRKR2_CORE_API_INCLUDE_DIRS
    ${KRKR2_CORE_DIR}
    ${KRKR2_CORE_DIR}/common
    ${KRKR2_CORE_DIR}/common/compat
    ${KRKR2_CORE_DIR}/storage
    ${KRKR2_CORE_DIR}/storage/impl
    ${KRKR2_CORE_DIR}/storage/text
    ${KRKR2_CORE_DIR}/message
    ${KRKR2_CORE_DIR}/event
    ${KRKR2_CORE_DIR}/event/impl
    ${KRKR2_CORE_DIR}/system
    ${KRKR2_CORE_DIR}/system/impl
    ${KRKR2_CORE_DIR}/script
    ${KRKR2_CORE_DIR}/script/kag
    ${KRKR2_CORE_DIR}/archive
    ${KRKR2_CORE_DIR}/archive/base
    ${KRKR2_CORE_DIR}/archive/xp3
    ${KRKR2_CORE_DIR}/io
    ${KRKR2_CORE_DIR}/io/local
    ${KRKR2_CORE_DIR}/io/packaged
    ${KRKR2_CORE_DIR}/input
    ${KRKR2_CORE_DIR}/imageops
    ${KRKR2_CORE_DIR}/log
    ${KRKR2_CORE_DIR}/tjs2
    ${KRKR2_CORE_DIR}/utils
    ${KRKR2_CORE_DIR}/utils/impl
    ${KRKR2_CORE_DIR}/plugin
    ${KRKR2_CORE_DIR}/plugin/extension
    ${KRKR2_CORE_DIR}/host
    ${KRKR2_CORE_DIR}/host/app
    ${KRKR2_CORE_DIR}/host/platform
    ${KRKR2_CORE_DIR}/host/services
    ${KRKR2_CORE_DIR}/host/launch
    ${KRKR2_CORE_DIR}/host/control
    ${KRKR2_CORE_DIR}/host/locale
    ${KRKR2_CORE_DIR}/host/resources
    ${KRKR2_CORE_DIR}/host/headless
    ${KRKR2_CORE_DIR}/host/sdl3
    ${KRKR2_CORE_DIR}/visual
    ${KRKR2_CORE_DIR}/visual/font
    ${KRKR2_CORE_DIR}/visual/image
    ${KRKR2_CORE_DIR}/visual/image/texturecodec
    ${KRKR2_CORE_DIR}/visual/loader
    ${KRKR2_CORE_DIR}/visual/layer
    ${KRKR2_CORE_DIR}/visual/render
    ${KRKR2_CORE_DIR}/visual/render/blend
    ${KRKR2_CORE_DIR}/visual/window
    ${KRKR2_CORE_DIR}/visual/transition
    ${KRKR2_CORE_DIR}/visual/video
    ${KRKR2_CORE_DIR}/visual/backend/sdlgpu
    ${KRKR2_CORE_DIR}/sound
    ${KRKR2_CORE_DIR}/sound/backend
    ${KRKR2_CORE_DIR}/sound/codec
    ${KRKR2_CORE_DIR}/sound/dsp
    ${KRKR2_CORE_DIR}/movie
    ${KRKR2_CORE_DIR}/movie/ffmpeg
    ${KRKR2_CORE_DIR}/movie/player
)
set(KRKR2_CORE_HOST_INCLUDE_DIRS
    ${KRKR2_CORE_DIR}/host
    ${KRKR2_CORE_DIR}/host/app
    ${KRKR2_CORE_DIR}/host/platform
    ${KRKR2_CORE_DIR}/host/services
    ${KRKR2_CORE_DIR}/host/settings
    ${KRKR2_CORE_DIR}/host/launch
    ${KRKR2_CORE_DIR}/host/control
    ${KRKR2_CORE_DIR}/host/locale
    ${KRKR2_CORE_DIR}/host/resources
    ${KRKR2_CORE_DIR}/host/headless
    ${KRKR2_CORE_DIR}/host/sdl3
)

function(krkr2_target_include_base_headers target)
    target_include_directories(${target} PRIVATE ${KRKR2_CORE_API_INCLUDE_DIRS})
endfunction()

function(krkr2_target_include_environ_headers target)
    target_include_directories(${target} PRIVATE ${KRKR2_CORE_HOST_INCLUDE_DIRS})
endfunction()
