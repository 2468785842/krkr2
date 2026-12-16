#pragma once

#include "tjsTypes.h"

// 字形链路的字符码：完整 Unicode 标量。UTF-16 代理对在进入排版、字形与测量
// 之前合并，补充平面字符因此能和 BMP 字符一样取字形、算宽度、进字符缓存。
using tTVPCharCode = tjs_uint32;

// 从 UTF-16 串读出一个码点并前进。孤立代理按原值返回，保证仍可绘制与测量。
inline tTVPCharCode TVPNextCodePoint(const tjs_char *&p) {
    const tjs_char high = *p;
    if(high >= 0xd800 && high <= 0xdbff && p[1] >= 0xdc00 && p[1] <= 0xdfff) {
        const tTVPCharCode code = 0x10000 +
            ((static_cast<tTVPCharCode>(high) - 0xd800) << 10) +
            (p[1] - 0xdc00);
        p += 2;
        return code;
    }
    ++p;
    return static_cast<tTVPCharCode>(high);
}
