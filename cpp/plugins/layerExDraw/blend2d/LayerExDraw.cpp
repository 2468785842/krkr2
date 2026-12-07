#include <algorithm>
#include <cassert>
#include <functional>
#include <memory>
#include <string>
#include <cstring>
#include "ncbind.hpp"
#include "LayerExDraw.hpp"
#include "log/TVPLog.h"

#include "BinaryStream.h"
#include "FontImpl.h"

#include <vector>
#include <cstdio>
#include <cmath>
#include <freetype/freetype.h>


namespace {
    BLResult loadFontData(BLFontData &font, tTJSBinaryStream &stream) {
        BLArray<uint8_t> bytes;
        uint8_t *buffer = nullptr;
        BLResult result =
            bytes.modifyOp(BL_MODIFY_OP_ASSIGN_FIT, stream.GetSize(), &buffer);
        if(result != BL_SUCCESS)
            return result;
        stream.ReadBuffer(buffer, stream.GetSize());
        // This overload retains the array storage; the raw-pointer overload
        // only borrows it and must not outlive the source buffer.
        return font.createFromData(bytes);
    }
} // namespace

#define NCB_MODULE_NAME TJS_W("layerExDraw.dll")

extern void TVPGetAllFontList(std::vector<ttstr> &list);

// プライベートフォント（addPrivateFont / 既定フォント）。getFontList の対象。
static std::vector<BLFontData> bl_font_data_vec;
static std::vector<BLFontFace> bl_font_face_vec;
static std::vector<ttstr> bl_font_face_name; // 方便一点吧

// 描画のために遅延ロードしたシステムフォント。getFontList には出さない
// （システムフォント一覧は TVPGetAllFontList 側が返す）。
static std::vector<BLFontData> bl_lazy_font_data_vec;
static std::vector<BLFontFace> bl_lazy_font_face_vec;
static std::vector<ttstr> bl_lazy_font_face_name;

/**
 * フォントデータを読み込み、含まれる全フェイスを登録する。
 */
static void registerFontFaces(const BLFontData &data,
                              std::vector<BLFontData> &dataStore,
                              std::vector<BLFontFace> &faceStore,
                              std::vector<ttstr> &nameStore,
                              const ttstr *aliasName = nullptr) {
    dataStore.push_back(data);
    for(int i = 0; i < data.faceCount(); i++) {
        BLFontFace face;
        if(face.createFromData(data, i) != BL_SUCCESS)
            continue;
        faceStore.push_back(face);
        if(aliasName && i == 0) {
            // ゲーム側が別名で指定している場合に備えて、要求された名前でも引ける
            nameStore.push_back(*aliasName);
        } else {
            const BLString &name = face.familyName();
            nameStore.emplace_back(name.data(), name.size());
        }
    }
}

void initGdiPlus() {
    const std::unique_ptr<tTJSBinaryStream> stream{ TVPCreateFontStream(
        TVPGetDefaultFontName()) };
    if(stream) {
        BLFontData bl_font_data;
        BLResult stat = loadFontData(bl_font_data, *stream);
        if(stat != BL_SUCCESS) {
            TVPThrowExceptionMessage(TJS_W("blend2d cannot load:%1"),
                                     TVPGetDefaultFontName());
        }
        registerFontFaces(bl_font_data, bl_font_data_vec, bl_font_face_vec,
                          bl_font_face_name);
    }
}

// GDI+ 終了
void deInitGdiPlus() {
    bl_font_data_vec.clear();
    bl_font_face_vec.clear();
    bl_font_face_name.clear();
    bl_lazy_font_data_vec.clear();
    bl_lazy_font_face_vec.clear();
    bl_lazy_font_face_name.clear();
}

/**
 * 指定ファミリー名のフェイスを探す。見つからなければエンジンから
 * 遅延ロードを試みる。エンジンが名前を知らない場合は空を返す。
 */
static BLFontFace findFontFace(const ttstr &familyName) {
    for(size_t i = 0; i < bl_font_face_name.size(); i++) {
        if(bl_font_face_name[i] == familyName)
            return bl_font_face_vec[i];
    }
    for(size_t i = 0; i < bl_lazy_font_face_name.size(); i++) {
        if(bl_lazy_font_face_name[i] == familyName)
            return bl_lazy_font_face_vec[i];
    }
    // TVPCreateFontStream は未知の名前で既定フォントへフォールバックするため、
    // 実在するかどうかは TVPFindFont で先に確かめる。
    if(!TVPFindFont(familyName))
        return BLFontFace();

    const std::unique_ptr<tTJSBinaryStream> stream{ TVPCreateFontStream(
        familyName) };
    if(!stream)
        return BLFontFace();

    BLFontData data;
    if(loadFontData(data, *stream) != BL_SUCCESS)
        return BLFontFace();

    registerFontFaces(data, bl_lazy_font_data_vec, bl_lazy_font_face_vec,
                      bl_lazy_font_face_name, &familyName);
    for(size_t i = 0; i < bl_lazy_font_face_name.size(); i++) {
        if(bl_lazy_font_face_name[i] == familyName)
            return bl_lazy_font_face_vec[i];
    }
    return BLFontFace();
}

static bool isFontAvailable(const ttstr &familyName) {
    return !findFontFace(familyName).empty();
}

/**
 * 画像読み込み処理
 * @param name ファイル名
 * @return 画像情報
 */
BLImage loadImage(const tjs_char *name) // 以后应该要让krkr内核进行图像解码
{
    BLImage image;
    ttstr filename = TVPGetPlacedPath(name);
    if(filename.length()) {
        tTJSBinaryStream *in =
            TVPCreateBinaryStreamForRead(filename, TJS_W(""));
        if(in) {
            std::vector<tjs_uint8> fileData(in->GetSize());
            if(!fileData.empty()) {
                in->ReadBuffer(fileData.data(), fileData.size());
                image.readFromData(fileData.data(), fileData.size());
            }
            delete in;
        }
    }
    return image;
}

// --------------------------------------------------------
// フォント情報
// --------------------------------------------------------

/**
 * プライベートフォントの追加
 * @param fontFileName フォントファイル名
 */
void GdiPlus::addPrivateFont(const tjs_char *fontFileName) {
    ttstr filename = TVPGetPlacedPath(fontFileName);
    if(filename.length()) {
        std::unique_ptr<tTJSBinaryStream> in{ TVPCreateBinaryStreamForRead(
            filename, TJS_W("")) };
        if(in) {
            BLFontData bl_font_data;
            BLResult stat = loadFontData(bl_font_data, *in);
            if(stat != BL_SUCCESS) {
                TVPThrowExceptionMessage(TJS_W("blend2d cannot load:%1"),
                                         fontFileName);
            }
            registerFontFaces(bl_font_data, bl_font_data_vec, bl_font_face_vec,
                              bl_font_face_name);
            return;
        }
    }
    TVPThrowExceptionMessage(TJS_W("cannot open:%1"), fontFileName);
}

/**
 * フォント一覧の取得
 * @param privateOnly true ならプライベートフォントのみ取得
 */
tTJSVariant GdiPlus::getFontList(bool privateOnly) {
    iTJSDispatch2 *array = TJSCreateArrayObject();

    // 获取系统字体 直接用TVPFont的数据即可
    if(!privateOnly) {
        std::vector<ttstr> ret;
        TVPGetAllFontList(ret);
        for(auto ftN : ret) {
            if(!ftN.IsEmpty()) {
                tTJSVariant vname(ftN), *param = &vname;
                array->FuncCall(0, TJS_W("add"), NULL, 0, 1, &param, array);
            }
        }
    }

    // BLFontManager已保存字体
    for(const auto &i : bl_font_face_name) {
        if(i.length()) {
            tTJSVariant vname(i), *param = &vname;
            array->FuncCall(0, TJS_W("add"), NULL, 0, 1, &param, array);
        }
    }

    tTJSVariant ret(array, array);
    array->Release();
    return ret;
}

// --------------------------------------------------------
// フォント情報
// --------------------------------------------------------

/**
 * コンストラクタ
 */
FontInfo::FontInfo() :
    emSize(12), style(0), gdiPlusUnsupportedFont(false),
    forceSelfPathDraw(false), propertyModified(true) {}

/**
 * コンストラクタ
 * @param familyName フォントファミリー
 * @param emSize フォントのサイズ
 * @param style フォントスタイル
 */
FontInfo::FontInfo(const tjs_char *familyName, tjs_real emSize, tjs_int style) :
    gdiPlusUnsupportedFont(false), forceSelfPathDraw(false),
    propertyModified(true) {
    setFamilyName(familyName);
    setEmSize(emSize);
    setStyle(style);
}

/**
 * コピーコンストラクタ
 */
FontInfo::FontInfo(const FontInfo &orig) :
    emSize(orig.emSize), style(orig.style),
    gdiPlusUnsupportedFont(orig.gdiPlusUnsupportedFont),
    forceSelfPathDraw(orig.forceSelfPathDraw), propertyModified(true) {
    if(!orig.familyName.IsEmpty()) {
        setFamilyName(orig.familyName.c_str());
    }
}

/**
 * デストラクタ
 */
FontInfo::~FontInfo() { clear(); }

/**
 * フォント情報のクリア
 */
void FontInfo::clear() {
    if(this->ftFace) {
        FT_Done_Face(this->ftFace);
        this->ftFace = nullptr;
    }
    buffer.reset();
    this->familyName = "";
    this->gdiPlusUnsupportedFont = false;
    this->propertyModified = true;
}

// emSize は GDI+ の UnitPixel と同様にピクセル指定
static void updateFtPixelSize(FT_Face face, tjs_real size) {
    if(!face)
        return;
    const FT_UInt pixelSize =
        static_cast<FT_UInt>(std::max(1.0, std::floor(size + 0.5)));
    FT_Set_Pixel_Sizes(face, 0, pixelSize);
}

void FontInfo::setEmSize(tjs_real size) {
    emSize = size;
    propertyModified = true;
    updateFtPixelSize(ftFace, emSize);
}

/**
 * フォントの指定
 */
void FontInfo::setFamilyName(const tjs_char *familyName) {
    if(forceSelfPathDraw) {
        propertyModified = true;
        clear();
        gdiPlusUnsupportedFont = true;
        if(familyName)
            this->familyName = familyName;
        if(!this->familyName.IsEmpty()) {
            const std::unique_ptr<tTJSBinaryStream> stream{ TVPCreateFontStream(
                this->familyName) };
            if(stream) {
                const auto bufferSize = static_cast<FT_Long>(stream->GetSize());
                buffer = std::make_unique<FT_Byte[]>(bufferSize);
                stream->ReadBuffer(buffer.get(), bufferSize);
                if(FT_New_Memory_Face(TVPGetFontLibrary(), buffer.get(),
                                      bufferSize, 0, &ftFace) == 0) {
                    updateFtPixelSize(ftFace, emSize);
                } else {
                    buffer.reset();
                    ftFace = nullptr;
                }
            }
        }
        return;
    }

    if(!familyName)
        return;
    if(this->familyName == familyName && (ftFace || !gdiPlusUnsupportedFont))
        return;

    propertyModified = true;
    clear();
    this->familyName = familyName;

    // GDI+ の FontFamily::IsAvailable() に相当する判定。未知のフォント名では
    // パス描画にフォールバックする（TVPCreateFontStream は既定フォントへ
    // フォールバックするので、実在確認は TVPFindFont で行う）。
    gdiPlusUnsupportedFont = !isFontAvailable(this->familyName);

    const std::unique_ptr<tTJSBinaryStream> stream{ TVPCreateFontStream(
        this->familyName) };
    if(!stream)
        return;

    const auto bufferSize = static_cast<FT_Long>(stream->GetSize());
    buffer = std::make_unique<FT_Byte[]>(bufferSize);
    stream->ReadBuffer(buffer.get(), bufferSize);
    if(FT_New_Memory_Face(TVPGetFontLibrary(), buffer.get(), bufferSize, 0,
                          &ftFace) != 0) {
        buffer.reset();
        ftFace = nullptr;
        return;
    }
    updateFtPixelSize(ftFace, emSize);
}

void FontInfo::setForceSelfPathDraw(bool state) {
    forceSelfPathDraw = state;
    this->setFamilyName(familyName.c_str());
}

bool FontInfo::getForceSelfPathDraw() const { return forceSelfPathDraw; }

bool FontInfo::getSelfPathDraw() const {
    return forceSelfPathDraw || gdiPlusUnsupportedFont;
}

void FontInfo::updateSizeParams() const {
    if(!propertyModified)
        return;

    propertyModified = false;

    if(ftFace) {
        if(!ftFace->size)
            return;
        FT_Fixed scale = ftFace->size->metrics.y_scale;
        ascent = static_cast<float>(FT_MulFix(ftFace->ascender, scale)) / 64.0f;
        descent =
            static_cast<float>(FT_MulFix(ftFace->descender, scale)) / 64.0f;
        lineSpacing =
            static_cast<float>(FT_MulFix(ftFace->height, scale)) / 64.0f;
        ascentLeading = (lineSpacing - ascent) / 2.0f;
        descentLeading = -ascentLeading;
        return;
    }

    BLFont _font = getBLFont();
    if(!_font.empty()) {
        BLFontMetrics metrics = _font.metrics();
        ascent = metrics.ascent;
        descent = metrics.descent;
        // lineGap だけでは行高にならない（GDI+ の tmHeight / FT height に相当）
        lineSpacing = metrics.ascent + metrics.descent + metrics.lineGap;
        ascentLeading = (lineSpacing - ascent - descent) / 2.0f;
        descentLeading = -ascentLeading;
        return;
    }

    ascent = emSize * 0.8f;
    descent = emSize * 0.2f;
    lineSpacing = emSize * 1.2f;
    ascentLeading = 0;
    descentLeading = 0;
}


tjs_real FontInfo::getAscent() const {
    this->updateSizeParams();
    return ascent;
}


tjs_real FontInfo::getDescent() const {
    this->updateSizeParams();
    return descent;
}

tjs_real FontInfo::getAscentLeading() const {
    this->updateSizeParams();
    return ascentLeading;
}


tjs_real FontInfo::getDescentLeading() const {
    this->updateSizeParams();
    return descentLeading;
}

tjs_real FontInfo::getLineSpacing() const {
    this->updateSizeParams();
    return lineSpacing;
}

BLFont FontInfo::getBLFont() const {
    BLFont _font;
    // 見つからない場合に別フォント（既定フォント）で代用すると、指定と違う
    // 字形が描かれてしまう。呼び出し側は空を「描画不可」として扱う。
    BLFontFace face = findFontFace(familyName);
    if(face.empty())
        return _font;

    _font.createFromFace(face, emSize);
    return _font;
}


// --------------------------------------------------------
// アピアランス情報
// --------------------------------------------------------

Appearance::Appearance() {}

Appearance::~Appearance() { clear(); }
Appearance *Appearance::Clone() const {
    Appearance *newItm = new Appearance();
    for(auto itm : drawInfos) {
        DrawInfo newdraw(itm);
        newItm->drawInfos.push_back(newdraw);
    }
    return newItm;
}

/**
 * 情報のクリア
 */
void Appearance::clear() {
    drawInfos.clear();

    // customLineCapsも削除
    // std::vector<CustomLineCap*>::const_iterator i = customLineCaps.begin();
    // while (i != customLineCaps.end()) {
    //	delete *i;
    //	i++;
    //}
    // customLineCaps.clear();
}


// --------------------------------------------------------
// 各型変換処理
// --------------------------------------------------------

extern bool IsArray(const tTJSVariant &var);

/**
 * 座標情報の生成
 */
extern PointF getPoint(const tTJSVariant &var);

/**
 * 点の配列を取得
 */
static void getPoints(const tTJSVariant &var, std::vector<PointF> &points) {
    ncbPropAccessor info(var);
    int c = info.GetArrayCount();
    for(int i = 0; i < c; i++) {
        tTJSVariant p;
        if(info.checkVariant(i, p)) {
            points.push_back(getPoint(p));
        }
    }
}

static void getPoints(ncbPropAccessor &info, int n,
                      std::vector<PointF> &points) {
    tTJSVariant var;
    if(info.checkVariant(n, var)) {
        getPoints(var, points);
    }
}

static void getPoints(ncbPropAccessor &info, const tjs_char *n,
                      std::vector<PointF> &points) {
    tTJSVariant var;
    if(info.checkVariant(n, var)) {
        getPoints(var, points);
    }
}

// -----------------------------

/**
 * 矩形情報の生成
 */
static RectF getRect(const tTJSVariant &var);

/**
 * 矩形の配列を取得
 */
static void getRects(const tTJSVariant &var, std::vector<RectF> &rects) {
    ncbPropAccessor info(var);
    int c = info.GetArrayCount();
    for(int i = 0; i < c; i++) {
        tTJSVariant p;
        if(info.checkVariant(i, p)) {
            rects.push_back(getRect(p));
        }
    }
}

// -----------------------------

/**
 * 実数の配列を取得
 */
static void getReals(const tTJSVariant &var, std::vector<tjs_real> &points) {
    ncbPropAccessor info(var);
    int c = info.GetArrayCount();
    for(int i = 0; i < c; i++) {
        points.push_back((tjs_real)info.getRealValue(i));
    }
}

static void getReals(ncbPropAccessor &info, int n,
                     std::vector<tjs_real> &points) {
    tTJSVariant var;
    if(info.checkVariant(n, var)) {
        getReals(var, points);
    }
}

static void getReals(ncbPropAccessor &info, const tjs_char *n,
                     std::vector<tjs_real> &points) {
    tTJSVariant var;
    if(info.checkVariant(n, var)) {
        getReals(var, points);
    }
}

// -----------------------------

/**
 * 色の配列を取得
 */
static void getColors(const tTJSVariant &var, std::vector<tjs_uint32> &colors) {
    ncbPropAccessor info(var);
    int c = info.GetArrayCount();
    for(int i = 0; i < c; i++) {
        colors.push_back((tjs_uint32)info.getIntValue(i));
    }
}

static void getColors(ncbPropAccessor &info, int n,
                      std::vector<tjs_uint32> &colors) {
    tTJSVariant var;
    if(info.checkVariant(n, var)) {
        getColors(var, colors);
    }
}

static void getColors(ncbPropAccessor &info, const tjs_char *n,
                      std::vector<tjs_uint32> &colors) {
    tTJSVariant var;
    if(info.checkVariant(n, var)) {
        getColors(var, colors);
    }
}

static RectF calculateBounds(const std::vector<PointF> &points) {
    RectF bounds;
    if(!points.empty()) {
        tjs_real x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        for(size_t i = 1; i < points.size(); i++) {
            x0 = std::min(x0, points[i].x);
            y0 = std::min(y0, points[i].y);
            x1 = std::max(x1, points[i].x);
            y1 = std::max(y1, points[i].y);
        }
        bounds.reset(x0, y0, x1 - x0, y1 - y0);
    }
    return bounds;
}

namespace {

    struct GradientStopSpec {
        double offset;
        BLRgba32 color;
    };

