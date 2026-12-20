include_guard(GLOBAL)

function(krkr2_attach_build_info_targets)
  set(_targets
    core_log
    core_host
    log_format_tests
    krkr2_settings
  )
  foreach(_target IN LISTS _targets)
    if(TARGET "${_target}")
      target_compile_definitions("${_target}" PRIVATE
        "KRKR2_BUILD_CONFIGURATION=\"$<CONFIG>\""
        "KRKR2_BUILD_LTO=$<IF:$<BOOL:$<TARGET_PROPERTY:${_target},INTERPROCEDURAL_OPTIMIZATION>>,1,0>"
      )
      add_dependencies("${_target}" krkr2_build_info_refresh)
    endif()
  endforeach()
endfunction()

function(krkr2_generate_build_info)
  if(NOT Python3_EXECUTABLE)
    message(FATAL_ERROR "Python3_EXECUTABLE is required to generate build metadata")
  endif()
  if(NOT KRKR2_GENERATED_DIR)
    message(FATAL_ERROR "KRKR2_GENERATED_DIR is required to generate build metadata")
  endif()

  set(_script "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/generate_build_info.py")
  set(_template "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/BuildInfo.hpp.in")

  set(KRKR2_BUILD_ID "")
  if(DEFINED ENV{GITHUB_RUN_ID} AND "$ENV{GITHUB_RUN_ID}" MATCHES "^[0-9]+$")
    set(KRKR2_BUILD_ID "$ENV{GITHUB_RUN_ID}")
  endif()

  set(KRKR2_RUN_ATTEMPT "")
  if(DEFINED ENV{GITHUB_RUN_ATTEMPT} AND "$ENV{GITHUB_RUN_ATTEMPT}" MATCHES "^[0-9]+$")
    set(KRKR2_RUN_ATTEMPT "$ENV{GITHUB_RUN_ATTEMPT}")
  endif()

  set(KRKR2_APPLE_SDK "")
  if(APPLE)
    set(_apple_sdk_root "${CMAKE_OSX_SYSROOT}")
    if(NOT _apple_sdk_root)
      set(_apple_sdk_root "$ENV{SDKROOT}")
    endif()
    if(_apple_sdk_root)
      get_filename_component(KRKR2_APPLE_SDK "${_apple_sdk_root}" NAME)
    endif()
  endif()

  if(NOT CMAKE_ANDROID_NDK_VERSION AND ANDROID_NDK_VERSION)
    set(CMAKE_ANDROID_NDK_VERSION "${ANDROID_NDK_VERSION}")
  endif()

  if(NOT CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION AND DEFINED ENV{WindowsSDKVersion})
    set(_windows_sdk_version "$ENV{WindowsSDKVersion}")
    string(REGEX MATCH "[0-9]+(\\.[0-9]+)+" _windows_sdk_version "${_windows_sdk_version}")
    set(CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION "${_windows_sdk_version}")
  endif()

  file(MAKE_DIRECTORY "${KRKR2_GENERATED_DIR}/krkr2")
  if(ANDROID)
    if(ANDROID_PLATFORM MATCHES "^android-([0-9]+)$")
      set(CMAKE_SYSTEM_VERSION "${CMAKE_MATCH_1}")
    endif()

    set(_android_ndk_root "")
    if(CMAKE_ANDROID_NDK)
      set(_android_ndk_root "${CMAKE_ANDROID_NDK}")
    elseif(ANDROID_NDK)
      set(_android_ndk_root "${ANDROID_NDK}")
    endif()
    if(_android_ndk_root)
      file(STRINGS "${_android_ndk_root}/source.properties" _android_ndk_revision REGEX "^Pkg\\.Revision[ \t]*=" LIMIT_COUNT 1)
      if(_android_ndk_revision MATCHES "^Pkg\\.Revision[ \t]*=[ \t]*([0-9]+(\\.[0-9]+)*)")
        set(CMAKE_ANDROID_NDK_VERSION "${CMAKE_MATCH_1}")
      endif()
    endif()
  endif()

  configure_file("${_template}" "${KRKR2_GENERATED_DIR}/krkr2/BuildInfo.hpp" @ONLY)

  set(_git_tool "git")
  find_package(Git QUIET)
  if(GIT_FOUND)
    set(_git_tool "${GIT_EXECUTABLE}")
  endif()

  execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${_script}"
      --output-dir "${KRKR2_GENERATED_DIR}"
      --source-dir "${CMAKE_SOURCE_DIR}"
      --git "${_git_tool}"
    RESULT_VARIABLE _generate_result
    OUTPUT_QUIET
    ERROR_VARIABLE _generate_error
  )
  if(NOT _generate_result EQUAL 0)
    message(FATAL_ERROR "Failed to generate build metadata: ${_generate_error}")
  endif()

  add_custom_target(krkr2_build_info_refresh
    COMMAND "${Python3_EXECUTABLE}" "${_script}"
      --output-dir "${KRKR2_GENERATED_DIR}"
      --source-dir "${CMAKE_SOURCE_DIR}"
      --git "${_git_tool}"
    BYPRODUCTS "${KRKR2_GENERATED_DIR}/krkr2/BuildInfoGit.hpp"
    COMMENT "Refreshing krkr2 build metadata"
    VERBATIM
  )

  if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.19)
    cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL krkr2_attach_build_info_targets)
  else()
    krkr2_attach_build_info_targets()
  endif()
endfunction()
