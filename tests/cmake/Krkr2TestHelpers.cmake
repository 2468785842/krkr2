set(KRKR2_TESTS_DIR "${CMAKE_CURRENT_LIST_DIR}/..")
set(KRKR2_TEST_DATA_DIR "${KRKR2_TESTS_DIR}/unit/data")

# Shared entry point for suites that need engine logging or the locale fallback.
# Suites that need neither link Catch2::Catch2WithMain instead of ENGINE_MAIN.
set(KRKR2_TEST_ENGINE_MAIN "${KRKR2_TESTS_DIR}/unit/support/catch_main.cpp")

# krkr2_add_catch2_tests(<target> [ENGINE_MAIN] [TEST_PREFIX <prefix>]
#     SOURCES <source>... [LIBRARIES <target>...] [INCLUDES <dir>...]
#     [DEFINITIONS <def>...])
function(krkr2_add_catch2_tests target)
    cmake_parse_arguments(ARG "ENGINE_MAIN" "TEST_PREFIX"
        "SOURCES;LIBRARIES;INCLUDES;DEFINITIONS" ${ARGN})
    if(NOT ARG_SOURCES)
        message(FATAL_ERROR "krkr2_add_catch2_tests(${target}) requires SOURCES")
    endif()

    set(sources ${ARG_SOURCES})
    if(ARG_ENGINE_MAIN)
        list(APPEND sources "${KRKR2_TEST_ENGINE_MAIN}")
        set(catch2_main Catch2::Catch2)
    else()
        set(catch2_main Catch2::Catch2WithMain)
    endif()

    add_executable(${target} ${sources})
    target_link_libraries(${target} PRIVATE ${catch2_main} ${ARG_LIBRARIES})
    # 平台检测统一走 cpp/core/common/TVPPlatform.h；叶子测试可能不链接 krkr2core。
    target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/cpp/core/common)
    if(ARG_INCLUDES)
        target_include_directories(${target} PRIVATE ${ARG_INCLUDES})
    endif()
    if(ARG_DEFINITIONS)
        target_compile_definitions(${target} PRIVATE ${ARG_DEFINITIONS})
    endif()

    if(ARG_TEST_PREFIX)
        catch_discover_tests(${target} TEST_PREFIX "${ARG_TEST_PREFIX}")
    else()
        catch_discover_tests(${target})
    endif()
endfunction()
