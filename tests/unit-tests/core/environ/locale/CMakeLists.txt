krkr2_add_catch2_tests(locale_format_tests
    SOURCES locale_format_test.cpp
    LIBRARIES core_locale
    DEFINITIONS KRKR2_ASSET_DIR="${CMAKE_SOURCE_DIR}/assets")

krkr2_add_catch2_tests(locale_config_tests
    SOURCES locale_config_test.cpp
    LIBRARIES core_locale)
