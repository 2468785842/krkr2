cmake_minimum_required(VERSION 3.19)
project(core_sysinit LANGUAGES CXX)

set(SYSTEM_PATH ${CMAKE_CURRENT_LIST_DIR})
set(CORE_SYSINIT_SOURCE_FILES
    ${SYSTEM_PATH}/SysInitIntf.cpp
    ${SYSTEM_PATH}/impl/SysInitImpl.cpp
    ${SYSTEM_PATH}/impl/SysInitProtectStub.cpp
    ${SYSTEM_PATH}/SystemIntf.cpp
    ${SYSTEM_PATH}/DetectCPU.cpp
    ${SYSTEM_PATH}/impl/SystemImpl.cpp
)

add_library(${PROJECT_NAME} STATIC ${CORE_SYSINIT_SOURCE_FILES})
target_include_directories(${PROJECT_NAME} PUBLIC
    ${SYSTEM_PATH}
    ${SYSTEM_PATH}/impl
)
krkr2_target_include_base_headers(${PROJECT_NAME})
krkr2_target_include_environ_headers(${PROJECT_NAME})
target_link_libraries(${PROJECT_NAME} PUBLIC tjs2 core_msg PRIVATE core_input)
