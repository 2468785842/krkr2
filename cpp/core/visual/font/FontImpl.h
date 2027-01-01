#pragma once
#include "tjs.h"
#include "tjsHashSearch.h"
#include <cstdint>
#include <freetype/freetype.h>
#include <string>

const FT_Library TVPGetFontLibrary();
void TVPReleaseFontLibrary();

void TVPInitFontNames();
int TVPEnumFontsProc(const ttstr &FontPath);
void TVPGetAllFontList(std::vector<ttstr> &list);
const ttstr &TVPGetDefaultFontName();
tTJSBinaryStream *TVPCreateFontStream(const ttstr &fontname);

// 字体名映射（枚举字体、addFont 等）每次变化都会递增；供字体资源缓存判断失效。
using TVPFontMappingGeneration = std::uint64_t;
TVPFontMappingGeneration TVPGetFontMappingGeneration();

// 解析 fontname 实际对应的字体资源身份（与 TVPCreateFontStream
// 的解析/默认回退一致）。
struct TVPFontCacheIdentity {
    ttstr Path;
    std::string NativePath;
    TVPFontMappingGeneration Generation = 0;
};
// 一次解析同时拿到资源身份和流，避免映射并发变化时身份与实际打开的文件不一致。
tTJSBinaryStream *TVPCreateFontStream(const ttstr &fontname,
                                      TVPFontCacheIdentity &identity);

//---------------------------------------------------------------------------
// 字体系统就绪化（FontSystem + 光栅器）
//
// 以前只有 `tTVPNativeBaseBitmap` 的构造（= 创建 Window/Layer）才会
// `TVPInializeFontRasterizers()`，所以**没有 Window 的脚本里 `new Font()`**
// 会在 `tTJSNI_Font::Construct` 里对空指针取成员（Windows 上 0xC0000005
// 直接崩）。 这个入口幂等，且在没有位图时也能调；启动期的 `TVPInitFontNames()`
// 末尾会调一次， 保证脚本开始执行前 `TVPFontSystem` 一定非空。
class FontSystem;
FontSystem *TVPEnsureFontSystemInitialized();
struct TVPFontNamePathInfo {
    ttstr Path;
    // 非空时按 UTF-8 原生文件系统路径直接打开，绕过存储层的大小写归一化。
    std::string NativePath;
};
TVPFontNamePathInfo *TVPFindFont(const ttstr &name);

//---------------------------------------------------------------------------
// font enumeration and existence check
//---------------------------------------------------------------------------
class tTVPttstrHash {
public:
    static tjs_uint32 Make(const ttstr &val);
};
extern tTJSHashTable<ttstr, TVPFontNamePathInfo, tTVPttstrHash> TVPFontNames;
