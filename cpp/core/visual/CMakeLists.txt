cmake_minimum_required(VERSION 3.19)
project(core_visual_module LANGUAGES CXX)

set(VISUAL_PATH ${CMAKE_CURRENT_LIST_DIR})
set(VISUAL_SOURCE_FILES
    ${VISUAL_PATH}/font/CharacterData.cpp
    ${VISUAL_PATH}/font/FontImageCache.cpp
    ${VISUAL_PATH}/font/FontImpl.cpp
    ${VISUAL_PATH}/font/FontSystem.cpp
    ${VISUAL_PATH}/font/FreeType.cpp
    ${VISUAL_PATH}/font/FreeTypeFontRasterizer.cpp
    ${VISUAL_PATH}/font/GlyphAtlas.cpp
    ${VISUAL_PATH}/font/PrerenderedFont.cpp
    ${VISUAL_PATH}/image/BitmapBitsAlloc.cpp
    ${VISUAL_PATH}/image/BitmapInfomation.cpp
    ${VISUAL_PATH}/image/BitmapIntf.cpp
    ${VISUAL_PATH}/image/ImageFunction.cpp
    ${VISUAL_PATH}/image/LoadBPG.cpp
    ${VISUAL_PATH}/image/LoadJPEG.cpp
    ${VISUAL_PATH}/image/LoadJXR.cpp
    ${VISUAL_PATH}/image/LoadPNG.cpp
    ${VISUAL_PATH}/image/LoadPVRv3.cpp
    ${VISUAL_PATH}/image/LoadTLG.cpp
    ${VISUAL_PATH}/image/LoadWEBP.cpp
    ${VISUAL_PATH}/image/PVRTCDecoder.cpp
    ${VISUAL_PATH}/image/SaveTLG5.cpp
    ${VISUAL_PATH}/image/SaveTLG6.cpp
    ${VISUAL_PATH}/image/texturecodec/astcrt.cpp
    ${VISUAL_PATH}/image/texturecodec/etcpak.cpp
    ${VISUAL_PATH}/image/texturecodec/imagepacker.cpp
    ${VISUAL_PATH}/image/texturecodec/pvrtc.cpp
    ${VISUAL_PATH}/layer/BitmapLayerTreeOwner.cpp
    ${VISUAL_PATH}/layer/ComplexRect.cpp
    ${VISUAL_PATH}/layer/LayerBitmapImpl.cpp
    ${VISUAL_PATH}/layer/LayerBitmapIntf.cpp
    ${VISUAL_PATH}/layer/LayerImpl.cpp
    ${VISUAL_PATH}/layer/LayerIntf.cpp
    ${VISUAL_PATH}/layer/LayerManager.cpp
    ${VISUAL_PATH}/layer/LayerTreeOwnerImpl.cpp
    ${VISUAL_PATH}/layer/RectItf.cpp
    ${VISUAL_PATH}/loader/GraphicsLoaderImpl.cpp
    ${VISUAL_PATH}/loader/GraphicsLoaderIntf.cpp
    ${VISUAL_PATH}/loader/GraphicsLoadThread.cpp
    ${VISUAL_PATH}/render/argb.cpp
    ${VISUAL_PATH}/render/BasicDrawDevice.cpp
    ${VISUAL_PATH}/render/blend/blend_function.cpp
    ${VISUAL_PATH}/render/blend/ResampleImage.cpp
    ${VISUAL_PATH}/render/blend/WeightFunctor.cpp
    ${VISUAL_PATH}/render/DrawDevice.cpp
    ${VISUAL_PATH}/render/PassThroughDrawDevice.cpp
    ${VISUAL_PATH}/render/RenderManager.cpp
    ${VISUAL_PATH}/render/tvpgl.cpp
    ${VISUAL_PATH}/render/tvpps.inc
    ${VISUAL_PATH}/transition/TransIntf.cpp
    ${VISUAL_PATH}/video/VideoOvlImpl.cpp
    ${VISUAL_PATH}/video/VideoOvlIntf.cpp
    ${VISUAL_PATH}/window/MenuItemImpl.cpp
    ${VISUAL_PATH}/window/MenuItemIntf.cpp
    ${VISUAL_PATH}/window/TVPScreen.cpp
    ${VISUAL_PATH}/window/WindowImpl.cpp
    ${VISUAL_PATH}/window/WindowIntf.cpp
)

