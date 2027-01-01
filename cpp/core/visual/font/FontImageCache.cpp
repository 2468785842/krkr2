#include "FontImageCache.h"
#include "TVPPlatform.h"

#if defined(TVP_PLATFORM_WINDOWS)
#include <io.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#endif

std::string MakeLocalFontImageCacheKey(const std::string &storagePath,
                                       const std::string &nativePath,
                                       std::uint64_t generation, int fd) {
    if(fd < 0)
        return {};
    auto key = MakeFontImageCacheKey(storagePath, nativePath, generation);
    auto append = [&](auto value) {
        key += ':';
        key += std::to_string(value);
    };

    // 文件身份可以区分同路径换文件，大小与高精度时间覆盖原地改写。
#if defined(TVP_PLATFORM_WINDOWS)
    const auto handle = reinterpret_cast<HANDLE>(_get_osfhandle(fd));
    BY_HANDLE_FILE_INFORMATION info{};
    if(handle == INVALID_HANDLE_VALUE ||
       !GetFileInformationByHandle(handle, &info))
        return {};
    append(info.dwVolumeSerialNumber);
    append(info.nFileIndexHigh);
    append(info.nFileIndexLow);
    append(info.nFileSizeHigh);
    append(info.nFileSizeLow);
    append(info.ftLastWriteTime.dwHighDateTime);
    append(info.ftLastWriteTime.dwLowDateTime);
#else
    struct stat info{};
    if(fstat(fd, &info) != 0 || !S_ISREG(info.st_mode))
        return {};
    append(info.st_dev);
    append(info.st_ino);
    append(info.st_size);
#if defined(TVP_PLATFORM_MACOS) || defined(TVP_PLATFORM_IOS)
    const auto modified = info.st_mtimespec;
    const auto changed = info.st_ctimespec;
#else
    const auto modified = info.st_mtim;
    const auto changed = info.st_ctim;
#endif
    append(modified.tv_sec);
    append(modified.tv_nsec);
    append(changed.tv_sec);
    append(changed.tv_nsec);
#endif
    return key;
}
