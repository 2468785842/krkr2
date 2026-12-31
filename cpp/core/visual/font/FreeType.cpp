//---------------------------------------------------------------------------
/*
        Risa [りさ]      alias 吉里吉里3 [kirikiri-3]
         stands for "Risa Is a Stagecraft Architecture"
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
//! @file
//! @brief FreeType フォントドライバ
//---------------------------------------------------------------------------

#include "tjsCommHead.h"
#include "FreeType.h"
// #include "NativeFreeTypeFace.h"
// #include "uni_cp932.h"
// #include "cp932_uni.h"

#include "BinaryStream.h"
#include "MsgIntf.h"
#include "SysInitIntf.h"
#include "ComplexRect.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4819)
#endif
#include <ft2build.h>
#include FT_TRUETYPE_UNPATENTED_H
#include FT_SYNTHESIS_H
#include FT_BITMAP_H
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include "FontImpl.h"
#include "FontImageCache.h"

#include "StringUtil.h"

//---------------------------------------------------------------------------

FT_Library FreeTypeLibrary = nullptr; //!< FreeType ライブラリ
void TVPInitializeFont() {
    if(FreeTypeLibrary == nullptr) {
        FT_Error err = FT_Init_FreeType(&FreeTypeLibrary);
    }
}
void TVPUninitializeFreeFont() {
    if(FreeTypeLibrary) {
        FT_Done_FreeType(FreeTypeLibrary);
        FreeTypeLibrary = nullptr;
    }
}

//---------------------------------------------------------------------------
namespace {
    std::string MakeFontImageCacheKey(const TVPFontCacheIdentity &identity) {
        std::string key = identity.NativePath.empty() ? std::string("storage:")
                                                      : std::string("native:");
        key += identity.NativePath.empty() ? identity.Path.AsU8String()
                                           : identity.NativePath;
        key += '#';
        key += std::to_string(identity.Generation);
        return key;
    }

    tTVPFontImageCache &GetFontImageCache() {
        static tTVPFontImageCache cache;
        return cache;
    }

    // フォントファイル全体を読み込んで共有する。KAG の文字列計測は同じ文字を
    // 毎フレーム何度も FreeType に問い合わせるため、FreeType のストリームが
    // 小さな読み取りを大量に発行するとファイル I/O が支配的になる。
    // キャッシュキーは fontname ではなく、実際に開いたフォント資源の
    // Path/NativePath + フォント名マッピング代次。同名族の addFont 置換や
    // 未知フォント名のデフォルトフォールバック後の登録でも古い画像を返さない。
    tTVPFontImageCache::Image
    LoadSharedFontImage(const TVPFontCacheIdentity &identity,
                        const ttstr &fontname, tTJSBinaryStream *stream) {
        tTVPFontImageCache &cache = GetFontImageCache();
        const std::string key = MakeFontImageCacheKey(identity);
        if(auto cached = cache.Find(key, identity.Generation))
            return cached;
        const tjs_uint64 size = stream->GetSize();
        if(size > 0x7fffffffULL)
            TVPThrowExceptionMessage(TVPCannotOpenFontFile, fontname);
        // 空文件不再在这里提前抛异常：保留旧路径（后续 OpenFaceByIndex 失败
        // 抛 TVPFontCannotBeUsed）的异常类型与语义。
        auto image = std::make_shared<std::vector<unsigned char>>(
            static_cast<size_t>(size));
        if(size == 0)
            return image;
        stream->ReadBuffer(image->data(), static_cast<tjs_uint>(size));
        return cache.Admit(key, identity.Generation, image);
    }
} // namespace

//---------------------------------------------------------------------------
/**
 * ファイルシステム経由でのFreeType Face クラス
 */
