# G7（IsSoftware() 语义拆分）前置夹具：脚本可见像素出口的"今日行为"。
# 只登记一个目标：这些用例共享同一批引擎全局（渲染管理器单例、纹理释放队列），
# 聚合后目标名能说明范围（tests/README.md 的"同一主题同一范围"）。
krkr2_add_catch2_tests(pixel_authority_tests
    SOURCES pixel_authority_test.cpp
            "${CMAKE_SOURCE_DIR}/tests/unit/support/cpu_texture.cpp"
    LIBRARIES krkr2core
    INCLUDES "${KRKR2CORE_PATH}" "${KRKR2CORE_PATH}/visual" "${KRKR2CORE_PATH}/visual/font"
        "${KRKR2CORE_PATH}/visual/image" "${KRKR2CORE_PATH}/visual/layer"
        "${KRKR2CORE_PATH}/visual/render" "${KRKR2CORE_PATH}/visual/window"
        "${KRKR2CORE_PATH}/host" "${KRKR2CORE_PATH}/host/app"
        "${KRKR2CORE_PATH}/host/settings" "${KRKR2CORE_PATH}/tjs2"
        "${CMAKE_SOURCE_DIR}/tests/unit/support")

if(TARGET krkr2)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME window-safe-area-runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/repros/window_safe_area.py
            --engine $<TARGET_FILE:krkr2>
            --output-dir ${CMAKE_BINARY_DIR}/window-safe-area)
    set_tests_properties(window-safe-area-runtime PROPERTIES
        TIMEOUT 120 LABELS "integration;visual;semantics")
    add_test(NAME kag-prefetch-runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/repros/kag_prefetch.py
            --engine $<TARGET_FILE:krkr2>
            --output-dir ${CMAKE_BINARY_DIR}/kag-prefetch)
    set_tests_properties(kag-prefetch-runtime PROPERTIES
        TIMEOUT 120 LABELS "integration;visual;semantics")
    # 同一批出口的**脚本层**回归：驱动 fixtures/pixel-authority，跑
    # software / hardware / hardware+KRKR2_GPU_COPY=1 三轮，判据是脚本打印的
    # getPixel / mainImageBuffer* / copy9Patch 与落盘 BMP 的像素计数，且三轮逐字节一致。
    # 没有 GPU 的 CI（lavapipe/llvmpipe）由 tests/smoke/core/backend_evidence.py
    # 分级：只要求"这条路径确实执行过"的证据，不把缺少接管行判成缺陷；
    # --require-gpu 留给确定有 GPU 的 CI。夹具在临时副本里跑，不写仓库树。
    add_test(NAME pixel-authority-runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/repros/pixel_authority_repro.py
            --engine $<TARGET_FILE:krkr2>
            --output-dir ${CMAKE_BINARY_DIR}/pixel-authority)
    # 三轮引擎 + 一轮首次设备/着色器初始化，给足预算（video-overlay-runtime 同为 300）。
    set_tests_properties(pixel-authority-runtime PROPERTIES
        TIMEOUT 300 LABELS "integration;visual;semantics")
endif()

krkr2_add_catch2_tests(kag_image_lookahead_tests
    SOURCES kag_image_lookahead_test.cpp
    INCLUDES ${KRKR2CORE_PATH}/script/kag)
