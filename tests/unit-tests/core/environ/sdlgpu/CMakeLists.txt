krkr2_add_catch2_tests(sdlgpu_tests
    SOURCES sdlgpu_test.cpp
    LIBRARIES krkr2core
    INCLUDES "${KRKR2CORE_PATH}" "${KRKR2CORE_PATH}/environ" "${KRKR2CORE_PATH}/visual")
