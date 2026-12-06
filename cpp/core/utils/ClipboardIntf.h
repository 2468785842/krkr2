//---------------------------------------------------------------------------
/*
        TVP2 ( T Visual Presenter 2 )  A script authoring tool
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// Clipboard Class interface
//---------------------------------------------------------------------------
#ifndef ClipboardIntfH
#define ClipboardIntfH

#include "tjsNative.h"

#include <string>

/*[*/
//---------------------------------------------------------------------------
// tTVPClipboardFormat
//---------------------------------------------------------------------------
enum tTVPClipboardFormat { cbfText = 1 };
/*]*/

//---------------------------------------------------------------------------
// 宿主注入：由窗口宿主安装，无头宿主不安装，三个 TVPClipboard* 函数在
// 后端缺失时保持"无剪贴板"的旧行为。文本一律按 UTF-8 传递。
//---------------------------------------------------------------------------
struct ITVPClipboardBackend {
    virtual bool hasText() = 0;
    virtual bool getText(std::string &utf8) = 0;
    virtual bool setText(const std::string &utf8) = 0;
    virtual ~ITVPClipboardBackend() = default;
};

void TVPSetClipboardBackend(ITVPClipboardBackend *backend);
ITVPClipboardBackend *TVPGetClipboardBackend();

//---------------------------------------------------------------------------
// implement these in each platform
//---------------------------------------------------------------------------
TJS_EXP_FUNC_DEF(bool, TVPClipboardHasFormat, (tTVPClipboardFormat format));

TJS_EXP_FUNC_DEF(void, TVPClipboardSetText, (const ttstr &text));

TJS_EXP_FUNC_DEF(bool, TVPClipboardGetText, (ttstr & text));

//---------------------------------------------------------------------------
// tTJSNI_BaseClipboard
//---------------------------------------------------------------------------
class tTJSNI_BaseClipboard : public tTJSNativeInstance {
public:
    tjs_error Construct(tjs_int numparams, tTJSVariant **param,
                        iTJSDispatch2 *dsp) override;

    void Invalidate() override;
};
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// tTJSNC_Clipboard : TJS Clipboard Class
//---------------------------------------------------------------------------
class tTJSNC_Clipboard : public tTJSNativeClass {
    typedef tTJSNativeClass inherited;

public:
    tTJSNC_Clipboard();

    static tjs_uint32 ClassID;

protected:
    tTJSNativeInstance *CreateNativeInstance() override;
};

//---------------------------------------------------------------------------
extern tTJSNativeClass *TVPCreateNativeClass_Clipboard();
//---------------------------------------------------------------------------
#endif
