//---------------------------------------------------------------------------
// Instantiates tTJSMessageHolder objects from generated TVPMessages.decl.h
//---------------------------------------------------------------------------
#include "tjsCommHead.h"
#include "tjsError.h"

#define TVP_MSG_DECL(name, key, msg) tTJSMessageHolder name(TJS_W(key), msg);
#define TVP_MSG_DECL_CONST(name, key, msg)                                     \
    tTJSMessageHolder name(TJS_W(key), msg, false);
#define TVP_MSG_DECL_NULL(name)                                                \
    tTJSMessageHolder name(TJS_W(""), nullptr, false);
#define TVP_MSG_DEFINE(name, key, msg) TVP_MSG_DECL(name, key, TJS_W(msg))

#include "TVPMessages.decl.h"