    BLRgba32 lerpRgba(const BLRgba32 &a, const BLRgba32 &b, double t) {
        t = std::clamp(t, 0.0, 1.0);
        auto mix = [t](uint32_t x, uint32_t y) {
            return static_cast<uint32_t>(std::lround(
                static_cast<double>(x) +
                (static_cast<double>(y) - static_cast<double>(x)) * t));
        };
        return BLRgba32(mix(a.r(), b.r()), mix(a.g(), b.g()), mix(a.b(), b.b()),
                        mix(a.a(), b.a()));
    }

    // GDI+ の gammaCorrection は線形空間で補間する。blend2d は sRGB 空間で
    // 補間するので、中間ストップを足して近似する。
    double srgbToLinear(double c) {
        return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    }
    double linearToSrgb(double c) {
        return c <= 0.0031308 ? c * 12.92
                              : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
    }

    void resampleStopsLinear(std::vector<GradientStopSpec> &stops) {
        if(stops.size() < 2)
            return;
        std::vector<GradientStopSpec> out;
        const int kSubdiv = 16;
        for(size_t i = 0; i + 1 < stops.size(); i++) {
            const GradientStopSpec &s0 = stops[i];
            const GradientStopSpec &s1 = stops[i + 1];
            for(int k = 0; k < kSubdiv; k++) {
                const double t = static_cast<double>(k) / kSubdiv;
                GradientStopSpec s;
                s.offset = s0.offset + (s1.offset - s0.offset) * t;
                auto mix = [t](uint32_t x, uint32_t y) {
                    const double a = srgbToLinear(x / 255.0);
                    const double b = srgbToLinear(y / 255.0);
                    return static_cast<uint32_t>(
                        std::lround(linearToSrgb(a + (b - a) * t) * 255.0));
                };
                const uint32_t alpha = static_cast<uint32_t>(std::lround(
                    s0.color.a() +
                    (static_cast<double>(s1.color.a()) - s0.color.a()) * t));
                s.color = BLRgba32(mix(s0.color.r(), s1.color.r()),
                                   mix(s0.color.g(), s1.color.g()),
                                   mix(s0.color.b(), s1.color.b()), alpha);
                out.push_back(s);
            }
        }
        out.push_back(stops.back());
        stops.swap(out);
    }

    /**
     * GDI+ のブラシ共通パラメータを BLGradient のストップ列へ変換する。
     * @param color0 グラデーション始点（放射状なら中心色）
     * @param color1 グラデーション終点（放射状なら外周色）
     */
    void commonBrushParameter(ncbPropAccessor &info, BLGradient &gradient,
                              BLRgba32 color0, BLRgba32 color1) {
        std::vector<GradientStopSpec> stops{ { 0.0, color0 }, { 1.0, color1 } };
        tTJSVariant var;

        // SetBlend: 位置ごとに「終点色の割合」を指定する
        if(info.checkVariant(TJS_W("blend"), var)) {
            std::vector<tjs_real> factors;
            std::vector<tjs_real> positions;
            ncbPropAccessor binfo(var);
            if(IsArray(var)) {
                getReals(binfo, 0, factors);
                getReals(binfo, 1, positions);
            } else {
                getReals(binfo, TJS_W("blendFactors"), factors);
                getReals(binfo, TJS_W("blendPositions"), positions);
            }
            const size_t count = std::min(factors.size(), positions.size());
            if(count >= 2) {
                stops.clear();
                for(size_t i = 0; i < count; i++) {
                    stops.push_back(
                        { positions[i], lerpRgba(color0, color1, factors[i]) });
                }
            }
        }

        // SetBlendBellShape: focus をピークにした釣鐘状の補間
        if(info.checkVariant(TJS_W("blendBellShape"), var)) {
            ncbPropAccessor sinfo(var);
            double focus = 0.5, scale = 1.0;
            if(IsArray(var)) {
                focus = (tjs_real)sinfo.getRealValue(0);
                scale = (tjs_real)sinfo.getRealValue(1);
            } else {
                focus = (tjs_real)info.getRealValue(TJS_W("focus"));
                scale = (tjs_real)info.getRealValue(TJS_W("scale"));
            }
            focus = std::clamp(focus, 0.0, 1.0);
            scale = std::clamp(scale, 0.0, 1.0);
            const int kSteps = 24;
            stops.clear();
            for(int i = 0; i <= kSteps; i++) {
                const double p = static_cast<double>(i) / kSteps;
                double f = p <= focus
                    ? (focus > 0.0 ? p / focus : 1.0)
                    : (focus < 1.0 ? (1.0 - p) / (1.0 - focus) : 1.0);
                f = std::sin(f * kPi * 0.5);
                stops.push_back({ p, lerpRgba(color0, color1, f * scale) });
            }
        }

        // SetBlendTriangularShape: focus で終点色、両端で始点色
        if(info.checkVariant(TJS_W("blendTriangularShape"), var)) {
            ncbPropAccessor sinfo(var);
            double focus = 0.5, scale = 1.0;
            if(IsArray(var)) {
                focus = (tjs_real)sinfo.getRealValue(0);
                scale = (tjs_real)sinfo.getRealValue(1);
            } else {
                focus = (tjs_real)info.getRealValue(TJS_W("focus"));
                scale = (tjs_real)info.getRealValue(TJS_W("scale"));
            }
            focus = std::clamp(focus, 0.0, 1.0);
            scale = std::clamp(scale, 0.0, 1.0);
            stops.clear();
            stops.push_back({ 0.0, color0 });
            if(focus > 0.0 && focus < 1.0) {
                stops.push_back({ focus, lerpRgba(color0, color1, scale) });
            }
            stops.push_back({ 1.0, color0 });
        }

        // SetInterpolationColors: 色と位置を直接指定
        if(info.checkVariant(TJS_W("interpolationColors"), var)) {
            std::vector<tjs_uint32> colors;
            std::vector<tjs_real> positions;
            ncbPropAccessor binfo(var);
            if(IsArray(var)) {
                getColors(binfo, 0, colors);
                getReals(binfo, 1, positions);
            } else {
                getColors(binfo, TJS_W("presetColors"), colors);
                getReals(binfo, TJS_W("blendPositions"), positions);
            }
            const size_t count = std::min(colors.size(), positions.size());
            if(count > 0) {
                stops.clear();
                for(size_t i = 0; i < count; i++) {
                    stops.push_back({ positions[i], BLRgba32(colors[i]) });
                }
            }
        }

        if(info.checkVariant(TJS_W("useGammaCorrection"), var) && (bool)var) {
            resampleStopsLinear(stops);
        }

        gradient.resetStops();
        for(const auto &s : stops) {
            gradient.addStop(std::clamp(s.offset, 0.0, 1.0), s.color);
        }
    }

} // namespace

/**
 * ブラシの生成
 */
/**
 * GDI+ の HatchStyle をタイルパターンとして描く。
 *
 * GDI+ の各スタイルは固定ピクセルパターンで定義されており、blend2d に同等の
 * 組み込み機能はない。ここでは同じ「向き・密度・太さ」を持つパターンで近似する。
 * 完全一致は求めず、全スタイルがそれぞれ固有の見た目になることを保証する。
 */
BLImage createHatchPattern(HatchStyle style, BLRgba32 foreColor,
                           BLRgba32 backColor, int size = 8) {
    BLImage pattern(size, size, BL_FORMAT_PRGB32);
    BLContext ctx(pattern);

    ctx.setCompOp(BL_COMP_OP_SRC_COPY);
    ctx.setFillStyle(backColor);
    ctx.fillAll();

    ctx.setCompOp(BL_COMP_OP_SRC_OVER);
    ctx.setFillStyle(foreColor);

    // 斜線（step: 間隔, thick: 太さ, forward: ＼ 方向かどうか）
    auto diagonals = [&](int step, int thick, bool forward) {
        for(int i = -size; i < size; i += step) {
            for(int t = 0; t < thick; t++) {
                if(forward) {
                    ctx.fillTriangle(i + t, 0, i + t + 1, 0, i + t + size + 1,
                                     size);
                } else {
                    ctx.fillTriangle(i + t, size, i + t + 1, size,
                                     i + t + size + 1, 0);
                }
            }
        }
    };
    auto hLines = [&](int step, int thick) {
        for(int y = 0; y < size; y += step) {
            ctx.fillRect(0, y, size, thick);
        }
    };
    auto vLines = [&](int step, int thick) {
        for(int x = 0; x < size; x += step) {
            ctx.fillRect(x, 0, thick, size);
        }
    };
    auto dashes = [&](int step, int len, bool horizontal) {
        for(int i = 0; i < size; i += step) {
            for(int x = 0; x < size; x += len * 2) {
                if(horizontal)
                    ctx.fillRect(x, i, len, 1);
                else
                    ctx.fillRect(i, x, 1, len);
            }
        }
    };
    auto dots = [&](int step) {
        for(int y = 0; y < size; y += step) {
            for(int x = 0; x < size; x += step) {
                ctx.fillRect(x, y, 1, 1);
            }
        }
    };
    auto checker = [&](int cell) {
        for(int y = 0; y < size; y += cell) {
            for(int x = 0; x < size; x += cell) {
                if(((x / cell) + (y / cell)) % 2 == 0)
                    ctx.fillRect(x, y, cell, cell);
            }
        }
    };

    switch(style) {
        // --- 基本 ---
        case HatchStyleHorizontal:
            hLines(size / 2 ? size / 2 : 1, 1);
            break;
        case HatchStyleVertical:
            vLines(size / 2 ? size / 2 : 1, 1);
            break;
        case HatchStyleForwardDiagonal:
            diagonals(2, 1, true);
            break;
        case HatchStyleBackwardDiagonal:
            diagonals(2, 1, false);
            break;
        case HatchStyleCross:
            ctx.fillRect(0, size / 2, size, 1);
            ctx.fillRect(size / 2, 0, 1, size);
            break;
        case HatchStyleDiagonalCross:
            diagonals(2, 1, true);
            diagonals(2, 1, false);
            break;

        // --- 密度パターン（05% 〜 90%） ---
        case HatchStyle05Percent:
            dots(size);
            break;
        case HatchStyle10Percent:
            dots(size / 2 + 1);
            break;
        case HatchStyle20Percent:
            dots(size / 3 + 1);
            break;
        case HatchStyle25Percent:
            dots(size / 4 + 1);
            break;
        case HatchStyle30Percent:
            dots(3);
            break;
        case HatchStyle40Percent:
            dots(2);
            break;
        case HatchStyle50Percent:
            checker(1);
            break;
        case HatchStyle60Percent:
            checker(1);
            ctx.setCompOp(BL_COMP_OP_SRC_COPY);
            ctx.setFillStyle(backColor);
            dots(4);
            ctx.setCompOp(BL_COMP_OP_SRC_OVER);
            ctx.setFillStyle(foreColor);
            break;
        case HatchStyle70Percent:
            checker(1);
            hLines(2, 1);
            break;
        case HatchStyle75Percent:
            checker(1);
            hLines(1, 1);
            break;
        case HatchStyle80Percent:
            ctx.fillRect(0, 0, size, size);
            ctx.setCompOp(BL_COMP_OP_SRC_COPY);
            ctx.setFillStyle(backColor);
            dots(3);
            ctx.setCompOp(BL_COMP_OP_SRC_OVER);
            ctx.setFillStyle(foreColor);
            break;
        case HatchStyle90Percent:
            ctx.fillRect(0, 0, size, size);
            ctx.setCompOp(BL_COMP_OP_SRC_COPY);
            ctx.setFillStyle(backColor);
            dots(4);
            ctx.setCompOp(BL_COMP_OP_SRC_OVER);
            ctx.setFillStyle(foreColor);
            break;

        // --- 斜線バリエーション ---
        case HatchStyleLightDownwardDiagonal:
            diagonals(3, 1, false);
            break;
        case HatchStyleLightUpwardDiagonal:
            diagonals(3, 1, true);
            break;
        case HatchStyleDarkDownwardDiagonal:
            diagonals(3, 2, false);
            break;
        case HatchStyleDarkUpwardDiagonal:
            diagonals(3, 2, true);
            break;
        case HatchStyleWideDownwardDiagonal:
            diagonals(size, 1, false);
            break;
        case HatchStyleWideUpwardDiagonal:
            diagonals(size, 1, true);
            break;

        // --- 縦横バリエーション ---
        case HatchStyleLightVertical:
            vLines(size / 2, 1);
            break;
        case HatchStyleLightHorizontal:
            hLines(size / 2, 1);
            break;
        case HatchStyleNarrowVertical:
            vLines(2, 1);
            break;
        case HatchStyleNarrowHorizontal:
            hLines(2, 1);
            break;
        case HatchStyleDarkVertical:
            vLines(size / 2, 2);
            break;
        case HatchStyleDarkHorizontal:
            hLines(size / 2, 2);
            break;

        // --- 破線 ---
        case HatchStyleDashedDownwardDiagonal:
            diagonals(2, 1, false);
            ctx.setCompOp(BL_COMP_OP_SRC_COPY);
            ctx.setFillStyle(backColor);
            for(int y = 0; y < size; y += 4)
                ctx.fillRect(0, y, size, 2);
            ctx.setCompOp(BL_COMP_OP_SRC_OVER);
            ctx.setFillStyle(foreColor);
            break;
        case HatchStyleDashedUpwardDiagonal:
            diagonals(2, 1, true);
            ctx.setCompOp(BL_COMP_OP_SRC_COPY);
            ctx.setFillStyle(backColor);
            for(int y = 0; y < size; y += 4)
                ctx.fillRect(0, y, size, 2);
            ctx.setCompOp(BL_COMP_OP_SRC_OVER);
            ctx.setFillStyle(foreColor);
            break;
        case HatchStyleDashedHorizontal:
            dashes(3, 2, true);
            break;
        case HatchStyleDashedVertical:
            dashes(3, 2, false);
            break;

        // --- 装飾パターン ---
        case HatchStyleSmallConfetti:
            dots(3);
            ctx.fillRect(0, 0, 1, 1);
            break;
        case HatchStyleLargeConfetti:
            dots(4);
            ctx.fillRect(0, 0, 2, 2);
            ctx.fillRect(size / 2, size / 2, 2, 2);
            break;
        case HatchStyleZigZag:
            for(int y = 0; y < size; y += 4) {
                for(int x = 0; x < size; x += 2) {
                    const int off = ((x / 2) % 2) ? 1 : 0;
                    ctx.fillRect(x, y + off, 2, 1);
                }
            }
            break;
        case HatchStyleWave:
            for(int y = 0; y < size; y += 4) {
                for(int x = 0; x < size; x++) {
                    const int off = (x % 4 < 2) ? 0 : 1;
                    ctx.fillRect(x, y + off, 1, 1);
                }
            }
            break;
        case HatchStyleDiagonalBrick:
            for(int y = 0; y < size; y += 4) {
                hLines(4, 1);
                const int off = ((y / 4) % 2) ? size / 2 : 0;
                for(int x = 0; x < size; x += size / 2)
                    ctx.fillRect((x + off) % size, y, 1, 4);
            }
            break;
        case HatchStyleHorizontalBrick:
            for(int y = 0; y < size; y += 4) {
                ctx.fillRect(0, y, size, 1);
                const int off = ((y / 4) % 2) ? size / 2 : 0;
                for(int x = 0; x < size; x += size / 2)
                    ctx.fillRect((x + off) % size, y, 1, 4);
            }
            break;
        case HatchStyleWeave:
            for(int i = 0; i < size; i += 4) {
                ctx.fillRect(i, 0, 2, size);
                ctx.fillRect(0, i, size, 2);
            }
            break;
        case HatchStylePlaid:
            for(int i = 0; i < size; i += 4) {
                ctx.fillRect(i, 0, 2, size);
                ctx.fillRect(0, i, size, 2);
            }
            diagonals(size / 2, 1, true);
            break;
        case HatchStyleDivot:
            diagonals(4, 1, true);
            diagonals(4, 1, false);
            break;
        case HatchStyleDottedGrid:
            dots(size / 2);
            break;
        case HatchStyleDottedDiamond:
            diagonals(size / 2, 1, true);
            diagonals(size / 2, 1, false);
            dots(size / 2);
            break;
        case HatchStyleShingle:
            diagonals(4, 2, false);
            break;
        case HatchStyleTrellis:
            diagonals(3, 1, true);
            diagonals(3, 1, false);
            break;
        case HatchStyleSphere:
            ctx.fillCircle(size / 2.0, size / 2.0, size / 4.0);
            break;
        case HatchStyleSmallGrid:
            hLines(2, 1);
            vLines(2, 1);
            break;
        case HatchStyleSmallCheckerBoard:
            checker(2);
            break;
        case HatchStyleLargeCheckerBoard:
            checker(size / 2);
            break;
        case HatchStyleOutlinedDiamond:
            diagonals(size / 2, 1, true);
            diagonals(size / 2, 1, false);
            break;
        case HatchStyleSolidDiamond:
            ctx.fillTriangle(0, size / 2.0, size / 2.0, 0, size, size / 2.0);
            ctx.fillTriangle(0, size / 2.0, size / 2.0, size, size, size / 2.0);
            break;

        // GDI+ の総数マーカー。描画対象外なので斜線で埋める。
        // HatchStyleMin/Max/LargeGrid
        // は既存スタイルの別名なので個別に書かない。
        case HatchStyleTotal:
        default:
            diagonals(2, 1, true);
            break;
    }
    ctx.end();
    return pattern;
}
BLBrush *createBrush(const tTJSVariant colorOrBrush) {
    if(colorOrBrush.Type() != tvtObject) {
        // 纯色
        return new BLBrush((tjs_int)colorOrBrush);
    } else {
        // 種別ごとに作り分ける
        ncbPropAccessor info(colorOrBrush);
        BrushType type =
            (BrushType)info.getIntValue(TJS_W("type"), BrushTypeSolidColor);
        switch(type) {
            case BrushTypeSolidColor:
                return new BLBrush(
                    info.getIntValue(TJS_W("color"), 0xFFFFFFFF));
            case BrushTypeHatchFill: {
                HatchStyle hatchStyle = (HatchStyle)info.getIntValue(
                    TJS_W("hatchStyle"), HatchStyleHorizontal);
                BLRgba32 foreColor((tjs_uint32)info.getIntValue(
                    TJS_W("foreColor"), 0xFFFFFFFF));
                BLRgba32 backColor((tjs_uint32)info.getIntValue(
                    TJS_W("backColor"), 0xFF000000));
                return new BLBrush(
                    createHatchPattern(hatchStyle, foreColor, backColor));
            }
            case BrushTypeTextureFill: {
                ttstr imgname =
                    info.GetValue(TJS_W("image"), ncbTypedefs::Tag<ttstr>());
                BLImage image = loadImage(imgname.c_str());

                if(!image.empty()) {
                    BLPattern pattern(image);

                    WrapMode wrapMode = (WrapMode)info.getIntValue(
                        TJS_W("wrapMode"), WrapModeTile);
                    switch(wrapMode) {
                        case WrapModeTile:
                            pattern.setExtendMode(BL_EXTEND_MODE_REPEAT);
                            break;
                        case WrapModeTileFlipX:
                            pattern.setExtendMode(
                                BL_EXTEND_MODE_REFLECT_X_REPEAT_Y);
                            break;
                        case WrapModeTileFlipY:
                            pattern.setExtendMode(
                                BL_EXTEND_MODE_REPEAT_X_REFLECT_Y);
                            break;
                        case WrapModeTileFlipXY:
                            pattern.setExtendMode(BL_EXTEND_MODE_REFLECT);
                            break;
                        case WrapModeClamp:
                            pattern.setExtendMode(BL_EXTEND_MODE_PAD);
                            break;
                        default:
                            pattern.setExtendMode(BL_EXTEND_MODE_REPEAT);
                            break;
                    }

                    tTJSVariant dstRectVar;
                    if(info.checkVariant(TJS_W("dstRect"), dstRectVar)) {
                        RectF dstRect = getRect(dstRectVar);
                        if(dstRect.w > 0 && dstRect.h > 0 &&
                           (dstRect.x != 0 || dstRect.y != 0 ||
                            dstRect.w != image.width() ||
                            dstRect.h != image.height())) {
                            // dstRect
                            // は「元画像をこの矩形へ引き伸ばして貼る」指定。
                            // 先にスケールし、その後で原点を移す。
                            BLMatrix2D matrix = BLMatrix2D::makeScaling(
                                dstRect.w / image.width(),
                                dstRect.h / image.height());
                            matrix.transform(BLMatrix2D::makeTranslation(
                                dstRect.x, dstRect.y));
                            pattern.applyTransform(matrix);
                        }
                    }
                    return new BLBrush(pattern);
                }
                break;
            }
            case BrushTypePathGradient: {
                BLGradient gradient(BL_GRADIENT_TYPE_RADIAL);
                std::vector<PointF> points;
                getPoints(info, TJS_W("points"), points);
                if(points.empty())
                    TVPThrowExceptionMessage(TJS_W("must set poins"));

                RectF bounds = calculateBounds(points);
                // 外周円の中心と半径。focusScales があれば内側円を縮める。
                double cx = bounds.x + bounds.w / 2.0;
                double cy = bounds.y + bounds.h / 2.0;
                double radius = std::max(bounds.w, bounds.h) / 2.0;
                double innerRadius = 0.0;
                double focusX = cx, focusY = cy;

                tTJSVariant var;
                if(info.checkVariant(TJS_W("centerPoint"), var)) {
                    PointF cp = getPoint(var);
                    focusX = cp.x;
                    focusY = cp.y;
                }
                if(info.checkVariant(TJS_W("focusScales"), var)) {
                    ncbPropAccessor sinfo(var);
                    double sx = 0.0, sy = 0.0;
                    if(IsArray(var)) {
                        sx = (tjs_real)sinfo.getRealValue(0);
                        sy = (tjs_real)sinfo.getRealValue(1);
                    } else {
                        sx = (tjs_real)info.getRealValue(TJS_W("xScale"));
                        sy = (tjs_real)info.getRealValue(TJS_W("yScale"));
                    }
                    // GDI+ の focusScales は中心色が占める割合。blend2d では
                    // 内側円の半径として近似する。
                    innerRadius =
                        radius * std::clamp(std::min(sx, sy), 0.0, 1.0);
                }
                gradient.setValues(BLRadialGradientValues(
                    focusX, focusY, cx, cy, innerRadius, radius));

                WrapMode wrapMode = (WrapMode)info.getIntValue(
                    TJS_W("wrapMode"), WrapModeClamp);
                gradient.setExtendMode(wrapMode == WrapModeClamp
                                           ? BL_EXTEND_MODE_PAD
                                           : BL_EXTEND_MODE_REPEAT);

                BLRgba32 centerColor(0xFFFFFFFF);
                if(info.checkVariant(TJS_W("centerColor"), var)) {
                    centerColor = BLRgba32((tjs_uint32)(tjs_int)var);
                }
                BLRgba32 surroundColor = centerColor;
                if(info.checkVariant(TJS_W("surroundColors"), var)) {
                    std::vector<tjs_uint32> colors;
                    getColors(var, colors);
                    if(!colors.empty())
                        surroundColor = BLRgba32(colors[0]);
                }

                commonBrushParameter(info, gradient, centerColor,
                                     surroundColor);
                return new BLBrush(gradient);
            }
            case BrushTypeLinearGradient: {
                BLGradient gradient(BL_GRADIENT_TYPE_LINEAR);

                tTJSVariant var;
                if(info.checkVariant(TJS_W("point1"), var) &&
                   info.checkVariant(TJS_W("point2"), var)) {
                    PointF p1 = getPoint(var);
                    info.checkVariant(TJS_W("point2"), var);
                    PointF p2 = getPoint(var);
                    gradient.setValues(
                        BLLinearGradientValues(p1.x, p1.y, p2.x, p2.y));
                } else if(info.checkVariant(TJS_W("rect"), var)) {
                    RectF rect = getRect(var);
                    if(info.HasValue(TJS_W("angle"))) {
                        // 角度指定: 矩形中心を通る直線。長さは GDI+ と同じく
                        // 矩形の対角線長にして端まで色が乗るようにする。
                        double angle =
                            (tjs_real)info.getRealValue(TJS_W("angle"), 0);
                        double rad = angle * kPi / 180.0;
                        double cx = rect.x + rect.w / 2.0;
                        double cy = rect.y + rect.h / 2.0;
                        double length =
                            std::sqrt(rect.w * rect.w + rect.h * rect.h) / 2.0;
                        gradient.setValues(BLLinearGradientValues(
                            cx - std::cos(rad) * length,
                            cy - std::sin(rad) * length,
                            cx + std::cos(rad) * length,
                            cy + std::sin(rad) * length));
                    } else {
                        // 角度指定が無い場合は mode に従う
                        auto mode = (LinearGradientMode)info.getIntValue(
                            TJS_W("mode"), LinearGradientModeHorizontal);
                        double x0 = rect.x, y0 = rect.y;
                        double x1 = rect.x + rect.w, y1 = rect.y + rect.h;
                        switch(mode) {
                            case LinearGradientModeVertical:
                                gradient.setValues(
                                    BLLinearGradientValues(x0, y0, x0, y1));
                                break;
                            case LinearGradientModeForwardDiagonal:
                                gradient.setValues(
                                    BLLinearGradientValues(x0, y0, x1, y1));
                                break;
                            case LinearGradientModeBackwardDiagonal:
                                gradient.setValues(
                                    BLLinearGradientValues(x1, y0, x0, y1));
                                break;
                            case LinearGradientModeHorizontal:
                            default:
                                gradient.setValues(
                                    BLLinearGradientValues(x0, y0, x1, y0));
                                break;
                        }
                    }
                } else {
                    TVPThrowExceptionMessage(
                        TJS_W("must set point1,2 or rect"));
                }

                if(info.checkVariant(TJS_W("wrapMode"), var)) {
                    gradient.setExtendMode((WrapMode)(tjs_int)var ==
                                                   WrapModeClamp
                                               ? BL_EXTEND_MODE_PAD
                                               : BL_EXTEND_MODE_REPEAT);
                } else {
                    gradient.setExtendMode(BL_EXTEND_MODE_PAD);
                }

                BLRgba32 color1(
                    (tjs_uint32)(tjs_int)info.getIntValue(TJS_W("color1"), 0));
                BLRgba32 color2(
                    (tjs_uint32)(tjs_int)info.getIntValue(TJS_W("color2"), 0));

                commonBrushParameter(info, gradient, color1, color2);
                return new BLBrush(gradient);
            }
            default:
                TVPThrowExceptionMessage(TJS_W("invalid brush type"));
                break;
        }
    }
    return new BLBrush();
}

