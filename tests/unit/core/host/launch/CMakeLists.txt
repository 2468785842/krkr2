krkr2_add_catch2_tests(launch_tests
    SOURCES launch_parser_test.cpp argument_split_test.cpp launch_target_test.cpp
    LIBRARIES core_launch)

if(TARGET krkr2)
    find_package(nlohmann_json CONFIG REQUIRED)
    target_sources(launch_tests PRIVATE dialog_channel_test.cpp
        "${CMAKE_SOURCE_DIR}/cpp/core/host/launch/DialogChannel.cpp")
    target_link_libraries(launch_tests PRIVATE nlohmann_json::nlohmann_json)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME launch_cli_smoke
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/core/cli_smoke.py $<TARGET_FILE:krkr2>)
    set_tests_properties(launch_cli_smoke PROPERTIES TIMEOUT 180)
    add_test(NAME launcher_probe_smoke
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/core/launcher_probe.py $<TARGET_FILE:krkr2>)
    set_tests_properties(launcher_probe_smoke PROPERTIES TIMEOUT 180)
endif()
