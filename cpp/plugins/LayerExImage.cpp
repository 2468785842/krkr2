// Layer.light / colorize / modulate / noise / generateWhiteNoise
//
// Ported from krkrsdl3 plugins/LayerExImage.cpp + LayerExImage.h (commit
// c774f5e, original plugin by わたなべごう / wtnbgo,
// https://github.com/wtnbgo/layerExImage). The HSL conversion routines come
// from CxImage (see the CxImage notice below) and are reproduced verbatim;
// only the layer buffer access (LayerIntf.h) and the module binding (ncbind,
// TJS_W) were adapted. Upstream is distributed under the Kirikiri Z license.
//
/** original code header */
/*
 * 07/08/2001 v1.00 - Davide Pizzolato - www.xdp.it
 * CxImage version 5.99c 17/Oct/2004
 */
#include "DebugIntf.h"
#include "LayerIntf.h"
#include "MsgIntf.h"
#include "ncbind.hpp"
#include "RenderManager.h"
#include "SysInitIntf.h"
#include "tjsCommHead.h"

#include <algorithm>
#include <cstdlib>

#define NCB_MODULE_NAME TJS_W("layerExImage.dll")

namespace layer_ex_image {

    typedef std::uint8_t BYTE;
    typedef std::uint16_t WORD;

    /** A BGRA 8-bit row span set; pitch may be larger than width * 4. */
    struct Pixels {
        BYTE *buffer = nullptr;
        long pitch = 0;
        long width = 0;
        long height = 0;
    };

#define HSLMAX 255 /* H,L, and S vary over 0-HSLMAX */
#define RGBMAX                                                                 \
    255 /* R,G, and B vary over 0-RGBMAX; HSLMAX BEST IF DIVISIBLE BY 6 */
#define HSLUNDEFINED                                                           \
    (HSLMAX * 2 / 3) /* Hue is undefined when Saturation is 0 */

    struct RGBQUAD {
        BYTE rgbBlue;
        BYTE rgbGreen;
        BYTE rgbRed;
        BYTE rgbReserved;
    };

    static RGBQUAD RGBtoHSL(RGBQUAD lRGBColor) {
        BYTE R, G, B; /* input RGB values */
        BYTE H, L, S; /* output HSL values */
        BYTE cMax, cMin; /* max and min RGB values */
        WORD Rdelta, Gdelta,
            Bdelta; /* intermediate value: % of spread from max */

        R = lRGBColor.rgbRed; /* get R, G, and B out of DWORD */
        G = lRGBColor.rgbGreen;
        B = lRGBColor.rgbBlue;

        cMax = std::max(std::max(R, G), B); /* calculate lightness */
        cMin = std::min(std::min(R, G), B);
        L = (BYTE)((((cMax + cMin) * HSLMAX) + RGBMAX) / (2 * RGBMAX));

        if(cMax == cMin) { /* r=g=b --> achromatic case */
            S = 0; /* saturation */
            H = HSLUNDEFINED; /* hue */
        } else { /* chromatic case */
            if(L <= (HSLMAX / 2)) /* saturation */
                S = (BYTE)((((cMax - cMin) * HSLMAX) + ((cMax + cMin) / 2)) /
                           (cMax + cMin));
            else
                S = (BYTE)((((cMax - cMin) * HSLMAX) +
                            ((2 * RGBMAX - cMax - cMin) / 2)) /
                           (2 * RGBMAX - cMax - cMin));
            /* hue */
            Rdelta =
                (WORD)((((cMax - R) * (HSLMAX / 6)) + ((cMax - cMin) / 2)) /
                       (cMax - cMin));
            Gdelta =
                (WORD)((((cMax - G) * (HSLMAX / 6)) + ((cMax - cMin) / 2)) /
                       (cMax - cMin));
            Bdelta =
                (WORD)((((cMax - B) * (HSLMAX / 6)) + ((cMax - cMin) / 2)) /
                       (cMax - cMin));

            if(R == cMax)
                H = (BYTE)(Bdelta - Gdelta);
            else if(G == cMax)
                H = (BYTE)((HSLMAX / 3) + Rdelta - Bdelta);
            else /* B == cMax */
                H = (BYTE)(((2 * HSLMAX) / 3) + Gdelta - Rdelta);

            // if (H < 0) H += HSLMAX;     //always false
            if(H > HSLMAX)
                H -= HSLMAX;
        }
        RGBQUAD hsl = { L, S, H, 0 };
        return hsl;
    }

