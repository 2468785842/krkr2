#include "TVPPlatform.h"
#include "FontImpl.h"
#include <ft2build.h>
#include FT_TRUETYPE_IDS_H
#include FT_SFNT_NAMES_H
#include FT_FREETYPE_H
#include "StorageIntf.h"
#include "DebugIntf.h"
#include "MsgIntf.h"
#include <map>
#include <atomic>
#include <mutex>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include "Application.h"
#include "Platform.h"
#include "TVPLog.h"
#include "settings/Settings.h"
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#include "StorageImpl.h"
#include "BinaryStream.h"
#include "FontSystem.h"
#include "StringUtil.h"
#include "SystemFonts.h"

tTJSHashTable<ttstr, TVPFontNamePathInfo, tTVPttstrHash> TVPFontNames;
static std::mutex TVPFontNameMappingMutex;
static std::atomic<TVPFontMappingGeneration> TVPFontMappingGenerationCounter{
    0
};
static ttstr TVPResolvedDefaultFontName;

TVPFontMappingGeneration TVPGetFontMappingGeneration() {
    return TVPFontMappingGenerationCounter.load(std::memory_order_acquire);
}

static void TVPAddFontNameMapping(const ttstr &fontname,
                                  const TVPFontNamePathInfo &info) {
    std::lock_guard<std::mutex> lock(TVPFontNameMappingMutex);
    TVPFontNames.Add(fontname, info);
    TVPFontMappingGenerationCounter.fetch_add(1, std::memory_order_release);
}
const ttstr &TVPGetDefaultFontName() { return TVPResolvedDefaultFontName; }
void TVPGetAllFontList(std::vector<ttstr> &list) {
    std::lock_guard<std::mutex> lock(TVPFontNameMappingMutex);
    auto itend = TVPFontNames.GetLast();
    for(auto it = TVPFontNames.GetFirst(); it != itend; ++it) {
        list.push_back(it.GetKey());
    }
}

//---------------------------------------------------------------------------
// 字体系统就绪化。`TVPInializeFontRasterizers()` 定义在
// impl/LayerBitmapImpl.cpp，
// 没有头文件声明（只有那一个文件在用），这里按外部链接引用。
extern void TVPInializeFontRasterizers();

FontSystem *TVPEnsureFontSystemInitialized() {
    if(!TVPFontSystem) {
        // 首次就绪：创建 FreeType 光栅器 + FontSystem。两者构造都不需要位图，
        // 也不需要字形已枚举（默认 face 名由 ConstructDefaultFont 读全局串）。
        TVPInializeFontRasterizers();
        // 这条在"脚本在启动流程完成前就跑起来"的异常时序下才会出现；
        // 正常启动由 TVPInitFontNames() 末尾保证非空，所以这里只记诊断。
        if(!TVPFontSystem)
            G_CoreLog.critical(
                "font system is not initialized; `new Font()` would crash. "
                "The engine must run TVPInitFontNames() during startup.");
    }
    return TVPFontSystem;
}

static FT_Library TVPFontLibrary;

const FT_Library TVPGetFontLibrary() {

    if(!TVPFontLibrary) {
        FT_Error error = FT_Init_FreeType(&TVPFontLibrary);
        if(error)
            TVPThrowExceptionMessage(
                (ttstr(TJS_W("Initialize FreeType failed, error = ")) +
                 TJSIntegerToString((tjs_int)error))
                    .c_str());
        TVPInitFontNames();
    }
    return TVPFontLibrary;
}

