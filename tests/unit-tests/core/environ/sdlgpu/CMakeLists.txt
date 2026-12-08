krkr2_add_catch2_tests(sdlgpu_tests
    SOURCES sdlgpu_test.cpp
    LIBRARIES krkr2core
    INCLUDES "${KRKR2CORE_PATH}" "${KRKR2CORE_PATH}/environ" "${KRKR2CORE_PATH}/visual")

if(TARGET krkr2)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME pixel_diff_tests
        COMMAND ${Python3_EXECUTABLE} -m unittest discover
                -s ${CMAKE_SOURCE_DIR}/tests/python/game-smoke
                -p test_pixel_diff.py)
endif()
