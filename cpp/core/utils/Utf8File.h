#pragma once

#include "TVPPlatform.h"

#include <cstdio>
#include <filesystem>
#include <system_error>

// 路径参数一律为 UTF-8。Windows 上 CRT 的 fopen/remove 按 ANSI 代码页解释，
// 非 ASCII 安装目录会静默失败，所以这里统一转宽字符走 W API；其他平台 CRT
// 本身就按字节处理 UTF-8 路径。
inline FILE *TVPOpenUtf8File(const char *utf8Path, const char *mode) {
    if(!utf8Path || !mode)
        return nullptr;
#if defined(TVP_PLATFORM_WINDOWS)
    const auto widePath = std::filesystem::u8path(utf8Path).wstring();
    std::wstring wideMode;
    for(const char *p = mode; *p; ++p)
        wideMode.push_back(static_cast<wchar_t>(*p));
    return ::_wfopen(widePath.c_str(), wideMode.c_str());
#else
    return std::fopen(utf8Path, mode);
#endif
}

// 删除文件或空目录，成功返回 true；路径不存在也算失败，保持 CRT
// remove()/unlink() 的旧契约。POSIX 的 unlink() 不接受目录，这里统一用
// filesystem::remove 让两种用途语义一致。
inline bool TVPRemoveUtf8Path(const char *utf8Path) {
    if(!utf8Path)
        return false;
    std::error_code ec;
#if defined(TVP_PLATFORM_WINDOWS)
    const bool removed =
        std::filesystem::remove(std::filesystem::u8path(utf8Path), ec);
#else
    const bool removed =
        std::filesystem::remove(std::filesystem::path(utf8Path), ec);
#endif
    return removed && !ec;
}
