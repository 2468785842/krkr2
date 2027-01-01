cmake_minimum_required(VERSION 3.19)
project(krkr2plugin_impl)

add_library(${PROJECT_NAME} STATIC)

target_sources(${PROJECT_NAME} PRIVATE
    KAGParser/kagparserex.cpp
    EmotePlayer.cpp
    TextRender.cpp
    scriptsEx.cpp
    dirlist.cpp
    csvParser.cpp
    packinone.cpp
    packinone_datapack.cpp
    layerExMovie.cpp
    layerExBTOA.cpp
    LayerExRaster.cpp
    LayerExAreaAverage.cpp
    shrinkCopy.cpp
    LayerExImage.cpp
    AlphaMovie.cpp
    varfile.cpp
    saveStruct.cpp
    getabout.cpp
    addFont.cpp
    wutcwf.cpp
    windowEx.cpp
    getSample.cpp
    layerExPerspective.cpp
    fftgraph.cpp
    LayerExBase.cpp
    xp3filter.cpp
    util_generic.cpp
    lzfs.cpp
    kztouch.cpp
    k2compat.cpp
    tlgSliceLoader.cpp
    systemEx.cpp
    tjsDataPack.cpp
)

target_include_directories(${PROJECT_NAME} PUBLIC
    ${KRKR2CORE_PATH}/
    ${KRKR2CORE_API_INCLUDE_DIRS}
    ${KRKR2CORE_PATH}/plugin
    ${KRKR2CORE_PATH}/plugin/extension
    ${KRKR2CORE_PATH}/movie/player
)

add_definitions(-D__STDC_CONSTANT_MACROS -DTJS_TEXT_OUT_CRLF)

target_include_directories(${PROJECT_NAME} PUBLIC ${KRKR2PLUGIN_PATH})
target_link_libraries(${PROJECT_NAME} PUBLIC krkr2core)

add_library(krkr2plugin_api INTERFACE)
get_target_property(plugin_include_dirs ${PROJECT_NAME} INTERFACE_INCLUDE_DIRECTORIES)
target_include_directories(krkr2plugin_api INTERFACE ${plugin_include_dirs})
target_link_libraries(krkr2plugin_api INTERFACE krkr2core)

if(KRKR2_ENABLE_PSD)
    add_subdirectory(psdfile)
    target_link_libraries(${PROJECT_NAME} PUBLIC "$<LINK_LIBRARY:WHOLE_ARCHIVE,psdfile>")
endif()
add_subdirectory(psbfile)
add_subdirectory(layerExDraw)
add_subdirectory(motionplayer)
add_subdirectory(win32dialog)
# 転場プラグイン (krkrsdl3 @c774f5e から移植): スタティックライブラリを WHOLE_ARCHIVE で
# リンクし、NCB_PRE_REGIST_CALLBACK によるプロバイダ登録がエンジンに確実に残るようにする。
add_subdirectory(extrans)
add_subdirectory(extNagano)

add_subdirectory(json)
add_subdirectory(fstat)
#add_subdirectory(steam)
#add_subdirectory(DrawDeviceForSteam)
target_link_libraries(${PROJECT_NAME} PUBLIC
    "$<LINK_LIBRARY:WHOLE_ARCHIVE,psbfile,layerExDraw,motionplayer,win32dialog,json,fstat,extrans,extNagano>"
)
add_library(krkr2plugin INTERFACE)
target_link_libraries(krkr2plugin INTERFACE "$<LINK_LIBRARY:WHOLE_ARCHIVE,krkr2plugin_impl>")

find_package(fmt CONFIG REQUIRED)
target_link_libraries(${PROJECT_NAME} PRIVATE fmt::fmt)

# AlphaMovie inflates the alpha plane of alpha_decode_attr == 2 files; zlib is
# already linked by krkr2core but is needed as a target for this library.
find_package(ZLIB REQUIRED)
target_link_libraries(${PROJECT_NAME} PRIVATE ZLIB::ZLIB)

# lzfs decodes LZ4 frames while reading and packinone's TJS data packs use
# raw-block LZ4; lz4 is already a manifest dependency.
find_package(lz4 CONFIG REQUIRED)
target_link_libraries(${PROJECT_NAME} PUBLIC lz4::lz4)

# PackinOne's makeDataPackDigest uses XXH32 (also used as a ChaCha nonce).
find_package(xxHash CONFIG REQUIRED)
target_link_libraries(${PROJECT_NAME} PRIVATE xxHash::xxhash)

# The built-in plugin target and large plugin libraries all include the same
# stable TJS headers, so they share the PCH helper. psdfile is optional.
foreach(target IN ITEMS ${PROJECT_NAME} motionplayer psbfile)
    krkr2_target_use_pch(${target})
endforeach()
if(TARGET psdfile)
    krkr2_target_use_pch(psdfile)
endif()
