cmake_minimum_required(VERSION 3.19)
project(json)

find_package(nlohmann_json CONFIG REQUIRED)

add_library(${PROJECT_NAME} STATIC)

target_sources(${PROJECT_NAME} PRIVATE
    jsonFormat.cpp
    jsonPlugin.cpp
)

target_include_directories(${PROJECT_NAME} PUBLIC ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(${PROJECT_NAME} PRIVATE krkr2plugin_api)
target_link_libraries(${PROJECT_NAME} PUBLIC nlohmann_json::nlohmann_json)