set(VISUAL_HEADERS_DIR
    ${VISUAL_PATH}
    ${VISUAL_PATH}/font
    ${VISUAL_PATH}/image
    ${VISUAL_PATH}/image/texturecodec
    ${VISUAL_PATH}/loader
    ${VISUAL_PATH}/layer
    ${VISUAL_PATH}/render
    ${VISUAL_PATH}/render/blend
    ${VISUAL_PATH}/window
    ${VISUAL_PATH}/transition
    ${VISUAL_PATH}/video
)

if(APPLE)
    list(APPEND VISUAL_SOURCE_FILES ${VISUAL_PATH}/font/SystemFonts_macos.cpp)
elseif(ANDROID)
    list(APPEND VISUAL_SOURCE_FILES ${VISUAL_PATH}/font/SystemFonts_android.cpp)
elseif(LINUX)
    list(APPEND VISUAL_SOURCE_FILES ${VISUAL_PATH}/font/SystemFonts_linux.cpp)
endif()

add_library(${PROJECT_NAME} STATIC ${VISUAL_SOURCE_FILES})
target_include_directories(${PROJECT_NAME} PUBLIC ${VISUAL_HEADERS_DIR})
krkr2_target_link_foundation(${PROJECT_NAME} PUBLIC)
target_link_libraries(${PROJECT_NAME} PRIVATE core_sound_module core_utils_module)
krkr2_target_include_base_headers(${PROJECT_NAME})
krkr2_target_include_environ_headers(${PROJECT_NAME})
target_include_directories(${PROJECT_NAME} PRIVATE
    ${KRKR2_CORE_DIR}/plugin
)

target_link_libraries(${PROJECT_NAME} PRIVATE libbpg)

find_package(Freetype REQUIRED)
if(APPLE)
    find_library(CORETEXT_FRAMEWORK CoreText REQUIRED)
    find_library(COREFOUNDATION_FRAMEWORK CoreFoundation REQUIRED)
    target_link_libraries(${PROJECT_NAME} PRIVATE
        ${CORETEXT_FRAMEWORK} ${COREFOUNDATION_FRAMEWORK})
elseif(LINUX)
    find_package(Fontconfig REQUIRED)
    target_link_libraries(${PROJECT_NAME} PRIVATE Fontconfig::Fontconfig)
endif()
find_package(PNG REQUIRED)
find_package(WebP CONFIG REQUIRED)
find_package(xxHash CONFIG REQUIRED)
find_package(FFMPEG REQUIRED COMPONENTS swscale avutil)
target_include_directories(${PROJECT_NAME} PRIVATE ${FFMPEG_INCLUDE_DIRS})
target_link_libraries(${PROJECT_NAME}
    PUBLIC Freetype::Freetype
    PRIVATE
        PNG::PNG
        WebP::webpdecoder
        xxHash::xxhash
        ${FFMPEG_LIBRARIES}
)

find_package(JXR REQUIRED)
target_compile_definitions(${PROJECT_NAME} PRIVATE -D__ANSI__)
target_include_directories(${PROJECT_NAME} PRIVATE ${JXR_INCLUDE_DIRS})
target_link_libraries(${PROJECT_NAME} PRIVATE ${JXR_LIBRARIES})

find_package(libjpeg-turbo CONFIG REQUIRED)
target_link_libraries(${PROJECT_NAME} PUBLIC
    $<IF:$<TARGET_EXISTS:libjpeg-turbo::turbojpeg>,libjpeg-turbo::turbojpeg,libjpeg-turbo::turbojpeg-static>
)

target_link_libraries(${PROJECT_NAME} PRIVATE core_imageops)

find_package(lz4 CONFIG REQUIRED)
target_link_libraries(${PROJECT_NAME} PUBLIC
    lz4::lz4
)

if(TARGET krkr2_profile)
    target_link_libraries(${PROJECT_NAME} PRIVATE krkr2_profile)
endif()
