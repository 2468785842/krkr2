krkr2_add_catch2_tests(launch_tests
    SOURCES launch_parser_test.cpp argument_split_test.cpp launch_target_test.cpp
    LIBRARIES core_launch)

if(TARGET krkr2)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME runtime_asset_sync
        COMMAND ${Python3_EXECUTABLE} -m unittest discover -s ${CMAKE_SOURCE_DIR}/tests/python/game-smoke -p test_resources.py -v)
    add_test(NAME launch_cli_smoke
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/game-smoke/core/cli_smoke.py $<TARGET_FILE:krkr2>)
    set_tests_properties(launch_cli_smoke PROPERTIES TIMEOUT 180)
endif()
