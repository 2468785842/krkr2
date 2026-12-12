# G7（IsSoftware() 语义拆分）前置夹具：脚本可见像素出口的"今日行为"。
# 只登记一个目标：这些用例共享同一批引擎全局（渲染管理器单例、纹理释放队列），
# 聚合后目标名能说明范围（tests/README.md 的"同一主题同一范围"）。
krkr2_add_catch2_tests(pixel_authority_tests
    SOURCES pixel_authority_test.cpp
    LIBRARIES krkr2core
    INCLUDES "${KRKR2CORE_PATH}" "${KRKR2CORE_PATH}/visual"
        "${KRKR2CORE_PATH}/environ" "${KRKR2CORE_PATH}/tjs2")
