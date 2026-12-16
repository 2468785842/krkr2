#pragma once
#include "tjs.h"
#include "tjsHashSearch.h"
#include <functional>
#include <freetype/freetype.h>

const FT_Library TVPGetFontLibrary();
void TVPReleaseFontLibrary();

void TVPInitFontNames();
int TVPEnumFontsProc(const ttstr &FontPath);
void TVPGetAllFontList(std::vector<ttstr> &list);
const ttstr &TVPGetDefaultFontName();
tTJSBinaryStream *TVPCreateFontStream(const ttstr &fontname);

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
    std::function<tTJSBinaryStream *(TVPFontNamePathInfo *)> Getter;
    int Index{};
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