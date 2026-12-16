cmake_minimum_required(VERSION 3.16)
project(Tests LANGUAGES CXX)

find_package(Catch2 3 REQUIRED)

include(CTest)
include(Catch)
include(${CMAKE_CURRENT_LIST_DIR}/cmake/Krkr2TestHelpers.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/test_scopes.cmake)

set(TEST_CONFIG_DIR "${CMAKE_CURRENT_BINARY_DIR}")
configure_file(unit/support/test_config.h.in test_config.h)

krkr2_add_test_directories(${KRKR2_TEST_SCOPE})
