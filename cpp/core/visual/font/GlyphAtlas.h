//---------------------------------------------------------------------------
// 页式字形图集（G5-B2）
//
// 目的：把"每字形一张 Gray 纹理 + 每次绘制都 Update"换成"按字形身份号缓存到
// 若干张 R8 大页里"，这样同一字形第二次出现时既不用新建纹理也不用再上传。
// 设计与取舍见
// .agents/notes/proposed/architecture/2026-12-08-glyph-atlas-gpu.md。
//
// 约定（B1a 已落定的契约，见 t6 输出）：
//   * 页格式 Gray（R8），子矩形写入走 `iTVPTexture2D::Update(pixel, Gray,
//   pitch, rc)`
//     ——源缓冲是子图自身的行数据（第 0 行就是字形第 0 行），目标是页内矩形；
//   * 绘制时源矩形 = 页内矩形原点 + 裁剪后的字形子矩形（t7 的
//     `tTVPGlyphSourceRect::Translate`），偏移由 `OperateRect` 的 BlendRegion
//     表达， 不需要任何新的 C++ 接口。
//
// 线程：只在渲染线程使用（`InternalBlendText` 即取即用、`OperateRect`
// 同步提交）。 页内重打包与淘汰都发生在 Lookup
// 里，即两次绘制之间——这与既有"每字形一张纹理、
// 下一个字形覆盖同一张纹理"的假设一致。
//---------------------------------------------------------------------------
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "tjsCommHead.h"

#include "CharacterData.h"
#include "ComplexRect.h"

class iTVPTexture2D;

//---------------------------------------------------------------------------
struct tTVPGlyphAtlasConfig {
    int maxPageSide = 1024; //!< 常规页边长上限（R8，1MB）
    int largePageSide = 2048; //!< 单字形超过 largeGlyphThreshold 时的页边长
    int largeGlyphThreshold = 512; //!< 超过这个尺寸的字形才要求大页
    int maxPages = 4; //!< 页数上限（默认 4 × 1MB = 4MB 预算）
    std::size_t budgetBytes = static_cast<std::size_t>(4) << 20; //!< 页内存预算
    int gutter = 1; //!< 每字形四周留的像素（UV 取 texel 中心时要有余量）
    int minPageSide = 256; //!< 页降级的下限（1024 → 512 → 256）
    //! 起始页边长的下限阶梯（t41）：页从**能装下首个字形的最小档**起步，而不是
    //! 一上来就 maxPageSide。1024x1024 R8 的 GPU 副本首传是固定 1MB，小场景里
    //! 这一笔就抵掉了全部增量收益（实测 4 个字形：1MB vs 图集关 7KB）。
    int sizeLadderBottom = 64;
    //! 显式指定起始页边长（0 = 自适应）；主要给夹具与将来的"首屏估算"用。
    int firstPageSide = 0;
    //! true = 多色字形（RGBA 页，4 字节/像素）；false = Gray 覆盖率页（R8）。
    bool FullColored = false;
};

//---------------------------------------------------------------------------
struct tTVPGlyphAtlasStats {
    tjs_uint64 hits = 0;
    tjs_uint64 misses = 0;
    tjs_uint64 inserts = 0;
    tjs_uint64 evictions = 0; //!< LRU 淘汰的条目数
    tjs_uint64 repacks = 0; //!< 页重打包次数
    tjs_uint64 downgrades = 0; //!< 因为放不下而降级页边长的次数
    tjs_uint64 rejected = 0; //!< 判定"不进图集"的次数（多色/零尺寸/彻底放不下）
    tjs_uint64 uploadBytes = 0; //!< 累计 Update 的字节数（只传新字形）
    tjs_uint64 consolidations =
        0; //!< 页尺寸整合次数（t41：小页撑不住时换成大页）
    tjs_uint64 pages = 0;
    tjs_uint64 entries = 0;
    tjs_uint64 bytes = 0;
};

//---------------------------------------------------------------------------
struct tTVPGlyphAtlasRegion {
    iTVPTexture2D *Texture = nullptr;
    tTVPGlyphSourceRect Source; //!< Page = 字形在页内的矩形（已含 gutter 偏移）
    tjs_uint64 Generation = 0; //!< 取区域时的图集代次；整清后旧区域应被丢弃
};

//---------------------------------------------------------------------------
/**
 * 页式字形图集。
 *
 * 键是 `tTVPCharacterData::Identity`（进程内单调，裸指针会因 LRU 淘汰后地址复用
 * 而误命中），命中时再用几何/格式/模糊参数做廉价二次校验。
 *
 * 淘汰是三级：①条目 LRU（腾出页内区域）→ ②页重打包（碎片率高时重排存活条目）
 * → ③页降级（1024 → 512 → 256），都不行就返回 false，调用方退回单张纹理。
 */
class tTVPGlyphAtlas {
public:
    //! 页纹理工厂：返回一张 `Gray` 纹理，失败返回 nullptr（用于页降级判定）。
    using PageFactory = iTVPTexture2D *(*)(int side);

    tTVPGlyphAtlas(tTVPGlyphAtlasConfig config, PageFactory factory);
    ~tTVPGlyphAtlas();

    tTVPGlyphAtlas(const tTVPGlyphAtlas &) = delete;
    tTVPGlyphAtlas &operator=(const tTVPGlyphAtlas &) = delete;

    //! 命中或插入；false 表示这个字形不该进图集（调用方走单纹理回退）。
    bool Lookup(tTVPCharacterData *data, tTVPGlyphAtlasRegion &out);

