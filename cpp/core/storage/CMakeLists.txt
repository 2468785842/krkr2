cmake_minimum_required(VERSION 3.19)
project(core_storage LANGUAGES CXX)

set(STORAGE_PATH ${CMAKE_CURRENT_LIST_DIR})
set(CORE_ROOT ${CMAKE_SOURCE_DIR}/cpp/core)
set(UTILS_PATH ${CMAKE_SOURCE_DIR}/cpp/core/utils)

set(STORAGE_PUBLIC_INCLUDES
    ${STORAGE_PATH}
    ${STORAGE_PATH}/impl
    ${STORAGE_PATH}/text
    ${KRKR2_CORE_API_INCLUDE_DIRS}
)

# 工具和归档测试只需要共享归档基础层（archive/base），不配置完整存储介质。
if(NOT KRKR2_BUILD_APP AND (NOT ENABLE_TESTS OR NOT KRKR2_TEST_SCOPE STREQUAL "full"))
    return()
endif()

# 完整存储：StorageIntf/存储实现、文本流、本地/环境文件后端、归档初始化。
set(CORE_STORAGE_SOURCE_FILES
    ${STORAGE_PATH}/StorageIntf.cpp
    ${STORAGE_PATH}/UtilStreams.cpp
    ${STORAGE_PATH}/impl/CreateStream.cpp
    ${STORAGE_PATH}/impl/FileMedia.cpp
    ${STORAGE_PATH}/impl/StorageImpl.cpp
    ${STORAGE_PATH}/text/BinaryStream.cpp
    ${STORAGE_PATH}/text/CharacterSet.cpp
    ${STORAGE_PATH}/text/TextEncoding.cpp
    ${STORAGE_PATH}/text/TextStream.cpp
    ${CORE_ROOT}/io/local/LocalFileBackend.cpp
    ${CORE_ROOT}/io/local/FileBackendInit.cpp
    ${CORE_ROOT}/io/packaged/EnvironFileBackendInit.cpp
    ${CORE_ROOT}/archive/base/EngineArchiveInit.cpp
    ${CORE_ROOT}/host/platform/FileSelector.cpp
)

add_library(${PROJECT_NAME} STATIC ${CORE_STORAGE_SOURCE_FILES})
target_include_directories(${PROJECT_NAME} PUBLIC ${STORAGE_PUBLIC_INCLUDES})
target_include_directories(${PROJECT_NAME} PRIVATE
    ${UTILS_PATH}
    ${UTILS_PATH}/impl
    ${CORE_ROOT}/host/app
    ${CORE_ROOT}/host/platform
    ${CORE_ROOT}/system
    ${CORE_ROOT}/archive/xp3
    ${CORE_ROOT}/io/local
    ${CORE_ROOT}/io/packaged
)
# 完整存储清理 XP3 段缓存；EngineArchiveInit 注册 ZIP/7Z/TAR/XP3 creator。
# 归档库仅依赖 core_storage_archive，不反向依赖 core_storage，无目标环。
target_link_libraries(${PROJECT_NAME} PUBLIC core_storage_archive
    PRIVATE archive_xp3 archive_zip archive_7z archive_tar)

find_package(unrar CONFIG REQUIRED)
find_package(LibArchive REQUIRED)
# The libarchive overlay owns its XML/compression dependencies.
target_link_libraries(${PROJECT_NAME} PRIVATE unrar::unrar LibArchive::LibArchive)

find_package(ZLIB REQUIRED)
find_package(Boost COMPONENTS locale REQUIRED NO_MODULE)
target_link_libraries(${PROJECT_NAME} PRIVATE ZLIB::ZLIB Boost::locale)

# 兼容旧目标名
add_library(core_storage_engine ALIAS ${PROJECT_NAME})
