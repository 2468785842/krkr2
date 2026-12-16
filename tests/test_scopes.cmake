# Single source of truth mapping KRKR2_TEST_SCOPE to test directories.
# Every test directory mirrors the cpp/ module it covers; see tests/README.md.
set(KRKR2_TEST_DIRS_config
    core/host/services
    core/host/locale
    core/host/resources
)
set(KRKR2_TEST_DIRS_launch
    core/host/launch
    core/host/settings
)
set(KRKR2_TEST_DIRS_strings
    core/tjs2
)
set(KRKR2_TEST_DIRS_archives
    core/archive
)
set(KRKR2_TEST_DIRS_imageops
    core/imageops
)
set(KRKR2_TEST_DIRS_platform
    core/event
    core/input
    core/visual
)
set(KRKR2_TEST_DIRS_full
    core/visual/backend/sdlgpu
    core/archive
    core/storage/text
    core/utils
    core/host/services
    core/host/launch
    core/host/locale
    core/host/resources
    core/host/settings
    core/event
    core/imageops
    core/input
    core/log
    core/message
    core/movie
    core/semantics
    core/tjs2
    core/visual
    plugins/extrans
    plugins/json
    plugins/layer_ports
    plugins/motionplayer
    plugins/psbfile
    plugins/util_generic
)

function(krkr2_add_test_directories scope)
    if(NOT DEFINED KRKR2_TEST_DIRS_${scope})
        message(FATAL_ERROR "Unknown test scope: ${scope}")
    endif()

    set(dirs ${KRKR2_TEST_DIRS_${scope}})
    if(scope STREQUAL "platform" AND KRKR2_BUILD_APP)
        list(APPEND dirs core/host/launch core/host/settings)
    endif()

    foreach(dir IN LISTS dirs)
        add_subdirectory("${KRKR2_TESTS_DIR}/unit/${dir}"
            "${CMAKE_BINARY_DIR}/tests/unit/${dir}")
    endforeach()

    # The static link closure only exists when the application libraries are built.
    if(KRKR2_BUILD_APP AND scope MATCHES "^(full|platform|archives)$")
        add_subdirectory("${CMAKE_SOURCE_DIR}/tests/unit/core/archive/libarchive"
            "${CMAKE_BINARY_DIR}/tests/unit/core/archive/libarchive")
    endif()
endfunction()