void TVPReleaseFontLibrary() {
    if(TVPFontLibrary) {
        FT_Done_FreeType(TVPFontLibrary);
    }
}
//---------------------------------------------------------------------------
static int TVPInternalEnumFonts(const FT_Byte *pBuf, int buflen,
                                const ttstr &FontPath,
                                const std::string &NativePath = {}) {
    unsigned int faceCount = 0;
    FT_Face fontface;
    FT_Error error =
        FT_New_Memory_Face(TVPGetFontLibrary(), pBuf, buflen, 0, &fontface);
    if(error) {
        TVPAddLog(ttstr(TJS_W("Load Font \"") + FontPath + "\" failed (" +
                        TJSIntegerToString((int)error) + ")"));
        return faceCount;
    }
    int nFaceNum = fontface->num_faces;
    for(int i = 0; i < nFaceNum; ++i) {
        if(i > 0) {
            if(FT_New_Memory_Face(TVPGetFontLibrary(), pBuf, buflen, i,
                                  &fontface)) {
                continue;
            }
        }
        if(FT_IS_SCALABLE(fontface)) {
            FT_UInt namecount = FT_Get_Sfnt_Name_Count(fontface);
            int addCount = 0;
            for(FT_UInt j = 0; j < namecount; ++j) {
                FT_SfntName name;
                if(FT_Get_Sfnt_Name(fontface, j, &name)) {
                    continue;
                }
                if(name.name_id != TT_NAME_ID_FONT_FAMILY) {
                    continue;
                }
                if(name.platform_id != TT_PLATFORM_MICROSOFT) {
                    continue;
                }
                switch(name.language_id) { // for CJK names
                    case TT_MS_LANGID_JAPANESE_JAPAN:
                    case TT_MS_LANGID_CHINESE_GENERAL:
                    case TT_MS_LANGID_CHINESE_TAIWAN:
                    case TT_MS_LANGID_CHINESE_PRC:
                    case TT_MS_LANGID_CHINESE_HONG_KONG:
                    case TT_MS_LANGID_CHINESE_SINGAPORE:
                    case TT_MS_LANGID_KOREAN_EXTENDED_WANSUNG_KOREA:
                    case TT_MS_LANGID_KOREAN_JOHAB_KOREA:
                        break;
                    default:
                        continue;
                }
                ttstr fontname;
                if(name.encoding_id == TT_MS_ID_UNICODE_CS) {
                    std::vector<tjs_char> tmp;
                    int namelen = name.string_len / 2;
                    tmp.resize(namelen + 1);
                    for(int k = 0; k < namelen; ++k) {
                        tmp[k] = (name.string[k * 2] << 8) |
                            (name.string[k * 2 + 1]);
                    }
                    fontname = &tmp.front();
                } else {
                    continue;
                }
                TVPFontNamePathInfo info;
                info.Path = FontPath;
                info.NativePath = NativePath;
                TVPAddFontNameMapping(fontname, info);
                addCount = 1;
            }
            /*if (!addCount)*/ {
                ttstr fontname((tjs_nchar *)fontface->family_name);
                TVPFontNamePathInfo info;
                info.Path = FontPath;
                info.NativePath = NativePath;
                TVPAddFontNameMapping(fontname, info);
            }
            ++faceCount;
        }

        FT_Done_Face(fontface);
    }
    return faceCount;
}

/**
 *  only support little word!!!
 * @param FontPath font path str
 * @return load failed return 0, otherwise > 0
 */
int TVPEnumFontsProc(const ttstr &FontPath) {
    if(!TVPIsExistentStorageNoSearch(FontPath)) {
        return 0;
    }

    tTJSBinaryStream *Stream = TVPCreateStream(FontPath, TJS_BS_READ);
    if(!Stream) {
        return 0;
    }
    int bufflen = Stream->GetSize();
    std::vector<FT_Byte> buf;
    buf.resize(bufflen);
    Stream->ReadBuffer(&buf.front(), bufflen);
    delete Stream;
    return TVPInternalEnumFonts(&buf.front(), bufflen, FontPath);
}

// 系统字体由平台 API 返回原生绝对路径，大小写以文件系统实际文件为准。
// 这里直接用原生文件流读取，不经过 TVP 存储层的小写归一化与查找。
static int TVPEnumSystemFontFile(const std::string &path) {
    std::ifstream input(std::filesystem::u8path(path),
                        std::ios::binary | std::ios::ate);
    if(!input)
        return 0;
    const auto length = input.tellg();
    if(length <= 0 ||
       static_cast<std::uintmax_t>(length) >
           static_cast<std::uintmax_t>(std::numeric_limits<int>::max()))
        return 0;
    std::vector<FT_Byte> buf(static_cast<std::size_t>(length));
    input.seekg(0);
    if(!input.read(reinterpret_cast<char *>(buf.data()),
                   static_cast<std::streamsize>(buf.size())))
        return 0;
    ttstr fontPath;
    if(!TVPEncodeUTF8ToUTF16(fontPath, path))
        return 0;
    return TVPInternalEnumFonts(buf.data(), static_cast<int>(buf.size()),
                                fontPath, path);
}