/**
 * ブラシの追加
 * @param colorOrBrush ARGB色指定またはブラシ情報（辞書）
 * @param ox 表示オフセットX
 * @param oy 表示オフセットY
 */
void Appearance::addBrush(tTJSVariant colorOrBrush, tjs_real ox, tjs_real oy) {
    drawInfos.push_back(DrawInfo(ox, oy, createBrush(colorOrBrush), 1));
}

/**
 * ペンの追加
 * @param colorOrBrush ARGB色指定またはブラシ情報（辞書）
 * @param widthOrOption ペン幅またはペン情報（辞書）
 * @param ox 表示オフセットX
 * @param oy 表示オフセットY
 */
void Appearance::addPen(tTJSVariant colorOrBrush, tTJSVariant widthOrOption,
                        tjs_real ox, tjs_real oy) {
    BLPen *pen = nullptr;
    tjs_real width = 1.0;
    if(colorOrBrush.Type() == tvtObject) {
        BLBrush *brush = createBrush(colorOrBrush);
        pen = new BLPen(brush, width);
        delete brush;
    } else {
        pen = new BLPen((tjs_uint32)(tjs_int)colorOrBrush, width);
    }
    if(widthOrOption.Type() != tvtObject) {
        pen->strokeWidth = ((tjs_real)(tjs_real)widthOrOption);
    } else {
        ncbPropAccessor info(widthOrOption);
        tjs_real penWidth = 1.0;
        tTJSVariant var;

        // SetWidth
        if(info.checkVariant(TJS_W("width"), var)) {
            penWidth = (tjs_real)(tjs_real)var;
        }
        pen->strokeWidth = penWidth;

        // SetAlignment / SetCompoundArray / SetDashCap は blend2d に相当機能が
        // ない（GDI+ はパス内側寄せ・複線・破線端形状を持つ）。無視する。
        // SetDashOffset
        if(info.checkVariant(TJS_W("dashOffset"), var)) {
            pen->strokeOptions.dashOffset = (tjs_real)(tjs_real)var;
        }

        // SetDashStyle
        // SetDashPattern
        if(info.checkVariant(TJS_W("dashStyle"), var)) {
            if(IsArray(var)) {
                std::vector<tjs_real> reals;
                getReals(var, reals);
                BLArray<double> bla;
                for(size_t i = 0; i < reals.size(); i++) {
                    bla.append(reals.at(i));
                }
                pen->strokeOptions.dashArray = bla;
            } else {
                DashStyle dashStyle = (DashStyle)(tjs_int)var;
                BLArray<double> bla;
                switch(dashStyle) {

                    case DashStyleSolid:
                        break;
                    case DashStyleDash:
                        bla.append(5.0f);
                        bla.append(3.0f);
                        break;
                    case DashStyleDot:
                        bla.append(1.0f);
                        bla.append(3.0f);
                        break;
                    case DashStyleDashDot:
                        bla.append(5.0f);
                        bla.append(3.0f);
                        bla.append(1.0f);
                        bla.append(3.0f);
                        break;
                    case DashStyleDashDotDot:
                        bla.append(5.0f);
                        bla.append(3.0f);
                        bla.append(1.0f);
                        bla.append(3.0f);
                        bla.append(1.0f);
                        bla.append(3.0f);
                        break;
                }
                pen->strokeOptions.dashArray = bla;
            }
        }

        // SetStartCap
        // SetCustomStartCap
        if(info.checkVariant(TJS_W("startCap"), var)) {
            BLStrokeCap retCap;
            BLPath custom;
            if(getLineCap(var, retCap, custom, penWidth)) {
                if(custom.empty())
                    pen->strokeOptions.startCap = retCap;
                else {
                    pen->startCapType = 1;
                    pen->startCap = custom;
                }
            }
        }

        // SetEndCap
        // SetCustomEndCap
        if(info.checkVariant(TJS_W("endCap"), var)) {
            BLStrokeCap retCap;
            BLPath custom;
            if(getLineCap(var, retCap, custom, penWidth)) {
                if(custom.empty())
                    pen->strokeOptions.endCap = retCap;
                else {
                    pen->endCapType = 1;
                    pen->endCap = custom;
                }
            }
        }

        // SetLineJoin
        if(info.checkVariant(TJS_W("lineJoin"), var)) {
            LineJoin lineJoin = (LineJoin)(tjs_int)var;
            switch(lineJoin) {
                case LineJoinMiter: {
                    pen->strokeOptions.join = BL_STROKE_JOIN_MITER_BEVEL;
                    break;
                }
                case LineJoinBevel: {
                    pen->strokeOptions.join = BL_STROKE_JOIN_BEVEL;
                    break;
                }
                case LineJoinRound: {
                    pen->strokeOptions.join = BL_STROKE_JOIN_ROUND;
                    break;
                }
                case LineJoinMiterClipped: {
                    pen->strokeOptions.join = BL_STROKE_JOIN_MITER_CLIP;
                    break;
                }
                default:
                    pen->strokeOptions.join = BL_STROKE_JOIN_MITER_CLIP;
            }
        }

        // SetMiterLimit
        if(info.checkVariant(TJS_W("miterLimit"), var)) {
            pen->strokeOptions.miterLimit = (tjs_real)(tjs_real)var;
        }
    }
    drawInfos.push_back(DrawInfo(ox, oy, pen, 0));
}

bool Appearance::getLineCap(tTJSVariant &in, BLStrokeCap &cap, BLPath &custom,
                            tjs_real pw) {
    switch(in.Type()) {
        case tvtVoid:
        case tvtInteger: {
            LineCap lcap = (LineCap)(tjs_int)in;
            switch(lcap) {
                case LineCapFlat: {
                    cap = BL_STROKE_CAP_BUTT;
                    break;
                }
                case LineCapRound: {
                    cap = BL_STROKE_CAP_ROUND;
                    break;
                }
                case LineCapSquare: {
                    cap = BL_STROKE_CAP_SQUARE;
                    break;
                }
                case LineCapTriangle: {
                    cap = BL_STROKE_CAP_TRIANGLE;
                    break;
                }
                default: {
                    cap = BL_STROKE_CAP_BUTT;
                    break;
                }
            }
            break;
        }
        case tvtObject: {
            ncbPropAccessor info(in);
            // GDI+ の AdjustableArrowCap(height, width, filled) と同じく、
            // 指定値はペン幅とは独立した絶対値。未指定時のみペン幅を使う。
            tjs_real width = pw, height = pw;
            tTJSVariant var;
            if(info.checkVariant(TJS_W("width"), var))
                width = (tjs_real)(tjs_real)var;
            if(info.checkVariant(TJS_W("height"), var))
                height = (tjs_real)(tjs_real)var;
            bool filled = (bool)info.getIntValue(TJS_W("filled"), 1);

            // 矢印は「線の終点を頂点に、進行方向の逆へ広がる」形。
            // ローカル座標では原点が終点、-Y が進行方向。
            if(filled) {
                custom.moveTo(-width / 2, -height);
                custom.lineTo(0, 0);
                custom.lineTo(width / 2, -height);
                custom.close();
            } else {
                custom.moveTo(-width / 2, -height);
                custom.lineTo(0, 0);
                custom.lineTo(width / 2, -height);
            }
        } break;
        default:
            return false;
    }
    return true;
}

Path::Path() {}

Path::~Path() {}

/**
 * 現在の図形を閉じずに次の図形を開始します
 */
void Path::startFigure() { figureStarted = true; }

/**
 * 現在の図形を閉じます
 */
void Path::closeFigure() { path.close(); }

/**
 * 円弧の描画
 * @param x 左上座標
 * @param y 左上座標
 * @param width 横幅
 * @param height 縦幅
 * @param startAngle 時計方向円弧開始位置
 * @param sweepAngle 描画角度
 */
void Path::drawArc(tjs_real x, tjs_real y, tjs_real width, tjs_real height,
                   tjs_real startAngle, tjs_real sweepAngle) {
    float startRad = startAngle * kPi / 180.0f;
    float sweepRad = sweepAngle * kPi / 180.0f;
    float rx = width / 2.0f;
    float ry = height / 2.0f;
    float cx = x + rx;
    float cy = y + ry;
    path.arcTo(cx, cy, rx, ry, startRad, sweepRad);
}

/**
 * ベジェ曲線の描画
 * @param app アピアランス
 * @param x1
 * @param y1
 * @param x2
 * @param y2
 * @param x3
 * @param y3
 * @param x4
 * @param y4
 */
void Path::drawBezier(tjs_real x1, tjs_real y1, tjs_real x2, tjs_real y2,
                      tjs_real x3, tjs_real y3, tjs_real x4, tjs_real y4) {
    if(!figureStarted) {
        path.moveTo(x1, y1);
        figureStarted = true;
    }
    path.cubicTo(x2, y2, x3, y3, x4, y4);
}

/**
 * 連続ベジェ曲線の描画
 * @param app アピアランス
 * @param points 点の配列
 */
void Path::drawBeziers(tTJSVariant points) {
    std::vector<PointF> ps;
    getPoints(points, ps);

    if(ps.size() < 4 || (ps.size() - 1) % 3 != 0)
        return;

    if(!figureStarted && !ps.empty()) {
        path.moveTo(ps[0].x, ps[0].y);
        figureStarted = true;
    }

    for(size_t i = 1; i < ps.size(); i += 3) {
        if(i + 2 < ps.size()) {
            path.cubicTo(ps[i].x, ps[i].y, ps[i + 1].x, ps[i + 1].y,
                         ps[i + 2].x, ps[i + 2].y);
        }
    }
}

/**
 * Closed cardinal spline の描画
 * @param app アピアランス
 * @param points 点の配列
 */
void Path::drawClosedCurve(tTJSVariant points) {
    drawClosedCurve2(points, 0.5);
}

/**
 * Closed cardinal spline の描画
 * @param app アピアランス
 * @param points 点の配列
 * @pram tension tension
 */
void Path::drawClosedCurve2(tTJSVariant points, tjs_real tension) {
    std::vector<PointF> ps;
    getPoints(points, ps);
    if(ps.size() < 2)
        return;

    // 计算Cardinal spline控制点
    for(size_t i = 0; i < ps.size(); i++) {
        PointF p0 = ps[(i + ps.size() - 1) % ps.size()];
        PointF p1 = ps[i];
        PointF p2 = ps[(i + 1) % ps.size()];
        PointF p3 = ps[(i + 2) % ps.size()];

        // Cardinal spline公式
        PointF cp1 = p1 + (p2 - p0) * tension / 3.0;
        PointF cp2 = p2 - (p3 - p1) * tension / 3.0;

        if(i == 0) {
            path.moveTo(p1.x, p1.y);
            figureStarted = true;
        }
        path.cubicTo(cp1.x, cp1.y, cp2.x, cp2.y, p2.x, p2.y);
    }

    path.close();
}

/**
 * cardinal spline の描画
 * @param app アピアランス
 * @param points 点の配列
 */
void Path::drawCurve(tTJSVariant points) { drawCurve3(points, 0.5f, 0, -1); }

/**
 * cardinal spline の描画
 * @param app アピアランス
 * @param points 点の配列
 * @parma tension tension
 */
void Path::drawCurve2(tTJSVariant points, tjs_real tension) {
    drawCurve3(points, tension, 0, -1);
}

