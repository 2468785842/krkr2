cmake_minimum_required(VERSION 3.19)
project(win32dialog)

add_library(${PROJECT_NAME} STATIC)

target_sources(${PROJECT_NAME} PRIVATE
    main.cpp
    Win32DialogBackendCommon.cpp
)

if(WIN32)
    target_sources(${PROJECT_NAME} PRIVATE Win32DialogBackend_windows.cpp)
    target_link_libraries(${PROJECT_NAME} PRIVATE user32 gdi32 comctl32)
elseif(ANDROID)
    target_sources(${PROJECT_NAME} PRIVATE Win32DialogBackend_android.cpp)
    target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_SOURCE_DIR}/platforms/android/cpp)
    find_package(SDL3 3.4 CONFIG REQUIRED)
    target_link_libraries(${PROJECT_NAME} PRIVATE SDL3::SDL3 core_input)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(${PROJECT_NAME} PRIVATE Win32DialogBackend_linux.cpp)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(WIN32DIALOG_GTK REQUIRED IMPORTED_TARGET gtk+-3.0)
    target_link_libraries(${PROJECT_NAME} PRIVATE PkgConfig::WIN32DIALOG_GTK)
elseif(APPLE)
    target_sources(${PROJECT_NAME} PRIVATE Win32DialogBackend_macos.mm)
    target_compile_options(${PROJECT_NAME} PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
    find_library(KRKR2_WIN32DIALOG_COCOA_FRAMEWORK Cocoa REQUIRED)
    target_link_libraries(${PROJECT_NAME} PRIVATE ${KRKR2_WIN32DIALOG_COCOA_FRAMEWORK})
else()
    target_sources(${PROJECT_NAME} PRIVATE Win32DialogBackend_stub.cpp)
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE krkr2plugin_api)
