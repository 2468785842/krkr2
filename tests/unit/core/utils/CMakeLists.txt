# UTF-8 路径 helper 是纯头文件，用例只验证其平台行为。
krkr2_add_catch2_tests(utf8_file_tests
    SOURCES utf8_file_test.cpp
    INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/utils)