/**
 * cardinal spline の描画
 * @param app アピアランス
 * @param points 点の配列
 * @param offset
 * @param numberOfSegments
 * @param tension tension
 */
void Path::drawCurve3(tTJSVariant points, int offset, int numberOfSegments,
                      tjs_real tension) {
    std::vector<PointF> ps;
    getPoints(points, ps);
    if(ps.size() < 2)
        return;

    if(numberOfSegments < 0)
        numberOfSegments = (int)ps.size() - 1;
    if(offset < 0 || offset + numberOfSegments >= (int)ps.size())
        return;

    if(!figureStarted && offset < ps.size()) {
        path.moveTo(ps[offset].x, ps[offset].y);
        figureStarted = true;
    }

    for(int i = offset; i < offset + numberOfSegments; i++) {
        PointF p0 = (i > 0) ? ps[i - 1] : ps[i];
        PointF p1 = ps[i];
        PointF p2 = ps[i + 1];
        PointF p3 = (i + 2 < ps.size()) ? ps[i + 2] : ps[i + 1];

        PointF cp1 = p1 + (p2 - p0) * tension / 3.0f;
        PointF cp2 = p2 - (p3 - p1) * tension / 3.0f;

        path.cubicTo(cp1.x, cp1.y, cp2.x, cp2.y, p2.x, p2.y);
    }
}

/**
 * 円錐の描画
 * @param x 左上座標
 * @param y 左上座標
 * @param width 横幅
 * @param height 縦幅
 * @param startAngle 時計方向円弧開始位置
 * @param sweepAngle 描画角度
 */
void Path::drawPie(tjs_real x, tjs_real y, tjs_real width, tjs_real height,
                   tjs_real startAngle, tjs_real sweepAngle) {
    float rx = width / 2.0f;
    float ry = height / 2.0f;
    float cx = x + rx;
    float cy = y + ry;

    float startRad = startAngle * kPi / 180.0f;
    float sweepRad = sweepAngle * kPi / 180.0f;
    float endRad = startRad + sweepRad;

    // 移动到中心
    path.moveTo(cx, cy);
    figureStarted = true;

    // 画到起始点
    float startX = cx + rx * cos(startRad);
    float startY = cy + ry * sin(startRad);
    path.lineTo(startX, startY);

    // 画圆弧
    path.arcTo(cx, cy, rx, ry, startRad, sweepRad);

    // 回到中心并闭合
    path.lineTo(cx, cy);
    path.close();
}

/**
 * 楕円の描画
 * @param app アピアランス
 * @param x
 * @param y
 * @param width
 * @param height
 */
void Path::drawEllipse(tjs_real x, tjs_real y, tjs_real width,
                       tjs_real height) {
    float cx = x + width / 2.0f;
    float cy = y + height / 2.0f;
    float rx = width / 2.0f;
    float ry = height / 2.0f;

    BLEllipse ellipse(cx, cy, rx, ry);
    path.addEllipse(ellipse);
    figureStarted = false; // 椭圆是独立图形
}

/**
 * 線分の描画
 * @param app アピアランス
 * @param x1 始点X座標
 * @param y1 始点Y座標
 * @param x2 終点X座標
 * @param y2 終点Y座標
 */
void Path::drawLine(tjs_real x1, tjs_real y1, tjs_real x2, tjs_real y2) {
    if(!figureStarted) {
        path.moveTo(x1, y1);
        figureStarted = true;
    } else {
        path.lineTo(x1, y1);
    }
    path.lineTo(x2, y2);
}

/**
 * 連続線分の描画
 * @param app アピアランス
 * @param points 点の配列
 */
void Path::drawLines(tTJSVariant points) {
    std::vector<PointF> ps;
    getPoints(points, ps);
    if(ps.empty())
        return;

    if(!figureStarted) {
        path.moveTo(ps[0].x, ps[0].y);
        figureStarted = true;
    }

    for(size_t i = 1; i < ps.size(); i++) {
        path.lineTo(ps[i].x, ps[i].y);
    }
}

/**
 * 多角形の描画
 * @param app アピアランス
 * @param points 点の配列

 */
void Path::drawPolygon(tTJSVariant points) {
    std::vector<PointF> ps;
    getPoints(points, ps);
    if(ps.empty())
        return;

    path.moveTo(ps[0].x, ps[0].y);
    figureStarted = true;

    for(size_t i = 1; i < ps.size(); i++) {
        path.lineTo(ps[i].x, ps[i].y);
    }

    path.close();
}

/**
 * 矩形の描画
 * @param app アピアランス
 * @param x
 * @param y
 * @param width
 * @param height
 */
void Path::drawRectangle(tjs_real x, tjs_real y, tjs_real width,
                         tjs_real height) {
    BLRect rect(x, y, width, height);
    path.addRect(rect, BL_GEOMETRY_DIRECTION_CW);
    figureStarted = false;
}

/**
 * 複数矩形の描画
 * @param app アピアランス
 * @param rects 矩形情報の配列
 */
void Path::drawRectangles(tTJSVariant rects) {
    std::vector<RectF> rs;
    getRects(rects, rs);

    for(const auto &rect : rs) {
        path.addRect(BLRect(rect.x, rect.y, rect.w, rect.h),
                     BL_GEOMETRY_DIRECTION_CW);
    }
    figureStarted = false;
}

// --------------------------------------------------------
// フォント描画系
// --------------------------------------------------------

void LayerExDraw::updateRect(RectF &rect) {
    if(!updateWhenDraw)
        return;
    // 空矩形を渡すと tTJSNI_BaseLayer::Update が交差判定で即 return し、
    // 描画したのに画面が更新されない。clip と交差させた実領域を渡す。
    tTVPRect rc(static_cast<tjs_int>(std::floor(rect.x)),
                static_cast<tjs_int>(std::floor(rect.y)),
                static_cast<tjs_int>(std::ceil(rect.x + rect.w)),
                static_cast<tjs_int>(std::ceil(rect.y + rect.h)));
    const BLRectI clip = currentClipRect();
    rc.left = std::max(rc.left, clip.x);
    rc.top = std::max(rc.top, clip.y);
    rc.right = std::min(rc.right, clip.x + static_cast<tjs_int>(clip.w));
    rc.bottom = std::min(rc.bottom, clip.y + static_cast<tjs_int>(clip.h));
    if(rc.right <= rc.left || rc.bottom <= rc.top)
        return;
    _this->Update(rc);
}

/**
 * コンストラクタ
 */
LayerExDraw::LayerExDraw(DispatchT obj) :
    layerExBase_GL(obj), width(-1), height(-1), pitch(0), buffer(NULL),
    bitmap(NULL), context(NULL), metaGraphics(NULL), clipLeft(-1), clipTop(-1),
    clipWidth(-1), clipHeight(-1), smoothingMode(SmoothingModeAntiAlias),
    textRenderingHint(TextRenderingHintAntiAlias), updateWhenDraw(true) {
    viewTransform.reset();
    transform.reset();
}

/**
 * デストラクタ
 */
LayerExDraw::~LayerExDraw() {
    destroyRecord();
    if(context) {
        context->end();
        delete context;
    }
    if(bitmap)
        delete bitmap;
}

BLRectI LayerExDraw::currentClipRect() const {
    if(clipWidth < 0 || clipHeight < 0 || !bitmap)
        return BLRectI(0, 0, std::max(0, width), std::max(0, height));

    const int l = std::max(0, clipLeft);
    const int t = std::max(0, clipTop);
    const int r = std::min(static_cast<int>(width), clipLeft + clipWidth);
    const int b = std::min(static_cast<int>(height), clipTop + clipHeight);
    return BLRectI(l, t, std::max(0, r - l), std::max(0, b - t));
}

/**
 * BLContext::end() は実装を破棄して状態も失うため、描画先に接続し直して
 * clip と現在のトランスフォームを毎回適用する。
 */
void LayerExDraw::beginContext(BLImage *target) {
    if(!context || !target)
        return;
    context->begin(*target);
    context->setCompOp(BL_COMP_OP_SRC_OVER);
    // clip は単位行列のまま設定し、レイヤ画素座標で固定する。
    // clip が明示されていない場合のみレイヤ全面を使う。
    const BLRectI clip = currentClipRect();
    if(clipWidth >= 0 && clipHeight >= 0)
        context->clipToRect(BLRect(clip.x, clip.y, clip.w, clip.h));
    context->setTransform(calcTransform);
}

void LayerExDraw::reset() {
    layerExBase_GL::reset();
    if(!(context && width == _width && height == _height && pitch == _pitch &&
         buffer == _buffer)) {
        if(context) {
            context->end();
            delete context;
            context = NULL;
        }
        if(bitmap) {
            delete bitmap;
            bitmap = NULL;
        }
        width = _width;
        height = _height;
        pitch = _pitch;
        buffer = _buffer;
        // ソフトウェア描画以外ではレイヤの画素バッファが取得できない。
        // その場合は何も描かない（GDI+ 版も同じ制約）。
        if(buffer && width > 0 && height > 0) {
            bitmap = new BLImage;
            if(bitmap->createFromData(width, height, BL_FORMAT_PRGB32, buffer,
                                      pitch) != BL_SUCCESS) {
                delete bitmap;
                bitmap = NULL;
            }
        }
        if(bitmap)
            context = new BLContext;
        updateTransform();
        clipWidth = clipHeight = -1;
    }
    if(_clipLeft != clipLeft || _clipTop != clipTop ||
       _clipWidth != clipWidth || _clipHeight != clipHeight) {
        clipLeft = _clipLeft;
        clipTop = _clipTop;
        clipWidth = _clipWidth;
        clipHeight = _clipHeight;
    }
}

void LayerExDraw::updateViewTransform() {
    calcTransform.reset();
    calcTransform.transform(transform);
    calcTransform.transform(viewTransform);
    redrawRecord();
}

/**
 * 表示トランスフォームの指定
 * @param matrix トランスフォームマトリックス
 */
void LayerExDraw::setViewTransform(GdipMatrix *trans) {
    if(!trans)
        return;
    if(!viewTransform.equals(trans->_core)) {
        viewTransform.reset();
        viewTransform.transform(trans->_core);
        updateViewTransform();
    }
}

void LayerExDraw::resetViewTransform() {
    viewTransform.reset();
    updateViewTransform();
}

// GDI+ の Matrix::Rotate / Scale / Translate(angle, MatrixOrderAppend) と同じく
// 現在の行列へ後ろから合成する。角度は GDI+ に合わせて度数で受け取る。
void LayerExDraw::rotateViewTransform(tjs_real angle) {
    viewTransform.rotate(angle * kPi / 180.0);
    updateViewTransform();
}

void LayerExDraw::scaleViewTransform(tjs_real sx, tjs_real sy) {
    viewTransform.scale(sx, sy);
    updateViewTransform();
}

void LayerExDraw::translateViewTransform(tjs_real dx, tjs_real dy) {
    viewTransform.translate(dx, dy);
    updateViewTransform();
}

void LayerExDraw::updateTransform() {
    calcTransform.reset();
    calcTransform.transform(transform);
    calcTransform.transform(viewTransform);
}

/**
 * トランスフォームの指定
 * @param matrix トランスフォームマトリックス
 */
void LayerExDraw::setTransform(GdipMatrix *trans) {
    if(!transform.equals(trans->_core)) {
        transform.reset();
        transform.transform(trans->_core);
        updateTransform();
    }
}

void LayerExDraw::resetTransform() {
    transform.reset();
    updateTransform();
}

void LayerExDraw::rotateTransform(tjs_real angle) {
    transform.rotate(angle * kPi / 180.0);
    updateTransform();
}

void LayerExDraw::scaleTransform(tjs_real sx, tjs_real sy) {
    transform.scale(sx, sy);
    updateTransform();
}

void LayerExDraw::translateTransform(tjs_real dx, tjs_real dy) {
    transform.translate(dx, dy);
    updateTransform();
}

/**
 * 画面の消去
 * @param argb 消去色
 */
void LayerExDraw::clear(tjs_uint32 argb) {
    if(!context || !bitmap)
        return;
    context->begin(*bitmap);
    // GDI+ の Graphics::Clear と同じく置き換え（ブレンドしない）
    context->setCompOp(BL_COMP_OP_SRC_COPY);
    context->resetTransform();
    context->setFillStyle(BLRgba32(argb));
    context->fillAll();
    context->end();
    if(metaGraphics) {
        metaGraphics->bgColor = BLRgba32(argb);
    }
    _this->Update();
}


/**
 * パスの描画
 * @param app アピアランス
 * @param path パス
 */
RectF LayerExDraw::drawPath(const Appearance *app, const Path *path) {
    if(!path)
        return RectF();
    return _drawPath(app, &path->path);
}

static RectF transformRect(const BLMatrix2D &matrix, const RectF &rect) {
    // 获取矩形的四个角点
    BLPoint corners[4] = { BLPoint(rect.x, rect.y),
                           BLPoint(rect.x + rect.w, rect.y),
                           BLPoint(rect.x, rect.y + rect.h),
                           BLPoint(rect.x + rect.w, rect.y + rect.h) };

    // 变换所有点
    for(int i = 0; i < 4; i++) {
        matrix.mapPoint(corners[i]);
    }

    // 计算变换后的边界
    tjs_real minX = corners[0].x;
    tjs_real maxX = corners[0].x;
    tjs_real minY = corners[0].y;
    tjs_real maxY = corners[0].y;

    for(int i = 1; i < 4; i++) {
        if(corners[i].x < minX)
            minX = corners[i].x;
        if(corners[i].x > maxX)
            maxX = corners[i].x;
        if(corners[i].y < minY)
            minY = corners[i].y;
        if(corners[i].y > maxY)
            maxY = corners[i].y;
    }

    return RectF(minX, minY, maxX - minX, maxY - minY);
}

RectF LayerExDraw::computePathBounds(const BLPath *path,
                                     const BLMatrix2D &local,
                                     double strokeWidth) const {
    if(!path || path->empty())
        return RectF();

    BLBox box;
    if(path->getBoundingBox(&box) != BL_SUCCESS)
        return RectF();

    // GDI+ の GetBounds(path, matrix, pen) と同じく線幅の半分だけ外へ広げる
    if(strokeWidth > 0.0) {
        const double half = strokeWidth / 2.0;
        box.x0 -= half, box.y0 -= half;
        box.x1 += half, box.y1 += half;
    }

    BLMatrix2D m = local;
    m.transform(calcTransform);
    return transformRect(
        m, RectF(box.x0, box.y0, box.x1 - box.x0, box.y1 - box.y0));
}

namespace {

    /**
     * パスの始点・終点と、そこでの進行方向ベクトルを求める。
     * カスタムキャップの向き合わせに使う。
     */
    bool firstAndLastVertex(const BLPath &path, BLPoint *first, BLPoint *last,
                            BLPoint *startDir, BLPoint *endDir) {
        const BLPathView view = path.view();
        if(!view.vertexData || view.size < 2)
            return false;

        const BLPoint *v = view.vertexData;
        const size_t n = view.size;

        *first = v[0];
        *last = v[n - 1];

        size_t i = 1;
        while(i < n && v[i].x == v[0].x && v[i].y == v[0].y)
            ++i;
        if(i >= n)
            return false;
        *startDir = BLPoint(v[i].x - v[0].x, v[i].y - v[0].y);

        size_t j = n - 1;
        while(j > 0 && v[j - 1].x == v[n - 1].x && v[j - 1].y == v[n - 1].y)
            --j;
        if(j == 0)
            return false;
        *endDir = BLPoint(v[n - 1].x - v[j - 1].x, v[n - 1].y - v[j - 1].y);

        return true;
    }

    // キャップのローカル形状は +Y を進行方向として作ってあるので、
    // 進行方向ベクトルからその向きへの回転角を求める。
    double directionAngle(const BLPoint &dir) {
        return std::atan2(-dir.x, dir.y);
    }

    bool isClosedPath(const BLPath &path) {
        const BLPathView view = path.view();
        if(!view.commandData || view.size == 0)
            return false;
        return view.commandData[view.size - 1] == BL_PATH_CMD_CLOSE;
    }

} // namespace

void LayerExDraw::draw(BLImage *ctx, const BLPen *pen, const BLMatrix2D *matrix,
                       const BLPath *path) {
    if(!context || !ctx || !pen || !path)
        return;
    beginContext(ctx);
    if(matrix)
        context->applyTransform(*matrix);

    // 線幅・破線・線分結合・端形状はすべて strokeOptions 側で指定する
    BLStrokeOptions options = pen->strokeOptions;
    options.width = pen->strokeWidth;
    context->setStrokeOptions(options);
    context->setStrokeStyle(pen->brush ? BLRgba32(0) : pen->color);
    context->strokePath(*path);

    // 自定义键帽: blend2d にカスタムキャップ機能がないので、端点に
    // 向きを合わせたパスを別途描く。
    if(pen->startCapType == 1 || pen->endCapType == 1) {
        BLPoint first, last, startDir, endDir;
        if(firstAndLastVertex(*path, &first, &last, &startDir, &endDir)) {
            auto drawCap = [&](const BLPath &cap, const BLPoint &at,
                               const BLPoint &dir) {
                BLMatrix2D m = BLMatrix2D::makeRotation(directionAngle(dir));
                m.transform(BLMatrix2D::makeTranslation(at.x, at.y));
                context->save();
                context->applyTransform(m);
                if(isClosedPath(cap))
                    context->fillPath(cap);
                else
                    context->strokePath(cap);
                context->restore();
            };
            if(pen->startCapType == 1 && !pen->startCap.empty()) {
                // 始点側は線の外側（進行方向の逆）を向く
                BLPoint outward(-startDir.x, -startDir.y);
                drawCap(pen->startCap, first, outward);
            }
            if(pen->endCapType == 1 && !pen->endCap.empty()) {
                drawCap(pen->endCap, last, endDir);
            }
        }
    }
    context->end();
}

void LayerExDraw::fill(BLImage *ctx, const BLBrush *brush,
                       const BLMatrix2D *matrix, const BLPath *path) {
    if(!context || !ctx || !brush || !path)
        return;
    beginContext(ctx);
    if(matrix)
        context->applyTransform(*matrix);
    // 设置填充类型
    switch(brush->type) {
        case BrushTypeSolidColor:
            context->setFillStyle(brush->solidBrush);
            break;
        case BrushTypeHatchFill:
        case BrushTypeTextureFill:
            context->setFillStyle(brush->textureBrush);
            break;
        case BrushTypePathGradient:
        case BrushTypeLinearGradient:
            context->setFillStyle(brush->pathGradientBrush);
            break;
        default:
            context->setFillStyle(BLRgba32(0, 0, 0, 255));
            break;
    }
    context->fillPath(*path);
    context->end();
}

/**
 * パスを描画する
 * @param app 表示表現
 * @param path 描画するパス
 * @return 更新領域情報
 */