class tGenericFreeTypeFace : public tBaseFreeTypeFace {
protected:
    FT_Face Face; //!< FreeType face オブジェクト
    // フォントファイル全体のメモリイメージ。FreeType はこれまでファイル
    // ストリーム経由で小さな読み取りを大量に発行しており、無バッファの
    // ファイルストリームでは 1 回の文字計量で数十回のシステムコールに
    // なっていた。全体を一度だけ読み込んでメモリ上のストリームとして渡す。
    // 同一フォントを複数の Face が使う場合と、フォント切り替え時の再読込を
    // 避けるため、解析済みのフォント資源＋マッピング代次をキーに共有する。
    std::shared_ptr<const std::vector<unsigned char>> FontImage;
    std::vector<ttstr> FaceNames; //!< Face名を列挙した配列

private:
    FT_StreamRec Stream;

public:
    tGenericFreeTypeFace(const ttstr &fontname, tjs_uint32 options);
    ~tGenericFreeTypeFace() override;

    FT_Face GetFTFace() const override;
    void GetFaceNameList(std::vector<ttstr> &dest) const override;
    tjs_char GetDefaultChar() const override { return L' '; }

private:
    void Clear();
    bool OpenFaceByIndex(tjs_uint index, FT_Face &face);
};
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
/**
 * コンストラクタ
 * @param fontname	フォント名
 * @param options	オプション(TVP_TF_XXXX
 * 定数かTVP_FACE_OPTIONS_XXXX定数の組み合わせ)
 */
