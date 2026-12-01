krkr2_add_catch2_tests(motionplayer_snapshot_tests ENGINE_MAIN
    SOURCES motion_snapshot_test.cpp
    LIBRARIES krkr2plugin krkr2core
    INCLUDES "${TEST_CONFIG_DIR}" "${CMAKE_SOURCE_DIR}/cpp/plugins/motionplayer")
