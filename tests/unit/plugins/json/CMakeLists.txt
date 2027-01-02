find_package(nlohmann_json CONFIG REQUIRED)

# toJSONString / evalJSON / saveJSON / evalJSONStorage need a live TJS engine
# and the engine storage layer. The JSON text handling is kept free of both, so
# this suite builds that translation unit directly instead of pulling the
# plugin and engine libraries in.
krkr2_add_catch2_tests(json_format_tests
    SOURCES
        json_format_test.cpp
        ${KRKR2PLUGIN_PATH}/json/jsonFormat.cpp
    LIBRARIES nlohmann_json::nlohmann_json
    INCLUDES "${KRKR2PLUGIN_PATH}/json")

if(TARGET krkr2)
    configure_file("${KRKR2_TEST_DATA_DIR}/json/startup.tjs"
                   "${CMAKE_CURRENT_BINARY_DIR}/fixture/startup.tjs" COPYONLY)
    configure_file("${KRKR2_TEST_DATA_DIR}/json/colors.txt"
                   "${CMAKE_CURRENT_BINARY_DIR}/fixture/colors.txt" COPYONLY)
    add_test(NAME json-dollar-runtime
        COMMAND $<TARGET_FILE:krkr2> --headless --frames 2 --script-backend=tjs2
                "${CMAKE_CURRENT_BINARY_DIR}/fixture")
    set_tests_properties(json-dollar-runtime PROPERTIES
        TIMEOUT 60 LABELS "integration;plugins"
        PASS_REGULAR_EXPRESSION "JSON_DOLLAR_PASS"
        FAIL_REGULAR_EXPRESSION "An exception occurred;JSON_DOLLAR_FAIL")
endif()