tGenericFreeTypeFace::tGenericFreeTypeFace(const ttstr &fontname,
                                           tjs_uint32 options) {
    // フィールドの初期化
    Face = nullptr;
    memset(&Stream, 0, sizeof(Stream));

    TVPFontCacheIdentity identity;
    std::unique_ptr<tTJSBinaryStream> stream;
    if(TVPResolveFontCacheIdentity(fontname, identity))
        stream.reset(TVPCreateFontStream(fontname));
    if(!stream)
        TVPThrowExceptionMessage(TVPCannotOpenFontFile, fontname);

    // フォントファイル全体をメモリへ読み込み、FreeType にはメモリ上の
    // ストリームとして渡す（小さな読み取りごとのファイル I/O を無くす）。
    // stream は unique_ptr で正常/例外の全経路において自動解放される。
    FontImage = LoadSharedFontImage(identity, fontname, stream.get());
    stream.reset();
    if(FontImage->empty()) {
        // 空ファイルは旧実装では OpenFaceByIndex 失敗経由で
        // TVPFontCannotBeUsed になっていた。同じ例外型・意味を保つ。
        TVPThrowExceptionMessage(TVPFontCannotBeUsed, fontname);
    }

    // FT_StreamRec の各フィールドを埋める
    FT_StreamRec *fsr = &Stream;
    fsr->base = const_cast<unsigned char *>(FontImage->data());
    fsr->size = static_cast<unsigned long>(FontImage->size());
    fsr->pos = 0;
    fsr->descriptor.pointer = nullptr;
    fsr->pathname.pointer = nullptr;
    fsr->read = nullptr;
    fsr->close = nullptr;

    // Face をそれぞれ開き、Face名を取得して FaceNames に格納する
    tjs_uint face_num = 1;

    FT_Face face = nullptr;

    for(tjs_uint i = 0; i < face_num; i++) {
        if(!OpenFaceByIndex(i, face)) {
            FaceNames.push_back(ttstr());
        } else {
            const char *name = face->family_name;
            ttstr wname;
            TVPEncodeUTF8ToUTF16(wname, std::string(name));
            FaceNames.push_back(wname);
            face_num = face->num_faces;
        }
    }

    if(face)
        FT_Done_Face(face), face = nullptr;

    // FreeType エンジンでファイルを開こうとしてみる
    tjs_uint index = TVP_GET_FACE_INDEX_FROM_OPTIONS(options);
    if(!OpenFaceByIndex(index, Face)) {
        // フォントを開けなかった
        TVPThrowExceptionMessage(TVPFontCannotBeUsed, fontname);
    }
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
/**
 * デストラクタ
 */
tGenericFreeTypeFace::~tGenericFreeTypeFace() {
    if(Face)
        FT_Done_Face(Face), Face = nullptr;
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
/**
 * FreeType の Face オブジェクトを返す
 */
FT_Face tGenericFreeTypeFace::GetFTFace() const { return Face; }
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
/**
 * このフォントファイルが持っているフォントを配列として返す
 */
void tGenericFreeTypeFace::GetFaceNameList(std::vector<ttstr> &dest) const {
    dest = FaceNames;
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
/**
 * 指定インデックスのFaceを開く
 * @param index	開くindex
 * @param face	FT_Face 変数への参照
 * @return	Faceを開ければ true そうでなければ false
 * @note	初めて Face を開く場合は face で指定する変数には nullptr
 * を入れておくこと
 */
bool tGenericFreeTypeFace::OpenFaceByIndex(tjs_uint index, FT_Face &face) {
    if(face)
        FT_Done_Face(face), face = nullptr;

    FT_Parameter parameters[1];
    parameters[0].tag =
        FT_PARAM_TAG_UNPATENTED_HINTING; // Appleの特許回避を行う
    parameters[0].data = nullptr;

    FT_Open_Args args;
    memset(&args, 0, sizeof(args));
    args.flags = FT_OPEN_STREAM;
    args.stream = &Stream;
    args.driver = 0;
    args.num_params = 1;
    args.params = parameters;

    FT_Error err = FT_Open_Face(FreeTypeLibrary, &args, index, &face);

    return err == 0;
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
/**
 * コンストラクタ
 * @param fontname	フォント名
 * @param options	オプション
 */
tFreeTypeFace::tFreeTypeFace(const ttstr &fontname, tjs_uint32 options) :
    FontName(fontname) {
    TVPInitializeFont();

    // フィールドをクリア
    Face = nullptr;
    GlyphIndexToCharcodeVector = nullptr;
    UnicodeToLocalChar = nullptr;
    LocalCharToUnicode = nullptr;
    Options = options;
    Height = 10;
    HeightApplied = false;

    // フォントを開く
    // if(options & TVP_FACE_OPTIONS_FILE)
    {
        // ファイルを開く
        Face = new tGenericFreeTypeFace(fontname, options);
        // 例外がここで発生する可能性があるので注意
    }
    // else
    {
        // ネイティブのフォント名による指定 (プラットフォーム依存)
        // Face = new tNativeFreeTypeFace(fontname, options);
        // 例外がここで発生する可能性があるので注意
    }
    FTFace = Face->GetFTFace();

    // マッピングを確認する
    if(FTFace->charmap == nullptr) {
        // FreeType は自動的に UNICODE マッピングを使用するが、
        // フォントが UNICODE マッピングの情報を含んでいない場合は
        // 自動的な文字マッピングの選択は行われない。
        // とりあえず(日本語環境に限って言えば) SJIS
        // マッピングしかもってない
        // フォントが多いのでSJISを選択させてみる。
#if 0
		FT_Error err = FT_Select_Charmap(FTFace, FT_ENCODING_SJIS);
		if(!err)
		{
			// SJIS への切り替えが成功した
			// 変換関数をセットする
 			UnicodeToLocalChar = UnicodeToSJIS;
 			LocalCharToUnicode = SJISToUnicode;
		}
		else
#else
        FT_Error err;
#endif
        {
            int numcharmap = FTFace->num_charmaps;
            for(int i = 0; i < numcharmap; i++) {
                FT_Encoding enc = FTFace->charmaps[i]->encoding;
                if(enc != FT_ENCODING_NONE && enc != FT_ENCODING_APPLE_ROMAN) {
                    err = FT_Select_Charmap(FTFace, enc);
                    if(!err) {
                        break;
                    }
                }
            }
        }
    }
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
/**
 * デストラクタ
 */
tFreeTypeFace::~tFreeTypeFace() {
    if(GlyphIndexToCharcodeVector)
        delete GlyphIndexToCharcodeVector;
    if(Face)
        delete Face;
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
/**
 * このFaceが保持しているglyphの数を得る
 * @return	このFaceが保持しているglyphの数
 */
tjs_uint tFreeTypeFace::GetGlyphCount() {
    if(!FTFace)
        return 0;

    // FreeType
    // が返してくるグリフの数は、実際に文字コードが割り当てられていない
    // グリフをも含んだ数となっている
    // ここで、実際にフォントに含まれているグリフを取得する
    // TODO:スレッド保護されていないので注意！！！！！！
    if(!GlyphIndexToCharcodeVector) {
        // マップが作成されていないので作成する
        GlyphIndexToCharcodeVector = new tGlyphIndexToCharcodeVector;
        FT_ULong charcode;
        FT_UInt gindex;
        charcode = FT_Get_First_Char(FTFace, &gindex);
        while(gindex != 0) {
            FT_ULong code;
            if(LocalCharToUnicode)
                code = LocalCharToUnicode(charcode);
            else
                code = charcode;
            GlyphIndexToCharcodeVector->push_back(code);
            charcode = FT_Get_Next_Char(FTFace, charcode, &gindex);
        }
        std::sort(GlyphIndexToCharcodeVector->begin(),
                  GlyphIndexToCharcodeVector->end()); // 文字コード順で並び替え
    }

    return (tjs_uint)GlyphIndexToCharcodeVector->size();
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
/**
 * Glyph インデックスから対応する文字コードを得る
 * @param index
 * インデックス(FreeTypeの管理している文字indexとは違うので注意)
 * @return	対応する文字コード(対応するコードが無い場合は 0)
 */
tjs_char tFreeTypeFace::GetCharcodeFromGlyphIndex(tjs_uint index) {
    tjs_uint size = GetGlyphCount(); // グリフ数を得るついでにマップを作成する

    if(!GlyphIndexToCharcodeVector)
        return 0;
    if(index >= size)
        return 0;

    return static_cast<tjs_char>((*GlyphIndexToCharcodeVector)[index]);
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
/**
 * このフォントに含まれるFace名のリストを得る
 * @param dest	格納先配列
 */
void tFreeTypeFace::GetFaceNameList(std::vector<ttstr> &dest) {
    Face->GetFaceNameList(dest);
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
/**
 * フォントの高さを設定する
 * @param height	フォントの高さ(ピクセル単位)
 */
void tFreeTypeFace::SetHeight(int height) {
    if(HeightApplied && Height == height)
        return;
    Height = height;
    HeightApplied = true;
    InvalidateGlyphLayoutCache();
    FT_Error err = FT_Set_Pixel_Sizes(FTFace, 0, Height);
    if(err) {
        // TODO: Error ハンドリング
    }
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
/**
 * 指定した文字コードに対するグリフビットマップを得る
 * @param code	文字コード
 * @return	新規作成されたグリフビットマップオブジェクトへのポインタ
 *			nullptr の場合は変換に失敗した場合
 */
tTVPCharacterData *tFreeTypeFace::GetGlyphFromCharcode(tTVPCharCode code) {
    // グリフスロットにグリフを読み込み、寸法を取得する
    tGlyphMetrics metrics;
    if(!GetGlyphMetricsFromCharcode(code, metrics))
        return nullptr;

    // 文字をレンダリングする
    FT_Error err;

    if(FTFace->glyph->format != FT_GLYPH_FORMAT_BITMAP) {
        FT_Render_Mode mode;
        if(!(Options & TVP_FACE_OPTIONS_NO_ANTIALIASING))
            mode = FT_RENDER_MODE_NORMAL;
        else
            mode = FT_RENDER_MODE_MONO;
        err = FT_Render_Glyph(FTFace->glyph, mode);
        // note: デフォルトのレンダリングモードは
        // FT_RENDER_MODE_NORMAL (256色グレースケール)
        //       FT_RENDER_MODE_MONO は 1bpp モノクローム
        if(err)
            return nullptr;
    }

    // 一応ビットマップ形式をチェック
    FT_Bitmap *ft_bmp = &(FTFace->glyph->bitmap);
    FT_Bitmap new_bmp;
    bool release_ft_bmp = false;
    tTVPCharacterData *glyph_bmp = nullptr;
    try {
        if(ft_bmp->rows && ft_bmp->width) {
            // ビットマップがサイズを持っている場合
            if(ft_bmp->pixel_mode != ft_pixel_mode_grays) {
                // ft_pixel_mode_grays ではないので
                // ft_pixel_mode_grays 形式に変換する
                FT_Bitmap_New(&new_bmp);
                release_ft_bmp = true;
                ft_bmp = &new_bmp;
                err = FT_Bitmap_Convert(FTFace->glyph->library,
                                        &(FTFace->glyph->bitmap), &new_bmp, 1);
                // 結局 tGlyphBitmap
                // 形式に変換する際にアラインメントをし直すので
                // ここで指定する alignment は 1 でよい
                if(err) {
                    if(release_ft_bmp)
                        FT_Bitmap_Done(FTFace->glyph->library, ft_bmp);
                    return nullptr;
                }
            }

            if(ft_bmp->num_grays != 256) {
                // gray レベルが 256 ではない
                // 256 になるように乗算を行う
                tjs_int32 multiply =
                    static_cast<tjs_int32>((static_cast<tjs_int32>(1) << 30) -
                                           1) /
                    (ft_bmp->num_grays - 1);
                for(tjs_int y = ft_bmp->rows - 1; y >= 0; y--) {
                    unsigned char *p = ft_bmp->buffer + y * ft_bmp->pitch;
                    for(tjs_int x = ft_bmp->width - 1; x >= 0; x--) {
                        tjs_int32 v =
                            static_cast<tjs_int32>((*p * multiply) >> 22);
                        *p = static_cast<unsigned char>(v);
                        p++;
                    }
                }
            }
        }
        // 64倍されているものを解除する
        metrics.CellIncX = FT_PosToInt(metrics.CellIncX);
        metrics.CellIncY = FT_PosToInt(metrics.CellIncY);

        // tGlyphBitmap を作成して返す
        // int baseline = (int)(FTFace->height + FTFace->descender) *
        // FTFace->size->metrics.y_ppem / FTFace->units_per_EM;
        int baseline = (int)(FTFace->ascender) * FTFace->size->metrics.y_ppem /
            FTFace->units_per_EM;

        glyph_bmp = new tTVPCharacterData(ft_bmp->buffer, ft_bmp->pitch,
                                          FTFace->glyph->bitmap_left,
                                          baseline - FTFace->glyph->bitmap_top,
                                          ft_bmp->width, ft_bmp->rows, metrics);
        glyph_bmp->Gray = 256;

        if(Options & TVP_TF_UNDERLINE) {
            tjs_int pos = -1, thickness = -1;
            GetUnderline(pos, thickness);
            if(pos >= 0 && thickness > 0) {
                glyph_bmp->AddHorizontalLine(pos, thickness, 255);
            }
        }
        if(Options & TVP_TF_STRIKEOUT) {
            tjs_int pos = -1, thickness = -1;
            GetStrikeOut(pos, thickness);
            if(pos >= 0 && thickness > 0) {
                glyph_bmp->AddHorizontalLine(pos, thickness, 255);
            }
        }
    } catch(...) {
        if(release_ft_bmp)
            FT_Bitmap_Done(FTFace->glyph->library, ft_bmp);
        throw;
    }
    if(release_ft_bmp)
        FT_Bitmap_Done(FTFace->glyph->library, ft_bmp);

    return glyph_bmp;
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
/**
 * 指定した文字コードに対する描画領域を得る
 * @param code	文字コード
 * @return	レンダリング領域矩形へのポインタ
 *			nullptr の場合は変換に失敗した場合
 */
bool tFreeTypeFace::GetGlyphRectFromCharcode(tTVPRect &rt, tTVPCharCode code,
                                             tjs_int &advancex,
                                             tjs_int &advancey) {
    auto &entry = GlyphLayoutCache[code];
    if(entry.rectLoaded) {
        advancex = entry.advX;
        advancey = entry.advY;
        if(entry.rectOk)
            rt = tTVPRect(entry.rectL, entry.rectT, entry.rectR, entry.rectB);
        return entry.rectOk;
    }
    advancex = advancey = 0;
    entry.rectLoaded = true;
    entry.rectOk = false;
    entry.advX = entry.advY = 0;
    if(!LoadGlyphSlotFromCharcode(code))
        return false;

    int baseline = (int)(FTFace->ascender) * FTFace->size->metrics.y_ppem /
        FTFace->units_per_EM;
    /*
    FT_Render_Glyph でレンダリングしないと以下の各値は取得できない
    tjs_int t = baseline - FTFace->glyph->bitmap_top;
    tjs_int l = FTFace->glyph->bitmap_left;
    tjs_int w = FTFace->glyph->bitmap.width;
    tjs_int h = FTFace->glyph->bitmap.rows;
    */
    tjs_int t = baseline - FT_PosToInt(FTFace->glyph->metrics.horiBearingY);
    tjs_int l = FT_PosToInt(FTFace->glyph->metrics.horiBearingX);
    tjs_int w = FT_PosToInt(FTFace->glyph->metrics.width);
    tjs_int h = FT_PosToInt(FTFace->glyph->metrics.height);
    advancex = FT_PosToInt(FTFace->glyph->advance.x);
    advancey = FT_PosToInt(FTFace->glyph->advance.y);
    rt = tTVPRect(l, t, l + w, t + h);
    if(Options & TVP_TF_UNDERLINE) {
        tjs_int pos = -1, thickness = -1;
        GetUnderline(pos, thickness);
        if(pos >= 0 && thickness > 0) {
            if(rt.left > 0)
                rt.left = 0;
            if(rt.right < advancex)
                rt.right = advancex;
            if(pos < rt.top)
                rt.top = pos;
            if((pos + thickness) >= rt.bottom)
                rt.bottom = pos + thickness + 1;
        }
    }
    if(Options & TVP_TF_STRIKEOUT) {
        tjs_int pos = -1, thickness = -1;
        GetStrikeOut(pos, thickness);
        if(pos >= 0 && thickness > 0) {
            if(rt.left > 0)
                rt.left = 0;
            if(rt.right < advancex)
                rt.right = advancex;
            if(pos < rt.top)
                rt.top = pos;
            if((pos + thickness) >= rt.bottom)
                rt.bottom = pos + thickness + 1;
        }
    }
    entry.rectOk = true;
    entry.rectL = rt.left;
    entry.rectT = rt.top;
    entry.rectR = rt.right;
    entry.rectB = rt.bottom;
    entry.advX = advancex;
    entry.advY = advancey;
    return true;
}

//---------------------------------------------------------------------------
/**
 * 指定した文字コードに対するグリフの寸法を得る(文字を進めるためのサイズ)
 * @param code		文字コード
 * @param metrics	寸法
 * @return	成功の場合真、失敗の場合偽
 */
bool tFreeTypeFace::GetGlyphMetricsFromCharcode(tTVPCharCode code,
                                                tGlyphMetrics &metrics) {
    if(!LoadGlyphSlotFromCharcode(code))
        return false;

    // メトリック構造体を作成
    // CellIncX や CellIncY は ピクセル値が 64 倍された値なので注意
    // これはもともと FreeType の仕様だけれども、Risaでも内部的には
    // この精度で CellIncX や CellIncY を扱う
    metrics.CellIncX = FTFace->glyph->advance.x;
    metrics.CellIncY = FTFace->glyph->advance.y;

    return true;
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
/**
 * 指定した文字コードに対するグリフのサイズを得る(文字の大きさ)
 * @param code		文字コード
 * @param metrics	サイズ
 * @return	成功の場合真、失敗の場合偽
 */
bool tFreeTypeFace::GetGlyphSizeFromCharcode(tTVPCharCode code,
                                             tGlyphMetrics &metrics) {
    auto &entry = GlyphLayoutCache[code];
    if(entry.sizeLoaded) {
        if(!entry.sizeOk)
            return false;
        metrics.CellIncX = entry.sizeW;
        metrics.CellIncY = entry.sizeH;
        return true;
    }
    entry.sizeLoaded = true;
    entry.sizeOk = false;
    if(!LoadGlyphSlotFromCharcode(code))
        return false;

    // メトリック構造体を作成
    const tjs_int w = FT_PosToInt(FTFace->glyph->metrics.horiAdvance);
    const tjs_int h = FT_PosToInt(FTFace->glyph->metrics.vertAdvance);
    entry.sizeOk = true;
    entry.sizeW = w;
    entry.sizeH = h;
    metrics.CellIncX = w;
    metrics.CellIncY = h;

    return true;
}

//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
/**
 * 指定した文字コードに対するグリフをグリフスロットに設定する
 * @param code	文字コード
 * @return	成功の場合真、失敗の場合偽
 */
bool tFreeTypeFace::LoadGlyphSlotFromCharcode(tTVPCharCode code) {
    // TODO: スレッド保護

    // 文字コードを得る。SJIS 対応表は BMP のみなので補充平面は素通しする。
    FT_ULong localcode = code;
    if(UnicodeToLocalChar != nullptr && code <= 0xffff)
        localcode = UnicodeToLocalChar(static_cast<tjs_char>(code));

    // 文字コードから index を得る
    FT_UInt glyph_index = FT_Get_Char_Index(FTFace, localcode);
    if(glyph_index == 0)
        return false;

    // グリフスロットに文字を読み込む
    FT_Int32 load_glyph_flag = 0;
    if(!(Options & TVP_FACE_OPTIONS_NO_ANTIALIASING))
        load_glyph_flag |= FT_LOAD_NO_BITMAP;
    else
        load_glyph_flag |= FT_LOAD_TARGET_MONO;
    // note: ビットマップフォントを読み込みたくない場合は
    // FT_LOAD_NO_BITMAP を指定

    if(Options & TVP_FACE_OPTIONS_NO_HINTING)
        load_glyph_flag |= FT_LOAD_NO_HINTING | FT_LOAD_NO_AUTOHINT;
    if(Options & TVP_FACE_OPTIONS_FORCE_AUTO_HINTING)
        load_glyph_flag |= FT_LOAD_FORCE_AUTOHINT;

    FT_Error err;
    err = FT_Load_Glyph(FTFace, glyph_index, load_glyph_flag);

    if(err)
        return false;

    // フォントの変形を行う
    if(Options & TVP_TF_BOLD)
        FT_GlyphSlot_Embolden(FTFace->glyph);
    if(Options & TVP_TF_ITALIC)
        FT_GlyphSlot_Oblique(FTFace->glyph);

    return true;
}
//---------------------------------------------------------------------------

float FT_fixed26p6_to_float(long fixP) {
    const unsigned long fractional_base = 1 << 6;
    const unsigned long fractional_mask = fractional_base - 1;
    return (float)(abs(fixP) & fractional_mask) / fractional_base + (fixP >> 6);
}

const FT_Outline *tFreeTypeFace::GetOulineData(tTVPCharCode code, float &w,
                                               float &h) {
    FT_UInt glyph_index = FT_Get_Char_Index(FTFace, code);
    if(glyph_index == 0)
        return GetOulineData(GetDefaultChar(), w, h);
    if(FT_Load_Glyph(FTFace, glyph_index, FT_LOAD_DEFAULT)) {
        return nullptr;
    }
    w = FT_fixed26p6_to_float(FTFace->glyph->advance.x);
    h = FT_fixed26p6_to_float(FTFace->glyph->advance.y);
    FT_GlyphSlot pGlyphSlot = FTFace->glyph;
    return &pGlyphSlot->outline;
}
