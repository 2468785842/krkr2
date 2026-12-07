
#pragma once

#include "tjsCommHead.h"
#include "tvpfontstruc.h"
#include "tjsHashSearch.h"
#include <string>

class tTVPWStringHash {
public:
    static tjs_uint32 Make(const ttstr &val) {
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
};

class FontSystem {
    bool FontNamesInit;
    tTJSHashTable<ttstr, tjs_int, tTVPWStringHash> TVPFontNames;

    tTVPFont DefaultFont;
    bool DefaultLOGFONTCreated;

    void InitFontNames();
    //---------------------------------------------------------------------------
    void AddFont(const ttstr &name);
    //---------------------------------------------------------------------------
    bool FontExists(const ttstr &name);

    void ConstructDefaultFont();

public:
    FontSystem();
    ttstr GetBeingFont(ttstr fonts);
    [[nodiscard]] const tTVPFont &GetDefaultFont() const { return DefaultFont; }
};

// Shared font system instance; created and destroyed by the visual module.
extern FontSystem *TVPFontSystem;

