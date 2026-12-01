//---------------------------------------------------------------------------
/*
        TJS2 Script Engine
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// TJS Math class implementation
//---------------------------------------------------------------------------
#ifndef tjsMathH
#define tjsMathH

#include "tjsNative.h"

namespace TJS {

    //---------------------------------------------------------------------------
    // Pin Math.random's Xorshift seed instead of deriving it from wall time.
    // Call before the script engine is initialized; later calls do not reseed
    // an already constructed Math class.
    void TJSSetRandomSeed(tjs_uint32 seed);

    //---------------------------------------------------------------------------
    class tTJSNC_Math : public tTJSNativeClass {
    public:
        tTJSNC_Math();

    private:
        static tjs_uint32 ClassID;
    };
    //---------------------------------------------------------------------------
} // namespace TJS

#endif
