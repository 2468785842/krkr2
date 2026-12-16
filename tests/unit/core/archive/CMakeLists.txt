find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(ZLIB REQUIRED)

set(ARCHIVE_FIXTURES ${CMAKE_CURRENT_BINARY_DIR}/fixtures)
add_custom_command(
    OUTPUT ${ARCHIVE_FIXTURES}/ready.stamp
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/make_fixtures.py ${ARCHIVE_FIXTURES}
    DEPENDS ${CMAKE_CURRENT_LIST_DIR}/make_fixtures.py
    VERBATIM
)
add_custom_target(archive_fixtures DEPENDS ${ARCHIVE_FIXTURES}/ready.stamp)

krkr2_add_catch2_tests(archive_tests
    SOURCES archive_test.cpp xp3_protected_test.cpp headless_runtime.cpp
    LIBRARIES archive_zip archive_tar
    INCLUDES ${KRKR2CORE_PATH} ${KRKR2CORE_PATH}/archive/base ${KRKR2CORE_PATH}/archive/xp3
    DEFINITIONS KRKR2_ARCHIVE_TEST_DATA="${ARCHIVE_FIXTURES}")
add_dependencies(archive_tests archive_fixtures)

if(TARGET archive_xp3)
    target_link_libraries(archive_tests PRIVATE archive_xp3)
    target_compile_definitions(archive_tests PRIVATE KRKR2_ARCHIVE_TEST_XP3)
endif()
if(TARGET xp3)
    add_test(NAME xp3_tool_smoke COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_SOURCE_DIR}/tools/xp3/smoke_test.py $<TARGET_FILE:xp3>)
endif()
