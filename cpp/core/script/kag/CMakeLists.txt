cmake_minimum_required(VERSION 3.19)
project(core_kag LANGUAGES CXX)

set(KAG_PATH ${CMAKE_CURRENT_LIST_DIR})
set(CORE_KAG_SOURCE_FILES
    ${KAG_PATH}/KAGParserEx.cpp
)

add_library(${PROJECT_NAME} STATIC ${CORE_KAG_SOURCE_FILES})
target_include_directories(${PROJECT_NAME} PUBLIC ${KAG_PATH})
target_link_libraries(${PROJECT_NAME} PUBLIC
    tjs2
    core_msg
    core_event
    core_script
)
krkr2_target_include_base_headers(${PROJECT_NAME})
krkr2_target_include_environ_headers(${PROJECT_NAME})
