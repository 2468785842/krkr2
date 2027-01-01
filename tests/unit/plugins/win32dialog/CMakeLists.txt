if(WIN32)
    set(native_dialog_test windows_dialog_test.cpp)
    set(native_dialog_library win32dialog)
endif()

krkr2_add_catch2_tests(win32dialog_tests
    SOURCES win32dialog_test.cpp ${native_dialog_test}
    LIBRARIES ${native_dialog_library}
    INCLUDES "${CMAKE_SOURCE_DIR}/cpp/plugins/win32dialog")

if(TARGET krkr2)
    configure_file("${KRKR2_TEST_DATA_DIR}/win32dialog/startup.tjs"
                   "${CMAKE_CURRENT_BINARY_DIR}/fixture/startup.tjs" COPYONLY)
    add_test(NAME win32dialog-runtime
        COMMAND $<TARGET_FILE:krkr2> --headless --frames 2 --script-backend=tjs2
                "${CMAKE_CURRENT_BINARY_DIR}/fixture")
    set_tests_properties(win32dialog-runtime PROPERTIES
        TIMEOUT 60 LABELS "integration;plugins"
        PASS_REGULAR_EXPRESSION "WIN32DIALOG_PASS"
        FAIL_REGULAR_EXPRESSION "win32dialog: callback;An exception occurred")
endif()