RectF LayerExDraw::_drawPath(const Appearance *app, const BLPath *path) {
    RectF bounds;
    if(!context || !app || !path || path->empty())
        return bounds;

    // 記録は「描画コマンド」を残す。ここで transform を焼き込んでおくと、
    // 後から viewTransform だけ変えて再描画できる。
    if(metaGraphics) {
        BLPath recorded(*path);
        recorded.transform(transform);
        metaGraphics->vectorGraph.emplace_back(app->Clone(),
                                               new BLPath(recorded));
    }

    bool first = true;
    for(const auto &drawInfo : app->drawInfos) {
        if(!drawInfo.info)
            continue;

        BLMatrix2D drawMatrix =
            BLMatrix2D::makeTranslation(drawInfo.ox, drawInfo.oy);

        double strokeWidth = 0.0;
        if(drawInfo.type == 0) {
            BLPen *pen = static_cast<BLPen *>(drawInfo.info);
            strokeWidth = pen->strokeWidth;
            draw(bitmap, pen, &drawMatrix, path);
        } else {
            BLBrush *brush = static_cast<BLBrush *>(drawInfo.info);
            fill(bitmap, brush, &drawMatrix, path);
        }

        RectF r = computePathBounds(path, drawMatrix, strokeWidth);
        if(first) {
            bounds = r;
            first = false;
        } else {
            RectF merged;
            RectF::Union(merged, bounds, r);
            bounds = merged;
        }
    }

    updateRect(bounds);
    return bounds;
}

/**
 * 円弧の描画
 * @param x 左上座標
 * @param y 左上座標
 * @param width 横幅
 * @param height 縦幅
 * @param startAngle 時計方向円弧開始位置
 * @param sweepAngle 描画角度
 * @return 更新領域情報
 */
RectF LayerExDraw::drawArc(const Appearance *app, tjs_real x, tjs_real y,
                           tjs_real width, tjs_real height, tjs_real startAngle,
                           tjs_real sweepAngle) {
    BLPath path;
    float rx = width / 2.0f;
    float ry = height / 2.0f;
    float cx = x + rx;
    float cy = y + ry;
    float startRad = startAngle * kPi / 180.0f;
    float sweepRad = sweepAngle * kPi / 180.0f;

    path.moveTo(cx + rx * cos(startRad), cy + ry * sin(startRad));
    path.arcTo(cx, cy, rx, ry, startRad, sweepRad);

    return _drawPath(app, &path);
}

/**
 * ベジェ曲線の描画
 * @param app アピアランス
 * @param x1
 * @param y1
 * @param x2
 * @param y2
 * @param x3
 * @param y3
 * @param x4
 * @param y4
 * @return 更新領域情報
 */
RectF LayerExDraw::drawBezier(const Appearance *app, tjs_real x1, tjs_real y1,
                              tjs_real x2, tjs_real y2, tjs_real x3,
                              tjs_real y3, tjs_real x4, tjs_real y4) {
    BLPath path;
    path.moveTo(x1, y1);
    path.cubicTo(x2, y2, x3, y3, x4, y4);

    return _drawPath(app, &path);
}

/**
 * 連続ベジェ曲線の描画
 * @param app アピアランス
 * @param points 点の配列
 * @return 更新領域情報
 */
RectF LayerExDraw::drawBeziers(const Appearance *app, tTJSVariant points) {
    std::vector<PointF> ps;
    getPoints(points, ps);

    if(ps.size() < 4 || (ps.size() - 1) % 3 != 0)
        return RectF();

    BLPath path;
    path.moveTo(ps[0].x, ps[0].y);

    for(size_t i = 1; i < ps.size(); i += 3) {
        if(i + 2 < ps.size()) {
            path.cubicTo(ps[i].x, ps[i].y, ps[i + 1].x, ps[i + 1].y,
                         ps[i + 2].x, ps[i + 2].y);
        }
    }

    return _drawPath(app, &path);
}

/**
 * Closed cardinal spline の描画
 * @param app アピアランス
 * @param points 点の配列
 * @return 更新領域情報
 */
RectF LayerExDraw::drawClosedCurve(const Appearance *app, tTJSVariant points) {
    return drawClosedCurve2(app, points, 0.5f);
}

/**
 * Closed cardinal spline の描画
 * @param app アピアランス
 * @param points 点の配列
 * @pram tension tension
 * @return 更新領域情報
 */
RectF LayerExDraw::drawClosedCurve2(const Appearance *app, tTJSVariant points,
                                    tjs_real tension) {
    std::vector<PointF> ps;
    getPoints(points, ps);

    if(ps.size() < 2)
        return RectF();

    BLPath path;
    for(size_t i = 0; i < ps.size(); i++) {
        PointF p0 = ps[(i + ps.size() - 1) % ps.size()];
        PointF p1 = ps[i];
        PointF p2 = ps[(i + 1) % ps.size()];
        PointF p3 = ps[(i + 2) % ps.size()];

        PointF cp1 = p1 + (p2 - p0) * tension / 3.0f;
        PointF cp2 = p2 - (p3 - p1) * tension / 3.0f;

        if(i == 0) {
            path.moveTo(p1.x, p1.y);
        }
        path.cubicTo(cp1.x, cp1.y, cp2.x, cp2.y, p2.x, p2.y);
    }
    path.close();

    return _drawPath(app, &path);
}

/**
 * cardinal spline の描画
 * @param app アピアランス
 * @param points 点の配列
 * @return 更新領域情報
 */
RectF LayerExDraw::drawCurve(const Appearance *app, tTJSVariant points) {
    return drawCurve3(app, points, 0, -1, 0.5f);
}

/**
 * cardinal spline の描画
 * @param app アピアランス
 * @param points 点の配列
 * @parma tension tension
 * @return 更新領域情報
 */
RectF LayerExDraw::drawCurve2(const Appearance *app, tTJSVariant points,
                              tjs_real tension) {
    return drawCurve3(app, points, 0, -1, tension);
}

/**
 * cardinal spline の描画
 * @param app アピアランス
 * @param points 点の配列
 * @param offset
 * @param numberOfSegments
 * @param tension tension
 * @return 更新領域情報
 */
RectF LayerExDraw::drawCurve3(const Appearance *app, tTJSVariant points,
                              int offset, int numberOfSegments,
                              tjs_real tension) {
    std::vector<PointF> ps;
    getPoints(points, ps);

    if(ps.size() < 2)
        return RectF();

    if(numberOfSegments < 0)
        numberOfSegments = static_cast<int>(ps.size()) - 1;

    if(offset < 0 || offset + numberOfSegments >= static_cast<int>(ps.size()))
        return RectF();

    BLPath path;
    path.moveTo(ps[offset].x, ps[offset].y);

    for(int i = offset; i < offset + numberOfSegments; i++) {
        PointF p0 = (i > 0) ? ps[i - 1] : ps[i];
        PointF p1 = ps[i];
        PointF p2 = ps[i + 1];
        PointF p3 = (i + 2 < ps.size()) ? ps[i + 2] : ps[i + 1];

        PointF cp1 = p1 + (p2 - p0) * tension / 3.0f;
        PointF cp2 = p2 - (p3 - p1) * tension / 3.0f;

        path.cubicTo(cp1.x, cp1.y, cp2.x, cp2.y, p2.x, p2.y);
    }

    return _drawPath(app, &path);
}

/**
 * 円錐の描画
 * @param x 左上座標
 * @param y 左上座標
 * @param width 横幅
 * @param height 縦幅
 * @param startAngle 時計方向円弧開始位置
 * @param sweepAngle 描画角度
 * @return 更新領域情報
 */
RectF LayerExDraw::drawPie(const Appearance *app, tjs_real x, tjs_real y,
                           tjs_real width, tjs_real height, tjs_real startAngle,
                           tjs_real sweepAngle) {
    BLPath path;
    float rx = width / 2.0f;
    float ry = height / 2.0f;
    float cx = x + rx;
    float cy = y + ry;
    float startRad = startAngle * kPi / 180.0f;
    float sweepRad = sweepAngle * kPi / 180.0f;

    path.moveTo(cx, cy);
    path.lineTo(cx + rx * cos(startRad), cy + ry * sin(startRad));
    path.arcTo(cx, cy, rx, ry, startRad, sweepRad);
    path.close();

    return _drawPath(app, &path);
}

/**
 * 楕円の描画
 * @param app アピアランス
 * @param x
 * @param y
 * @param width
 * @param height
 * @return 更新領域情報
 */
RectF LayerExDraw::drawEllipse(const Appearance *app, tjs_real x, tjs_real y,
                               tjs_real width, tjs_real height) {
    BLPath path;
    BLEllipse ellipse(x + width / 2, y + height / 2, width / 2, height / 2);
    path.addEllipse(ellipse);

    return _drawPath(app, &path);
}

/**
 * 線分の描画
 * @param app アピアランス
 * @param x1 始点X座標
 * @param y1 始点Y座標
 * @param x2 終点X座標
 * @param y2 終点Y座標
 * @return 更新領域情報
 */
RectF LayerExDraw::drawLine(const Appearance *app, tjs_real x1, tjs_real y1,
                            tjs_real x2, tjs_real y2) {
    BLPath path;
    path.moveTo(x1, y1);
    path.lineTo(x2, y2);

    return _drawPath(app, &path);
}

/**
 * 連続線分の描画
 * @param app アピアランス
 * @param points 点の配列
 * @return 更新領域情報
 */
RectF LayerExDraw::drawLines(const Appearance *app, tTJSVariant points) {
    std::vector<PointF> ps;
    getPoints(points, ps);

    if(ps.empty())
        return RectF();

    BLPath path;
    path.moveTo(ps[0].x, ps[0].y);

    for(size_t i = 1; i < ps.size(); i++) {
        path.lineTo(ps[i].x, ps[i].y);
    }

    return _drawPath(app, &path);
}

/**
 * 多角形の描画
 * @param app アピアランス
 * @param points 点の配列
 * @return 更新領域情報
 */
RectF LayerExDraw::drawPolygon(const Appearance *app, tTJSVariant points) {
    std::vector<PointF> ps;
    getPoints(points, ps);

    if(ps.empty())
        return RectF();

    BLPath path;
    path.moveTo(ps[0].x, ps[0].y);

    for(size_t i = 1; i < ps.size(); i++) {
        path.lineTo(ps[i].x, ps[i].y);
    }
    path.close();

    return _drawPath(app, &path);
}

/**
 * 矩形の描画
 * @param app アピアランス
 * @param x
 * @param y
 * @param width
 * @param height
 * @return 更新領域情報
 */
RectF LayerExDraw::drawRectangle(const Appearance *app, tjs_real x, tjs_real y,
                                 tjs_real width, tjs_real height) {
    BLPath path;
    path.addRect(BLRect(x, y, width, height));

    return _drawPath(app, &path);
}

/**
 * 複数矩形の描画
 * @param app アピアランス
 * @param rects 矩形情報の配列
 * @return 更新領域情報
 */
RectF LayerExDraw::drawRectangles(const Appearance *app, tTJSVariant rects) {
    std::vector<RectF> rs;
    getRects(rects, rs);

    BLPath path;
    for(const auto &rect : rs) {
        path.addRect(BLRect(rect.x, rect.y, rect.w, rect.h));
    }

    return _drawPath(app, &path);
}

/**
 * 文字列のパスベースでの描画
 * @param font フォント
 * @param app アピアランス
 * @param x 描画位置X
 * @param y 描画位置Y
 * @param text 描画テキスト
 * @return 更新領域情報
 */
RectF LayerExDraw::drawPathString(const FontInfo *font, const Appearance *app,
                                  tjs_real x, tjs_real y,
                                  const tjs_char *text) {
    // general 版は常に drawPathString2（FreeType パス）を使用
    return drawPathString2(font, app, x, y, text);
}

/**
 * 文字列の描画
 * @param font フォント
 * @param app アピアランス（ブラシのみ参照されます）
 * @param x 描画位置X
 * @param y 描画位置Y
 * @param text 描画テキスト
 * @return 更新領域情報
 */
RectF LayerExDraw::drawString(const FontInfo *font, const Appearance *app,
                              tjs_real x, tjs_real y, const tjs_char *text) {
    if(font->getSelfPathDraw())
        return drawPathString2(font, app, x, y, text);

    BLFont blFont = font->getBLFont();
    if(blFont.empty())
        return drawPathString2(font, app, x, y, text);

    if(!context || !bitmap || !text)
        return RectF();

    RectF bounds;
    bool first = true;
    // 光栅文字も記録対象にしたいが、blend2d にはベクタ記録がない。
    // GDI+ 版でも drawString はメタファイルへ記録していたので、
    // 記録中はパス描画へ回して再描画できるようにする。
    if(metaGraphics)
        return drawPathString2(font, app, x, y, text);

    beginContext(bitmap);
    for(const auto &drawInfo : app->drawInfos) {
        if(!drawInfo.info || drawInfo.type != 1)
            continue;
        BLBrush *brush = static_cast<BLBrush *>(drawInfo.info);
        if(!brush)
            continue;

        // blend2d はベースライン原点。GDI+ の DrawString は y を上端として
        // 扱うので、アセント分だけ下へずらす。
        BLPoint position =
            BLPoint(x + drawInfo.ox, y + drawInfo.oy + font->getAscent());
        switch(brush->type) {
            case BrushTypeSolidColor:
                context->setFillStyle(brush->solidBrush);
                break;
            case BrushTypeHatchFill:
            case BrushTypeTextureFill:
                context->setFillStyle(brush->textureBrush);
                break;
            case BrushTypePathGradient:
            case BrushTypeLinearGradient:
                context->setFillStyle(brush->pathGradientBrush);
                break;
            default:
                context->setFillStyle(BLRgba32(0, 0, 0, 255));
                break;
        }
        context->fillUtf16Text(position, blFont,
                               reinterpret_cast<const uint16_t *>(text),
                               TJS_strlen(text));

        // 更新領域は測定結果を描画位置へずらして求める
        RectF r = measureString(font, text);
        r.x += x + drawInfo.ox;
        r.y += y + drawInfo.oy;
        RectF transformed = transformRect(calcTransform, r);
        if(first) {
            bounds = transformed;
            first = false;
        } else {
            RectF merged;
            RectF::Union(merged, bounds, transformed);
            bounds = merged;
        }
        // 塗りは 1 つだけ使う（GDI+ 版も break している）
        break;
    }
    context->end();

    updateRect(bounds);
    return bounds;
}

/**
 * 文字列の描画領域情報の取得
 * @param font フォント
 * @param text 描画テキスト
 * @return 描画領域情報
 */
RectF LayerExDraw::measureString(const FontInfo *font, const tjs_char *text) {
    if(font->getSelfPathDraw())
        return measureString2(font, text);

    BLFont blFont = font->getBLFont();
    if(blFont.empty())
        return measureString2(font, text);

    BLTextMetrics tm;
    BLGlyphBuffer gb;
    gb.setUtf16Text(reinterpret_cast<const uint16_t *>(text), TJS_strlen(text));
    blFont.shape(gb);
    blFont.getTextMetrics(gb, tm);

    // boundingBox はベースライン原点。GDI+ の MeasureString は行頭原点を
    // 返すので、アセント分だけ下げて揃える。
    const float w = static_cast<float>(tm.boundingBox.x1 - tm.boundingBox.x0);
    const float h = static_cast<float>(tm.boundingBox.y1 - tm.boundingBox.y0);
    return RectF(static_cast<float>(tm.boundingBox.x0),
                 static_cast<float>(tm.boundingBox.y0) + font->getAscent(), w,
                 h);
}

/**
 * 文字列に外接する領域情報の取得
 * @param font フォント
 * @param text 描画テキスト
 * @return 領域情報の辞書 left, top, width, height
 */
RectF LayerExDraw::measureStringInternal(const FontInfo *font,
                                         const tjs_char *text) {
    // GDI+ 版は MeasureCharacterRanges で墨跡の外接矩形を返していた。
    // パス描画側の実装（measureStringInternal2）が同じ意味を持つ。
    if(font->getSelfPathDraw() || font->ftFace)
        return measureStringInternal2(font, text);

    return measureString(font, text);
}

/**
 * 画像の描画。コピー先は元画像の Bounds を配慮した位置、サイズは Pixel
 * 指定になります。
 * @param x コピー先原点
 * @param y  コピー先原点
 * @param src コピー元画像
 * @return 更新領域情報
 */
RectF LayerExDraw::drawImage(tjs_real x, tjs_real y, GdipImage *src) {
    if(!src)
        return RectF();
    // GDI+ 版と同じく、画像の Bounds 原点を足してから描く
    RectF b = src->GetBounds();
    return drawImageRect(x + b.x, y + b.y, src, 0, 0, b.w, b.h);
}

/**
 * 画像の矩形コピー
 * @param dleft コピー先左端
 * @param dtop  コピー先上端
 * @param src コピー元画像
 * @param sleft 元矩形の左端
 * @param stop  元矩形の上端
 * @param swidth 元矩形の横幅
 * @param sheight  元矩形の縦幅
 * @return 更新領域情報
 */
RectF LayerExDraw::drawImageRect(tjs_real dleft, tjs_real dtop, GdipImage *src,
                                 tjs_real sleft, tjs_real stop, tjs_real swidth,
                                 tjs_real sheight) {
    return drawImageAffine(src, sleft, stop, swidth, sheight, true, 1, 0, 0, 1,
                           dleft, dtop);
}

/**
 * 画像の拡大縮小コピー
 * @param dleft コピー先左端
 * @param dtop  コピー先上端
 * @param dwidth コピー先の横幅
 * @param dheight  コピー先の縦幅
 * @param src コピー元画像
 * @param sleft 元矩形の左端
 * @param stop  元矩形の上端
 * @param swidth 元矩形の横幅
 * @param sheight  元矩形の縦幅
 * @return 更新領域情報
 */
RectF LayerExDraw::drawImageStretch(tjs_real dleft, tjs_real dtop,
                                    tjs_real dwidth, tjs_real dheight,
                                    GdipImage *src, tjs_real sleft,
                                    tjs_real stop, tjs_real swidth,
                                    tjs_real sheight) {
    return drawImageAffine(src, sleft, stop, swidth, sheight, true,
                           dwidth / swidth, 0, 0, dheight / sheight, dleft,
                           dtop);
}

/**
 * 画像のアフィン変換コピー
 * @param sleft 元矩形の左端
 * @param stop  元矩形の上端
 * @param swidth 元矩形の横幅
 * @param sheight  元矩形の縦幅
 * @param affine アフィンパラメータの種類(true:変換行列, false:座標指定),
 * @return 更新領域情報
 */