#if defined(TVP_PLATFORM_WINDOWS)
//---------------------------------------------------------------------------
//! WIN32 系统字体候选，**顺序即优先级**：微软雅黑优先、黑体兜底。
//!
//! 雅黑在 Windows 上有两种包装：老的 `msyh.ttf` 与现行的 `msyh.ttc`
//! （TrueType Collection，内含 "Microsoft YaHei" 与 "Microsoft YaHei UI"
//! 等面）。 只试 `.ttf` 时绝大多数装机都摸不到雅黑（本机 Fonts 目录里只有
//! `msyh.ttc` / `msyhbd.ttc` / `msyhl.ttc`，没有 `msyh.ttf`），于是非 SimHei 的
//! 字体请求全部落到黑体——这是文本保真度限制，不是配置问题。
//! 粗体/细体（`msyhbd` / `msyhl`）不列：字重交给 FreeType 按 face 选择。
const std::vector<ttstr> &TVPGetWin32FontCandidates() {
    static const std::vector<ttstr> candidates = {
        TJS_W("file://./c/Windows/Fonts/msyh.ttf"), // 旧包装，先试（若有）
        TJS_W("file://./c/Windows/Fonts/msyh.ttc"), // 现行包装
        TJS_W("file://./c/Windows/Fonts/simhei.ttf"), // 黑体兜底
    };
    return candidates;
}

//! 依次尝试候选，返回第一个**真的枚举出字体**的候选；都不行返回 nullptr。
//! `enumerate` 可注入（单测用假实现），空指针表示用真正的 `TVPEnumFontsProc`。
//! 语义与改动前的 `if(enum(msyh.ttf)) break; if(enum(simhei.ttf)) break;`
//! 等价： 顺序即优先级，第一个成功者胜出，后面的候选不再尝试。
const ttstr *TVPFindFirstWin32Font(const std::vector<ttstr> &candidates,
                                   int (*enumerate)(const ttstr &)) {
    int (*const tryOne)(const ttstr &) =
        enumerate ? enumerate : &TVPEnumFontsProc;
    for(const ttstr &path : candidates) {
        if(tryOne(path) > 0)
            return &path;
    }
    return nullptr;
}
#endif

static TVPFontNamePathInfo *TVPFindFontInTable(const ttstr &fontname) {
    TVPFontNamePathInfo *info = nullptr;
    if(!fontname.IsEmpty() && fontname[0] == TJS_W('@')) { // vertical version
        info = TVPFontNames.Find(fontname.c_str() + 1);
    }
    if(!info) {
        info = TVPFontNames.Find(fontname);
    }
    return info;
}

static bool TVPResolveFontCacheIdentity(const ttstr &fontname,
                                        TVPFontCacheIdentity &identity) {
    // 初始化会枚举字体并回调 TVPAddFontNameMapping()（需要同一把锁），
    // 必须在加锁前完成，否则首次解析字体会自死锁。
    TVPInitFontNames();
    std::lock_guard<std::mutex> lock(TVPFontNameMappingMutex);
    TVPFontNamePathInfo *info = TVPFindFontInTable(fontname);
    if(!info)
        info = TVPFontNames.Find(TVPResolvedDefaultFontName);
    if(!info)
        return false;
    identity.Path = info->Path;
    identity.NativePath = info->NativePath;
    identity.Generation = TVPGetFontMappingGeneration();
    return true;
}

static tTJSBinaryStream *
TVPCreateFontStreamFromIdentity(const TVPFontCacheIdentity &identity) {
    if(!identity.NativePath.empty()) {
        ttstr nativePath;
        if(!TVPEncodeUTF8ToUTF16(nativePath, identity.NativePath))
            return nullptr;
        return new tTVPLocalFileStream(nativePath, nativePath, TJS_BS_READ);
    }
    return TVPCreateBinaryStreamForRead(identity.Path, TJS_W(""));
}

tTJSBinaryStream *TVPCreateFontStream(const ttstr &fontname) {
    TVPFontCacheIdentity identity;
    if(!TVPResolveFontCacheIdentity(fontname, identity))
        return nullptr;
    return TVPCreateFontStreamFromIdentity(identity);
}

tTJSBinaryStream *TVPCreateFontStream(const ttstr &fontname,
                                      TVPFontCacheIdentity &identity) {
    if(!TVPResolveFontCacheIdentity(fontname, identity))
        return nullptr;
    return TVPCreateFontStreamFromIdentity(identity);
}

