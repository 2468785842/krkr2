cmake_minimum_required(VERSION 3.19)
project(win32dialog)

add_library(${PROJECT_NAME} STATIC)

target_sources(${PROJECT_NAME} PRIVATE
    main.cpp
    Win32DialogBackendCommon.cpp
    Win32DialogResource.cpp
)
target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_SOURCE_DIR}/cpp/core/host/dialog)

target_link_libraries(${PROJECT_NAME} PRIVATE krkr2plugin_api)
