krkr2_add_catch2_tests(sdlgpu_tests
    SOURCES sdlgpu_test.cpp window_mapping_test.cpp
    LIBRARIES krkr2core
    INCLUDES "${KRKR2CORE_PATH}" "${KRKR2CORE_PATH}/environ" "${KRKR2CORE_PATH}/visual")

# catch_discover_tests 一例一进程，进程级状态（共享 SDL_GPUDevice、快照池、
# 静态缓存）与用例之间的顺序问题都不会暴露。这一条把整套用例放进**同一进程**
# 按随机顺序再跑一遍：seed 固定，失败可复现；本地排查时可用
# `./sdlgpu_tests --order rand --rng-seed <N>` 换种子手动复跑。
add_test(NAME sdlgpu_single_process
    COMMAND sdlgpu_tests --order rand --rng-seed 20261209)

if(TARGET krkr2)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME pixel_diff_tests
        COMMAND ${Python3_EXECUTABLE} -m unittest discover
                -s ${CMAKE_SOURCE_DIR}/tests/python/game-smoke
                -p test_pixel_diff.py)
endif()
