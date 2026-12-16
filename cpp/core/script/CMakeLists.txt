cmake_minimum_required(VERSION 3.19)
project(core_script LANGUAGES CXX)

set(SCRIPT_PATH ${CMAKE_CURRENT_LIST_DIR})
set(CORE_SCRIPT_SOURCE_FILES
    ${SCRIPT_PATH}/ScriptMgnIntf.cpp
)

add_library(${PROJECT_NAME} STATIC ${CORE_SCRIPT_SOURCE_FILES})
target_include_directories(${PROJECT_NAME} PUBLIC ${KRKR2_CORE_API_INCLUDE_DIRS})
target_link_libraries(${PROJECT_NAME} PUBLIC
    tjs2
    core_msg
    core_sysinit
    core_storage
)