RectF LayerExDraw::drawImageAffine(GdipImage *src, tjs_real sleft,
                                   tjs_real stop, tjs_real swidth,
                                   tjs_real sheight, bool affine, tjs_real A,
                                   tjs_real B, tjs_real C, tjs_real D,
                                   tjs_real E, tjs_real F) {
    if(!src || !context || !bitmap)
        return RectF();
    if(swidth == 0 || sheight == 0)
        return RectF();

    // 元矩形 (sleft, stop, swidth, sheight) を宛先平行四辺形へ写す行列。
    // GDI+ DrawImage(points, 3) は points[0] を原点、points[1] を X 方向、
    // points[2] を Y 方向の辺として扱う。
    double ox, oy, ex1, ey1, ex2, ey2;
    if(affine) {
        // (A,B,C,D,E,F) は GDI+ の 6 要素アフィン
        ox = E, oy = F;
        ex1 = A * swidth, ey1 = B * swidth;
        ex2 = C * sheight, ey2 = D * sheight;
    } else {
        ox = A, oy = B;
        ex1 = C - A, ey1 = D - B;
        ex2 = E - A, ey2 = F - B;
    }

    BLMatrix2D matrix;
    matrix.reset(ex1 / swidth, ey1 / swidth, ex2 / sheight, ey2 / sheight,
                 ox - sleft * (ex1 / swidth) - stop * (ex2 / sheight),
                 oy - sleft * (ey1 / swidth) - stop * (ey2 / sheight));

    // 描画先のトランスフォームは calcTransform にこの行列を掛けたもの
    BLMatrix2D total = matrix;
    total.transform(calcTransform);

    RectF bounds;

    if(src->type == 0) {
        if(src->_core.empty())
            return RectF();

        const BLRectI srcRect(static_cast<int>(sleft), static_cast<int>(stop),
                              static_cast<int>(swidth),
                              static_cast<int>(sheight));
        context->begin(*bitmap);
        context->setCompOp(BL_COMP_OP_SRC_OVER);
        const BLRectI clip = currentClipRect();
        if(clipWidth >= 0 && clipHeight >= 0)
            context->clipToRect(BLRect(clip.x, clip.y, clip.w, clip.h));
        context->setTransform(total);
        context->blitImage(BLPoint(sleft, stop), src->_core, srcRect);
        context->end();

        // 元矩形を写した先の外接矩形
        bounds = transformRect(total, RectF(sleft, stop, swidth, sheight));
    } else if(src->type == 1) {
        // 記録済みのベクタ画像は、そのローカル座標系の内容を写して描く
        BLMatrix2D savedMtx = calcTransform;
        calcTransform = total;
        for(const auto &infoItm : src->vectorGraph) {
            if(!infoItm.app || !infoItm.path || infoItm.path->empty())
                continue;
            for(const auto &drawInfo : infoItm.app->drawInfos) {
                if(!drawInfo.info)
                    continue;
                BLMatrix2D drawMatrix =
                    BLMatrix2D::makeTranslation(drawInfo.ox, drawInfo.oy);
                if(drawInfo.type == 0) {
                    BLPen *pen = static_cast<BLPen *>(drawInfo.info);
                    draw(bitmap, pen, &drawMatrix, infoItm.path);
                } else {
                    BLBrush *brush = static_cast<BLBrush *>(drawInfo.info);
                    fill(bitmap, brush, &drawMatrix, infoItm.path);
                }
            }
        }
        calcTransform = savedMtx;

        bounds = transformRect(total, RectF(sleft, stop, swidth, sheight));
    }

    updateRect(bounds);
    return bounds;
}

void LayerExDraw::createRecord() {
    destroyRecord();
    if(!metaGraphics) {
        metaGraphics = new GdipImage(width, height);
    }
}

/**
 * 記録内容の現在の解像度での再描画
 */
bool LayerExDraw::redrawRecord() {
    // 再描画処理
    GdipImage *image = getRecordImage();
    if(image) {
        delete image;
        return true;
    }
    return false;
}
/**
 * デストラクタ
 */
void LayerExDraw::destroyRecord() {
    if(metaGraphics) {
        delete metaGraphics;
        metaGraphics = NULL;
    }
}


/**
 * @param record 描画内容を記録するかどうか
 */
void LayerExDraw::setRecord(bool record) {
    if(record) {
        if(!metaGraphics) {
            createRecord();
        }
    } else {
        if(metaGraphics) {
            destroyRecord();
        }
    }
}

/**
 * 記録内容をレイヤへ再描画する。
 *
 * 記録済みのパスは transform を焼き込んだ「レイヤ内容座標」で保持しているので、
 * 現在の viewTransform を掛けるだけで再現できる。
 */
bool LayerExDraw::redraw(GdipImage *image) {
    if(!image || !context || !bitmap)
        return false;

    if(image->type == 0) {
        if(image->_core.empty())
            return false;
        const RectF bounds = image->GetBounds();
        const BLRect ret(bounds.x, bounds.y, bounds.w, bounds.h);
        context->begin(*bitmap);
        context->setCompOp(BL_COMP_OP_SRC_COPY);
        context->resetTransform();
        context->setFillStyle(BLRgba32(0x0));
        context->clearAll();
        context->setCompOp(BL_COMP_OP_SRC_OVER);
        context->setTransform(viewTransform);
        context->blitImage(ret, image->_core);
        context->end();
        _this->Update();
        return true;
    }

    // ベクタ記録の再描画: 一旦消してから、記録済みの描画を viewTransform で
    // 再生する。transform は記録時に焼き込み済みなので calcTransform ではなく
    // viewTransform を使う。
    const BLRectI clip = currentClipRect();
    context->begin(*bitmap);
    context->setCompOp(BL_COMP_OP_SRC_COPY);
    context->resetTransform();
    context->setFillStyle(image->bgColor);
    context->fillAll();
    context->end();

    BLMatrix2D savedMtx = calcTransform;
    calcTransform = viewTransform;
    for(const auto &infoItm : image->vectorGraph) {
        if(!infoItm.app || !infoItm.path || infoItm.path->empty())
            continue;
        for(const auto &drawInfo : infoItm.app->drawInfos) {
            if(!drawInfo.info)
                continue;
            BLMatrix2D drawMatrix =
                BLMatrix2D::makeTranslation(drawInfo.ox, drawInfo.oy);
            if(drawInfo.type == 0) {
                BLPen *pen = static_cast<BLPen *>(drawInfo.info);
                draw(bitmap, pen, &drawMatrix, infoItm.path);
            } else {
                BLBrush *brush = static_cast<BLBrush *>(drawInfo.info);
                fill(bitmap, brush, &drawMatrix, infoItm.path);
            }
        }
    }
    calcTransform = savedMtx;

    _this->Update();
    return true;
}

/**
 * 記録内容を Image として取得
 * @return 成功したら true
 */
GdipImage *LayerExDraw::getRecordImage() {
    if(!metaGraphics)
        return NULL;
    GdipImage *image = new GdipImage(*metaGraphics);
    redraw(image);
    return image;
}

/**
 * 記録内容の保存
 *
 * GDI+ 版は EMF(ベクタ) を書き出していたが、blend2d にベクタ出力はない。
 * ここでは記録内容を現在のビットマップとして保存する。
 * @param filename 保存ファイル名
 * @return 成功したら true
 */
bool LayerExDraw::saveRecord(const tjs_char *filename) {
    if(!bitmap || bitmap->empty() || !filename)
        return false;

    ttstr ext = TVPExtractStorageExt(filename);
    BLImageCodec codec;
    if(codec.findByExtension(ext.AsStdString().c_str()) != BL_SUCCESS &&
       codec.findByExtension("bmp") != BL_SUCCESS) {
        return false;
    }

    BLArray<uint8_t> data;
    if(bitmap->writeToData(data, codec) != BL_SUCCESS)
        return false;

    tTJSBinaryStream *out = TVPCreateBinaryStreamForWrite(filename, "");
    if(!out)
        return false;
    out->WriteBuffer(data.data(), data.size());
    delete out;
    return true;
}


/**
 * 記録内容の読み込み
 *
 * 保存側と同じくラスタ画像として読み込み、レイヤへ描く。
 * @param filename 読み込みファイル名
 * @return 成功したら true
 */
bool LayerExDraw::loadRecord(const tjs_char *filename) {
    if(!filename)
        return false;
    BLImage image = loadImage(filename);
    if(image.empty())
        return false;

    if(!metaGraphics)
        createRecord();

    GdipImage gdip_image{ image };
    return redraw(&gdip_image);
}

/**
 * グリフアウトラインの取得
 * @param font フォント
 * @param offset オフセット
 * @param path グリフを書き出すパス
 * @param glyph 描画するグリフ
 */
void LayerExDraw::getGlyphOutline(const FontInfo *fontInfo, PointF &offset,
                                  BLPath *path, tjs_uint charcode) {
    if(!fontInfo->ftFace)
        return;

    if(charcode == '\n' || charcode == '\r' || charcode == '\t')
        return;

    // 加载字形
    FT_UInt glyphIndex = FT_Get_Char_Index(fontInfo->ftFace, charcode);
    if(glyphIndex == 0) {
        if(charcode < 0x20)
            return;
        // 不支持此字符
        G_PluginLog.error("not find Unicode >> {} << in FontFamily",
                          ttstr{ (tjs_char)charcode }.AsNarrowStdString());
    }

    FT_Int32 flags = FT_LOAD_DEFAULT | FT_LOAD_NO_BITMAP;
    if(FT_Load_Glyph(fontInfo->ftFace, glyphIndex, flags) != 0) {
        // 字形加载失败
        G_PluginLog.error("FT Load Glyph Failed!");
        return;
    }

    // 获取字形度量
    FT_GlyphSlot glyph = fontInfo->ftFace->glyph;

    // 字形格式检查
    if(glyph->format != FT_GLYPH_FORMAT_OUTLINE) {
        // 非矢量字形，无法处理
        G_PluginLog.error("Not Vector Fonts Can't resolve!");
        return;
    }

    static constexpr float scaleFactor = 1.0f / 64.0f;

    BLPoint glyphOffset{ offset.x, offset.y + fontInfo->getAscent() };

    FT_Outline outline = glyph->outline;

    const auto getPoint = [&](int index) -> BLPoint {
        return { outline.points[index].x * scaleFactor + glyphOffset.x,
                 -outline.points[index].y * scaleFactor + glyphOffset.y };
    };

    // 获取二次贝塞尔曲线结束点的逻辑
    std::function getConicEndPoint = [&](int contourStart, int index,
                                         int contourEnd) -> BLPoint {
        int nextIndex = index == contourEnd ? contourStart : index + 1;
        FT_Byte nextTag = FT_CURVE_TAG(outline.tags[nextIndex]);

        if(nextTag == FT_CURVE_TAG_ON) {
            return getPoint(nextIndex);
        }

        // 如果下一个点还是 Control 点，结束点就是两者的中点
        BLPoint pCurrent = getPoint(index);
        BLPoint pNext = getPoint(nextIndex);
        return { (pCurrent.x + pNext.x) / 2.0f, (pCurrent.y + pNext.y) / 2.0f };
    };

    // Full Definition:
    // http://freetype.org/freetype2/docs/glyphs/glyphs-6.html
    for(int i = 0; i < outline.n_contours; ++i) {
        int contourStart = (i == 0) ? 0 : outline.contours[i - 1] + 1;
        int contourEnd = outline.contours[i];

        if(contourStart == contourEnd)
            continue;

        FT_Byte contourStartTag = FT_CURVE_TAG(outline.tags[contourStart]);
        BLPoint contourStartP = getPoint(contourStart);

        // 如果起点是一个二次控制点（Conic），FreeType
        // 的规则规定实际起点是轮廓最后一点与第一点的中点
        // 为了安全起见，这里先初始化 moveTo。实际后续逻辑中会进一步处理。
        path->moveTo(contourStartP.x, contourStartP.y);

        FT_Byte prevTag{}, currentTag{};
        BLPoint prevP{}, currentP{};

        for(int j = contourStart + 1; j <= contourEnd; ++j) {
            prevTag = FT_CURVE_TAG(outline.tags[j - 1]);
            currentTag = FT_CURVE_TAG(outline.tags[j]);

            prevP = getPoint(j - 1);
            currentP = getPoint(j);

            // 1. 三次贝塞尔曲线 (Cubic Bezier)
            if(prevTag == FT_CURVE_TAG_CUBIC && currentTag == FT_CURVE_TAG_ON) {
                BLPoint startP = getPoint(j - 3);
                BLPoint control = getPoint(j - 2);
                path->cubicTo(control.x, control.y, prevP.x, prevP.y,
                              currentP.x, currentP.y);
                continue;
            }

            // 2. 直线 (Line)
            if(prevTag == FT_CURVE_TAG_ON && currentTag == FT_CURVE_TAG_ON) {
                path->lineTo(currentP.x, currentP.y);
                continue;
            }

            // 3. 正常的二次贝塞尔曲线：从 ON 到 CONIC (控制点)
            if(prevTag == FT_CURVE_TAG_ON && currentTag == FT_CURVE_TAG_CONIC) {
                BLPoint endP = getConicEndPoint(contourStart, j, contourEnd);
                path->quadTo(currentP.x, currentP.y, endP.x, endP.y);
                continue;
            }

            // 4. 连续的二次贝塞尔控制点：CONIC 到 CONIC
            if(prevTag == FT_CURVE_TAG_CONIC &&
               currentTag == FT_CURVE_TAG_CONIC) {
                BLPoint midStartP = { (prevP.x + currentP.x) / 2.0f,
                                      (prevP.y + currentP.y) / 2.0f };
                BLPoint endP = getConicEndPoint(contourStart, j, contourEnd);
                path->quadTo(currentP.x, currentP.y, endP.x, endP.y);
            }
        }

        // --- 闭合多边形 (Outline Close) 逻辑处理 ---
        if(currentTag == FT_CURVE_TAG_ON &&
           contourStartTag == FT_CURVE_TAG_ON) {
            path->lineTo(contourStartP.x, contourStartP.y);
        }

        if(currentTag == FT_CURVE_TAG_ON &&
           contourStartTag == FT_CURVE_TAG_CONIC) {
            BLPoint endP =
                getConicEndPoint(contourStart, contourStart, contourEnd);
            path->quadTo(contourStartP.x, contourStartP.y, endP.x, endP.y);
        }

        if(currentTag == FT_CURVE_TAG_CONIC &&
           contourStartTag == FT_CURVE_TAG_ON) {
            path->quadTo(currentP.x, currentP.y, contourStartP.x,
                         contourStartP.y);
        }

        if(currentTag == FT_CURVE_TAG_CUBIC) {
            BLPoint startP = getPoint(contourEnd - 2);
            path->cubicTo(prevP.x, prevP.y, currentP.x, currentP.y,
                          contourStartP.x, contourStartP.y);
        }

        // 对应 GdipClosePathFigure(path);
        path->close();
    }

    offset.x += static_cast<float>(glyph->metrics.horiAdvance) * scaleFactor;
}

/*
 * テキストアウトラインの取得
 * @param font フォント
 * @param offset オフセット
 * @param path グリフを書き出すパス
 * @param text 描画するテキスト
 */
void LayerExDraw::getTextOutline(const FontInfo *fontInfo, PointF &offset,
                                 BLPath *path, ttstr text) {
    if(text.IsEmpty())
        return;

    const float lineStartX = offset.x;
    const float lineStep = static_cast<float>(fontInfo->getLineSpacing());

    for(tjs_int i = 0; i < text.GetLen(); i++) {
        const tjs_char ch = text[i];
        if(ch == '\n') {
            offset.x = lineStartX;
            offset.y += lineStep;
            continue;
        }
        if(ch == '\r') {
            if(i + 1 < text.GetLen() && text[i + 1] == '\n')
                continue;
            offset.x = lineStartX;
            offset.y += lineStep;
            continue;
        }
        if(ch >= 0xd800 && ch <= 0xdbff && i + 1 < text.GetLen() &&
           text[i + 1] >= 0xdc00 && text[i + 1] <= 0xdfff) {
            const tjs_uint code = 0x10000 +
                ((static_cast<tjs_uint>(ch) - 0xd800) << 10) +
                (text[i + 1] - 0xdc00);
            ++i;
            this->getGlyphOutline(fontInfo, offset, path, code);
            continue;
        }
        this->getGlyphOutline(fontInfo, offset, path, ch);
    }
}

namespace {

    int countTextLines(const tjs_char *text) {
        if(!text || !*text)
            return 1;

        int lines = 1;
        for(tjs_int i = 0; text[i]; ++i) {
            if(text[i] == '\n')
                lines++;
            else if(text[i] == '\r' && text[i + 1] != '\n')
                lines++;
        }
        return lines;
    }

    static bool getPathInkBox(const BLPath &path, BLBox *box) {
        if(path.getControlBox(box) == BL_SUCCESS && box->y1 > box->y0)
            return true;
        return path.getBoundingBox(box) == BL_SUCCESS && box->y1 > box->y0;
    }

    // measureString2 / drawPathString2 共通:
    // パス実寸＋ディセンダント余白で行高を決める
    float calcPathTextHeight(const FontInfo *font, const BLPath &path,
                             bool useMeasurePadding, int lineCount) {
        lineCount = std::max(1, lineCount);
        const float lineH = static_cast<float>(font->getLineSpacing());
        const float lineMinH = useMeasurePadding ? lineH * 1.124f : lineH;
        const float minH = lineMinH * static_cast<float>(lineCount);

        BLBox box{};
        if(!getPathInkBox(path, &box))
            return minH;

        const float pathH = static_cast<float>(box.y1 - box.y0);
        constexpr float kInkMargin = 2.0f;
        if(!useMeasurePadding)
            return std::max(minH, pathH + kInkMargin);

        const float descentPad = std::fabs(font->getDescent());
        return std::max(minH, pathH + descentPad + kInkMargin + 1.0f);
    }

} // namespace

/**
 * 文字列の描画更新領域情報の取得(OpenTypeフォント対応)
 * @param font フォント
 * @param text 描画テキスト
 * @return 更新領域情報の辞書 left, top, width, height
 */
RectF LayerExDraw::measureString2(const FontInfo *font, const tjs_char *text) {
    // 文字列のパスを準備
    BLPath path{};
    PointF offset{ 0.0f, 0.0f };
    this->getTextOutline(font, offset, &path, text);

    BLBox box{};
    const BLResult blr = path.getBoundingBox(&box);

    RectF result{};

    if(blr == BL_SUCCESS) {
        // GDI+ のコードは元の result.Width（外接矩形の幅）に加算しています
        float pathWidth = static_cast<float>(box.x1 - box.x0);
        result.w = pathWidth + static_cast<float>(0.167f * font->emSize * 2.0f);
    } else {
        // パスが空などの場合は幅0
        result.w = static_cast<float>(0.167f * font->emSize * 2.0f);
    }

    result.x = 0.0f;
    result.y = 0.0f;
    result.h = calcPathTextHeight(font, path, true, countTextLines(text));

    return result;
}

/**
 * 文字列に外接する領域情報の取得(OpenTypeのPostScriptフォント対応)
 * @param font フォント
 * @param text 描画テキスト
 * @return 更新領域情報の辞書 left, top, width, height
 */
