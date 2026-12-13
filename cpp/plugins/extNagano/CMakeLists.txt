# extNagano : 転場プラグイン (krkrsdl3 @c774f5e plugins/extNagano からの移植, 詳細は docs/reference/plugins.md)
cmake_minimum_required(VERSION 3.19)
project(extNagano LANGUAGES CXX)

add_library(${PROJECT_NAME} STATIC)
target_link_libraries(${PROJECT_NAME} PRIVATE krkr2plugin_api)

target_sources(${PROJECT_NAME} PRIVATE
    3duniversal.cpp
    blurfade.cpp
    book.cpp
    extNagano.cpp
    flutter.cpp
    honeyturn.cpp
    imagewipe.cpp
    morphing.cpp
    multiripple.cpp
    rgbfade.cpp
    scanline.cpp
    spin.cpp
    zoomfade.cpp
)