    //! 整清（字体重映射 / Unmap / 低内存 / 最小化 / 设备 Reset）。
    void InvalidateAll();

    [[nodiscard]] tjs_uint64 Generation() const { return _generation; }
    [[nodiscard]] const tTVPGlyphAtlasStats &Stats() const { return _stats; }
    [[nodiscard]] const tTVPGlyphAtlasConfig &Config() const { return _config; }
    [[nodiscard]] std::size_t PageCount() const { return _pages.size(); }
    [[nodiscard]] int PageSide(std::size_t index) const;

    //! 运行期调预算（IndividualConfigManager 这类配置接入点）。
    void SetBudget(std::size_t bytes);

private:
    struct Entry {
        tjs_uint64 Identity = 0;
        tjs_uint64 LastUse = 0;
        std::size_t Page = 0;
        tTVPRect Glyph; //!< 页内字形矩形（不含 gutter）
        // 廉价二次校验用的字段快照
        tjs_uint BlackBoxX = 0;
        tjs_uint BlackBoxY = 0;
        tjs_int Pitch = 0;
        bool FullColored = false;
        tjs_int BlurLevel = 0;
        tjs_int BlurWidth = 0;
        bool Blured = false;
    };

    struct Page {
        //! shelf 装箱的一行：行高取该行最高字形，行内从左往右切。
        struct Shelf {
            int Y = 0;
            int Height = 0;
            int CursorX = 0;
        };

        iTVPTexture2D *Texture = nullptr;
        int Side = 0;
        int ShelfY = 0; //!< 下一行的 y
        std::vector<Shelf> Shelves;
        std::vector<tTVPRect> Free; //!< 被淘汰条目归还的区域（first-fit）
        std::size_t Live = 0;
    };

    static bool MatchesGlyph(const Entry &entry,
                             const tTVPCharacterData &glyph);
    void FillEntry(Entry &entry, const tTVPCharacterData &glyph) const;

    //! 在某一页里找一块能放 (w,h) 的区域；found 为页内矩形。
    bool AllocateInPage(std::size_t pageIndex, int w, int h, tTVPRect &found);
    //! 同上，但直接作用在一份页状态上（重打包时先在副本上试装）。
    static bool AllocateInPageData(Page &page, int gutter, int w, int h,
                                   tTVPRect &found);
    //! 新建一页（按 1024 → 512 → 256 降级）；返回页下标或 npos。
    std::size_t AddPage(int needSide);
    //! 淘汰最久未用的条目（可限定页），返回是否真的淘汰了一个。
    bool EvictOne(std::size_t onlyPage = kNoPage);
    //! 重打包某一页：把存活条目按高度降序重排，返回是否发生了移动。
    //! 小页撑不住时的整合：按存活负载挑 (页边长,
    //! 页数)，把条目搬过去、旧页释放。
    bool Consolidate(int needW, int needH);
    //! 起始页边长（t41）：能装下 need 的最小档；0 表示没有可用档位。
    int PreferredPageSide(int needW, int needH) const;
    bool RepackPage(std::size_t pageIndex);
    void ReleaseEntry(std::size_t index);
    void DropAllPages();
    std::size_t FindByIdentity(tjs_uint64 identity) const;
    void CopyGlyphIntoPage(Page &page, const tTVPCharacterData &glyph,
                           const tTVPRect &rect);

    static constexpr std::size_t kNoPage = static_cast<std::size_t>(-1);

    tTVPGlyphAtlasConfig _config;
    PageFactory _factory;
    std::vector<Page> _pages;
    std::vector<Entry> _entries;
    std::unordered_map<tjs_uint64, std::size_t> _byIdentity;
    std::vector<std::size_t> _holes; //!< 条目池里空出来的下标
    tjs_uint64 _frame = 0;
    int _pageSide = 0; //!< 当前选定的页边长（自适应后固定，t41）
    tjs_uint64 _generation = 1;
    int _bytesPerPixel = 1;
    tTVPGlyphAtlasStats _stats;
};

//---------------------------------------------------------------------------
/**
 * 进程内图集（默认配置 + 真实页工厂：`GetRenderManager()->CreateTexture2D(...,
// Gray)`，hardware 后端会自动包成双驻留纹理）。
 *
 * 预算可用环境变量 `KRKR2_GLYPH_ATLAS_MB`（默认 4）覆盖；`KRKR2_GLYPH_ATLAS=0`
 * 关闭图集（`TVPGlyphAtlasLookup` 直接返回 false，调用方走单纹理回退）。
 */
tTVPGlyphAtlas *TVPGetGlyphAtlas();
//! 多色字形（RGBA）专用图集：与 Gray 图集分开管理，键同为 Identity。
tTVPGlyphAtlas *TVPGetGlyphAtlasRGBA();

//! 字形进图集；返回 false 表示该走单纹理回退（图集关闭 / 放不下）。
bool TVPGlyphAtlasLookup(tTVPCharacterData *data, tTVPGlyphAtlasRegion &out);

//! 整清：字体重映射、Unmap、低内存、最小化、设备 Reset 都要调用（幂等）。
void TVPGlyphAtlasInvalidateAll();

//! 图集是否启用（`KRKR2_GLYPH_ATLAS`，默认开）。
bool TVPGlyphAtlasEnabled();

//! 格式化一行 `[glyph-atlas]` 退出统计（含末尾换行），供 stderr
//! 输出与单测共用， 避免日志字段名与解析口径漂移。
std::string FormatGlyphAtlasStatsLine(const char *kind,
                                      const tTVPGlyphAtlasStats &stats);
