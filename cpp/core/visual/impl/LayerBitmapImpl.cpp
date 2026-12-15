//---------------------------------------------------------------------------
/*
        TVP2 ( T Visual Presenter 2 )  A script authoring tool
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// Base Layer Bitmap implementation
//---------------------------------------------------------------------------
#define _USE_MATH_DEFINES
#include "tjsCommHead.h"

#include <memory>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "LayerBitmapIntf.h"
#include "LayerBitmapImpl.h"
#include "MsgIntf.h"
#include "ComplexRect.h"
#include "tvpgl.h"
#include "tjsHashSearch.h"
#include "EventIntf.h"
#include "SysInitImpl.h"
#include "StorageIntf.h"
#include "DebugIntf.h"
#include "MsgIntf.h"
// #include "WindowFormUnit.h"
void TVPInitWindowOptions();
#include "UtilStreams.h"
// 布尔开关的统一解析（KRKR2_GPU_TEXT_FAST）；只用头文件里的 inline，不引入
// environ 的链接依赖。
#include "sdl3/EnvSwitch.h"

// #include "FontSelectFormUnit.h"

#include "StringUtil.h"
// #include "TVPSysFont.h"
#include "CharacterData.h"
#include "GlyphAtlas.h"
#include "PrerenderedFont.h"
#include "FontImpl.h"
#include "FontSystem.h"
#include "FreeType.h"
#include "FreeTypeFontRasterizer.h"
// #include "GDIFontRasterizer.h"
#include "BitmapBitsAlloc.h"
#include "RenderManager.h"

//---------------------------------------------------------------------------
// prototypes
//---------------------------------------------------------------------------
void TVPClearFontCache();
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// default FONT retrieve function
//---------------------------------------------------------------------------
FontSystem *TVPFontSystem = nullptr;
static tjs_int TVPGlobalFontStateMagic = 0;
// this is for checking global font status' change

enum {
    FONT_RASTER_FREE_TYPE,
    //	FONT_RASTER_GDI,
    FONT_RASTER_EOT
};
static FontRasterizer *TVPFontRasterizers[FONT_RASTER_EOT];
static bool TVPFontRasterizersInit = false;
static tjs_int TVPCurrentFontRasterizers = FONT_RASTER_FREE_TYPE;
// static tjs_int TVPCurrentFontRasterizers = FONT_RASTER_GDI;
void TVPInializeFontRasterizers() {
    if(TVPFontRasterizersInit == false) {
        TVPFontRasterizers[FONT_RASTER_FREE_TYPE] =
            new FreeTypeFontRasterizer();
        //		TVPFontRasterizers[FONT_RASTER_GDI] = new
        // GDIFontRasterizer();

        TVPFontSystem = new FontSystem();
        TVPFontRasterizersInit = true;
    }
}
void TVPUninitializeFontRasterizers() {
    for(tjs_int i = 0; i < FONT_RASTER_EOT; i++) {
        if(TVPFontRasterizers[i]) {
            TVPFontRasterizers[i]->Release();
            TVPFontRasterizers[i] = nullptr;
        }
    }
    if(TVPFontSystem) {
        delete TVPFontSystem;
        TVPFontSystem = nullptr;
    }
}
static tTVPAtExit TVPUninitializeFontRaster(TVP_ATEXIT_PRI_RELEASE,
                                            TVPUninitializeFontRasterizers);

void TVPSetFontRasterizer(tjs_int index) {
    if(TVPCurrentFontRasterizers != index && index >= 0 &&
       index < FONT_RASTER_EOT) {
        TVPCurrentFontRasterizers = index;
        TVPClearFontCache(); // ラスタライザが切り替わる時、キャッシュはクリアしてしまう
        TVPGlobalFontStateMagic++; // ApplyFont が走るようにする
    }
}
tjs_int TVPGetFontRasterizer() { return TVPCurrentFontRasterizers; }
FontRasterizer *GetCurrentRasterizer() {
    return TVPFontRasterizers[TVPCurrentFontRasterizers];
}

//---------------------------------------------------------------------------
#define TVP_CH_MAX_CACHE_COUNT 1300
#define TVP_CH_MAX_CACHE_COUNT_LOW 100
#define TVP_CH_MAX_CACHE_HASH_SIZE 512
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// Pre-rendered font management
//---------------------------------------------------------------------------
tTJSHashTable<ttstr, tTVPPrerenderedFont *> TVPPrerenderedFonts;

//---------------------------------------------------------------------------
// tTVPPrerenderedFontMap
//---------------------------------------------------------------------------
// 字形源解析的接缝（B2 字形图集）
//---------------------------------------------------------------------------
namespace {
    // 解析结果：源纹理 + "整字形在这张纹理里的矩形"。B2 起由字形图集给出
    // （页纹理 +
    // 页内矩形）；图集关闭（KRKR2_GLYPH_ATLAS=0）、多色字形或放不下时
    // 返回空，调用方走"每字形一张 Gray 纹理"的回退分支。
    struct tTVPGlyphSourceLookup {
        iTVPTexture2D *Texture = nullptr;
        tTVPGlyphSourceRect SourceRect;
    };

    tTVPGlyphSourceLookup TVPResolveGlyphSource(tTVPCharacterData *data) {
        tTVPGlyphSourceLookup result;
        tTVPGlyphAtlasRegion region;
        if(TVPGlyphAtlasLookup(data, region)) {
            result.Texture = region.Texture;
            result.SourceRect = region.Source;
        }
        return result;
    }
} // namespace
//---------------------------------------------------------------------------
struct tTVPPrerenderedFontMap {
    tTVPFont Font; // mapped font
    tTVPPrerenderedFont *Object; // prerendered font object
};
static std::vector<tTVPPrerenderedFontMap> TVPPrerenderedFontMapVector;
//---------------------------------------------------------------------------
void TVPMapPrerenderedFont(const tTVPFont &font, const ttstr &storage) {
    // map specified font to specified prerendered font
    ttstr fn = TVPSearchPlacedPath(storage);

    // search or retrieve specified storage
    tTVPPrerenderedFont *object;

    tTVPPrerenderedFont **found = TVPPrerenderedFonts.Find(fn);
    if(!found) {
        // not yet exist; create
        object = new tTVPPrerenderedFont(fn);
    } else {
        // already exist
        object = *found;
        object->AddRef();
    }

    // search existing mapped font
    std::vector<tTVPPrerenderedFontMap>::iterator i;
    for(i = TVPPrerenderedFontMapVector.begin();
        i != TVPPrerenderedFontMapVector.end(); i++) {
        if(i->Font == font) {
            // found font
            // replace existing
            i->Object->Release();
            i->Object = object;
            break;
        }
    }
    if(i == TVPPrerenderedFontMapVector.end()) {
        // not found
        tTVPPrerenderedFontMap map;
        map.Font = font;
        map.Object = object;
        TVPPrerenderedFontMapVector.push_back(map); // add
    }

    TVPGlobalFontStateMagic++; // increase magic number

    TVPClearFontCache(); // clear font cache
}
//---------------------------------------------------------------------------
void TVPUnmapPrerenderedFont(const tTVPFont &font) {
    // unmap specified font
    std::vector<tTVPPrerenderedFontMap>::iterator i;
    for(i = TVPPrerenderedFontMapVector.begin();
        i != TVPPrerenderedFontMapVector.end(); i++) {
        if(i->Font == font) {
            // found font
            // replace existing
            i->Object->Release();
            TVPPrerenderedFontMapVector.erase(i);
            TVPGlobalFontStateMagic++; // increase magic number
            TVPClearFontCache();
            return;
        }
    }
}
//---------------------------------------------------------------------------
static void TVPUnmapAllPrerenderedFonts() {
    // unmap all prerendered fonts
    std::vector<tTVPPrerenderedFontMap>::iterator i;
    for(i = TVPPrerenderedFontMapVector.begin();
        i != TVPPrerenderedFontMapVector.end(); i++) {
        i->Object->Release();
    }
    TVPPrerenderedFontMapVector.clear();
    TVPGlobalFontStateMagic++; // increase magic number
}
//---------------------------------------------------------------------------
static tTVPAtExit
    TVPUnmapAllPrerenderedFontsAtExit(TVP_ATEXIT_PRI_PREPARE,
                                      TVPUnmapAllPrerenderedFonts);
//---------------------------------------------------------------------------
static tTVPPrerenderedFont *TVPGetPrerenderedMappedFont(const tTVPFont &font) {
    // search mapped prerendered font
    std::vector<tTVPPrerenderedFontMap>::iterator i;
    for(i = TVPPrerenderedFontMapVector.begin();
        i != TVPPrerenderedFontMapVector.end(); i++) {
        if(i->Font == font) {
            // found font
            // replace existing
            i->Object->AddRef();

            // note that the object is AddRefed
            return i->Object;
        }
    }
    return nullptr;
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
typedef tTJSRefHolder<tTVPCharacterData> tTVPCharacterDataHolder;

typedef tTJSHashCache<tTVPFontAndCharacterData, tTVPCharacterDataHolder,
                      tTVPFontHashFunc, TVP_CH_MAX_CACHE_HASH_SIZE>
    tTVPFontCache;
tTVPFontCache TVPFontCache(TVP_CH_MAX_CACHE_COUNT);
//---------------------------------------------------------------------------
void TVPSetFontCacheForLowMem() {
    // set character cache limit
    TVPFontCache.SetMaxCount(TVP_CH_MAX_CACHE_COUNT_LOW);
}
//---------------------------------------------------------------------------
void TVPClearFontCache() {
    TVPFontCache.Clear();
    // 字形图集（B2）与 CPU 字形缓存同生共死：字体重映射、Unmap、低内存、
    // 最小化都从这里过，图集必须整清并让 generation+1。
    TVPGlyphAtlasInvalidateAll();
}
//---------------------------------------------------------------------------
struct tTVPClearFontCacheCallback : public tTVPCompactEventCallbackIntf {
    void OnCompact(tjs_int level) override {
        if(level >= TVP_COMPACT_LEVEL_MINIMIZE) {
            // clear the font cache on application minimize
            TVPClearFontCache();
        }
    }
} static TVPClearFontCacheCallback;
static bool TVPClearFontCacheCallbackInit = false;
//---------------------------------------------------------------------------
static tTVPCharacterData *TVPGetCharacter(const tTVPFontAndCharacterData &font,
                                          tTVPNativeBaseBitmap *bmp,
                                          tTVPPrerenderedFont *pfont,
                                          tjs_int aofsx, tjs_int aofsy) {
    // returns specified character data.
    // draw a character if needed.

    // compact interface initialization
    if(!TVPClearFontCacheCallbackInit) {
        TVPAddCompactEventHook(&TVPClearFontCacheCallback);
        TVPClearFontCacheCallbackInit = true;
    }

    // make hash and search over cache
    tjs_uint32 hash = tTVPFontCache::MakeHash(font);

    tTVPCharacterDataHolder *ptr =
        TVPFontCache.FindAndTouchWithHash(font, hash);
    if(ptr) {
        // found in the cache
        return ptr->GetObject();
    }

    // not found in the cache

    // look prerendered font
    const tTVPPrerenderedCharacterItem *pitem = nullptr;
    if(pfont)
        pitem = pfont->Find(font.Character);

    if(pitem) {
        // prerendered font
        tTVPCharacterData *data = new tTVPCharacterData();
        data->BlackBoxX = pitem->Width;
        data->BlackBoxY = pitem->Height;
        data->Metrics.CellIncX = pitem->IncX;
        data->Metrics.CellIncY = pitem->IncY;
        data->OriginX = pitem->OriginX + aofsx;
        data->OriginY = -pitem->OriginY + aofsy;

        data->Antialiased = font.Antialiased;

        data->FullColored = false;

        data->Blured = font.Blured;
        data->BlurWidth = font.BlurWidth;
        data->BlurLevel = font.BlurLevel;

        try {
            if(data->BlackBoxX && data->BlackBoxY) {
                // render
                tjs_int newpitch = (((pitem->Width - 1) >> 2) + 1) << 2;
                data->Pitch = newpitch;

                data->Alloc(newpitch * data->BlackBoxY);

                pfont->Retrieve(pitem, data->GetData(), newpitch);
                data->Gray = 256;
                // apply blur
                if(font.Blured) {
                    data->Blur(); // nasty ...
                    // Blur
                    // 改写像素但不改几何：身份号必须换，否则图集会把模糊前的
                    // 内容当成命中（B2 的键是 Identity）。
                    data->RenewIdentity();
                }

                // add to hash table
                tTVPCharacterDataHolder holder(data);
                TVPFontCache.AddWithHash(font, hash, holder);
            }
        } catch(...) {
            data->Release();
            throw;
        }

        return data;
    } else {
        // render font
        tTVPCharacterData *data =
            GetCurrentRasterizer()->GetBitmap(font, aofsx, aofsy);

        // add to hash table
        tTVPCharacterDataHolder holder(data);
        TVPFontCache.AddWithHash(font, hash, holder);
        return data;
    }
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// tTVPBitmap : internal bitmap object
//---------------------------------------------------------------------------
/*
        important:
        Note that each lines must be started at tjs_uint32 ( 4bytes )
   aligned address. This is the default Windows bitmap allocate
   behavior.
*/
tTVPBitmap::tTVPBitmap(tjs_uint width, tjs_uint height, tjs_uint bpp) {
    // tTVPBitmap constructor

    TVPInitWindowOptions(); // ensure window/bitmap usage options are
                            // initialized

    RefCount = 1;

    Allocate(width, height, bpp); // allocate initial bitmap
}
//---------------------------------------------------------------------------
tTVPBitmap::tTVPBitmap(tjs_uint width, tjs_uint height, tjs_uint bpp,
                       void *bits) {
    // tTVPBitmap constructor
    TVPInitWindowOptions(); // ensure window/bitmap usage options are
                            // initialized

    RefCount = 1;

    BitmapInfo = new BitmapInfomation(width, height, bpp);
    Width = width;
    Height = height;
    PitchBytes = BitmapInfo->GetPitchBytes();
    PitchStep = PitchBytes;

    // set bitmap bits
    try {
        Bits = bits;
        if(bpp == 8) {
            Palette = new tjs_uint[DEFAULT_PALETTE_COUNT];
            ActualPalCount = 0;
        } else {
            Palette = nullptr;
            ActualPalCount = 0;
        }
    } catch(...) {
        delete BitmapInfo;
        BitmapInfo = nullptr;
        throw;
    }
}
//---------------------------------------------------------------------------
tTVPBitmap::~tTVPBitmap() {
    tTVPBitmapBitsAlloc::Free(Bits);
    delete BitmapInfo;
    if(Palette)
        delete Palette;
}
//---------------------------------------------------------------------------
tTVPBitmap::tTVPBitmap(const tTVPBitmap &r) {
    // constructor for cloning bitmap
    TVPInitWindowOptions(); // ensure window/bitmap usage options are
                            // initialized

    RefCount = 1;

    // allocate bitmap which has the same metrics to r
    Allocate(r.GetWidth(), r.GetHeight(), r.GetBPP());

    // copy BitmapInfo
    *BitmapInfo = *r.BitmapInfo;

    // copy Bits
    if(r.Bits)
        memcpy(Bits, r.Bits, r.BitmapInfo->GetImageSize());
    if(r.Palette) {
        memcpy(Palette, r.Palette, sizeof(tjs_uint) * DEFAULT_PALETTE_COUNT);
        ActualPalCount = r.ActualPalCount;
    }

    // copy pitch
    PitchBytes = r.PitchBytes;
    PitchStep = r.PitchStep;
}
//---------------------------------------------------------------------------
void tTVPBitmap::Allocate(tjs_uint width, tjs_uint height, tjs_uint bpp) {
    // allocate bitmap bits
    // bpp must be 8 or 32

    // create BITMAPINFO
    BitmapInfo = new BitmapInfomation(width, height, bpp);

    Width = width;
    Height = height;
    PitchBytes = BitmapInfo->GetPitchBytes();
    PitchStep = PitchBytes;

    // allocate bitmap bits
    try {
        Bits = tTVPBitmapBitsAlloc::Alloc(BitmapInfo->GetImageSize(), width,
                                          height);
        if(bpp == 8) {
            Palette = new tjs_uint[DEFAULT_PALETTE_COUNT];
            ActualPalCount = 0;
        } else {
            Palette = nullptr;
            ActualPalCount = 0;
        }
    } catch(...) {
        delete BitmapInfo;
        BitmapInfo = nullptr;
        throw;
    }
}
//---------------------------------------------------------------------------
void *tTVPBitmap::GetScanLine(tjs_uint l) const {
    if((tjs_int)l >= BitmapInfo->GetHeight()) {
        TVPThrowExceptionMessage(TVPScanLineRangeOver, ttstr((tjs_int)l),
                                 ttstr((tjs_int)BitmapInfo->GetHeight() - 1));
    }

    return l * PitchBytes + (tjs_uint8 *)Bits;
}
//---------------------------------------------------------------------------
void tTVPBitmap::SetPaletteCount(tjs_uint count) {
    if(!Is8bit())
        TVPThrowExceptionMessage(TVPInvalidOperationFor32BPP);
    if(count >= DEFAULT_PALETTE_COUNT)
        TVPThrowExceptionMessage(TJSRangeError);

    ActualPalCount = count;
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// tTVPNativeBaseBitmap
//---------------------------------------------------------------------------
tTVPNativeBaseBitmap::tTVPNativeBaseBitmap(
    /*tjs_uint w, tjs_uint h, tjs_uint bpp*/) {
    TVPInializeFontRasterizers();
    // TVPFontRasterizer->AddRef(); TODO

    // TVPConstructDefaultFont();
    Font = TVPFontSystem->GetDefaultFont();
    PrerenderedFont = nullptr;
    // LogFont = TVPDefaultLOGFONT;
    FontChanged = true;
    GlobalFontState = -1;
    TextWidth = TextHeight = 0;
    // Bitmap = new tTVPBitmap(w, h, bpp);
}
//---------------------------------------------------------------------------
tTVPNativeBaseBitmap::tTVPNativeBaseBitmap(const tTVPNativeBaseBitmap &r) {
    TVPInializeFontRasterizers();
    // TVPFontRasterizer->AddRef(); TODO

    Bitmap = r.Bitmap;
    if(Bitmap)
        Bitmap->AddRef();

    Font = r.Font;
    PrerenderedFont = nullptr;
    // LogFont = TVPDefaultLOGFONT;
    FontChanged = true;
    TextWidth = TextHeight = 0;
}
//---------------------------------------------------------------------------
tTVPNativeBaseBitmap::~tTVPNativeBaseBitmap() {
    if(Bitmap)
        Bitmap->Release();
    if(PrerenderedFont)
        PrerenderedFont->Release();

    // TVPFontRasterizer->Release(); TODO
}
//---------------------------------------------------------------------------
tjs_uint tTVPNativeBaseBitmap::GetWidth() const { return Bitmap->GetWidth(); }
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::SetWidth(tjs_uint w) {
    SetSize(w, Bitmap->GetHeight());
}
//---------------------------------------------------------------------------
tjs_uint tTVPNativeBaseBitmap::GetHeight() const { return Bitmap->GetHeight(); }
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::SetHeight(tjs_uint h) {
    SetSize(Bitmap->GetWidth(), h);
}
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::SetSize(tjs_uint w, tjs_uint h, bool keepimage) {
    if(w == 0)
        w = 1;
    if(h == 0)
        h = 1;
    if(Bitmap->GetWidth() != w || Bitmap->GetHeight() != h) {
        // create a new bitmap and copy existing bitmap
        iTVPTexture2D *newbitmap;
        if(keepimage)
            newbitmap = GetRenderManager()->CreateTexture2D(w, h, Bitmap);
        else
            newbitmap = GetRenderManager()->CreateTexture2D(
                nullptr, 0, w, h, Bitmap->GetFormat());
#if 0
		tTVPBitmap *newbitmap = new tTVPBitmap(w, h, Bitmap->GetBPP());

		if(keepimage)
		{
			tjs_int pixelsize = Bitmap->Is32bit() ? 4 : 1;
			tjs_int lh = h < Bitmap->GetHeight() ?
				h : Bitmap->GetHeight();
			tjs_int lw = w < Bitmap->GetWidth() ?
				w : Bitmap->GetWidth();
			tjs_int cs = lw * pixelsize;
			tjs_int i;
			for(i = 0; i < lh; i++)
			{
				void * ds = newbitmap->GetScanLine(i);
				void * ss = Bitmap->GetScanLine(i);

				memcpy(ds, ss, cs);
			}
			if( pixelsize == 1 )
				memcpy(newbitmap->GetPalette(), Bitmap->GetPalette(), sizeof(tjs_uint)*tTVPBitmap::DEFAULT_PALETTE_COUNT);
		}
#endif
        Bitmap->Release();
        Bitmap = newbitmap;

        FontChanged = true;
    }
}
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::SetSizeAndImageBuffer(tTVPBitmap *bmp) {
    // create a new bitmap and copy existing bitmap
    iTVPTexture2D *newbitmap = GetRenderManager()->CreateTexture2D(bmp);
    Bitmap->Release();
    Bitmap = newbitmap;
    FontChanged = true;
}
//---------------------------------------------------------------------------
tjs_uint tTVPNativeBaseBitmap::GetBPP() const {
    switch(Bitmap->GetFormat()) {
        case TVPTextureFormat::Gray:
            return 8;
        case TVPTextureFormat::RGBA:
            return 32;
        case TVPTextureFormat::RGB:
            return 24;
        default:
            // error !
            return 0;
    }
#if 0
	return Bitmap->GetBPP();
#endif
}
//---------------------------------------------------------------------------
bool tTVPNativeBaseBitmap::Is32BPP() const {
    return Bitmap->GetFormat() != TVPTextureFormat::Gray;
}
//---------------------------------------------------------------------------
bool tTVPNativeBaseBitmap::Is8BPP() const {
    return Bitmap->GetFormat() == TVPTextureFormat::Gray;
}

bool tTVPNativeBaseBitmap::IsOpaque() const { return Bitmap->IsOpaque(); }

//---------------------------------------------------------------------------
bool tTVPNativeBaseBitmap::Assign(const tTVPNativeBaseBitmap &rhs) {
    if(this == &rhs || Bitmap == rhs.Bitmap)
        return false;

    Bitmap->Release();
    Bitmap = rhs.Bitmap;
    Bitmap->AddRef();

    Font = rhs.Font;
    FontChanged = true; // informs internal font information is invalidated

    return true; // changed
}
//---------------------------------------------------------------------------
bool tTVPNativeBaseBitmap::AssignBitmap(const tTVPNativeBaseBitmap &rhs) {
    // assign only bitmap
    if(this == &rhs || Bitmap == rhs.Bitmap)
        return false;

    Bitmap->Release();
    Bitmap = rhs.Bitmap;
    Bitmap->AddRef();

    // font information are not copyed
    FontChanged = true; // informs internal font information is invalidated

    return true;
}
bool tTVPNativeBaseBitmap::AssignTexture(iTVPTexture2D *tex) {
    if(Bitmap == tex)
        return false;

    Bitmap->Release();
    Bitmap = tex; // CreateTexture2D(bmp);
    Bitmap->AddRef();

    // font information are not copyed
    FontChanged = true; // informs internal font information is invalidated

    return true;
}
//---------------------------------------------------------------------------
const void *tTVPNativeBaseBitmap::GetScanLine(tjs_uint l) const {
    return Bitmap->GetScanLineForRead(l);
}
//---------------------------------------------------------------------------
void *tTVPNativeBaseBitmap::GetScanLineForWrite(tjs_uint l) {
    Independ();
    return Bitmap->GetScanLineForWrite(l);
}
//---------------------------------------------------------------------------
tjs_int tTVPNativeBaseBitmap::GetPitchBytes() const {
    if(Bitmap)
        return Bitmap->GetPitch();
    return 0;
}
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::Independ() {
    // sever Bitmap's image sharing
    if(Bitmap->IsIndependent() && !Bitmap->IsStatic())
        return;
    iTVPTexture2D *newb = GetRenderManager()->CreateTexture2D(
        Bitmap->GetWidth(), Bitmap->GetHeight(), Bitmap);
    Bitmap->Release();
    Bitmap = newb;
    FontChanged = true; // informs internal font information is invalidated
}
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::IndependNoCopy() {
    // indepent the bitmap, but not to copy the original bitmap
    if(!Bitmap->IsStatic() && Bitmap->IsIndependent())
        return;
    Recreate();
}
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::Recreate() {
    Recreate(Bitmap->GetWidth(), Bitmap->GetHeight(),
             Bitmap->GetFormat() == TVPTextureFormat::Gray ? 8 : 32);
}
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::Recreate(tjs_uint w, tjs_uint h, tjs_uint bpp) {
    Bitmap->Release();
    Bitmap = GetRenderManager()->CreateTexture2D(
        nullptr, 0, w, h,
        bpp == 8 ? TVPTextureFormat::Gray : TVPTextureFormat::RGBA);
    FontChanged = true; // informs internal font information is invalidated
}

bool tTVPNativeBaseBitmap::IsIndependent() const {
    return Bitmap->IsIndependent() && !Bitmap->IsStatic();
}
#if 0
//---------------------------------------------------------------------------
tjs_uint tTVPNativeBaseBitmap::GetPalette( tjs_uint index ) const {
	if( !Is8BPP() ) TVPThrowExceptionMessage(TVPInvalidOperationFor32BPP);
	if( index >= Bitmap->GetPaletteCount() )
		TVPThrowExceptionMessage(TJSRangeError);

	return Bitmap->GetPalette()[index];
}
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::SetPalette( tjs_uint index, tjs_uint color ) {
	if( !Is8BPP() ) TVPThrowExceptionMessage(TVPInvalidOperationFor32BPP);
	if( index >= Bitmap->GetPaletteCount() ) {
		Bitmap->SetPaletteCount( index+1 );
	}
	Bitmap->GetPalette()[index] = color;
}
#endif
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::ApplyFont() {
    // apply font
    if(FontChanged || GlobalFontState != TVPGlobalFontStateMagic) {
        Independ();

        FontChanged = false;
        GlobalFontState = TVPGlobalFontStateMagic;
        CachedText.Clear();
        TextWidth = TextHeight = 0;

        if(PrerenderedFont)
            PrerenderedFont->Release();
        PrerenderedFont = TVPGetPrerenderedMappedFont(Font);

        // compute ascent offset
        GetCurrentRasterizer()->ApplyFont(this, true);
        tjs_int ascent = GetCurrentRasterizer()->GetAscentHeight();
        RadianAngle = Font.Angle * (M_PI / 1800);
        double angle90 = RadianAngle + M_PI_2;
        AscentOfsX = static_cast<tjs_int>(-cos(angle90) * ascent);
        AscentOfsY = static_cast<tjs_int>(sin(angle90) * ascent);

        // compute font hash
        FontHash = tTJSHashFunc<ttstr>::Make(Font.Face);
        FontHash ^= Font.Height ^ Font.Flags ^ Font.Angle;
    } else {
        GetCurrentRasterizer()->ApplyFont(this, false);
    }
}
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::SetFont(const tTVPFont &font) {
    Font = font;
    FontChanged = true;
}
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::GetFontList(tjs_uint32 flags,
                                       std::vector<ttstr> &list) {
    ApplyFont();
    std::vector<ttstr> ansilist;
    TVPGetAllFontList(ansilist);
    for(std::vector<ttstr>::iterator i = ansilist.begin(); i != ansilist.end();
        i++)
        list.push_back(*i);
}
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::MapPrerenderedFont(const ttstr &storage) {
    ApplyFont();
    TVPMapPrerenderedFont(Font, storage);
    FontChanged = true;
}
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::UnmapPrerenderedFont() {
    ApplyFont();
    TVPUnmapPrerenderedFont(Font);
    FontChanged = true;
}
//---------------------------------------------------------------------------
struct tTVPDrawTextData {
    tTVPRect rect;
    tjs_int bmppitch;
    tjs_int opa;
    bool holdalpha;
    tTVPBBBltMethod bltmode;
};

static iTVPTexture2D *_CharacterTexture = nullptr,
                     *_CharacterTextureRGBA = nullptr;

bool tTVPNativeBaseBitmap::InternalBlendText(tTVPCharacterData *data,
                                             tTVPDrawTextData *dtdata,
                                             tjs_uint32 color,
                                             const tTVPRect &srect,
                                             tTVPRect &drect) {
    // blend to the bitmap
    tjs_int pitch = data->Pitch;
    // tjs_uint8 *sl = (tjs_uint8*)GetScanLineForWrite(drect.top);
    tjs_int h = drect.bottom - drect.top;
    tjs_int w = drect.right - drect.left;
    // 取样起点是 (srect.left, srect.top)。InternalDrawText 裁剪只改两个矩形，
    // 字形数据没被裁；旧实现漏了 srect.left，左裁剪的字形会错列。
    tjs_uint8 *bp = data->GetData() + pitch * srect.top + srect.left;

    iTVPRenderMethod *method = nullptr;
    int opa_id, clr_id;
#define GEMTHOD_OPA_CLR(n)                                                     \
    static iTVPRenderMethod *_method =                                         \
        TVPGetRenderManager()->GetRenderMethod(#n);                            \
    static int _opa_id = _method->EnumParameterID("opacity");                  \
    static int _clr_id = _method->EnumParameterID("color");                    \
    method = _method;                                                          \
    opa_id = _opa_id;                                                          \
    clr_id = _clr_id;
#define GEMTHOD_OPA(n)                                                         \
    static iTVPRenderMethod *_method =                                         \
        TVPGetRenderManager()->GetRenderMethod(#n);                            \
    static int _opa_id = _method->EnumParameterID("opacity");                  \
    method = _method;                                                          \
    opa_id = _opa_id;                                                          \
    clr_id = -1;

    // 判据用能力查询 IsGpuComposited()，**不**用 IsSoftware()：后者回答的是
    // “像素权威在 CPU 吗”（hardware 后端如实报是），前者只回答“这一笔能不能
    // 交给 GPU 合成”。拆开之后快速路径才可能被执行；IsSoftware() 与
    // LayerIntf 的 IsGPU 分支保持原语义（见
    // .agents/notes/proposed/architecture/2026-12-09-issoftware-forwarding.md）。
    //
    // 但快速路径默认**关闭**（KRKR2_GPU_TEXT_FAST=1 才开）：它与慢路径的像素
    // 不等价。快速路径先用 TVPConvertAlphaToAdditiveAlpha 把字形转成 additive
    // alpha，再交给 AlphaBlend_a；而 AlphaBlend_a 自身还会对源做一次
    // alpha_to_premulalpha（tvpgl.cpp:708-728 → TVPAddAlphaBlend_a_d/_a，
    // tvpgl.h:115-179），RGB 被乘了两遍覆盖率。两条路径都会改写目标 alpha，
    // 只是公式不同（慢路径 ApplyColorMap_d 走 sopa 表，tvpgl.cpp:5722），所以
    // 实测差异全在 RGB：text-clip-alpha 夹具 max_delta=40、2.76% 像素超 C1
    // 阈值，因此不满足“像素权威逐位一致”，默认走慢路径。
    //
    // 验收口径（t10）：默认关闭就是最终状态——
    //   * 默认（不设开关）：两端都走慢路径，夹具两后端 reference/window 均
    //     max_delta=0、超阈 0，repeat 亦 0；hardware 侧仍有
    //     `[gpu] 接管 ApplyColorMap_d`，即文字合成仍在 GPU 上算；
    //   * KRKR2_GPU_TEXT_FAST=1 只做对照记录（route=fast、fast-path glyphs>0、
    //     max_delta=40 / 2.762% 超阈），不是通过门限，也不作为默认值。
    // 另注：tslm 副本的对白文字是图像、不经过 InternalBlendText（两端都没有
    // `[text] route=` 行），所以 text_parity 的 --require-takeover
    // 在该场景拿不到
    // 文字算子接管证据；要闭那条门得换真走引擎文字合成的夹具或改工具。
    static const bool textFastRequested =
        krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_TEXT_FAST", false);
    static const bool gpuComposited = TVPGetRenderManager()->IsGpuComposited();
    static bool fastGPURoute = textFastRequested && gpuComposited;
    if(getenv("KRKR2_GPU_STATS")) {
        static bool announced = false;
        if(!announced) {
            announced = true;
            const char *reason = fastGPURoute ? "gpu-composited capability"
                : !textFastRequested
                ? "text-fast-path-disabled(KRKR2_GPU_TEXT_FAST)"
                : "render-manager-not-gpu-composited";
            fprintf(stderr, "[text] route=%s reason=%s\n",
                    fastGPURoute ? "fast(additive-alpha texture)"
                                 : "slow(ApplyColorMap family)",
                    reason);
        }
    }

    iTVPTexture2D *pTexSrc;
    // 字形在源纹理里的整块区域。今天的文字路径是"每字形一张 Gray 纹理"，原点恒
    // (0,0)；B2 的图集页给出非零原点，取源时统一走此结构平移。
    tTVPGlyphSourceRect glyph_source;
    // 快速路径把裁剪后的可见区域放在纹理 (0,0)，取源用 (0,0,w,h)；其余路径
    // （含彩色字形）上传整字形，取源按 `glyph_source.Translate(srect)` 平移。
    bool croppedRgbaTexture = false;
    if(data->FullColored) {
        // 多色字形（numcolor > 256）是 RGBA 源，按 krkrz 的 FullColored 分支
        // 映射到 AlphaBlend 族：bmAlphaOnAlpha → AlphaBlend_d（负 opacity
        // 去除不适用于 RGBA 源，与原版一样不绘制）、bmAlphaOnAddAlpha →
        // AlphaBlend_a、其余 → AlphaBlend。源纹理按整字形上传，裁剪由源矩形
        // 表达。
        if(dtdata->bltmode == bmAlphaOnAlpha) {
            if(dtdata->opa <= 0)
                return true;
            GEMTHOD_OPA(AlphaBlend_d);
        } else if(dtdata->bltmode == bmAlphaOnAddAlpha) {
            GEMTHOD_OPA(AlphaBlend_a);
        } else {
            GEMTHOD_OPA(AlphaBlend);
        }
        const int fullOpa =
            dtdata->opa < 0 ? 0 : (dtdata->opa > 255 ? 255 : dtdata->opa);
        method->SetParameterOpa(opa_id, fullOpa);
        const tjs_uint glyph_w = data->BlackBoxX;
        const tjs_uint glyph_h = data->BlackBoxY;
        // 多色字形也走图集（RGBA 页，按 Identity 缓存）：同一字形第二次绘制
        // 不再逐帧上传整块 RGBA。图集关闭/放不下时退回单纹理。
        const bool forceSingleTexture =
            krkr::sdl::EnvSwitchEnabled("KRKR2_GLYPH_SINGLE_TEXTURE", false);
        tTVPGlyphSourceLookup resolved;
        if(!forceSingleTexture)
            resolved = TVPResolveGlyphSource(data);
        if(resolved.Texture) {
            pTexSrc = resolved.Texture;
            glyph_source = resolved.SourceRect;
        } else {
            if(!_CharacterTextureRGBA ||
               _CharacterTextureRGBA->GetFormat() != TVPTextureFormat::RGBA ||
               _CharacterTextureRGBA->GetInternalWidth() < glyph_w ||
               _CharacterTextureRGBA->GetInternalHeight() < glyph_h) {
                if(_CharacterTextureRGBA)
                    _CharacterTextureRGBA->Release();
                _CharacterTextureRGBA = GetRenderManager()->CreateTexture2D(
                    nullptr, data->Pitch, glyph_w, glyph_h,
                    TVPTextureFormat::RGBA,
                    RENDER_CREATE_TEXTURE_FLAG_NO_COMPRESS);
            }
            {
                krkr::render::TransferSourceScope transferSource(
                    krkr::render::TransferSource::TextCompose);
                _CharacterTextureRGBA->Update(
                    data->GetData(), TVPTextureFormat::RGBA, data->Pitch,
                    tTVPRect(0, 0, glyph_w, glyph_h));
            }
            pTexSrc = _CharacterTextureRGBA;
            glyph_source.Page = tTVPRect(0, 0, static_cast<tjs_int>(glyph_w),
                                         static_cast<tjs_int>(glyph_h));
        }
    } else if(fastGPURoute && dtdata->bltmode == bmAlphaOnAlpha &&
              dtdata->opa > 0) {
        // 快速路径（alpha 图层 + 硬件后端）的命中计数，随 KRKR2_GPU_STATS
        // 输出，让"这条路径确实跑了"成为可观测事实。
        if(getenv("KRKR2_GPU_STATS")) {
            static long long glyphs = 0;
            static long long printed = 0;
            if(++glyphs == 1 || glyphs - printed >= 100) {
                printed = glyphs;
                fprintf(stderr, "[text] fast-path glyphs=%lld\n", printed);
            }
        }
        // convert to addalpha bitmap
        tTVPBitmap *tmp = new tTVPBitmap(w, h, 32);
        tjs_int spitch = pitch;
        tjs_int dpitch = tmp->GetPitch();
        tjs_uint8 *src = bp;
        tjs_uint8 *dst = (tjs_uint8 *)tmp->GetBits();
        for(tjs_int y = 0; y < h; ++y) {
            for(tjs_int x = 0; x < w; ++x) {
                ((tjs_uint32 *)dst)[x] = (color & 0xFFFFFF) | (src[x] << 24);
            }
            TVPConvertAlphaToAdditiveAlpha((tjs_uint32 *)dst, w);
            dst += dpitch;
            src += spitch;
        }
        if(_CharacterTextureRGBA) {
            if(_CharacterTextureRGBA->GetFormat() != TVPTextureFormat::RGBA) {
                _CharacterTextureRGBA->Release();
                _CharacterTextureRGBA = nullptr;
            }
        }
        // 纹理必须自己持有像素：软件纹理的 CreateTexture2D(pixel,...) 是
        // “引用调用方缓冲”（RenderManager.cpp 的
        // tTVPSoftwareTexture2D::Create(nullptr, pixel, ...)，不拷贝），而 tmp
        // 紧接着就 Release；引用纹理也不接受 Update。所以统一先建空纹理再
        // Update（Update 会拷进纹理自己的缓冲），_CharacterTextureRGBA 才不会
        // 指向已释放的内存。
        if(!_CharacterTextureRGBA ||
           _CharacterTextureRGBA->GetInternalWidth() <
               static_cast<tjs_uint>(w) ||
           _CharacterTextureRGBA->GetInternalHeight() <
               static_cast<tjs_uint>(h)) {
            if(_CharacterTextureRGBA)
                _CharacterTextureRGBA->Release();
            _CharacterTextureRGBA = GetRenderManager()->CreateTexture2D(
                nullptr, dpitch, w, h, TVPTextureFormat::RGBA,
                RENDER_CREATE_TEXTURE_FLAG_NO_COMPRESS);
        }
        {
            krkr::render::TransferSourceScope transferSource(
                krkr::render::TransferSource::TextCompose);
            _CharacterTextureRGBA->Update(tmp->GetBits(),
                                          TVPTextureFormat::RGBA, dpitch,
                                          tTVPRect(0, 0, w, h));
        }

        tmp->Release();

        GEMTHOD_OPA_CLR(AlphaBlend_a);
        method->SetParameterOpa(opa_id, dtdata->opa);
        pTexSrc = _CharacterTextureRGBA;
        croppedRgbaTexture = true;
    } else {
        if(dtdata->bltmode == bmAlphaOnAlpha) {
            if(dtdata->opa > 0) {
                GEMTHOD_OPA_CLR(ApplyColorMap_d);
            } else {
                // opacity removal
                GEMTHOD_OPA_CLR(RemoveOpacity);
            }
        } else if(dtdata->bltmode == bmAlphaOnAddAlpha) {
            GEMTHOD_OPA_CLR(ApplyColorMap_a);
        } else {
            GEMTHOD_OPA_CLR(ApplyColorMap);
        }

        // 接缝：先问字形源解析器（B2 的图集在这里返回"页纹理 + 页内矩形"）。
        // 今天它恒返回空 → 走下面的单纹理回退分支，也就是加这段接缝之前的行为。
        // KRKR2_GLYPH_SINGLE_TEXTURE=1 强制跳过解析器，用于"回退路径与今天一致"
        // 的对拍。
        const bool forceSingleTexture =
            krkr::sdl::EnvSwitchEnabled("KRKR2_GLYPH_SINGLE_TEXTURE", false);
        tTVPGlyphSourceLookup resolved;
        if(!forceSingleTexture)
            resolved = TVPResolveGlyphSource(data);

        if(resolved.Texture) {
            // 图集命中：像素由图集维护，这里只取纹理与页内矩形。
            pTexSrc = resolved.Texture;
            glyph_source = resolved.SourceRect;
            method->SetParameterOpa(opa_id, dtdata->opa);
            method->SetParameterColor4B(clr_id, color);
        } else {
            // 单纹理回退（今天唯一可达的分支）：上传整字形（未裁剪），裁剪交给
            // 下面传的源矩形 srect：既不丢列，同一字形无论裁多少列上传的内容都
            // 一样，GPU 侧按内容去重可复用。
            const tjs_uint glyph_w = data->BlackBoxX;
            const tjs_uint glyph_h = data->BlackBoxY;
            if(!_CharacterTexture) {
                _CharacterTexture = GetRenderManager()->CreateTexture2D(
                    nullptr, pitch, glyph_w, glyph_h, TVPTextureFormat::Gray);
            } else if(_CharacterTexture->GetInternalWidth() < glyph_w ||
                      _CharacterTexture->GetInternalHeight() < glyph_h) {
                _CharacterTexture->Release();
                _CharacterTexture = GetRenderManager()->CreateTexture2D(
                    nullptr, pitch, glyph_w, glyph_h, TVPTextureFormat::Gray);
            }
            {
                krkr::render::TransferSourceScope transferSource(
                    krkr::render::TransferSource::TextCompose);
                _CharacterTexture->Update(data->GetData(),
                                          TVPTextureFormat::Gray, pitch,
                                          tTVPRect(0, 0, glyph_w, glyph_h));
            }

            method->SetParameterOpa(opa_id, dtdata->opa);
            method->SetParameterColor4B(clr_id, color);

            pTexSrc = _CharacterTexture;
            glyph_source.Page = tTVPRect(0, 0, static_cast<tjs_int>(glyph_w),
                                         static_cast<tjs_int>(glyph_h));
        }
    }
#if 0
    if (pShader->isBlendEnabled() || !IsIndependent()) {
		iTVPTexture2D *origTex = GetTexture();
		iTVPTexture2D *tex = GetTextureForRender();
        TVPRenderTexture2(pShader,
            tex, drect,
            origTex, drect,
            _CharacterTexture, texRect(0, 0, w, h));
    } else { // optimize for independent texture
		iTVPTexture2D *tmptex = TVPCreateTextureForRender(drect.get_width(), drect.get_height());
		iTVPTexture2D *tex = GetTexture();
        texRect rc(drect);
        rc.x = 0; rc.y = 0;
        TVPCopyTexture(
            tmptex, rc,
            tex, drect);
        TVPRenderTexture2(pShader,
            tex, drect,
            tmptex, rc,
            _CharacterTexture, texRect(0, 0, w, h));
        tmptex->Release();
    }
#endif
    // 快速路径纹理按可见区域建，源矩形从 (0,0) 起；常规路径的源矩形 =
    // 字形源原点
    // + 裁剪后的子矩形（`Page.left + srect.left`、`Page.top +
    // srect.top`）：图集页的 原点非零，漏掉这一步字形会缺角或串行（t7
    // 的专项用例覆盖）。
    const tTVPRect src_rect = croppedRgbaTexture
        ? tTVPRect(0, 0, w, h)
        : glyph_source.Translate(srect);
    tRenderTexRectArray::Element src_tex[] = { tRenderTexRectArray::Element(
        pTexSrc, src_rect) };
    TVPGetRenderManager()->OperateRect(
        method, GetTextureForRender(method->IsBlendTarget(), &drect), nullptr,
        drect, tRenderTexRectArray(src_tex));
    return true;
}

bool tTVPNativeBaseBitmap::InternalDrawText(tTVPCharacterData *data, tjs_int x,
                                            tjs_int y, tjs_uint32 color,
                                            tTVPDrawTextData *dtdata,
                                            tTVPRect &drect) {
    // 裁剪几何抽到 CharacterData.h 的
    // TVPClipGlyphDrawGeometry：与原来的内联实现 逐行等价（横向 → 纵向，`left
    // >= right` / `top >= bottom` 即放弃），但能覆盖 `srect != {0,0,w,h}`
    // 与目标越界的组合。
    tTVPGlyphDrawGeometry geometry;
    const bool drawable = TVPClipGlyphDrawGeometry(
        dtdata->rect, x, y, data->OriginX, data->OriginY, data->BlackBoxX,
        data->BlackBoxY, geometry);
    // 与原实现一致：即使不可画，drect 也保持裁剪后的值。
    drect = geometry.Dest;
    if(!drawable)
        return false;

    return InternalBlendText(data, dtdata, color, geometry.Source, drect);
}
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::DrawGlyph(
    iTJSDispatch2 *glyph, const tTVPRect &destrect, tjs_int x, tjs_int y,
    tjs_uint32 color, tTVPBBBltMethod bltmode, tjs_int opa, bool holdalpha,
    bool aa, tjs_int shlevel, tjs_uint32 shadowcolor, tjs_int shwidth,
    tjs_int shofsx, tjs_int shofsy, tTVPComplexRect *updaterects) {
    if(!Is32BPP())
        TVPThrowExceptionMessage(TVPInvalidOperationFor8BPP);

    if(bltmode == bmAlphaOnAlpha) {
        if(opa < -255)
            opa = -255;
        if(opa > 255)
            opa = 255;
    } else {
        if(opa < 0)
            opa = 0;
        if(opa > 255)
            opa = 255;
    }

    if(opa == 0)
        return; // nothing to do

    tjs_int itemcount;
    tTJSVariant tmp;
    if(TJS_SUCCEEDED(
           glyph->PropGet(TJS_MEMBERMUSTEXIST, TJS_W("count"), 0, &tmp, glyph)))
        itemcount = tmp;
    else
        itemcount = 0;

    if(itemcount < 8)
        TVPThrowExceptionMessage(TVPFaildGlyphForDrawGlyph);

    enum {
        GLYPH_WIDTH,
        GLYPH_HEIGHT,
        GLYPH_ORIGINX,
        GLYPH_ORIGINY,
        GLYPH_INCX,
        GLYPH_INCY,
        GLYPH_INC,
        GLYPH_BITMAP,
        GLYPH_COLORS,
        GLYPH_EOT
    };
    tjs_int glyphitem[7];
    for(tjs_int i = 0; i < 7; i++) {
        if(TJS_FAILED(glyph->PropGetByNum(TJS_MEMBERMUSTEXIST, i, &tmp, glyph)))
            TVPThrowExceptionMessage(TVPFaildGlyphForDrawGlyph);
        glyphitem[i] = tmp;
    }

    tTJSVariant bitmapValue;
    if(TJS_FAILED(glyph->PropGetByNum(TJS_MEMBERMUSTEXIST, GLYPH_BITMAP,
                                      &bitmapValue, glyph)))
        TVPThrowExceptionMessage(TVPFaildGlyphForDrawGlyph);

    tjs_int numcolor = 256;
    if(itemcount >= 9) {
        if(TJS_FAILED(glyph->PropGetByNum(TJS_MEMBERMUSTEXIST, GLYPH_COLORS,
                                          &tmp, glyph)))
            TVPThrowExceptionMessage(TVPFaildGlyphForDrawGlyph);
        numcolor = tmp;
    }
    // 位图与 numcolor 都在同一个 glyph 数组里；numcolor 不能覆盖位图 variant，
    // 否则多色字形的 o 会是整数 variant（空 octet 指针）或直接抛转换错误。
    tTJSVariantOctet *o = bitmapValue.AsOctetNoAddRef();

    Independ();
    ApplyFont();

    tTVPDrawTextData dtdata;
    dtdata.rect = destrect;
    dtdata.bmppitch = GetPitchBytes();
    dtdata.bltmode = bltmode;
    dtdata.opa = opa;
    dtdata.holdalpha = holdalpha;

    tTVPCharacterData *data = nullptr;
    tTVPCharacterData *shadow = nullptr;
    try {
        tGlyphMetrics metrics;
        metrics.CellIncX = glyphitem[GLYPH_INCX];
        metrics.CellIncY = glyphitem[GLYPH_INCY];
        data = new tTVPCharacterData(
            o->GetData(), glyphitem[GLYPH_WIDTH],
            glyphitem[GLYPH_ORIGINX] + AscentOfsX,
            -glyphitem[GLYPH_ORIGINY] + AscentOfsY, glyphitem[GLYPH_WIDTH],
            glyphitem[GLYPH_HEIGHT], metrics, numcolor > 256);

        data->Antialiased = aa;
        data->Blured = false;
        data->BlurWidth = shwidth;
        data->BlurLevel = shlevel;
        data->Gray = numcolor;
        if(shlevel != 0) {
            if(shlevel == 255 && shwidth == 0) {
                // normal shadow
                shadow = data;
                shadow->AddRef();
            } else {
                // blured shadow
                shadow = new tTVPCharacterData(
                    o->GetData(), glyphitem[GLYPH_WIDTH],
                    glyphitem[GLYPH_ORIGINX] + AscentOfsX,
                    -glyphitem[GLYPH_ORIGINY] + AscentOfsY,
                    glyphitem[GLYPH_WIDTH], glyphitem[GLYPH_HEIGHT], metrics,
                    numcolor > 256);
                shadow->Antialiased = aa;
                shadow->Blured = true;
                shadow->BlurWidth = shwidth;
                shadow->BlurLevel = shlevel;
                shadow->Gray = numcolor;
                if(!shadow->FullColored) {
                    shadow->Blur();
                    // 与 prerendered
                    // 那条一样的理由：模糊之后的像素才是要画的内容。
                    shadow->RenewIdentity();
                }
            }
        }

        if(data) {

            if(data->BlackBoxX != 0 && data->BlackBoxY != 0) {
                tTVPRect drect;
                tTVPRect shadowdrect;

                bool shadowdrawn = false;

                if(shadow) {
                    shadowdrawn =
                        InternalDrawText(shadow, x + shofsx, y + shofsy,
                                         shadowcolor, &dtdata, shadowdrect);
                }

                bool drawn =
                    InternalDrawText(data, x, y, color, &dtdata, drect);
                if(updaterects) {
                    if(!shadowdrawn) {
                        if(drawn)
                            updaterects->Or(drect);
                    } else {
                        if(drawn) {
                            tTVPRect d;
                            TVPUnionRect(&d, drect, shadowdrect);
                            updaterects->Or(d);
                        } else {
                            updaterects->Or(shadowdrect);
                        }
                    }
                }
            }
        }
    } catch(...) {
        if(data)
            data->Release();
        if(shadow)
            shadow->Release();
        throw;
    }

    if(data)
        data->Release();
    if(shadow)
        shadow->Release();
}
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::DrawTextSingle(
    const tTVPRect &destrect, tjs_int x, tjs_int y, const ttstr &text,
    tjs_uint32 color, tTVPBBBltMethod bltmode, tjs_int opa, bool holdalpha,
    bool aa, tjs_int shlevel, tjs_uint32 shadowcolor, tjs_int shwidth,
    tjs_int shofsx, tjs_int shofsy, tTVPComplexRect *updaterects) {
    // text drawing function for single character

    if(!Is32BPP())
        TVPThrowExceptionMessage(TVPInvalidOperationFor8BPP);

    if(bltmode == bmAlphaOnAlpha) {
        if(opa < -255)
            opa = -255;
        if(opa > 255)
            opa = 255;
    } else {
        if(opa < 0)
            opa = 0;
        if(opa > 255)
            opa = 255;
    }

    if(opa == 0)
        return; // nothing to do

    Independ();

    ApplyFont();

    const tjs_char *p = text.c_str();
    tTVPDrawTextData dtdata;
    dtdata.rect = destrect;
    dtdata.bmppitch = GetPitchBytes();
    dtdata.bltmode = bltmode;
    dtdata.opa = opa;
    dtdata.holdalpha = holdalpha;

    tTVPFontAndCharacterData font;
    font.Font = Font;
    font.Antialiased = aa;
    font.Hinting = true;
    font.BlurLevel = shlevel;
    font.BlurWidth = shwidth;
    font.FontHash = FontHash;

    font.Character = *p;

    font.Blured = false;
    tTVPCharacterData *shadow = nullptr;
    tTVPCharacterData *data = nullptr;

    try {
        data = TVPGetCharacter(font, this, PrerenderedFont, AscentOfsX,
                               AscentOfsY);

        if(shlevel != 0) {
            if(shlevel == 255 && shwidth == 0) {
                // normal shadow
                shadow = data;
                shadow->AddRef();
            } else {
                // blured shadow
                font.Blured = true;
                shadow = TVPGetCharacter(font, this, PrerenderedFont,
                                         AscentOfsX, AscentOfsY);
            }
        }

        if(data) {

            if(data->BlackBoxX != 0 && data->BlackBoxY != 0) {
                tTVPRect drect;
                tTVPRect shadowdrect;

                bool shadowdrawn = false;

                if(shadow) {
                    shadowdrawn =
                        InternalDrawText(shadow, x + shofsx, y + shofsy,
                                         shadowcolor, &dtdata, shadowdrect);
                }

                bool drawn =
                    InternalDrawText(data, x, y, color, &dtdata, drect);
                if(updaterects) {
                    if(!shadowdrawn) {
                        if(drawn)
                            updaterects->Or(drect);
                    } else {
                        if(drawn) {
                            tTVPRect d;
                            TVPUnionRect(&d, drect, shadowdrect);
                            updaterects->Or(d);
                        } else {
                            updaterects->Or(shadowdrect);
                        }
                    }
                }
            }
        }
    } catch(...) {
        if(data)
            data->Release();
        if(shadow)
            shadow->Release();
        throw;
    }

    if(data)
        data->Release();
    if(shadow)
        shadow->Release();
}
//---------------------------------------------------------------------------
// structure for holding data for a character
struct tTVPCharacterDrawData {
    tTVPCharacterData *Data; // main character data
    tTVPCharacterData *Shadow; // shadow character data
    tjs_int X, Y;
    tTVPRect ShadowRect;
    bool ShadowDrawn;

    tTVPCharacterDrawData(tTVPCharacterData *data, tTVPCharacterData *shadow,
                          tjs_int x, tjs_int y) {
        Data = data;
        Shadow = shadow;
        X = x;
        Y = y;
        ShadowDrawn = false;

        if(Data)
            Data->AddRef();
        if(Shadow)
            Shadow->AddRef();
    }

    ~tTVPCharacterDrawData() {
        if(Data)
            Data->Release();
        if(Shadow)
            Shadow->Release();
    }

    tTVPCharacterDrawData(const tTVPCharacterDrawData &rhs) {
        Data = Shadow = nullptr;
        *this = rhs;
    }

    void operator=(const tTVPCharacterDrawData &rhs) {
        X = rhs.X;
        Y = rhs.Y;
        ShadowRect = rhs.ShadowRect;
        ShadowDrawn = rhs.ShadowDrawn;

        if(Data != rhs.Data) {
            if(Data)
                Data->Release();
            Data = rhs.Data;
            if(Data)
                Data->AddRef();
        }
        if(Shadow != rhs.Shadow) {
            if(Shadow)
                Shadow->Release();
            Shadow = rhs.Shadow;
            if(Shadow)
                Shadow->AddRef();
        }
    }
};
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::DrawTextMultiple(
    const tTVPRect &destrect, tjs_int x, tjs_int y, const ttstr &text,
    tjs_uint32 color, tTVPBBBltMethod bltmode, tjs_int opa, bool holdalpha,
    bool aa, tjs_int shlevel, tjs_uint32 shadowcolor, tjs_int shwidth,
    tjs_int shofsx, tjs_int shofsy, tTVPComplexRect *updaterects) {
    // text drawing function for multiple characters

    if(!Is32BPP())
        TVPThrowExceptionMessage(TVPInvalidOperationFor8BPP);

    if(bltmode == bmAlphaOnAlpha) {
        if(opa < -255)
            opa = -255;
        if(opa > 255)
            opa = 255;
    } else {
        if(opa < 0)
            opa = 0;
        if(opa > 255)
            opa = 255;
    }

    if(opa == 0)
        return; // nothing to do

    Independ();

    ApplyFont();

    const tjs_char *p = text.c_str();
    tTVPDrawTextData dtdata;
    dtdata.rect = destrect;
    dtdata.bmppitch = GetPitchBytes();
    dtdata.bltmode = bltmode;
    dtdata.opa = opa;
    dtdata.holdalpha = holdalpha;

    tTVPFontAndCharacterData font;
    font.Font = Font;
    font.Antialiased = aa;
    font.Hinting = true;
    font.BlurLevel = shlevel;
    font.BlurWidth = shwidth;
    font.FontHash = FontHash;

    std::vector<tTVPCharacterDrawData> drawdata;
    drawdata.reserve(text.GetLen());

    // prepare all drawn characters
    while(*p) // while input string is remaining
    {
        font.Character = TVPNextCodePoint(p);

        font.Blured = false;
        tTVPCharacterData *data = nullptr;
        tTVPCharacterData *shadow = nullptr;
        try {
            data = TVPGetCharacter(font, this, PrerenderedFont, AscentOfsX,
                                   AscentOfsY);

            if(data) {
                if(shlevel != 0) {
                    if(shlevel == 255 && shwidth == 0) {
                        // normal shadow
                        // shadow is the same as main character data
                        shadow = data;
                        shadow->AddRef();
                    } else {
                        // blured shadow
                        font.Blured = true;
                        shadow = TVPGetCharacter(font, this, PrerenderedFont,
                                                 AscentOfsX, AscentOfsY);
                    }
                }

                if(data->BlackBoxX != 0 && data->BlackBoxY != 0) {
                    // append to array
                    drawdata.push_back(
                        tTVPCharacterDrawData(data, shadow, x, y));
                }

                // step to the next character position
                x += data->Metrics.CellIncX;
                if(data->Metrics.CellIncY != 0) {
                    // Windows 9x returns negative CellIncY.
                    // so we must verify whether CellIncY is proper.
                    if(Font.Angle < 1800) {
                        if(data->Metrics.CellIncY > 0)
                            data->Metrics.CellIncY = -data->Metrics.CellIncY;
                    } else {
                        if(data->Metrics.CellIncY < 0)
                            data->Metrics.CellIncY = -data->Metrics.CellIncY;
                    }
                    y += data->Metrics.CellIncY;
                }
            }
        } catch(...) {
            if(data)
                data->Release();
            if(shadow)
                shadow->Release();
            throw;
        }
        if(data)
            data->Release();
        if(shadow)
            shadow->Release();
    }

    // draw shadows first
    if(shlevel != 0) {
        for(std::vector<tTVPCharacterDrawData>::iterator i = drawdata.begin();
            i != drawdata.end(); i++) {
            tTVPCharacterData *shadow = i->Shadow;

            if(shadow) {
                i->ShadowDrawn =
                    InternalDrawText(shadow, i->X + shofsx, i->Y + shofsy,
                                     shadowcolor, &dtdata, i->ShadowRect);
            }
        }
    }

    // then draw main characters
    // and compute returning update rectangle
    for(std::vector<tTVPCharacterDrawData>::iterator i = drawdata.begin();
        i != drawdata.end(); i++) {
        tTVPCharacterData *data = i->Data;
        tTVPRect drect;

        bool drawn = InternalDrawText(data, i->X, i->Y, color, &dtdata, drect);
        if(updaterects) {
            if(!i->ShadowDrawn) {
                if(drawn)
                    updaterects->Or(drect);
            } else {
                if(drawn) {
                    tTVPRect d;
                    TVPUnionRect(&d, drect, i->ShadowRect);
                    updaterects->Or(d);
                } else {
                    updaterects->Or(i->ShadowRect);
                }
            }
        }
    }
}
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::GetTextSize(const ttstr &text) {
    ApplyFont();

    if(text != CachedText) {
        CachedText = text;

        if(PrerenderedFont) {
            tjs_uint width = 0;
            const tjs_char *buf = text.c_str();
            while(*buf) {
                const tTVPCharCode code = TVPNextCodePoint(buf);
                const tTVPPrerenderedCharacterItem *item =
                    PrerenderedFont->Find(code);
                if(item != nullptr) {
                    width += item->Inc;
                } else {
                    tjs_int w, h;
                    GetCurrentRasterizer()->GetTextExtent(code, w, h);
                    width += w;
                }
            }
            TextWidth = width;
            TextHeight = std::abs(Font.Height);
        } else {
            tjs_uint width = 0;
            const tjs_char *buf = text.c_str();

            while(*buf) {
                const tTVPCharCode code = TVPNextCodePoint(buf);
                tjs_int w, h;
                GetCurrentRasterizer()->GetTextExtent(code, w, h);
                width += w;
            }
            TextWidth = width;
            TextHeight = std::abs(Font.Height);
        }
    }
}
//---------------------------------------------------------------------------
tjs_int tTVPNativeBaseBitmap::GetTextWidth(const ttstr &text) {
    GetTextSize(text);
    return TextWidth;
}
//---------------------------------------------------------------------------
tjs_int tTVPNativeBaseBitmap::GetTextHeight(const ttstr &text) {
    GetTextSize(text);
    return TextHeight;
}
//---------------------------------------------------------------------------
double tTVPNativeBaseBitmap::GetEscWidthX(const ttstr &text) {
    GetTextSize(text);
    return cos(RadianAngle) * TextWidth;
}
//---------------------------------------------------------------------------
double tTVPNativeBaseBitmap::GetEscWidthY(const ttstr &text) {
    GetTextSize(text);
    return sin(RadianAngle) * (-TextWidth);
}
//---------------------------------------------------------------------------
double tTVPNativeBaseBitmap::GetEscHeightX(const ttstr &text) {
    GetTextSize(text);
    return sin(RadianAngle) * TextHeight;
}
//---------------------------------------------------------------------------
double tTVPNativeBaseBitmap::GetEscHeightY(const ttstr &text) {
    GetTextSize(text);
    return cos(RadianAngle) * TextHeight;
}
//---------------------------------------------------------------------------
void tTVPNativeBaseBitmap::GetFontGlyphDrawRect(const ttstr &text,
                                                struct tTVPRect &area) {
    ApplyFont();
    GetCurrentRasterizer()->GetGlyphDrawRect(text, area);
}
iTVPTexture2D *tTVPNativeBaseBitmap::GetTextureForRender(bool isBlendTarget,
                                                         const tTVPRect *rc) {
    if(isBlendTarget || !rc)
        Independ();
    else {
        int w = Bitmap->GetWidth(), h = Bitmap->GetHeight();
        if(rc->left == 0 && rc->top == 0 && rc->right >= w && rc->bottom >= h) {
            IndependNoCopy();
        } else {
            Independ();
        }
    }
    return GetTexture();
}
//---------------------------------------------------------------------------