    //<F. Livraghi> fixed implementation for HSL2RGB routine
    static float HueToRGB(float n1, float n2, float hue) {
        float rValue;

        if(hue > 360)
            hue = hue - 360;
        else if(hue < 0)
            hue = hue + 360;

        if(hue < 60)
            rValue = n1 + (n2 - n1) * hue / 60.0f;
        else if(hue < 180)
            rValue = n2;
        else if(hue < 240)
            rValue = n1 + (n2 - n1) * (240 - hue) / 60;
        else
            rValue = n1;

        return rValue;
    }

    //<F. Livraghi> fixed implementation for HSL2RGB routine
    static RGBQUAD HSLtoRGB(RGBQUAD lHSLColor) {
        float h, s, l;
        float m1, m2;
        BYTE r, g, b;

        h = (float)lHSLColor.rgbRed * 360.0f / 255.0f;
        s = (float)lHSLColor.rgbGreen / 255.0f;
        l = (float)lHSLColor.rgbBlue / 255.0f;

        if(l <= 0.5)
            m2 = l * (1 + s);
        else
            m2 = l + s - l * s;

        m1 = 2 * l - m2;

        if(s == 0) {
            r = g = b = (BYTE)(l * 255.0f);
        } else {
            r = (BYTE)(HueToRGB(m1, m2, h + 120) * 255.0f);
            g = (BYTE)(HueToRGB(m1, m2, h) * 255.0f);
            b = (BYTE)(HueToRGB(m1, m2, h - 120) * 255.0f);
        }

        RGBQUAD rgb = { b, g, r, 0 };
        return rgb;
    }

    static int hue2rgb(double n1, double n2, double hue) {
        double color;
        if(hue < 0) {
            hue += 1.0;
        } else if(hue > 1.0) {
            hue -= 1.0;
        };
        if(hue < 1.0 / 6.0)
            color = n1 + (n2 - n1) * hue * 6.0;
        else if(hue < 1.0 / 2.0)
            color = n2;
        else if(hue < 2.0 / 3.0)
            color = n1 + (n2 - n1) * (2.0 / 3.0 - hue) * 6.0;
        else
            color = n1;
        return (int)(color * 255.0);
    }

    static void modulate(int &b, int &g, int &r, double h, double s, double l) {
        // RGB正規化
        double red = r / 255.0;
        double green = g / 255.0;
        double blue = b / 255.0;

        // RGBからHSLに変換
        double cMax = std::max(std::max(red, green), blue);
        double cMin = std::min(std::min(red, green), blue);
        double delta = cMax - cMin;
        double add = cMax + cMin;
        double luminance = add / 2.0;
        double hue;
        double saturation;
        if(delta == 0) {
            saturation = 0;
            hue = 0;
        } else {
            if(luminance < 0.5) {
                saturation = delta / add;
            } else {
                saturation = delta / (2.0 - add);
            }
            if(red == cMax) {
                hue = (green - blue) / delta;
            } else if(green == cMax) {
                hue = 2.0 + (blue - red) / delta;
            } else {
                hue = 4.0 + (red - green) / delta;
            }
            hue /= 6.0;
        }
        // 色変換処理
        // %処理はこれでいいんだろうか…
        hue += h;
        while(hue < 0) {
            hue += 1.0;
        };
        while(hue > 1.0) {
            hue -= 1.0;
        };
        if(s > 0) {
            saturation += (1.0 - saturation) * s;
        } else {
            saturation += saturation * s;
        }
        if(l > 0) {
            luminance += (1.0 - luminance) * l;
        } else {
            luminance += luminance * l;
        }

        // HSLからRGBに戻す
        if(saturation == 0.0) {
            r = g = b = (int)(luminance * 255.0);
        } else {
            double m2;
            if(luminance <= 0.5f) {
                m2 = luminance * (1 + saturation);
            } else {
                m2 = luminance + saturation - luminance * saturation;
            }
            double m1 = 2.0 * luminance - m2;
            r = hue2rgb(m1, m2, hue + 1.0 / 3.0);
            g = hue2rgb(m1, m2, hue);
            b = hue2rgb(m1, m2, hue - 1.0 / 3.0);
        }
    }

