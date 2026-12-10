add_library(core_host_services STATIC
    LocalHostServices.cpp
    WritableStorage.cpp
)
target_include_directories(core_host_services PUBLIC ${CMAKE_CURRENT_LIST_DIR}/..)
target_link_libraries(core_host_services PUBLIC core_host_assets)
