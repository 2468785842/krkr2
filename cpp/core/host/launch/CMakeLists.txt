find_package(argparse CONFIG REQUIRED)
find_package(ZLIB REQUIRED)

add_library(core_launch STATIC
    LaunchTarget.cpp
    cli/ArgumentSplit.cpp
    cli/LaunchParser.cpp
    cli/SettingsArguments.cpp
)
target_compile_features(core_launch PUBLIC cxx_std_17)
target_include_directories(core_launch PUBLIC ${CMAKE_CURRENT_LIST_DIR}/..)
target_include_directories(core_launch PUBLIC ${CMAKE_CURRENT_LIST_DIR}/../../common)
target_link_libraries(core_launch PUBLIC core_settings)
target_link_libraries(core_launch PRIVATE argparse::argparse ZLIB::ZLIB)