    static BYTE Clamp255(int v) { return (BYTE)std::max(0, std::min(255, v)); }

    /**
     * Apply a 256-entry lookup table to B, G and R; alpha is left alone.
     * (upstream layerExImage::lut, not exported to TJS)
     */
    void ApplyLut(const Pixels &px, const BYTE *pLut) {
        BYTE *src = px.buffer;
        for(long i = 0; i < px.height; i++) {
            BYTE *p = src;
            for(long j = 0; j < px.width; j++) {
                *p++ = pLut[*p]; // B
                *p++ = pLut[*p]; // G
                *p++ = pLut[*p]; // R
                p++; // A
            }
            src += px.pitch;
        }
    }

    /**
     * 明度とコントラスト
     * @param brightness 明度 -255 ～ 255, 負数の場合は暗くなる
     * @param contrast コントラスト -100 ～100, 0 の場合変化しない
     */
    void Light(const Pixels &px, int brightness, int contrast) {
        float c = (100 + contrast) / 100.0f;
        brightness += 128;
        BYTE cTable[256];
        for(int i = 0; i < 256; i++)
            cTable[i] = Clamp255((int)((i - 128) * c + brightness));
        ApplyLut(px, cTable);
    }

    /**
     * 色相と彩度
     * @param hue 色相
     * @param sat 彩度
     * @param blend ブレンド 0 (効果なし) ～ 1 (full effect)
     */
    void Colorize(const Pixels &px, int hue, int sat, double blend) {
        if(blend < 0.0f)
            blend = 0.0f;
        if(blend > 1.0f)
            blend = 1.0f;
        int a0 = (int)(256 * blend);
        int a1 = 256 - a0;

        bool bFullBlend = false;
        if(blend > 0.999f)
            bFullBlend = true;

        RGBQUAD color, hsl;

        BYTE *src = px.buffer;
        for(long y = 0; y < px.height; y++) {
            BYTE *p = src;
            for(long x = 0; x < px.width; x++) {
                color.rgbBlue = p[0];
                color.rgbGreen = p[1];
                color.rgbRed = p[2];
                if(bFullBlend) {
                    color = RGBtoHSL(color);
                    color.rgbRed = (BYTE)hue;
                    color.rgbGreen = (BYTE)sat;
                    color = HSLtoRGB(color);
                } else {
                    hsl = RGBtoHSL(color);
                    hsl.rgbRed = (BYTE)hue;
                    hsl.rgbGreen = (BYTE)sat;
                    hsl = HSLtoRGB(hsl);
                    color.rgbRed =
                        (BYTE)((hsl.rgbRed * a0 + color.rgbRed * a1) >> 8);
                    color.rgbBlue =
                        (BYTE)((hsl.rgbBlue * a0 + color.rgbBlue * a1) >> 8);
                    color.rgbGreen =
                        (BYTE)((hsl.rgbGreen * a0 + color.rgbGreen * a1) >> 8);
                }
                *p++ = color.rgbBlue; // B
                *p++ = color.rgbGreen; // G
                *p++ = color.rgbRed; // R
                p++; // A
            }
            src += px.pitch;
        }
    }

    /**
     * 色相と彩度と輝度調整
     * @param hue 色相 -180～180 (度)
     * @param saturation 彩度 -100～100 (%)
     * @param luminance 輝度 -100～100 (%)
     */
    void Modulate(const Pixels &px, int hue, int saturation, int luminance) {
        double h = hue / 360.0f;
        double s = saturation / 100.0f;
        double l = luminance / 100.0f;

        BYTE *src = px.buffer;
        for(long y = 0; y < px.height; y++) {
            BYTE *p = src;
            for(long x = 0; x < px.width; x++) {
                int b = p[0];
                int g = p[1];
                int r = p[2];
                layer_ex_image::modulate(b, g, r, h, s, l);
                *p++ = (BYTE)b;
                *p++ = (BYTE)g;
                *p++ = (BYTE)r;
                p++;
            }
            src += px.pitch;
        }
    }

