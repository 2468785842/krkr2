#pragma once

//---------------------------------------------------------------------------
// 平台宏
//
// 项目内所有平台检测统一使用这里定义的 TVP_PLATFORM_* 宏，不再直接判断
// 编译器预定义宏（_WIN32/__ANDROID__/__APPLE__/__linux__ 等）。
//---------------------------------------------------------------------------
#if defined(__APPLE__)
#include <TargetConditionals.h>
#if defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE
#define TVP_PLATFORM_IOS 1
#else
#define TVP_PLATFORM_MACOS 1
#endif
#endif

#if defined(__ANDROID__)
#define TVP_PLATFORM_ANDROID 1
#elif defined(__linux__)
#define TVP_PLATFORM_LINUX 1
#endif

#if defined(_WIN32)
#define TVP_PLATFORM_WINDOWS 1
#endif

#if defined(__FreeBSD__)
#define TVP_PLATFORM_BSD 1
#endif

#if !defined(TVP_PLATFORM_WINDOWS)
#define TVP_PLATFORM_POSIX 1
#endif

#if defined(TVP_PLATFORM_IOS) || defined(TVP_PLATFORM_ANDROID)
#define TVP_PLATFORM_MOBILE 1
#endif
