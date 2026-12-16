krkr2_add_catch2_tests(motionplayer_snapshot_tests ENGINE_MAIN
    SOURCES motion_snapshot_test.cpp
    LIBRARIES krkr2plugin krkr2core
    INCLUDES "${TEST_CONFIG_DIR}" "${CMAKE_SOURCE_DIR}/cpp/plugins/motionplayer")

krkr2_add_catch2_tests(motionplayer_blink_tests ENGINE_MAIN
    SOURCES blink_control_test.cpp player_script_api_test.cpp physics_control_test.cpp bezier_patch_test.cpp bezier_real_net_test.cpp physics_real_metadata_test.cpp emote_sample_test.cpp source_classification_test.cpp emote_tween_test.cpp camera_offset_test.cpp player_zfactor_test.cpp emote_root_rotation_test.cpp motion_blend_capability_test.cpp motion_stencil_gate_test.cpp
    LIBRARIES krkr2plugin krkr2core
    INCLUDES "${TEST_CONFIG_DIR}" "${CMAKE_SOURCE_DIR}/cpp/plugins/motionplayer")

# Known-failing reproduction (do not fold into motionplayer_blink_tests): the
# reference seeds every "variableList" entry to 0.0f (krkrsdl3@78ed499
# plugins/emoteplayer/emotefile.cpp:1050-1062); ours seeds from the first
# frameList entry of the labelled range table. See
# .agents/notes/proposed/game-compat/2026-12-11-motionplayer-emote-animation-repro.md.
krkr2_add_catch2_tests(motionplayer_varlist_seed_tests ENGINE_MAIN
    SOURCES emote_varlist_seed_test.cpp timeline_play_lookup_test.cpp timeline_data_audit_test.cpp
    LIBRARIES krkr2plugin krkr2core
    INCLUDES "${TEST_CONFIG_DIR}" "${CMAKE_SOURCE_DIR}/cpp/plugins/motionplayer")
