//---------------------------------------------------------------------------
/*
        TVP2 ( T Visual Presenter 2 )  A script authoring tool
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// Character code conversion
//---------------------------------------------------------------------------
#include "tjsCommHead.h"

#include "CharacterSet.h"
#include "tjsConfig.h"
#include "tjsEncoding.h"

#include <string>

// 转换统一走 tjs2 的 encoding 层：代理对按 4 字节 UTF-8、孤立代理按 WTF-8
// 处理。这里只保留旧的导出签名，避免两份实现给出不同的字节序列。
//---------------------------------------------------------------------------
tjs_int TVPWideCharToUtf8String(const tjs_char *in, char *out) {
    if(!in)
        return -1;
    const size_t count = TJS::encoding::Utf8Length(in);
    if(count == static_cast<size_t>(-1))
        return -1;
    if(!out)
        return static_cast<tjs_int>(count);
    const size_t written = TJS::encoding::WriteUtf8(out, count + 1, in);
    return written == static_cast<size_t>(-1) ? -1
                                              : static_cast<tjs_int>(written);
}

//---------------------------------------------------------------------------
tjs_int TVPUtf8ToWideCharString(const char *in, tjs_char *out) {
    if(!in)
        return -1;
    const size_t count = TJS::encoding::Utf16Length(in);
    if(count == static_cast<size_t>(-1))
        return -1;
    if(!out)
        return static_cast<tjs_int>(count);
    const size_t written = TJS::encoding::WriteUtf16(out, count + 1, in);
    return written == static_cast<size_t>(-1) ? -1
                                              : static_cast<tjs_int>(written);
}

//---------------------------------------------------------------------------
tjs_int TVPUtf8ToWideCharString(const char *in, tjs_uint length,
                                tjs_char *out) {
    if(!in)
        return -1;
    size_t n = 0;
    while(n < length && in[n])
        ++n;
    const std::string bounded(in, n);
    return TVPUtf8ToWideCharString(bounded.c_str(), out);
}
//---------------------------------------------------------------------------
