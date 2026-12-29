krkr2_add_catch2_tests(sdlgpu_tests
    SOURCES sdlgpu_test.cpp operator_registry_test.cpp window_mapping_test.cpp
            window_update_region_test.cpp
            motion_surface_test.cpp
            device_contract_test.cpp
            warp_snapshot_reuse_test.cpp
            f1_coverage_test.cpp
            takeover_probe_test.cpp
            takeover_triangle_test.cpp
            fill_materialize_test.cpp
            dirty_region_test.cpp
            family_stats_test.cpp
            cputexture2d_odr_test.cpp
            "${CMAKE_SOURCE_DIR}/tests/unit/support/cpu_texture.cpp"
    LIBRARIES motionplayer krkr2core
    INCLUDES "${KRKR2CORE_PATH}"
             "${KRKR2CORE_PATH}/host" "${KRKR2CORE_PATH}/host/app"
             "${KRKR2CORE_PATH}/host/platform" "${KRKR2CORE_PATH}/host/services"
             "${KRKR2CORE_PATH}/host/settings" "${KRKR2CORE_PATH}/host/sdl3"
             "${KRKR2CORE_PATH}/visual" "${KRKR2CORE_PATH}/visual/backend/sdlgpu"
             "${KRKR2CORE_PATH}/visual/font" "${KRKR2CORE_PATH}/visual/image"
             "${KRKR2CORE_PATH}/visual/image/texturecodec" "${KRKR2CORE_PATH}/visual/layer"
             "${KRKR2CORE_PATH}/visual/render" "${KRKR2CORE_PATH}/visual/render/blend"
             "${KRKR2CORE_PATH}/visual/window" "${KRKR2CORE_PATH}/visual/video"
             "${KRKR2CORE_PATH}/tjs2" "${KRKR2CORE_PATH}/common"
             "${CMAKE_SOURCE_DIR}/cpp/plugins/motionplayer"
             "${CMAKE_SOURCE_DIR}/tests/unit/support"
    DEFINITIONS
        "KRKR2_GOLDEN_DIR=\"${CMAKE_SOURCE_DIR}/tests/unit/golden\"")

# catch_discover_tests 一例一进程，进程级状态（共享 SDL_GPUDevice、快照池、
# 静态缓存）与用例之间的顺序问题都不会暴露。这些条目把整套用例放进**同一进程**
# 按随机顺序再跑一遍：seed 固定，失败可复现；本地排查时可用
# `./sdlgpu_tests --order rand --rng-seed <N>` 换种子手动复跑。
#
# 固定一个种子不够：2026-12-12 实测 12 个种子里 5 个（4/5/7/8/12）触发
# 访问违例，而 20261209 最初通过、后来也会复现（带时序依赖）。根因是
# SDL_VideoQuit() 在 VIDEO 引用计数归零时卸载 Vulkan loader，而共享
# SDL_GPUDevice 活到进程结束，其 vk* 函数指针指向已卸载的库；修法见
# SdlGpu.cpp 的 AcquireSharedDevice（设备存活期间钉住一个 VIDEO 引用）。
# 六个种子是回归口径；4 与 12 在修复前必然失败，用来钉住这条路径。
# 名字共用前缀，`ctest -R sdlgpu_single_process` 一次跑全。
add_test(NAME sdlgpu_single_process
    COMMAND sdlgpu_tests --order rand --rng-seed 20261209)
foreach(SEED 4 5 7 8 12)
    add_test(NAME "sdlgpu_single_process_seed_${SEED}"
        COMMAND sdlgpu_tests --order rand --rng-seed ${SEED})
    set_tests_properties("sdlgpu_single_process_seed_${SEED}"
        PROPERTIES LABELS sdlgpu)
endforeach()

if(TARGET krkr2)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME pixel_diff_tests
        COMMAND ${Python3_EXECUTABLE} -m unittest discover
                -s ${CMAKE_SOURCE_DIR}/tests/python/smoke
                -p test_pixel_diff.py)
endif()