    /**
     * ノイズ追加
     * @param level ノイズレベル 0 (no noise) ～ 255 (lot of noise).
     */
    void Noise(const Pixels &px, int level) {
        BYTE *src = px.buffer;
        for(long y = 0; y < px.height; y++) {
            BYTE *p = src;
            for(long x = 0; x < px.width; x++) {
                int n = (int)((std::rand() / (float)RAND_MAX - 0.5) * level);
                *p++ = Clamp255((int)(*p + n));
                n = (int)((std::rand() / (float)RAND_MAX - 0.5) * level);
                *p++ = Clamp255((int)(*p + n));
                n = (int)((std::rand() / (float)RAND_MAX - 0.5) * level);
                *p++ = Clamp255((int)(*p + n));
                p++;
            }
            src += px.pitch;
        }
    }

    /**
     * ノイズ生成（元の画像を無視してグレースケールのホワイトノイズを描画／α情報は維持）
     */
    void GenerateWhiteNoise(const Pixels &px) {
        BYTE *src = px.buffer;
        for(long y = 0; y < px.height; y++) {
            BYTE *p = src;
            for(long x = 0; x < px.width; x++, p += 4) {
                BYTE n = (BYTE)(std::rand() / (RAND_MAX / 255));
                p[2] = p[1] = p[0] = n;
            }
            src += px.pitch;
        }
    }

    /**
     * The clipped BGRA span of a layer, for writing. The image only lives in
     * the texture when a GPU render manager is active (layerExRaster policy).
     */
    Pixels RequireWritablePixels(tTJSNI_Layer *layer, void *base) {
        Pixels px;
        if(!layer || !layer->GetHasImage())
            TVPThrowExceptionMessage(
                TJS_W("layerExImage requires a Layer with an image"));
        // Operate on clip ∩ image, like layerExBTOA, so an oversized clip
        // never walks outside the buffer.
        const long imageWidth = static_cast<long>(layer->GetImageWidth());
        const long imageHeight = static_cast<long>(layer->GetImageHeight());
        const long left = std::max(0L, static_cast<long>(layer->GetClipLeft()));
        const long top = std::max(0L, static_cast<long>(layer->GetClipTop()));
        const long width =
            std::min(imageWidth,
                     static_cast<long>(layer->GetClipLeft()) +
                         static_cast<long>(layer->GetClipWidth())) -
            left;
        const long height =
            std::min(imageHeight,
                     static_cast<long>(layer->GetClipTop()) +
                         static_cast<long>(layer->GetClipHeight())) -
            top;
        if(width <= 0 || height <= 0) {
            px.width = px.height = 0;
            return px;
        }
        const long pitch =
            static_cast<long>(layer->GetMainImagePixelBufferPitch());
        if(!base || pitch == 0)
            TVPThrowExceptionMessage(
                TJS_W("layerExImage cannot access the layer image buffer"));
        px.buffer = static_cast<BYTE *>(base) + top * pitch + left * 4;
        px.pitch = pitch;
        px.width = width;
        px.height = height;
        return px;
    }

} // namespace layer_ex_image

static const char *const copyright =
    "----- CxImage Copyright START -----\n"
    "CxImage version 7.0.2 07/Feb/2011\n"
    "CxImage : Copyright (C) 2001 - 2011, Davide Pizzolato\n"
    "Original CImage and CImageIterator implementation are:\n"
    "Copyright (C) 1995, Alejandro Aguilar Sierra "
    "(asierra(at)servidor(dot)unam(dot)mx)\n"
    "----- CxImage Copyright END -----\n";

/**
 * レイヤ拡張 イメージ操作用ネイティブインスタンス
 */
class layerExImage {
    typedef layer_ex_image::Pixels Pixels;

public:
    explicit layerExImage(iTJSDispatch2 *objthis) : objthis(objthis) {}

