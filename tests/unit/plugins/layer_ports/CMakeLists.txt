# Layer plug-ins ported from krkrsdl3 @c774f5e (shrinkCopy, layerExImage,
# AlphaMovie). The pixel routines are pure, so each test compiles the plug-in
# source directly; ncbind registration only links itself into a list and never
# runs without LoadModule.

find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(ZLIB REQUIRED)

set(AMV_FIXTURES ${CMAKE_CURRENT_BINARY_DIR}/fixtures)
add_custom_command(
    OUTPUT ${AMV_FIXTURES}/dc_only.amv
    COMMAND ${CMAKE_COMMAND} -E make_directory ${AMV_FIXTURES}
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/make_amv_fixture.py
            ${AMV_FIXTURES}/dc_only.amv
    DEPENDS ${CMAKE_CURRENT_LIST_DIR}/make_amv_fixture.py
    VERBATIM
)
add_custom_target(layer_ports_amv_fixtures DEPENDS ${AMV_FIXTURES}/dc_only.amv)

krkr2_add_catch2_tests(shrink_copy_tests
    SOURCES shrink_copy_test.cpp
    LIBRARIES krkr2core)

krkr2_add_catch2_tests(layer_ex_image_tests
    SOURCES layer_ex_image_test.cpp
    LIBRARIES krkr2core)

krkr2_add_catch2_tests(alpha_movie_tests
    SOURCES alpha_movie_test.cpp
    LIBRARIES krkr2core ZLIB::ZLIB
    DEFINITIONS KRKR2_AMV_FIXTURE_DIR="${AMV_FIXTURES}")
add_dependencies(alpha_movie_tests layer_ports_amv_fixtures)
