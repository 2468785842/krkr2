add_library(core_settings STATIC
    Settings.cpp
)
target_compile_features(core_settings PUBLIC cxx_std_17)
target_include_directories(core_settings PUBLIC ${CMAKE_CURRENT_LIST_DIR}/..)
