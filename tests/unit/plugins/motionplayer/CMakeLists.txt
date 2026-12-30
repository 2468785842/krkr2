krkr2_add_catch2_tests(motionplayer_snapshot_tests ENGINE_MAIN
    SOURCES motion_snapshot_test.cpp
    LIBRARIES krkr2plugin krkr2core
    INCLUDES "${TEST_CONFIG_DIR}" "${CMAKE_SOURCE_DIR}/cpp/plugins/motionplayer")

krkr2_add_catch2_tests(motionplayer_blink_tests ENGINE_MAIN
    SOURCES blink_control_test.cpp player_script_api_test.cpp physics_control_test.cpp bezier_patch_test.cpp bezier_real_net_test.cpp physics_real_metadata_test.cpp emote_sample_test.cpp source_classification_test.cpp emote_tween_test.cpp camera_offset_test.cpp player_zfactor_test.cpp emote_root_rotation_test.cpp motion_blend_capability_test.cpp motion_stencil_gate_test.cpp emote_surface_test.cpp motion_evaluation_test.cpp motion_compute_test.cpp
        motion_dependencies_test.cpp motion_gpu_optimization_test.cpp
        motion_lifecycle_test.cpp motion_resource_test.cpp
        motion_parallel_test.cpp motion_render_cache_test.cpp
    LIBRARIES krkr2plugin krkr2core
    INCLUDES "${TEST_CONFIG_DIR}" "${CMAKE_SOURCE_DIR}/cpp/plugins/motionplayer")

# Regression coverage for the reference seeding rule: every "variableList"
# entry seeds to 0.0f (krkrsdl3@78ed499 plugins/emoteplayer/emotefile.cpp:1050-1062).
# It originally reproduced our first-frameList-entry seeding from the labelled
# range table. See
# .agents/notes/implemented/game-compat/2026-12-11-motionplayer-emote-animation-repro.md.
krkr2_add_catch2_tests(motionplayer_varlist_seed_tests ENGINE_MAIN
    SOURCES emote_varlist_seed_test.cpp timeline_play_lookup_test.cpp timeline_data_audit_test.cpp
        motion_timeline_test.cpp
    LIBRARIES krkr2plugin krkr2core
    INCLUDES "${TEST_CONFIG_DIR}" "${CMAKE_SOURCE_DIR}/cpp/plugins/motionplayer")
