#pragma once
// Shared TJS bindings for PackinOne.dll and tjsDataPack.dll.

#include "ncbind.hpp"

namespace krkr::packinone::native {
    tjs_error SaveDataPack(tTJSVariant *result, tjs_int numparams,
                           tTJSVariant **param, iTJSDispatch2 *objthis);
    tjs_error LoadDataPack(tTJSVariant *result, tjs_int numparams,
                           tTJSVariant **param, iTJSDispatch2 *objthis);
    tjs_error MakeDataPackDigest(tTJSVariant *result, tjs_int numparams,
                                 tTJSVariant **param, iTJSDispatch2 *objthis);
    tjs_error MakeDataPackThumb(tTJSVariant *result, tjs_int numparams,
                                tTJSVariant **param, iTJSDispatch2 *objthis);
    void InstallDataPackMembers();
} // namespace krkr::packinone::native
