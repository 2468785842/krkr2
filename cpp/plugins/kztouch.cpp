#include "ncbind.hpp"

#define NCB_MODULE_NAME TJS_W("kztouch.dll")

namespace {
    tjs_error CheckTouchMouseLeftClick(tTJSVariant *result, tjs_int,
                                       tTJSVariant **, iTJSDispatch2 *) {
        if(result)
            *result = 1;
        return TJS_S_OK;
    }
} // namespace

// kztouch.dll の Window 側タッチ API はコアの Window に実装済み。
// ここでは System 側の互換メンバだけを追加する。
NCB_ATTACH_FUNCTION(checkTouchMouseLeftClick, System, CheckTouchMouseLeftClick);
