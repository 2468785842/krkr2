krkr2_add_catch2_tests(texture_presentation_tests
    SOURCES texture_presentation_test.cpp render_settings_test.cpp
    INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/visual)

if(KRKR2_BUILD_APP)
    krkr2_add_catch2_tests(pvrtc_decoder_tests
        SOURCES pvrtc_decoder_test.cpp ${CMAKE_SOURCE_DIR}/cpp/core/visual/PVRTCDecoder.cpp
        INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/visual)
endif()

if(TARGET krkr2)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME windowex-lifetime-runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/game-smoke/repros/windowex_lifetime_repro.py
            --engine $<TARGET_FILE:krkr2>
            --output-dir ${CMAKE_BINARY_DIR}/windowex-lifetime)
    set_tests_properties(windowex-lifetime-runtime PROPERTIES TIMEOUT 35 LABELS "integration;plugin")
endif()
