# extrans : 転場プラグイン (krkrsdl3 @c774f5e plugins/extrans からの移植, 詳細は docs/reference/plugins.md)
cmake_minimum_required(VERSION 3.19)
project(extrans LANGUAGES CXX)

add_library(${PROJECT_NAME} STATIC)
target_link_libraries(${PROJECT_NAME} PRIVATE krkr2plugin_api)

target_sources(${PROJECT_NAME} PRIVATE
    extrans.cpp
    mosaic.cpp
    ripple.cpp
    rotatebase.cpp
    rotatetrans.cpp
    turn.cpp
    turntrans_table.cpp
    wave.cpp
)