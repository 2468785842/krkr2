//---------------------------------------------------------------------------
// TVP message formatting and exception helpers
//---------------------------------------------------------------------------
#pragma once

#include "tjs.h"

TJS_EXP_FUNC_DEF(ttstr, TVPFormatMessage,
                 (const tjs_char *msg, const ttstr &p1));

TJS_EXP_FUNC_DEF(ttstr, TVPFormatMessage,
                 (const tjs_char *msg, const ttstr &p1, const ttstr &p2));

// Resolves a generated message holder to the active-language text, falling
// back to a script override and then the compiled English default.
TJS_EXP_FUNC_DEF(ttstr, TVPResolveMessage, (const tTJSMessageHolder &msg));

TJS_EXP_FUNC_DEF(void, TVPThrowExceptionMessage, (const tjs_char *msg));

TJS_EXP_FUNC_DEF(void, TVPThrowExceptionMessage,
                 (const tjs_char *msg, const ttstr &p1, tjs_int num));

TJS_EXP_FUNC_DEF(void, TVPThrowExceptionMessage,
                 (const tjs_char *msg, const ttstr &p1));

TJS_EXP_FUNC_DEF(void, TVPThrowExceptionMessage,
                 (const tjs_char *msg, const ttstr &p1, const ttstr &p2));

TJS_EXP_FUNC_DEF(void, TVPThrowExceptionMessage,
                 (const tTJSMessageHolder &msg));

TJS_EXP_FUNC_DEF(void, TVPThrowExceptionMessage,
                 (const tTJSMessageHolder &msg, const ttstr &p1));

TJS_EXP_FUNC_DEF(void, TVPThrowExceptionMessage,
                 (const tTJSMessageHolder &msg, const ttstr &p1, tjs_int num));

TJS_EXP_FUNC_DEF(void, TVPThrowExceptionMessage,
                 (const tTJSMessageHolder &msg, const ttstr &p1,
                  const ttstr &p2));
