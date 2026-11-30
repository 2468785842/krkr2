krkr2_add_catch2_tests(movie_ffmpeg_tests ENGINE_MAIN
    SOURCES movie_ffmpeg_test.cpp
    LIBRARIES core_movie_module
    INCLUDES "${TEST_CONFIG_DIR}"
    DEFINITIONS KRKR2_TEST_STUB_LOCALE)
