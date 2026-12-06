find_package(Boost COMPONENTS locale REQUIRED NO_MODULE)

# 编码检测不依赖日志和存储；直接编译被测源码，保持用例只覆盖检测规则。
krkr2_add_catch2_tests(text_encoding_tests
    SOURCES text_encoding_test.cpp
        ${CMAKE_SOURCE_DIR}/cpp/core/base/TextEncoding.cpp
    INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/base
    LIBRARIES Boost::locale)

# UTF-8 路径 helper 是纯头文件，用例只验证其平台行为。
krkr2_add_catch2_tests(utf8_file_tests
    SOURCES utf8_file_test.cpp
    INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/utils)
