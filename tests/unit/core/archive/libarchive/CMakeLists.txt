find_package(LibArchive REQUIRED)

# Deliberately do not link the engine or codec libraries here: the imported
# archive target must carry its own static link closure.
krkr2_add_catch2_tests(libarchive_dependency_tests
    SOURCES libarchive_dependency_test.cpp
    LIBRARIES LibArchive::LibArchive
    DEFINITIONS KRKR2_XAR_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/fixture.xar")
