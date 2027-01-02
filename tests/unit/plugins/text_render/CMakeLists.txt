if(TARGET krkr2)
    configure_file("${KRKR2_TEST_DATA_DIR}/text_render/startup.tjs"
                   "${CMAKE_CURRENT_BINARY_DIR}/fixture/startup.tjs" COPYONLY)
    add_test(NAME text-render-wrapping
        COMMAND $<TARGET_FILE:krkr2> --headless --frames 2 --script-backend=tjs2
                "${CMAKE_CURRENT_BINARY_DIR}/fixture")
    set_tests_properties(text-render-wrapping PROPERTIES
        TIMEOUT 60 LABELS "integration;plugins"
        PASS_REGULAR_EXPRESSION "TEXT_RENDER_PASS"
        FAIL_REGULAR_EXPRESSION "An exception occurred;TEXT_RENDER_FAIL")
endif()