//---------------------------------------------------------------------------
void TVPInitFontNames() {
    static bool TVPFontNamesInit = false;
    // enumlate all fonts
    if(TVPFontNamesInit)
        return;
    TVPFontNamesInit = true;
#if defined(TVP_PLATFORM_ANDROID)
    std::vector<ttstr> pathlist = Android_GetExternalStoragePath();
#endif
    do {
        ttstr userFont =
            ttstr(krkr::settings::RequireSettings()->font.defaultFont);
        if(!userFont.IsEmpty() && TVPEnumFontsProc(userFont))
            break;

        if(TVPEnumFontsProc(TVPGetAppPath() + "default.ttf"))
            break;
        if(TVPEnumFontsProc(TVPGetAppPath() + "default.ttc"))
            break;
        if(TVPEnumFontsProc(TVPGetAppPath() + "default.otf"))
            break;
        if(TVPEnumFontsProc(TVPGetAppPath() + "default.otc"))
            break;
#if defined(TVP_PLATFORM_ANDROID)
        int fontCount = 0;
        for(const ttstr &path : pathlist) {
            fontCount += TVPEnumFontsProc(path + "/default.ttf");
            if(fontCount)
                break;
        }
        if(fontCount)
            break;

        if(TVPEnumFontsProc(Android_GetInternalStoragePath() + "/default.ttf"))
            break;
#elif defined(TVP_PLATFORM_WINDOWS)
        // 候选顺序：雅黑（.ttf 旧包装 / .ttc 现行包装）→ 黑体兜底。
        // 只试第一个"真的枚举出字体"的候选，与改动前 break 的语义一致。
        if(TVPFindFirstWin32Font(TVPGetWin32FontCandidates(), nullptr))
            break;
#endif

#if !defined(TVP_PLATFORM_WINDOWS)
        // 没有随包字体：使用平台系统字体（macOS CoreText / Linux fontconfig /
        // Android /system/fonts 候选）。
        bool found = false;
        for(const std::string &path : TVPGetSystemFontFiles()) {
            if(TVPEnumSystemFontFile(path) > 0) {
                found = true;
                break;
            }
        }
        if(found)
            break;
#endif
    } while(false);
    {
        std::lock_guard<std::mutex> lock(TVPFontNameMappingMutex);
        if(TVPFontNames.GetCount() > 0) {
            // set default fontface name
            TVPResolvedDefaultFontName = TVPFontNames.GetLast().GetKey();
        }
    }

    // check exePath + "/fonts/*.ttf"
    {
        std::vector<ttstr> list;
        auto lister = [&](const ttstr &name, tTVPLocalFileInfo *s) {
            if(s->Mode & (S_IFREG | S_IFDIR)) {
                list.emplace_back(name);
            }
        };
#if defined(TVP_PLATFORM_ANDROID)
        TVPGetLocalFileListAt(Android_GetInternalStoragePath() + "/fonts",
                              lister);
        for(const ttstr &path : pathlist) {
            TVPGetLocalFileListAt(path + "/fonts", lister);
        }
#endif
        TVPGetLocalFileListAt(TVPGetAppPath() + "/fonts", lister);
        auto itend = list.end();
        for(auto it = list.begin(); it != itend; ++it) {
            TVPEnumFontsProc(*it);
        }
    }

    if(TVPResolvedDefaultFontName.IsEmpty()) {
        G_CoreLog.error(
            "No usable font found; pass --default-font or install a system "
            "font");
        TVPShowSimpleMessageBox(
            ("Could not find any usable font.\nPlease specify --default-font "
             "or install a system font."),
            "Exception Occured");
    }

    // 字体系统（FontSystem + 光栅器）在这一步就绪：以前它只在第一次创建
    // Window/Layer（`tTVPNativeBaseBitmap` 构造）时才被拉起，于是**没有 Window
    // 的 脚本里 `new Font()`**
    // 会对空指针取成员（0xC0000005）。启动期这里是必经之路 （`Application.cpp`
    // 的 `TVPInitFontNames()`），所以脚本开始执行前一定非空。
    TVPEnsureFontSystemInitialized();
}
//---------------------------------------------------------------------------
TVPFontNamePathInfo *TVPFindFont(const ttstr &fontname) {
    // check existence of font
    TVPInitFontNames();
    std::lock_guard<std::mutex> lock(TVPFontNameMappingMutex);
    return TVPFindFontInTable(fontname);
}

tjs_uint32 tTVPttstrHash::Make(const ttstr &val) {
    const tjs_char *ptr = val.c_str();
    if(*ptr == 0)
        return 0;
    tjs_uint32 v = 0;
    while(*ptr) {
        v += *ptr;
        v += (v << 10);
        v ^= (v >> 6);
        ptr++;
    }
    v += (v << 3);
    v ^= (v >> 11);
    v += (v << 15);
    if(!v)
        v = (tjs_uint32)-1;
    return v;
}
