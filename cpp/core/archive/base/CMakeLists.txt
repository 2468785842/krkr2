cmake_minimum_required(VERSION 3.19)
project(core_storage_archive LANGUAGES CXX)

set(ARCHIVE_BASE_PATH ${CMAKE_CURRENT_LIST_DIR})

set(CORE_STORAGE_ARCHIVE_SOURCES
    ${ARCHIVE_BASE_PATH}/ArchiveBase.cpp
    ${ARCHIVE_BASE_PATH}/ArchiveRegistry.cpp
    ${ARCHIVE_BASE_PATH}/ArchiveFilename.cpp
    ${ARCHIVE_BASE_PATH}/ArchiveStream.cpp
    ${ARCHIVE_BASE_PATH}/ArchiveHandleCache.cpp
    ${ARCHIVE_BASE_PATH}/StorageGlobals.cpp
    ${ARCHIVE_BASE_PATH}/MemoryStream.cpp
)

add_library(${PROJECT_NAME} STATIC ${CORE_STORAGE_ARCHIVE_SOURCES})
target_include_directories(${PROJECT_NAME} PUBLIC
    ${ARCHIVE_BASE_PATH}
    ${KRKR2_CORE_API_INCLUDE_DIRS}
)
target_link_libraries(${PROJECT_NAME} PUBLIC tjs2 core_io core_msg)
