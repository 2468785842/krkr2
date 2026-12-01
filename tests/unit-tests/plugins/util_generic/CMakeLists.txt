find_package(lz4 CONFIG REQUIRED)

krkr2_add_catch2_tests(util_generic_tests ENGINE_MAIN
    SOURCES util_generic_test.cpp
    LIBRARIES krkr2plugin krkr2core)

# lzfs_test.cpp builds its fixtures with LZ4F_compressFrame, so it links lz4
# directly instead of relying on the plug-in's transitive closure.
krkr2_add_catch2_tests(lzfs_tests ENGINE_MAIN
    SOURCES lzfs_test.cpp
    LIBRARIES krkr2plugin krkr2core lz4::lz4)