RectF LayerExDraw::measureStringInternal2(const FontInfo *font,
                                          const tjs_char *text) {
    // 文字列のパスを準備
    BLPath path{};
    PointF offset{ 0.0f, 0.0f };
    this->getTextOutline(font, offset, &path, text);

    BLBox box{};
    const BLResult blr = path.getBoundingBox(&box);

    RectF result{};

    if(blr == BL_SUCCESS) {
        // GDI+版と同様、X と Height
        // のみを上書きし、Width（w）はパスの幅をそのまま使用
        result.w = static_cast<float>(box.x1 - box.x0);
    } else {
        result.w = 0.0f;
    }

    // GDI+版の「REAL(LONG(0.167 * font->emSize))」を再現
    result.x = static_cast<float>(static_cast<long>(0.167f * font->emSize));
    result.y = 0.0f;
    result.h = calcPathTextHeight(font, path, false, countTextLines(text));

    return result;
}

/**
 * 文字列の描画(OpenTypeフォント対応)
 * @param font フォント
 * @param app アピアランス
 * @param x 描画位置X
 * @param y 描画位置Y
 * @param text 描画テキスト
 * @return 更新領域情報
 */
RectF LayerExDraw::drawPathString2(const FontInfo *font, const Appearance *app,
                                   tjs_real x, tjs_real y,
                                   const tjs_char *text) {
    BLPath path{};

    // Windows / general 版と同じ座標微調整（LONG キャストで一致）
    PointF offset{
        x + static_cast<float>(static_cast<long>(0.167 * font->emSize)) - 0.5f,
        y - 0.5f
    };
    this->getTextOutline(font, offset, &path, text);

    RectF result = _drawPath(app, &path);

    result.x = x;
    result.y = y;
    result.w += static_cast<float>(0.167f * font->emSize * 2.0f);
    result.h = calcPathTextHeight(font, path, true, countTextLines(text));

    return result;
}

// 両方自前コンバータ
#define NCB_SET_CONVERTOR_BOTH(type, convertor)                                \
    NCB_TYPECONV_SRCMAP_SET(type, convertor<type>, true);                      \
    NCB_TYPECONV_DSTMAP_SET(type, convertor<type>, true)

// SRCだけ自前コンバータ
#define NCB_SET_CONVERTOR_SRC(type, convertor)                                 \
    NCB_TYPECONV_SRCMAP_SET(type, convertor<type>, true);                      \
    NCB_TYPECONV_DSTMAP_SET(type, ncbNativeObjectBoxing::Unboxing, true)

// DSTだけ自前コンバータ
#define NCB_SET_CONVERTOR_DST(type, convertor)                                 \
    NCB_TYPECONV_SRCMAP_SET(type, ncbNativeObjectBoxing::Boxing, true);        \
    NCB_TYPECONV_DSTMAP_SET(type, convertor<type>, true)

/**
 * 配列かどうかの判定
 * @param var VARIANT
 * @return 配列なら true
 */
bool IsArray(const tTJSVariant &var) {
    if(var.Type() == tvtObject) {
        iTJSDispatch2 *obj = var.AsObjectNoAddRef();
        return obj->IsInstanceOf(0, NULL, NULL, TJS_W("Array"), obj) ==
            TJS_S_TRUE;
    }
    return false;
}

