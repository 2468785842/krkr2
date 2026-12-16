

#pragma once

#include <atomic>

#include "tjsCommHead.h"
#include "tvpfontstruc.h"
#include "CharacterCode.h"
#include "ComplexRect.h"

/**
 * １グリフのメトリックを表す構造体
 */
struct tGlyphMetrics {
    tjs_int CellIncX; //!< 一文字進めるの必要なX方向のピクセル数
    tjs_int CellIncY; //!< 一文字進めるの必要なY方向のピクセル数
};

//---------------------------------------------------------------------------
/**
 * 字形身份号的下一个值（进程内单调递增）。
 *
 * 图形后端（B2 的字形图集）用身份号当"这个字形"的键：裸指针会因 LRU 淘汰后地址
 * 复用而误命中（ABA），复合键（Face/Height/…）又要复制 ttstr 且容易漏字段。
 * 放在头里是为了让只包含头文件的夹具也能拿到**同一个**计数器；`inline` 函数里的
 * 函数级 static 在整个程序内唯一。
 */
inline tjs_uint64 TVPNextGlyphIdentity() {
    static std::atomic<tjs_uint64> counter{ 1 };
    return counter.fetch_add(1, std::memory_order_relaxed);
}

//---------------------------------------------------------------------------
/**
 * １グリフを表すクラス
 */
class tTVPCharacterData {
    // character data holder for caching
private:
    tjs_uint8 *Data;
    tjs_int RefCount;

public:
    tjs_int OriginX{}; //!< 文字Bitmapを描画するascent位置との横オフセット
    tjs_int OriginY{}; //!< 文字Bitmapを描画するascent位置との縦オフセット
    tGlyphMetrics Metrics{}; //!< メトリック、送り幅と高さを保持
    tjs_int Pitch{}; //!< 保持している画像ピッチ
    tjs_uint BlackBoxX{}; //!< 保持している画像幅
    tjs_uint BlackBoxY{}; //!< 保持している画像高さ
    tjs_int BlurLevel{};
    tjs_int BlurWidth{};
    tjs_uint Gray; // 階調

    bool Antialiased{};
    bool Blured{};
    bool FullColored;

    /**
     * 字形身份号（+8 字节/字形）。构造时取号；**内容变了必须
     * RenewIdentity()**， 否则图集会把旧内容当成命中（Blur / Bold / Resample4/8
     * / AddHorizontalLine 都算内容变化）。拷贝构造的实际实现在
     * CharacterData.cpp 里仍抛
     * "unimplemented"，但这里用的是成员初始值，等于"将来实现时也必然取新号"。
     */
    tjs_uint64 Identity = TVPNextGlyphIdentity();

public:
    tTVPCharacterData() : Gray(65), FullColored(false) {
        RefCount = 1;
        Data = nullptr;
    }
    tTVPCharacterData(const tjs_uint8 *indata, tjs_int inpitch, tjs_int originx,
                      tjs_int originy, tjs_uint blackboxw, tjs_uint blackboxh,
                      const tGlyphMetrics &metrics, bool fullcolor = false);
    tTVPCharacterData(const tTVPCharacterData &ref);
    ~tTVPCharacterData();

    void Alloc(tjs_int size);

    [[nodiscard]] tjs_uint8 *GetData() const { return Data; }

    void AddRef() { RefCount++; }
    void Release() {
        if(RefCount == 1) {
            delete this;
        } else {
            RefCount--;
        }
    }

    void Expand();

    void Blur(tjs_int blurlevel, tjs_int blurwidth);
    void Blur();

    void Bold(tjs_int size);
    void Bold2(tjs_int size);

    void Resample4();
    void Resample8();

    /**
     * 水平線を追加する(取り消し線、アンダーライン用)
     * @param liney : ライン中心位置
     * @param thickness : ライン太さ
     * @param val : ライン値
     */
    void AddHorizontalLine(tjs_int liney, tjs_int thickness, tjs_uint8 val);

    /**
     * 换一个新身份号。内容真的变了才调用（Blur/Bold/Resample/加横线，以及将来
     * 任何改写像素或几何的路径），否则同一个键会指到两份不同内容。
     */
    void RenewIdentity() { Identity = TVPNextGlyphIdentity(); }

    /**
     * 图集命中时的廉价二次校验：身份号相同还不够，几何与格式字段也要一致。
     * `BlurLevel/BlurWidth/Blured` 一并比，是因为生产路径里 FreeType 光栅器
     * （`FreeTypeFontRasterizer.cpp`）也会调 `Blur()`，万一那里漏了
     * `RenewIdentity()`，这一层能挡住"内容变了但键没变"的误命中。
     */
    [[nodiscard]] bool MatchesIdentity(const tTVPCharacterData &other) const {
        return Identity == other.Identity && BlackBoxX == other.BlackBoxX &&
            BlackBoxY == other.BlackBoxY && Pitch == other.Pitch &&
            FullColored == other.FullColored && BlurLevel == other.BlurLevel &&
            BlurWidth == other.BlurWidth && Blured == other.Blured;
    }
};

