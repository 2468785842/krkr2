find_package(nlohmann_json CONFIG REQUIRED)

add_library(core_locale STATIC
    LocaleConfigManager.cpp
    LocaleFormat.cpp
)
target_include_directories(core_locale PUBLIC ${CMAKE_CURRENT_LIST_DIR}/..)
target_link_libraries(core_locale PUBLIC core_settings)
target_link_libraries(core_locale PRIVATE
    core_host_assets
    nlohmann_json::nlohmann_json
)
