
#pragma once

#include "tjsTypes.h"
#include "tjsString.h"
#include "CharacterCode.h"

class FontRasterizer {

public:
    virtual ~FontRasterizer() = default;
    virtual void AddRef() = 0;
    virtual void Release() = 0;
    virtual void ApplyFont(class tTVPNativeBaseBitmap *bmp, bool force) = 0;
    virtual void ApplyFont(const struct tTVPFont &font) = 0;
    virtual void GetTextExtent(tTVPCharCode ch, tjs_int &w, tjs_int &h) = 0;
    virtual tjs_int GetAscentHeight() = 0;
    virtual class tTVPCharacterData *
    GetBitmap(const struct tTVPFontAndCharacterData &font, tjs_int aofsx,
              tjs_int aofsy) = 0;
    virtual void GetGlyphDrawRect(const TJS::ttstr &text,
                                  struct tTVPRect &area) = 0;
};

// Rasterizer selection shared by the layer and native font bindings.
FontRasterizer *GetCurrentRasterizer();
void TVPSetFontRasterizer(tjs_int index);
tjs_int TVPGetFontRasterizer();

