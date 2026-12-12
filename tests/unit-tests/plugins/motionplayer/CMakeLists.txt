krkr2_add_catch2_tests(motionplayer_snapshot_tests ENGINE_MAIN
    SOURCES motion_snapshot_test.cpp
    LIBRARIES krkr2plugin krkr2core
    INCLUDES "${TEST_CONFIG_DIR}" "${CMAKE_SOURCE_DIR}/cpp/plugins/motionplayer")

krkr2_add_catch2_tests(motionplayer_blink_tests ENGINE_MAIN
    SOURCES blink_control_test.cpp player_script_api_test.cpp physics_control_test.cpp bezier_patch_test.cpp bezier_real_net_test.cpp physics_real_metadata_test.cpp emote_sample_test.cpp source_classification_test.cpp emote_tween_test.cpp camera_offset_test.cpp player_zfactor_test.cpp emote_root_rotation_test.cpp motion_blend_capability_test.cpp
    LIBRARIES krkr2plugin krkr2core
    INCLUDES "${TEST_CONFIG_DIR}" "${CMAKE_SOURCE_DIR}/cpp/plugins/motionplayer")
