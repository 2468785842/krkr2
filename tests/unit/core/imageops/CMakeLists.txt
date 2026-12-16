krkr2_add_catch2_tests(image_ops_tests
    SOURCES image_ops_test.cpp
    LIBRARIES core_imageops
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR})

# 生成 golden 的 OpenCV 参考实现已删除（见 image_ops_golden.h 顶部说明）。