// メンバ変数をプロパティとして登録
#define NCB_MEMBER_PROPERTY(name, type, membername)                            \
    struct AutoProp_##name {                                                   \
        static void ProxySet(Class *inst, type value) {                        \
            inst->membername = value;                                          \
        }                                                                      \
        static type ProxyGet(Class *inst) { return inst->membername; }         \
    };                                                                         \
    NCB_PROPERTY_PROXY(name, AutoProp_##name::ProxyGet,                        \
                       AutoProp_##name::ProxySet)

// ポインタ引数型の getter を変換登録
#define NCB_ARG_PROPERTY_RO(name, type, methodname)                            \
    struct AutoProp_##name {                                                   \
        static type ProxyGet(Class *inst) {                                    \
            type var;                                                          \
            inst->methodname(var);                                             \
            return var;                                                        \
        }                                                                      \
    };                                                                         \
    Property(TJS_W(#name), &AutoProp_##name::ProxyGet, (int)0, Proxy)

// ------------------------------------------------------
// 型コンバータ登録
// ------------------------------------------------------

NCB_TYPECONV_CAST_INTEGER(Status);
NCB_TYPECONV_CAST_INTEGER(MatrixOrder);
NCB_TYPECONV_CAST_INTEGER(ImageType);
NCB_TYPECONV_CAST_INTEGER(RotateFlipType);
NCB_TYPECONV_CAST_INTEGER(SmoothingMode);
NCB_TYPECONV_CAST_INTEGER(TextRenderingHint);

// ------------------------------------------------------- PointF
template <class T>
struct PointFConvertor {
    typedef ncbInstanceAdaptor<T> AdaptorT;
    template <typename ANYT>
    void operator()(ANYT &adst, const tTJSVariant &src) {
        if(src.Type() == tvtObject) {
            T *obj = AdaptorT::GetNativeInstance(src.AsObjectNoAddRef());
            if(obj) {
                dst = *obj;
            } else {
                ncbPropAccessor info(src);
                if(IsArray(src)) {
                    dst = PointF((tjs_real)info.getRealValue(0),
                                 (tjs_real)info.getRealValue(1));
                } else {
                    dst = PointF((tjs_real)info.getRealValue(TJS_W("x")),
                                 (tjs_real)info.getRealValue(TJS_W("y")));
                }
            }
        } else {
            dst = T();
        }
        adst = ncbTypeConvertor::ToTarget<ANYT>::Get(&dst);
    }

private:
    T dst;
};

NCB_SET_CONVERTOR_DST(PointF, PointFConvertor);
NCB_REGISTER_SUBCLASS_DELAY(PointF) {
    NCB_CONSTRUCTOR((tjs_real, tjs_real));
    NCB_MEMBER_PROPERTY(x, tjs_real, x);
    NCB_MEMBER_PROPERTY(y, tjs_real, y);
    NCB_METHOD(Equals);
};

PointF getPoint(const tTJSVariant &var) {
    PointFConvertor<PointF> conv;
    PointF ret;
    conv(ret, var);
    return ret;
}

// ------------------------------------------------------- RectF
template <class T>
struct RectFConvertor {
    typedef ncbInstanceAdaptor<T> AdaptorT;
    template <typename ANYT>
    void operator()(ANYT &adst, const tTJSVariant &src) {
        if(src.Type() == tvtObject) {
            T *obj = AdaptorT::GetNativeInstance(src.AsObjectNoAddRef());
            if(obj) {
                dst = *obj;
            } else {
                ncbPropAccessor info(src);
                if(IsArray(src)) {
                    dst = RectF((tjs_real)info.getRealValue(0),
                                (tjs_real)info.getRealValue(1),
                                (tjs_real)info.getRealValue(2),
                                (tjs_real)info.getRealValue(3));
                } else {
                    dst = RectF((tjs_real)info.getRealValue(TJS_W("x")),
                                (tjs_real)info.getRealValue(TJS_W("y")),
                                (tjs_real)info.getRealValue(TJS_W("width")),
                                (tjs_real)info.getRealValue(TJS_W("height")));
                }
            }
        } else {
            dst = T();
        }
        adst = ncbTypeConvertor::ToTarget<ANYT>::Get(&dst);
    }

private:
    T dst;
};

static RectF getRect(const tTJSVariant &var) {
    RectFConvertor<RectF> conv;
    RectF ret;
    conv(ret, var);
    return ret;
}

NCB_SET_CONVERTOR_DST(RectF, RectFConvertor);
NCB_REGISTER_SUBCLASS_DELAY(RectF) {
    NCB_CONSTRUCTOR((tjs_real, tjs_real, tjs_real, tjs_real));
    NCB_MEMBER_PROPERTY(x, tjs_real, x);
    NCB_MEMBER_PROPERTY(y, tjs_real, y);
    NCB_MEMBER_PROPERTY(width, tjs_real, w);
    NCB_MEMBER_PROPERTY(height, tjs_real, h);
    NCB_PROPERTY_RO(left, GetLeft);
    NCB_PROPERTY_RO(top, GetTop);
    NCB_PROPERTY_RO(right, GetRight);
    NCB_PROPERTY_RO(bottom, GetBottom);
    NCB_ARG_PROPERTY_RO(location, PointF, GetLocation);
    NCB_ARG_PROPERTY_RO(bounds, RectF, GetBounds);
    NCB_METHOD(Clone);
    NCB_METHOD(Equals);
    NCB_METHOD_DETAIL(Inflate, Class, void, Class::Inflate,
                      (tjs_real, tjs_real));
    NCB_METHOD_DETAIL(InflatePoint, Class, void, Class::Inflate,
                      (const PointF &));
    NCB_METHOD(IntersectsWith);
    NCB_METHOD(IsEmptyArea);
    NCB_METHOD_DETAIL(Offset, Class, void, Class::Offset, (tjs_real, tjs_real));
    NCB_METHOD(Union);
};

// --------------------------------------------------------------------
// GDI+のデフォルトコンストラクタ/コピーコンストラクタを持たない型の登録
// --------------------------------------------------------------------

/**
 * GDI+オブジェクトのラッピング用テンプレートクラス
 */
template <class T>
class GdipWrapper {
    typedef T GdipClassT;
    typedef GdipWrapper<GdipClassT> WrapperT;

protected:
    GdipClassT *obj;

public:
    // デフォルトコンストラクタ
    GdipWrapper() : obj(NULL) {}

    // 関数の帰り値としてのオブジェクト生成時用。
    // そのまま渡されたポインタを使う
    GdipWrapper(GdipClassT *obj) : obj(obj) {}

    // コピーコンストラクタ
    // 内蔵オブジェクトは Cloneする
    GdipWrapper(const GdipWrapper &orig) : obj(NULL) {
        if(orig.obj) {
            obj = orig.obj->Clone();
        }
    }

    // デストラクタ
    ~GdipWrapper() { delete obj; }

    GdipClassT *getGdipObject() { return obj; }

    void setGdipObject(GdipClassT *src) {
        if(obj) {
            delete obj;
        }
        obj = src;
    }

    struct BridgeFunctor {
        GdipClassT *operator()(WrapperT *p) const { return p->getGdipObject(); }
    };

    template <class CastT>
    struct CastBridgeFunctor {
        CastT *operator()(WrapperT *p) const {
            return (CastT *)p->getGdipObject();
        }
    };
};

/**
 * GDI+オブジェクトをラッピングしたクラス用のコンバータ（汎用）
 */
template <class T>
struct GdipTypeConvertor {
    typedef typename ncbTypeConvertor::Stripper<T>::Type GdipClassT;
    typedef T *GdipClassP;
    typedef GdipWrapper<GdipClassT> WrapperT;
    typedef ncbInstanceAdaptor<WrapperT> AdaptorT;

protected:
    GdipClassT *result; // 結果の一時保持用
public:
    GdipTypeConvertor() : result(nullptr) {}

    ~GdipTypeConvertor() { delete result; }

    virtual void operator()(GdipClassP &dst, const tTJSVariant &src) {
        WrapperT *obj;
        if(src.Type() == tvtObject &&
           (obj = AdaptorT::GetNativeInstance(src.AsObjectNoAddRef()))) {
            dst = obj->getGdipObject();
        } else {
            // FIXME: nullptr danger!!
            dst = NULL;
        }
    }

    void operator()(tTJSVariant &dst, const GdipClassP &src) {
        if(src != nullptr) {
            iTJSDispatch2 *adpobj = AdaptorT::CreateAdaptor(new WrapperT(src));
            if(adpobj) {
                dst = tTJSVariant(adpobj, adpobj);
                adpobj->Release();
            } else {
                // FIXME: nullptr danger!!
                // dst = NULL;
            }
        } else {
            dst.Clear();
        }
    }
};

// コンバータ登録用登録用マクロ

#define NCB_GDIP_CONVERTOR(type)                                               \
    NCB_SET_CONVERTOR(type *, GdipTypeConvertor<type>);                        \
    NCB_SET_CONVERTOR(const type *, GdipTypeConvertor<const type>)

#define NCB_GDIP_CONVERTOR2(type, convertor)                                   \
    NCB_SET_CONVERTOR(type *, convertor<type>);                                \
    NCB_SET_CONVERTOR(const type *, convertor<const type>)

// ラッピング処理用
#define NCB_REGISTER_GDIP_SUBCLASS(Class)                                      \
    NCB_GDIP_CONVERTOR(Class);                                                 \
    NCB_REGISTER_SUBCLASS(GdipWrapper<Class>) {                                \
        typedef Class GdipClass;
#define NCB_REGISTER_GDIP_SUBCLASS2(Class, Convertor)                          \
    NCB_GDIP_CONVERTOR2(Class, Convertor);                                     \
    NCB_REGISTER_SUBCLASS(GdipWrapper<Class>) {                                \
        typedef Class GdipClass;
#define NCB_GDIP_METHOD(name)                                                  \
    Method(TJS_W(#name), &GdipClass::name,                                     \
           Bridge<GdipWrapper<GdipClass>::BridgeFunctor>())
#define NCB_GDIP_MCAST(ret, method, args)                                      \
    static_cast<ret(GdipClass::*) args>(&GdipClass::method)
#define NCB_GDIP_METHOD2(name, ret, method, args)                              \
    Method(TJS_W(#name), NCB_GDIP_MCAST(ret, method, args),                    \
           Bridge<GdipWrapper<GdipClass>::BridgeFunctor>())
#define NCB_GDIP_PROPERTY(name, get, set)                                      \
    Property(TJS_W(#name), &GdipClass::get, &GdipClass::set,                   \
             Bridge<GdipWrapper<GdipClass>::BridgeFunctor>())
// XXX うまくうごかない
#define NCB_GDIP_PROPERTY_RO(name, get)                                        \
    Property(TJS_W(#name), &GdipClass::get, (int)0,                            \
             Bridge<GdipWrapper<GdipClass>::BridgeFunctor>())
#define NCB_GDIP_MEMBER_PROPERTY(name, type, membername)                       \
    struct AutoProp_##name {                                                   \
        static void ProxySet(GdipClass *inst, type value) {                    \
            inst->membername = value;                                          \
        }                                                                      \
        static type ProxyGet(GdipClass *inst) { return inst->membername; }     \
    };                                                                         \
    Property(TJS_W(#name), AutoProp_##name::ProxyGet,                          \
             AutoProp_##name::ProxySet,                                        \
             Bridge<GdipWrapper<GdipClass>::BridgeFunctor>())


// ------------------------------------------------------- Matrix

template <typename>
struct MatrixConvertor : GdipTypeConvertor<GdipMatrix> {
    void operator()(GdipClassP &dst, const tTJSVariant &src) {
        WrapperT *obj;
        if(src.Type() == tvtObject) {
            if((obj = AdaptorT::GetNativeInstance(src.AsObjectNoAddRef()))) {
                dst = obj->getGdipObject();
            } else {
                ncbPropAccessor info(src);
                if(IsArray(src)) {
                    this->result = new GdipMatrix(
                        BLMatrix2D((tjs_real)info.getRealValue(0),
                                   (tjs_real)info.getRealValue(1),
                                   (tjs_real)info.getRealValue(2),
                                   (tjs_real)info.getRealValue(3),
                                   (tjs_real)info.getRealValue(4),
                                   (tjs_real)info.getRealValue(5)));
                } else {
                    this->result = new GdipMatrix(
                        BLMatrix2D((tjs_real)info.getRealValue(TJS_W("m11")),
                                   (tjs_real)info.getRealValue(TJS_W("m12")),
                                   (tjs_real)info.getRealValue(TJS_W("m21")),
                                   (tjs_real)info.getRealValue(TJS_W("m22")),
                                   (tjs_real)info.getRealValue(TJS_W("dx")),
                                   (tjs_real)info.getRealValue(TJS_W("dy"))));
                }
                dst = this->result;
            }
        } else {
            dst = NULL;
        }
    }
};

static tjs_error MatrixFactory(GdipWrapper<GdipMatrix> **result,
                               tjs_int numparams, tTJSVariant **params,
                               iTJSDispatch2 *objthis) {
    BLMatrix2D *matrix = NULL;
    RectF *rect = NULL;
    PointF *point = NULL;
    if(numparams == 0) {
        matrix = new BLMatrix2D();
    } else if(numparams == 2 &&
              (params[0]->Type() == tvtObject &&
               (rect = ncbInstanceAdaptor<RectF>::GetNativeInstance(
                    params[0]->AsObjectNoAddRef()))) &&
              (params[1]->Type() == tvtObject &&
               (point = ncbInstanceAdaptor<PointF>::GetNativeInstance(
                    params[0]->AsObjectNoAddRef())))) {
        ncbPropAccessor rectObj(*params[0]);
        ncbPropAccessor pointsObj(*params[1]);
        RectF srcRect = getRect(*params[0]);
        std::vector<PointF> destPoints;
        getPoints(*params[1], destPoints);
        if(destPoints.size() >= 3) {
            float srcWidth = srcRect.w;
            float srcHeight = srcRect.h;
            float dx1 = destPoints[0].x;
            float dy1 = destPoints[0].y;
            float dx2 = destPoints[1].x;
            float dy2 = destPoints[1].y;
            float dx3 = destPoints[2].x;
            float dy3 = destPoints[2].y;
            float sx1 = srcRect.x;
            float sy1 = srcRect.y;
            float sx2 = srcRect.x + srcWidth;
            float sy2 = srcRect.y;
            float sx3 = srcRect.x;
            float sy3 = srcRect.y + srcHeight;

            float denom =
                sx1 * (sy2 - sy3) + sx2 * (sy3 - sy1) + sx3 * (sy1 - sy2);

            if(fabs(denom) < 1e-10) {
                matrix = new BLMatrix2D();
            } else {
                float a = (dx1 * (sy2 - sy3) + dx2 * (sy3 - sy1) +
                           dx3 * (sy1 - sy2)) /
                    denom;
                float b = (dy1 * (sy2 - sy3) + dy2 * (sy3 - sy1) +
                           dy3 * (sy1 - sy2)) /
                    denom;
                float c = (dx1 * (sx3 - sx2) + dx2 * (sx1 - sx3) +
                           dx3 * (sx2 - sx1)) /
                    denom;
                float d = (dy1 * (sx3 - sx2) + dy2 * (sx1 - sx3) +
                           dy3 * (sx2 - sx1)) /
                    denom;
                float e = (dx1 * (sx2 * sy3 - sx3 * sy2) +
                           dx2 * (sx3 * sy1 - sx1 * sy3) +
                           dx3 * (sx1 * sy2 - sx2 * sy1)) /
                    denom;
                float f = (dy1 * (sx2 * sy3 - sx3 * sy2) +
                           dy2 * (sx3 * sy1 - sx1 * sy3) +
                           dy3 * (sx1 * sy2 - sx2 * sy1)) /
                    denom;

                matrix = new BLMatrix2D(a, b, c, d, e, f);
            }
        } else {
            matrix = new BLMatrix2D();
        }
    } else if(numparams == 6) {
        matrix = new BLMatrix2D(
            (tjs_real)params[0]->AsReal(), (tjs_real)params[1]->AsReal(),
            (tjs_real)params[2]->AsReal(), (tjs_real)params[3]->AsReal(),
            (tjs_real)params[4]->AsReal(), (tjs_real)params[5]->AsReal());
    } else {
        return TJS_E_INVALIDPARAM;
    }
    *result = new GdipWrapper<GdipMatrix>(new GdipMatrix(BLMatrix2D(*matrix)));
    return TJS_S_OK;
}

NCB_REGISTER_GDIP_SUBCLASS2(GdipMatrix, MatrixConvertor)
Factory(MatrixFactory);
NCB_GDIP_METHOD(OffsetX);
NCB_GDIP_METHOD(OffsetY);
NCB_GDIP_METHOD(Equals);
NCB_GDIP_METHOD(SetElements);
NCB_GDIP_METHOD(GetLastStatus);
NCB_GDIP_METHOD(Invert);
NCB_GDIP_METHOD(IsIdentity);
NCB_GDIP_METHOD(IsInvertible);
NCB_GDIP_METHOD(Multiply);
NCB_GDIP_METHOD(Reset);
NCB_GDIP_METHOD(Rotate);
NCB_GDIP_METHOD(RotateAt);
NCB_GDIP_METHOD(Scale);
NCB_GDIP_METHOD(Shear);
NCB_GDIP_METHOD(Translate);
}
;

// ------------------------------------------------------- Image

/**
 * イメージ用コンバータ
 * 文字列からも変更可能
 */
template <class T>
struct ImageConvertor : public GdipTypeConvertor<GdipImage> {
    void operator()(GdipClassP &dst, const tTJSVariant &src) {
        if(src.Type() == tvtObject) {
            WrapperT *obj;
            if((obj = AdaptorT::GetNativeInstance(src.AsObjectNoAddRef()))) {
                dst = obj->getGdipObject();
            } else {
                LayerExDraw *layer =
                    ncbInstanceAdaptor<LayerExDraw>::GetNativeInstance(
                        src.AsObjectNoAddRef());
                if(layer) {
                    // レイヤを Image として渡された場合はビットマップを参照する
                    // Image を新しく作り、コンバータが所有権を持つ。
                    dst = this->result = layer->createImageFromLayer();
                } else {
                    dst = NULL;
                }
            }
        } else if(src.Type() == tvtString) { // 文字列から生成
            dst = this->result = new GdipImage(loadImage(src.GetString()));
        } else {
            dst = NULL;
        }
    }
};


static tjs_error ImageFactory(GdipWrapper<GdipImage> **result,
                              tjs_int numparams, tTJSVariant **params,
                              iTJSDispatch2 *objthis) {
    if(numparams == 0) {
        *result = new GdipWrapper<GdipImage>();
        return TJS_S_OK;
    } else if(numparams > 0 && params[0]->Type() == tvtString) {
        BLImage image = loadImage(params[0]->GetString());
        if(!image.empty()) {
            *result = new GdipWrapper<GdipImage>(new GdipImage(image));
            return TJS_S_OK;
        } else {
            TVPThrowExceptionMessage(TJS_W("cannot open:%1"), *params[0]);
        }
    }
    return TJS_E_INVALIDPARAM;
}

static void ImageLoad(GdipWrapper<GdipImage> *obj, const tjs_char *filename) {
    GdipImage *image = new GdipImage(loadImage(filename));
    if(image) {
        obj->setGdipObject(image);
    } else {
        TVPThrowExceptionMessage(TJS_W("cannot open:%1"), ttstr(filename));
    }
}

static tTJSVariant ImageClone(GdipWrapper<GdipImage> *obj) {
    typedef GdipWrapper<GdipImage> WrapperT;
    typedef ncbInstanceAdaptor<WrapperT> AdaptorT;
    tTJSVariant ret;
    GdipImage *src = obj->getGdipObject()->Clone();
    if(src) {
        iTJSDispatch2 *adpobj = AdaptorT::CreateAdaptor(new WrapperT(src));
        if(adpobj) {
            ret = tTJSVariant(adpobj, adpobj);
            adpobj->Release();
        } else {
            delete src;
        }
    }
    return ret;
}

static tTJSVariant ImageBounds(GdipWrapper<GdipImage> *obj) {
    typedef ncbInstanceAdaptor<RectF> AdaptorT;
    tTJSVariant ret;
    RectF src = obj->getGdipObject()->GetBounds();
    RectF *bounds = new RectF(src);
    iTJSDispatch2 *adpobj = AdaptorT::CreateAdaptor(bounds);
    if(adpobj) {
        ret = tTJSVariant(adpobj, adpobj);
        adpobj->Release();
    } else {
        delete bounds;
    }
    return ret;
}

NCB_REGISTER_GDIP_SUBCLASS2(GdipImage, ImageConvertor)
Factory(ImageFactory);
NCB_METHOD_PROXY(load, ImageLoad);
NCB_METHOD_PROXY(Clone, ImageClone);
NCB_METHOD_PROXY(GetBounds, ImageBounds);
NCB_GDIP_METHOD(GetFlags);
NCB_GDIP_METHOD(GetHeight);
NCB_GDIP_METHOD(GetHorizontalResolution);
NCB_GDIP_METHOD(GetLastStatus);
NCB_GDIP_METHOD(GetPixelFormat);
NCB_GDIP_METHOD(GetType);
NCB_GDIP_METHOD(GetVerticalResolution);
NCB_GDIP_METHOD(GetWidth);
NCB_GDIP_METHOD(RotateFlip);
}
;

// ------------------------------------------------------
// 自前記述クラス登録
// ------------------------------------------------------

NCB_REGISTER_SUBCLASS(FontInfo) {
    NCB_CONSTRUCTOR((const tjs_char *, tjs_real, tjs_int));
    NCB_PROPERTY(familyName, getFamilyName, setFamilyName);
    NCB_PROPERTY(emSize, getEmSize, setEmSize);
    NCB_PROPERTY(style, getStyle, setStyle);
    NCB_PROPERTY(forceSelfPathDraw, getForceSelfPathDraw, setForceSelfPathDraw);
    NCB_PROPERTY_RO(ascent, getAscent);
    NCB_PROPERTY_RO(descent, getDescent);
    NCB_PROPERTY_RO(ascentLeading, getAscentLeading);
    NCB_PROPERTY_RO(descentLeading, getDescentLeading);
    NCB_PROPERTY_RO(lineSpacing, getLineSpacing);
};

NCB_REGISTER_SUBCLASS(Appearance) {
    NCB_CONSTRUCTOR(());
    NCB_METHOD(clear);
    NCB_METHOD(addBrush);
    NCB_METHOD(addPen);
};

NCB_REGISTER_SUBCLASS(Path) {
    NCB_CONSTRUCTOR(());
    NCB_METHOD(startFigure);
    NCB_METHOD(closeFigure);
    NCB_METHOD(drawArc);
    NCB_METHOD(drawPie);
    NCB_METHOD(drawBezier);
    NCB_METHOD(drawBeziers);
    NCB_METHOD(drawClosedCurve);
    NCB_METHOD(drawClosedCurve2);
    NCB_METHOD(drawCurve);
    NCB_METHOD(drawCurve2);
    NCB_METHOD(drawCurve3);
    NCB_METHOD(drawEllipse);
    NCB_METHOD(drawLine);
    NCB_METHOD(drawLines);
    NCB_METHOD(drawPolygon);
    NCB_METHOD(drawRectangle);
    NCB_METHOD(drawRectangles);
};

#define ENUM(n) Variant(#n, (int)n)
#define NCB_SUBCLASS_NAME(name) NCB_SUBCLASS(name, name)
#define NCB_GDIP_SUBCLASS(Class) NCB_SUBCLASS(Class, GdipWrapper<Class>)

NCB_REGISTER_CLASS(GdiPlus) {
    // enums

    // Status
    ENUM(Ok);
    ENUM(GenericError);
    ENUM(InvalidParameter);
    ENUM(OutOfMemory);
    ENUM(ObjectBusy);
    ENUM(InsufficientBuffer);
    ENUM(NotImplemented);
    ENUM(Win32Error);
    ENUM(WrongState);
    ENUM(Aborted);
    ENUM(FileNotFound);
    ENUM(ValueOverflow);
    ENUM(AccessDenied);
    ENUM(UnknownImageFormat);
    ENUM(FontFamilyNotFound);
    ENUM(FontStyleNotFound);
    ENUM(NotTrueTypeFont);
    ENUM(UnsupportedGdiplusVersion);
    ENUM(GdiplusNotInitialized);
    ENUM(PropertyNotFound);
    ENUM(PropertyNotSupported);
    ENUM(ProfileNotFound);

    ENUM(FontStyleRegular);
    ENUM(FontStyleBold);
    ENUM(FontStyleItalic);
    ENUM(FontStyleBoldItalic);
    ENUM(FontStyleUnderline);
    ENUM(FontStyleStrikeout);

    ENUM(BrushTypeSolidColor);
    ENUM(BrushTypeHatchFill);
    ENUM(BrushTypeTextureFill);
    ENUM(BrushTypePathGradient);
    ENUM(BrushTypeLinearGradient);

    ENUM(DashCapFlat);
    ENUM(DashCapRound);
    ENUM(DashCapTriangle);

    ENUM(DashStyleSolid);
    ENUM(DashStyleDash);
    ENUM(DashStyleDot);
    ENUM(DashStyleDashDot);
    ENUM(DashStyleDashDotDot);

    ENUM(HatchStyleHorizontal);
    ENUM(HatchStyleVertical);
    ENUM(HatchStyleForwardDiagonal);
    ENUM(HatchStyleBackwardDiagonal);
    ENUM(HatchStyleCross);
    ENUM(HatchStyleDiagonalCross);
    ENUM(HatchStyle05Percent);
    ENUM(HatchStyle10Percent);
    ENUM(HatchStyle20Percent);
    ENUM(HatchStyle25Percent);
    ENUM(HatchStyle30Percent);
    ENUM(HatchStyle40Percent);
    ENUM(HatchStyle50Percent);
    ENUM(HatchStyle60Percent);
    ENUM(HatchStyle70Percent);
    ENUM(HatchStyle75Percent);
    ENUM(HatchStyle80Percent);
    ENUM(HatchStyle90Percent);
    ENUM(HatchStyleLightDownwardDiagonal);
    ENUM(HatchStyleLightUpwardDiagonal);
    ENUM(HatchStyleDarkDownwardDiagonal);
    ENUM(HatchStyleDarkUpwardDiagonal);
    ENUM(HatchStyleWideDownwardDiagonal);
    ENUM(HatchStyleWideUpwardDiagonal);
    ENUM(HatchStyleLightVertical);
    ENUM(HatchStyleLightHorizontal);
    ENUM(HatchStyleNarrowVertical);
    ENUM(HatchStyleNarrowHorizontal);
    ENUM(HatchStyleDarkVertical);
    ENUM(HatchStyleDarkHorizontal);
    ENUM(HatchStyleDashedDownwardDiagonal);
    ENUM(HatchStyleDashedUpwardDiagonal);
    ENUM(HatchStyleDashedHorizontal);
    ENUM(HatchStyleDashedVertical);
    ENUM(HatchStyleSmallConfetti);
    ENUM(HatchStyleLargeConfetti);
    ENUM(HatchStyleZigZag);
    ENUM(HatchStyleWave);
    ENUM(HatchStyleDiagonalBrick);
    ENUM(HatchStyleHorizontalBrick);
    ENUM(HatchStyleWeave);
    ENUM(HatchStylePlaid);
    ENUM(HatchStyleDivot);
    ENUM(HatchStyleDottedGrid);
    ENUM(HatchStyleDottedDiamond);
    ENUM(HatchStyleShingle);
    ENUM(HatchStyleTrellis);
    ENUM(HatchStyleSphere);
    ENUM(HatchStyleSmallGrid);
    ENUM(HatchStyleSmallCheckerBoard);
    ENUM(HatchStyleLargeCheckerBoard);
    ENUM(HatchStyleOutlinedDiamond);
    ENUM(HatchStyleSolidDiamond);
    ENUM(HatchStyleTotal);
    ENUM(HatchStyleLargeGrid);
    ENUM(HatchStyleMin);
    ENUM(HatchStyleMax);

    ENUM(LinearGradientModeHorizontal);
    ENUM(LinearGradientModeVertical);
    ENUM(LinearGradientModeForwardDiagonal);
    ENUM(LinearGradientModeBackwardDiagonal);

    ENUM(LineCapFlat);
    ENUM(LineCapSquare);
    ENUM(LineCapRound);
    ENUM(LineCapTriangle);
    ENUM(LineCapNoAnchor);
    ENUM(LineCapSquareAnchor);
    ENUM(LineCapRoundAnchor);
    ENUM(LineCapDiamondAnchor);
    ENUM(LineCapArrowAnchor);

    ENUM(LineJoinMiter);
    ENUM(LineJoinBevel);
    ENUM(LineJoinRound);
    ENUM(LineJoinMiterClipped);

    ENUM(PenAlignmentCenter);
    ENUM(PenAlignmentInset);

    ENUM(WrapModeTile);
    ENUM(WrapModeTileFlipX);
    ENUM(WrapModeTileFlipY);
    ENUM(WrapModeTileFlipXY);
    ENUM(WrapModeClamp);

    ENUM(MatrixOrderPrepend);
    ENUM(MatrixOrderAppend);

    ENUM(ImageTypeUnknown);
    ENUM(ImageTypeBitmap);
    ENUM(ImageTypeMetafile);

    ENUM(RotateNoneFlipNone);
    ENUM(Rotate90FlipNone);
    ENUM(Rotate180FlipNone);
    ENUM(Rotate270FlipNone);
    ENUM(RotateNoneFlipX);
    ENUM(Rotate90FlipX);
    ENUM(Rotate180FlipX);
    ENUM(Rotate270FlipX);
    ENUM(RotateNoneFlipY);
    ENUM(Rotate90FlipY);
    ENUM(Rotate180FlipY);
    ENUM(Rotate270FlipY);
    ENUM(RotateNoneFlipXY);
    ENUM(Rotate90FlipXY);
    ENUM(Rotate180FlipXY);
    ENUM(Rotate270FlipXY);

    ENUM(SmoothingModeInvalid);
    ENUM(SmoothingModeDefault);
    ENUM(SmoothingModeHighSpeed);
    ENUM(SmoothingModeHighQuality);
    ENUM(SmoothingModeNone);
    ENUM(SmoothingModeAntiAlias);

    ENUM(TextRenderingHintSystemDefault);
    ENUM(TextRenderingHintSingleBitPerPixelGridFit);
    ENUM(TextRenderingHintSingleBitPerPixel);
    ENUM(TextRenderingHintAntiAliasGridFit);
    ENUM(TextRenderingHintAntiAlias);
    ENUM(TextRenderingHintClearTypeGridFit);

    // statics
    NCB_METHOD(addPrivateFont);
    NCB_METHOD(getFontList);

    // classes
    NCB_SUBCLASS_NAME(PointF);
    NCB_SUBCLASS_NAME(RectF);

    SubClass(TJS_W("Image"), TypeWrap<GdipWrapper<GdipImage>>());
    SubClass(TJS_W("Matrix"), TypeWrap<GdipWrapper<GdipMatrix>>());

    NCB_SUBCLASS(Font, FontInfo);
    NCB_SUBCLASS(Appearance, Appearance);
    NCB_SUBCLASS(Path, Path);
}

NCB_GET_INSTANCE_HOOK(LayerExDraw){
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

#define LAYEREX_METHOD(type, name)                                             \
    Method(TJS_W(#name), &Type::name,                                          \
           Bridge<LayerExDraw::BridgeFunctor<type>>())

/**
 * Image はラッピングする必要があるので rawcallback で対応
 */
static tjs_error GetRecordImage(tTJSVariant *result, tjs_int numparams,
                                tTJSVariant **param, iTJSDispatch2 *objthis) {
    LayerExDraw *obj =
        ncbInstanceAdaptor<LayerExDraw>::GetNativeInstance(objthis, true);
    if(result)
        result->Clear();
    if(obj) {
        GdipImage *image = obj->getRecordImage();
        if(image) {
            typedef GdipWrapper<GdipImage> WrapperT;
            WrapperT *wrap = new WrapperT(image);
            iTJSDispatch2 *adpobj =
                ncbInstanceAdaptor<WrapperT>::CreateAdaptor(wrap);
            if(adpobj) {
                if(result)
                    *result = tTJSVariant(adpobj, adpobj);
                adpobj->Release();
            } else {
                delete wrap;
                delete image;
            }
        }
    }
    return TJS_S_OK;
}

// フックつきアタッチ
NCB_ATTACH_CLASS_WITH_HOOK(LayerExDraw, Layer) {
    NCB_PROPERTY(updateWhenDraw, getUpdateWhenDraw, setUpdateWhenDraw);
    NCB_PROPERTY(smoothingMode, getSmoothingMode, setSmoothingMode);
    NCB_PROPERTY(textRenderingHint, getTextRenderingHint, setTextRenderingHint);

    NCB_METHOD(setViewTransform);
    NCB_METHOD(resetViewTransform);
    NCB_METHOD(rotateViewTransform);
    NCB_METHOD(scaleViewTransform);
    NCB_METHOD(translateViewTransform);

    NCB_METHOD(setTransform);
    NCB_METHOD(resetTransform);
    NCB_METHOD(rotateTransform);
    NCB_METHOD(scaleTransform);
    NCB_METHOD(translateTransform);

    NCB_METHOD(clear);
    NCB_METHOD(drawPath);
    NCB_METHOD(drawArc);
    NCB_METHOD(drawPie);
    NCB_METHOD(drawBezier);
    NCB_METHOD(drawBeziers);
    NCB_METHOD(drawClosedCurve);
    NCB_METHOD(drawClosedCurve2);
    NCB_METHOD(drawCurve);
    NCB_METHOD(drawCurve2);
    NCB_METHOD(drawCurve3);
    NCB_METHOD(drawEllipse);
    NCB_METHOD(drawLine);
    NCB_METHOD(drawLines);
    NCB_METHOD(drawPolygon);
    NCB_METHOD(drawRectangle);
    NCB_METHOD(drawRectangles);
    NCB_METHOD(drawPathString);
    NCB_METHOD(drawString);
    NCB_METHOD(measureString);
    NCB_METHOD(measureStringInternal);

    NCB_METHOD(drawImage);
    NCB_METHOD(drawImageRect);
    NCB_METHOD(drawImageStretch);
    NCB_METHOD(drawImageAffine);

    NCB_PROPERTY(record, getRecord, setRecord);
    NCB_METHOD_RAW_CALLBACK(getRecordImage, GetRecordImage, 0);
    NCB_METHOD(redrawRecord);
    NCB_METHOD(saveRecord);
    NCB_METHOD(loadRecord);
}

// ----------------------------------- 起動・開放処理

NCB_PRE_REGIST_CALLBACK(initGdiPlus);
NCB_POST_UNREGIST_CALLBACK(deInitGdiPlus);
