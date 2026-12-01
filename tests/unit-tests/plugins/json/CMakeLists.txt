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
