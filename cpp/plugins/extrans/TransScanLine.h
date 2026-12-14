//---------------------------------------------------------------------------
// krkr2 移植用スキャンラインアダプタ (extrans / extNagano 共有)
//
// krkrsdl3 @c774f5e の iTVPScanLineProvider は GetPixelFormat / GetPitchBytes /
// GetScanLine / GetScanLineForWrite を持っていたが、本仓库
// cpp/core/visual/transhandler.h は それらを #if 0 で外し、iTVPTexture2D
// (GetScanLineForRead / GetScanLineForWrite / GetPitch)
// だけを公開している。ここでは元の 4 つの呼び出し形を同名の自由関数で提供し、
// 参照実装のトランジション本体 (行単位のピクセル処理) を変更せずに済ませる。
//   - Dest (書き込み): GetTextureForRender()  -> GetScanLineForWrite
//   (独立化を伴う)
//   - Src1/Src2 (読み込み): GetTexture()       -> GetScanLineForRead
//   - pitch は常に 32bpp ARGB を仮定 (転送ハンドラは 32bpp のみを扱う)
//---------------------------------------------------------------------------
#ifndef KRKR2_TRANS_SCANLINE_H
#define KRKR2_TRANS_SCANLINE_H

#include "tjsCommHead.h"
#include "transhandler.h"
#include "RenderManager.h"

inline tjs_error TVPTransGetScanLine(iTVPScanLineProvider *pro, tjs_int line,
                                     const void **scanline) {
    if(!pro)
        return TJS_E_FAIL;
    iTVPTexture2D *tex = pro->GetTexture();
    if(!tex || !scanline)
        return TJS_E_FAIL;
    if(line < 0 || line >= (tjs_int)tex->GetHeight())
        return TJS_E_FAIL;
    *scanline = tex->GetScanLineForRead((tjs_uint)line);
    return *scanline ? TJS_S_OK : TJS_E_FAIL;
}

inline tjs_error TVPTransGetScanLineForWrite(iTVPScanLineProvider *pro,
                                             tjs_int line, void **scanline) {
    if(!pro)
        return TJS_E_FAIL;
    // GetTextureForRender は書き込み前に独立化 (コピーオンライト) する。
    iTVPTexture2D *tex = pro->GetTextureForRender();
    if(!tex || !scanline)
        return TJS_E_FAIL;
    if(line < 0 || line >= (tjs_int)tex->GetHeight())
        return TJS_E_FAIL;
    *scanline = tex->GetScanLineForWrite((tjs_uint)line);
    return *scanline ? TJS_S_OK : TJS_E_FAIL;
}

inline tjs_error TVPTransGetPitchBytes(iTVPScanLineProvider *pro,
                                       tjs_int *pitch) {
    if(!pro)
        return TJS_E_FAIL;
    iTVPTexture2D *tex = pro->GetTexture();
    if(!tex || !pitch)
        return TJS_E_FAIL;
    *pitch = tex->GetPitch();
    return TJS_S_OK;
}

#endif