//---------------------------------------------------------------------------
/**
 * 一个字形的绘制几何：把 (x,y) 起的整字形矩形按裁剪矩形裁成"字形内子矩形 +
 * 目标矩形"。裁剪只平移源矩形、钳制目标矩形，字形数据本身不动——所以取源时
 * 必须带上 `Source.left/Source.top`，漏了就会错列（左裁剪的字形少几列）。
 */
struct tTVPGlyphDrawGeometry {
    tTVPRect Source; //!< 字形内被画到的子矩形（源纹理坐标 = 源原点 + 这里）
    tTVPRect Dest; //!< 目标坐标
};

/**
 * 与 `tTVPNativeBaseBitmap::InternalDrawText` 原来的内联裁剪逐行等价：
 * 横向前后各裁一次、`left >= right` 即放弃，再裁纵向、`top >= bottom` 即放弃。
 * 抽成自由函数是为了让夹具能覆盖 `srect != {0,0,w,h}` 与目标越界的组合。
 *
 * @param clip   允许绘制的目标矩形（`tTVPDrawTextData::rect`）
 * @param x,y    字形基点在目标坐标里的位置（尚未加 OriginX/OriginY）
 * @param origin_x,origin_y 字形原点偏移（`tTVPCharacterData::OriginX/OriginY`）
 * @param black_box_w,black_box_h 字形位图尺寸
 * @param out    成功时写入裁剪后的源/目标矩形
 * @return false 表示完全落在裁剪外，不需要绘制
 */
inline bool TVPClipGlyphDrawGeometry(const tTVPRect &clip, tjs_int x, tjs_int y,
                                     tjs_int origin_x, tjs_int origin_y,
                                     tjs_uint black_box_w, tjs_uint black_box_h,
                                     tTVPGlyphDrawGeometry &out) {
    out.Dest.left = x + origin_x;
    out.Dest.top = y + origin_y;
    out.Dest.right = out.Dest.left + static_cast<tjs_int>(black_box_w);
    out.Dest.bottom = out.Dest.top + static_cast<tjs_int>(black_box_h);

    out.Source.left = out.Source.top = 0;
    out.Source.right = static_cast<tjs_int>(black_box_w);
    out.Source.bottom = static_cast<tjs_int>(black_box_h);

    // check boundary
    if(out.Dest.left < clip.left) {
        out.Source.left += (clip.left - out.Dest.left);
        out.Dest.left = clip.left;
    }

    if(out.Dest.right > clip.right) {
        out.Source.right -= (out.Dest.right - clip.right);
        out.Dest.right = clip.right;
    }

    if(out.Source.left >= out.Source.right)
        return false; // not drawable

    if(out.Dest.top < clip.top) {
        out.Source.top += (clip.top - out.Dest.top);
        out.Dest.top = clip.top;
    }

    if(out.Dest.bottom > clip.bottom) {
        out.Source.bottom -= (out.Dest.bottom - clip.bottom);
        out.Dest.bottom = clip.bottom;
    }

    if(out.Source.top >= out.Source.bottom)
        return false; // not drawable

    return true;
}

/**
 * 字形在**源纹理**里的整块区域。今天的文字路径是"每字形一张 Gray 纹理"，
 * `Page` 恒为 `(0, 0, BlackBoxX, BlackBoxY)`；B2 的字形图集页会给出页内矩形，
 * 那时源矩形必须整体平移到页坐标——这是最容易错的换算，夹具单独覆盖。
 */
struct tTVPGlyphSourceRect {
    tTVPRect Page;

    /** 把字形内的子矩形平移到源纹理坐标（`Page.left + clipped.left`）。 */
    [[nodiscard]] tTVPRect Translate(const tTVPRect &clipped) const {
        tTVPRect out(clipped);
        out.add_offsets(Page.left, Page.top);
        return out;
    }
};

//---------------------------------------------------------------------------
// Character Cache management
//---------------------------------------------------------------------------
struct tTVPFontAndCharacterData {
    tTVPFont Font;
    tjs_uint32 FontHash{};
    tTVPCharCode Character{};
    tjs_int BlurLevel{};
    tjs_int BlurWidth{};
    bool Antialiased{};
    bool Blured{};
    bool Hinting{};
    bool operator==(const tTVPFontAndCharacterData &rhs) const {
        return Character == rhs.Character && Font == rhs.Font &&
            Antialiased == rhs.Antialiased && BlurLevel == rhs.BlurLevel &&
            BlurWidth == rhs.BlurWidth && Blured == rhs.Blured &&
            Hinting == rhs.Hinting;
    }
};
//---------------------------------------------------------------------------
class tTVPFontHashFunc {
public:
    static tjs_uint32 Make(const tTVPFontAndCharacterData &val) {
        tjs_uint32 v = val.FontHash;

        v ^= val.Antialiased ? 1 : 0;
        v ^= val.Character;
        v ^= val.Blured ? 1 : 0;
        v ^= val.BlurLevel ^ val.BlurWidth;
        return v;
    }
};
