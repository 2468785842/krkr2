cmake_minimum_required(VERSION 3.19)
project(core_utils_module LANGUAGES CXX)

set(UTILS_PATH ${CMAKE_CURRENT_LIST_DIR})
set(UTILS_SOURCE_FILES
    ${UTILS_PATH}/ClipboardIntf.cpp
    ${UTILS_PATH}/DebugIntf.cpp
    ${UTILS_PATH}/Determinism.cpp
    ${UTILS_PATH}/md5.c
    ${UTILS_PATH}/MiscUtility.cpp
    ${UTILS_PATH}/PadIntf.cpp
    ${UTILS_PATH}/Random.cpp
    ${UTILS_PATH}/ThreadIntf.cpp
    ${UTILS_PATH}/TickCount.cpp
    ${UTILS_PATH}/TimerIntf.cpp
    ${UTILS_PATH}/VelocityTracker.cpp
    ${UTILS_PATH}/VirtualClock.cpp

    ${UTILS_PATH}/impl/ClipboardImpl.cpp
    ${UTILS_PATH}/impl/DebugImpl.cpp
    ${UTILS_PATH}/impl/PadImpl.cpp
    ${UTILS_PATH}/impl/ThreadImpl.cpp
    ${UTILS_PATH}/impl/TimerImpl.cpp
    ${UTILS_PATH}/impl/TVPTimer.cpp
)

set(UTILS_HEADERS_DIR
    ${UTILS_PATH}/
    ${UTILS_PATH}/impl/
)

add_library(${PROJECT_NAME} STATIC ${UTILS_SOURCE_FILES})
target_include_directories(${PROJECT_NAME} PUBLIC ${UTILS_HEADERS_DIR})

# OpenMP 只属于真正编译 TVPExecThreadTask 的 core_utils_module：保留 Apple 现状，
# 其他平台由本目标私有链接，不再经 krkr2core INTERFACE 强迫无关 TU 带 -fopenmp。
if(NOT APPLE)
    find_package(OpenMP REQUIRED)
    target_link_libraries(${PROJECT_NAME} PRIVATE OpenMP::OpenMP_CXX)
endif()
krkr2_target_link_foundation(${PROJECT_NAME} PUBLIC)
krkr2_target_include_base_headers(${PROJECT_NAME})
krkr2_target_include_environ_headers(${PROJECT_NAME})
