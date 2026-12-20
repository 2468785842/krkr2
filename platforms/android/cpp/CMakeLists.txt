find_package(SDL3 3.4.8 EXACT CONFIG REQUIRED)
target_link_libraries(krkr2 PUBLIC SDL3::SDL3 core_host_services core_settings core_input)
target_include_directories(krkr2 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

add_library(krkr2_settings SHARED Settings.cpp Diagnostics.cpp)
target_link_libraries(krkr2_settings PRIVATE core_launch core_settings core_input core_log)
target_include_directories(krkr2_settings PRIVATE ${CMAKE_BINARY_DIR}/generated)

# Keep the launcher probe independent of the SDL game process.
find_package(Boost COMPONENTS locale REQUIRED NO_MODULE)
find_package(ZLIB REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_path(PICOSHA2_INCLUDE_DIR picosha2.h REQUIRED)
target_sources(krkr2_settings PRIVATE
    ${CMAKE_SOURCE_DIR}/cpp/core/host/launch/GameProbe.cpp
    ${CMAKE_SOURCE_DIR}/cpp/core/host/launch/ProbeTitle.cpp
    ${CMAKE_SOURCE_DIR}/cpp/core/storage/text/TextEncoding.cpp)
target_include_directories(krkr2_settings PRIVATE ${PICOSHA2_INCLUDE_DIR})
target_link_libraries(krkr2_settings PRIVATE Boost::locale ZLIB::ZLIB nlohmann_json::nlohmann_json)
