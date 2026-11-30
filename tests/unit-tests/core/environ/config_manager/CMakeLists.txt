krkr2_add_catch2_tests(config_format_tests
    SOURCES config_format_test.cpp
    LIBRARIES core_config_format
    DEFINITIONS
        KRKR2_ASSET_DIR="${CMAKE_SOURCE_DIR}/assets"
        KRKR2_LEGACY_LOCALE_DIR="${KRKR2_TEST_DATA_DIR}/locales/legacy")

krkr2_add_catch2_tests(locale_config_tests
    SOURCES locale_config_test.cpp
    LIBRARIES core_config)

krkr2_add_catch2_tests(config_manager_tests
    SOURCES config_manager_test.cpp
    LIBRARIES core_config)
