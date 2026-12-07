set(TJS_TEST_LIBRARY krkr2core)
set(TJS_TEST_DEFINITIONS)
if(KRKR2_TEST_SCOPE STREQUAL "strings")
    set(TJS_TEST_LIBRARY tjs2)
    set(TJS_TEST_DEFINITIONS KRKR2_TEST_STANDALONE_TJS)
endif()

krkr2_add_catch2_tests(tjs_string_tests ENGINE_MAIN
    SOURCES tjs_string_test.cpp tjs_encoding_test.cpp
    LIBRARIES ${TJS_TEST_LIBRARY}
    INCLUDES "${TEST_CONFIG_DIR}" "${KRKR2CORE_PATH}"
    DEFINITIONS ${TJS_TEST_DEFINITIONS})

if(TARGET core_ciallang_bridge)
    krkr2_add_catch2_tests(ciallang_runtime_tests ENGINE_MAIN
        SOURCES ciallang_runtime_test.cpp
        LIBRARIES ${TJS_TEST_LIBRARY}
        INCLUDES "${TEST_CONFIG_DIR}" "${KRKR2CORE_PATH}")
endif()
