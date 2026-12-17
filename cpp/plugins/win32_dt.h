//
// Created by lidong on 2025/1/5.
// more info:
// https://learn.microsoft.com/en-us/windows/win32/winprog/windows-data-types
//

#pragma once

#include "TVPPlatform.h"
#if !defined(TVP_PLATFORM_WINDOWS)
typedef void *PVOID;
typedef PVOID HANDLE;
typedef HANDLE HMENU;
typedef HANDLE HWND;
typedef HANDLE HICON;
typedef HANDLE HDC;
typedef HANDLE HBITMAP;
typedef HANDLE HGLOBAL;

// typedef unsigned long DWORD;

typedef unsigned short WORD;
typedef unsigned int UINT;
// typedef uintptr_t ULONG_PTR;
#else
#include <BaseTsd.h>
#endif
