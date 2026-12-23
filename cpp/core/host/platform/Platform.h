#pragma once

#include "TVPPlatform.h"
#include "HostDecls.h"
#include "tjsCommHead.h"
#include <string>
#include <vector>

struct TVPMemoryInfo { // all in kB
    unsigned long MemTotal;
    unsigned long MemFree;
    unsigned long SwapTotal;
    unsigned long SwapFree;
    unsigned long VirtualTotal;
    unsigned long VirtualUsed;
};

void TVPGetMemoryInfo(TVPMemoryInfo &m);
tjs_int TVPGetSystemFreeMemory(); // in MB
tjs_int TVPGetSelfUsedMemory(); // in MB
// 进程驻留内存（RSS）字节数；失败返回 0。供渲染观测记录，不参与业务逻辑。
unsigned long long TVPGetSelfUsedMemoryBytes();

std::vector<std::string> TVPGetDriverPath();
std::vector<std::string> TVPGetAppStoragePath();
std::string TVPGetCurrentLanguage();

#if defined(TVP_PLATFORM_ANDROID)
// Android asset and storage roots; defined in Platform_android.cpp and used by
// the font enumeration in visual/FontImpl.cpp.
ttstr Android_GetInternalStoragePath();
std::vector<ttstr> Android_GetExternalStoragePath();
#endif
bool TVPCheckStartupPath(const std::string &path);
std::string TVPGetPackageVersionString();
void TVPExitApplication(int code);
void TVPCheckMemory();
bool TVPDeleteFile(const std::string &filename);
bool TVPRenameFile(const std::string &from, const std::string &to);
bool TVPCopyFile(const std::string &from, const std::string &to);

void TVPRelinquishCPU();
void TVPPrintLog(const char *str);

// 宏定义冲突 sys/stat.h
#ifdef st_atime
#undef st_atime
#endif
#ifdef st_mtime
#undef st_mtime
#endif
#ifdef st_ctime
#undef st_ctime
#endif

struct tTVP_stat {
    uint16_t st_mode;
    uint64_t st_size;
    uint64_t st_atime;
    uint64_t st_mtime;
    uint64_t st_ctime;
};

bool TVP_stat(const tjs_char *name, tTVP_stat &s);
bool TVP_stat(const char *name, tTVP_stat &s);
bool TVP_utime(const char *name, time_t modtime);

void TVPSendToOtherApp(const std::string &filename);

void TVPControlAdDialog(int adType, int arg1, int arg2);
void TVPProcessInputEvents();
void TVPForceSwapBuffer();
tjs_uint32 TVPGetRoughTickCount32();