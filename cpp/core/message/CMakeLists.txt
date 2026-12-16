cmake_minimum_required(VERSION 3.19)
project(core_msg LANGUAGES CXX)

set(MSG_PATH ${CMAKE_CURRENT_LIST_DIR})
set(GEN_CODE_BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/gen)

file(MAKE_DIRECTORY ${GEN_CODE_BINARY_DIR})

#===============================================================#
#================== generate message headers ===================#
#===============================================================#
find_package(Python3 REQUIRED)
find_package(fmt CONFIG REQUIRED)

set(TVP_MESSAGES_DECL_H ${GEN_CODE_BINARY_DIR}/TVPMessages.decl.h)
set(TVP_MESSAGES_I18N_INC ${GEN_CODE_BINARY_DIR}/TVPMessages.i18n.inc)
file(GLOB TVP_MESSAGES_LOCALES CONFIGURE_DEPENDS
    ${MSG_PATH}/script/locales/*.json)

add_custom_command(
    OUTPUT ${TVP_MESSAGES_DECL_H} ${TVP_MESSAGES_I18N_INC}
    COMMAND ${Python3_EXECUTABLE}
        ${MSG_PATH}/script/create_messages.py
        --decl ${TVP_MESSAGES_DECL_H}
        --i18n ${TVP_MESSAGES_I18N_INC}
    WORKING_DIRECTORY ${MSG_PATH}/script
    DEPENDS
        ${MSG_PATH}/script/catalog.json
        ${MSG_PATH}/script/create_messages.py
        ${TVP_MESSAGES_LOCALES}
    COMMENT "Generate TVPMessages.decl.h and TVPMessages.i18n.inc"

    VERBATIM
)

add_custom_target(GENERATE_MSG_FILES
    DEPENDS ${TVP_MESSAGES_DECL_H} ${TVP_MESSAGES_I18N_INC})

set(CORE_MSG_SOURCE_FILES
    ${MSG_PATH}/impl/MessageRegistry.cpp
    ${MSG_PATH}/impl/MsgI18n.cpp
    ${MSG_PATH}/impl/Error.cpp
    ${MSG_PATH}/impl/About.cpp
    ${MSG_PATH}/impl/Version.cpp
)

add_library(${PROJECT_NAME} STATIC ${CORE_MSG_SOURCE_FILES})
add_dependencies(${PROJECT_NAME} GENERATE_MSG_FILES)

target_include_directories(${PROJECT_NAME} PUBLIC
    ${MSG_PATH}
    $<BUILD_INTERFACE:${GEN_CODE_BINARY_DIR}>
)

target_link_libraries(${PROJECT_NAME} PUBLIC tjs2 fmt::fmt)