    void reset() {
        tTJSNI_Layer *layer = nullptr;
        if(!objthis ||
           TJS_FAILED(objthis->NativeInstanceSupport(
               TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
               reinterpret_cast<iTJSNativeInstance **>(&layer))))
            TVPThrowExceptionMessage(TJS_W("layerExImage: not a Layer"));
        native = layer;
        pixels = Pixels{};
    }

    /** 明度とコントラスト */
    void light(int brightness, int contrast) {
        runClipped([&](const Pixels &px) {
            layer_ex_image::Light(px, brightness, contrast);
        });
    }

    /** 色相と彩度 */
    void colorize(int hue, int sat, double blend) {
        runClipped([&](const Pixels &px) {
            layer_ex_image::Colorize(px, hue, sat, blend);
        });
    }

    /** 色相と彩度と輝度調整 */
    void modulate(int hue, int saturation, int luminance) {
        runClipped([&](const Pixels &px) {
            layer_ex_image::Modulate(px, hue, saturation, luminance);
        });
    }

    /** ノイズ追加 */
    void noise(int level) {
        runClipped([&](const Pixels &px) { layer_ex_image::Noise(px, level); });
    }

    /** グレースケールのホワイトノイズ生成 */
    void generateWhiteNoise() {
        runClipped(
            [&](const Pixels &px) { layer_ex_image::GenerateWhiteNoise(px); });
    }

private:
    template <typename Fn>
    void runClipped(Fn &&fn) {
        if(!native)
            TVPThrowExceptionMessage(TJS_W("layerExImage: not a Layer"));
        const tTVPRect clip(static_cast<tjs_int>(native->GetClipLeft()),
                            static_cast<tjs_int>(native->GetClipTop()),
                            static_cast<tjs_int>(native->GetClipLeft() +
                                                 native->GetClipWidth()),
                            static_cast<tjs_int>(native->GetClipTop() +
                                                 native->GetClipHeight()));
        {
            tTVPMainImageWriteScope scope(native, clip, true);
            Pixels px =
                layer_ex_image::RequireWritablePixels(native, scope.Buffer);
            if(px.width > 0 && px.height > 0) {
                pixels = px;
                fn(px);
            }
        }
        redraw();
    }

    void redraw() {
        const tTVPRect rc(static_cast<tjs_int>(native->GetClipLeft()),
                          static_cast<tjs_int>(native->GetClipTop()),
                          static_cast<tjs_int>(native->GetClipLeft() +
                                               native->GetClipWidth()),
                          static_cast<tjs_int>(native->GetClipTop() +
                                               native->GetClipHeight()));
        native->Update(rc);
    }

    iTJSDispatch2 *objthis = nullptr;
    tTJSNI_Layer *native = nullptr;
    Pixels pixels;
};

// ----------------------------------- クラスの登録

NCB_GET_INSTANCE_HOOK(layerExImage){
    // インスタンスゲッタ
    NCB_INSTANCE_GETTER(objthis){
        // objthis を iTJSDispatch2* 型の引数とする
        ClassT *obj =
            GetNativeInstance(objthis); // ネイティブインスタンスポインタ取得
if(!obj) {
    obj = new ClassT(objthis); // ない場合は生成する
    SetNativeInstance(
        objthis, obj); // objthis に obj をネイティブインスタンスとして登録する
}
obj->reset();
return obj;
}
// デストラクタ（実際のメソッドが呼ばれた後に呼ばれる）
~NCB_GET_INSTANCE_HOOK_CLASS() {}
}
;

// フックつきアタッチ
NCB_ATTACH_CLASS_WITH_HOOK(layerExImage, Layer) {
    // lut(BYTE*) は TJS から呼べないので登録しない（上流も未登録）。
    NCB_METHOD(light);
    NCB_METHOD(colorize);
    NCB_METHOD(modulate);
    NCB_METHOD(noise);
    NCB_METHOD(generateWhiteNoise);
}

static void InitPluginLayerExImage() { TVPAddImportantLog(ttstr(copyright)); }

NCB_PRE_REGIST_CALLBACK(InitPluginLayerExImage);
