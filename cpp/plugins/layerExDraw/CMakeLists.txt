cmake_minimum_required(VERSION 3.19)
project(layerExDraw LANGUAGES CXX C)

add_library(${PROJECT_NAME} STATIC)
target_link_libraries(${PROJECT_NAME} PRIVATE krkr2plugin_api)

find_package(blend2d CONFIG REQUIRED)
target_link_libraries(${PROJECT_NAME} PRIVATE blend2d::blend2d)
target_sources(${PROJECT_NAME} PRIVATE blend2d/LayerExDraw.cpp)
