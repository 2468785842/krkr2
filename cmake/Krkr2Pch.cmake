# Shared precompiled-header helper.
#
# Only targets that can see tjsCommHead.h (directly or through tjs2's PUBLIC
# include directories) should use this. Do not apply it to mixed C/C++ targets
# or to Objective-C++ targets without validating the per-language PCH path.

set(KRKR2_PCH_HEADER "${CMAKE_SOURCE_DIR}/cpp/core/common/pch_core.h")

function(krkr2_target_use_pch target)
    if(NOT KRKR2_ENABLE_PCH)
        return()
    endif()
    if(NOT TARGET ${target})
        return()
    endif()
    target_precompile_headers(${target} PRIVATE "${KRKR2_PCH_HEADER}")
endfunction()
