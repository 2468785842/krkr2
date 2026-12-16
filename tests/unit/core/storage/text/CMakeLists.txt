find_package(Boost COMPONENTS locale REQUIRED NO_MODULE)

# 编码检测不依赖日志和存储；直接编译被测源码，保持用例只覆盖检测规则。
krkr2_add_catch2_tests(text_encoding_tests
    SOURCES text_encoding_test.cpp
        ${CMAKE_SOURCE_DIR}/cpp/core/storage/text/TextEncoding.cpp
    INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/storage/text
    LIBRARIES Boost::locale)
