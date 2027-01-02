if(WIN32)
    set(native_dialog_test windows_dialog_test.cpp)
    set(native_dialog_library win32dialog)
endif()

krkr2_add_catch2_tests(win32dialog_tests
    SOURCES win32dialog_test.cpp model_test.cpp resource_test.cpp ${native_dialog_test}
    LIBRARIES ${native_dialog_library}
    INCLUDES "${CMAKE_SOURCE_DIR}/cpp/plugins/win32dialog"
             "${CMAKE_SOURCE_DIR}/cpp/core/host/dialog")

if(NOT WIN32)
    target_sources(win32dialog_tests PRIVATE "${CMAKE_SOURCE_DIR}/cpp/plugins/win32dialog/Win32DialogResource.cpp")
endif()

if(TARGET krkr2)
    configure_file("${KRKR2_TEST_DATA_DIR}/dialog_host_controls/startup.tjs"
                   "${CMAKE_CURRENT_BINARY_DIR}/dialog_host_controls/startup.tjs" COPYONLY)
    add_test(NAME win32dialog-controls-api
        COMMAND $<TARGET_FILE:krkr2> --headless --frames 2 --script-backend=tjs2
                "${CMAKE_CURRENT_BINARY_DIR}/dialog_host_controls")
    set_tests_properties(win32dialog-controls-api PROPERTIES
        TIMEOUT 60 LABELS "integration;plugins"
        PASS_REGULAR_EXPRESSION "DIALOG_API_PASS"
        FAIL_REGULAR_EXPRESSION "win32dialog: callback;An exception occurred")
    configure_file("${KRKR2_TEST_DATA_DIR}/dialog_property_sheet/startup.tjs"
                   "${CMAKE_CURRENT_BINARY_DIR}/dialog_property_sheet/startup.tjs" COPYONLY)
    add_test(NAME win32dialog-property-sheet
        COMMAND $<TARGET_FILE:krkr2> --headless --frames 2 --script-backend=tjs2
                "${CMAKE_CURRENT_BINARY_DIR}/dialog_property_sheet")
    set_tests_properties(win32dialog-property-sheet PROPERTIES
        TIMEOUT 60 LABELS "integration;plugins"
        PASS_REGULAR_EXPRESSION "DIALOG_PROPERTY_SHEET_PASS"
        FAIL_REGULAR_EXPRESSION "win32dialog: callback;An exception occurred")
    add_test(NAME win32dialog-core-prompts
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_SOURCE_DIR}/tests/smoke/repros/dialog_core.py"
                --engine $<TARGET_FILE:krkr2> --headless-only)
    set_tests_properties(win32dialog-core-prompts PROPERTIES
        TIMEOUT 60 LABELS "integration;plugins")
    configure_file("${KRKR2_TEST_DATA_DIR}/win32dialog/startup.tjs"
                   "${CMAKE_CURRENT_BINARY_DIR}/fixture/startup.tjs" COPYONLY)
    add_test(NAME win32dialog-runtime
        COMMAND $<TARGET_FILE:krkr2> --headless --frames 2 --script-backend=tjs2
                "${CMAKE_CURRENT_BINARY_DIR}/fixture")
    set_tests_properties(win32dialog-runtime PROPERTIES
        TIMEOUT 60 LABELS "integration;plugins"
        PASS_REGULAR_EXPRESSION "WIN32DIALOG_PASS"
        FAIL_REGULAR_EXPRESSION "win32dialog: callback;An exception occurred")
    configure_file("${KRKR2_TEST_DATA_DIR}/dialog_host/startup.tjs"
                   "${CMAKE_CURRENT_BINARY_DIR}/dialog_host/startup.tjs" COPYONLY)
    add_test(NAME win32dialog-configured-result
        COMMAND $<TARGET_FILE:krkr2> --headless --frames 2 --script-backend=tjs2
                --dialog=headless --dialog-result=2
                "${CMAKE_CURRENT_BINARY_DIR}/dialog_host")
    set_tests_properties(win32dialog-configured-result PROPERTIES
        TIMEOUT 60 LABELS "integration;plugins"
        PASS_REGULAR_EXPRESSION "DIALOG_RESULT=2 saved=0"
        FAIL_REGULAR_EXPRESSION "win32dialog: callback;An exception occurred")
    add_test(NAME win32dialog-stdio-handshake
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_SOURCE_DIR}/tests/smoke/repros/dialog_stdio.py"
                --engine $<TARGET_FILE:krkr2> --handshake-only)
    set_tests_properties(win32dialog-stdio-handshake PROPERTIES
        TIMEOUT 60 LABELS "integration;plugins")
endif()
