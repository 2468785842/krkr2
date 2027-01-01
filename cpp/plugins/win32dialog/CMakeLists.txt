cmake_minimum_required(VERSION 3.19)
project(win32dialog)

add_library(${PROJECT_NAME} STATIC)

target_sources(${PROJECT_NAME} PRIVATE
    main.cpp
    Win32DialogBackendCommon.cpp
)

if(APPLE)
    target_sources(${PROJECT_NAME} PRIVATE Win32DialogBackend_macos.mm)
    target_compile_options(${PROJECT_NAME} PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
    find_library(KRKR2_WIN32DIALOG_COCOA_FRAMEWORK Cocoa REQUIRED)
    target_link_libraries(${PROJECT_NAME} PRIVATE ${KRKR2_WIN32DIALOG_COCOA_FRAMEWORK})
else()
    target_sources(${PROJECT_NAME} PRIVATE Win32DialogBackend_stub.cpp)
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE krkr2plugin_api)
