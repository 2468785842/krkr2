//---------------------------------------------------------------------------
// 页式字形图集（G5-B2）实现。设计与取舍见 GlyphAtlas.h 顶部注释与
// .agents/notes/proposed/architecture/2026-12-08-glyph-atlas-gpu.md。
//---------------------------------------------------------------------------
#include "GlyphAtlas.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "RenderManager.h"
#include "sdl3/EnvSwitch.h"

namespace {
    constexpr std::size_t kNoIndex = static_cast<std::size_t>(-1);

    std::size_t BudgetBytesFromEnv(std::size_t fallback) {
        const char *raw = std::getenv("KRKR2_GLYPH_ATLAS_MB");
        if(!raw || !*raw)
            return fallback;
        char *end = nullptr;
        const long mb = std::strtol(raw, &end, 10);
        if(end == raw || mb <= 0)
            return fallback;
        return static_cast<std::size_t>(mb) << 20;
    }

    // 默认页工厂：Gray 纹理。hardware 后端下 GetRenderManager()
    // 会把它包成双驻留 纹理（CPU 权威 + R8 镜像），软件后端下就是普通软件纹理。
    iTVPTexture2D *DefaultPageFactory(int side) {
        return TVPGetRenderManager()->CreateTexture2D(
            nullptr, 0, static_cast<unsigned>(side),
            static_cast<unsigned>(side), TVPTextureFormat::Gray);
    }

    // 判断空闲区域 r 能否放下 w×h；能放就切出左上角 (w,h)，把剩余部分拆成两条
    // 继续挂在空闲表里（右条 + 下条），尽量不浪费。
    bool SplitFreeRect(std::vector<tTVPRect> &free, std::size_t index, int w,
                       int h, tTVPRect &out) {
        const tTVPRect r = free[index];
        if(r.get_width() < w || r.get_height() < h)
            return false;
        free.erase(free.begin() + static_cast<std::ptrdiff_t>(index));
        out = tTVPRect(r.left, r.top, r.left + w, r.top + h);
        if(r.get_width() > w)
            free.emplace_back(r.left + w, r.top, r.right, r.top + h);
        if(r.get_height() > h)
            free.emplace_back(r.left, r.top + h, r.right, r.bottom);
        return true;
    }
} // namespace

//---------------------------------------------------------------------------
tTVPGlyphAtlas::tTVPGlyphAtlas(tTVPGlyphAtlasConfig config,
                               PageFactory factory) :
    _config(config), _factory(factory ? factory : &DefaultPageFactory) {
    if(_config.maxPageSide <= 0)
        _config.maxPageSide = 1024;
    if(_config.largePageSide < _config.maxPageSide)
        _config.largePageSide = std::max(_config.maxPageSide, 2048);
    if(_config.maxPages <= 0)
        _config.maxPages = 4;
    if(_config.minPageSide <= 0)
        _config.minPageSide = 256;
    if(_config.minPageSide > _config.maxPageSide)
        _config.minPageSide = _config.maxPageSide;
    if(_config.gutter < 0)
        _config.gutter = 0;
}

//---------------------------------------------------------------------------
tTVPGlyphAtlas::~tTVPGlyphAtlas() { DropAllPages(); }

//---------------------------------------------------------------------------
void tTVPGlyphAtlas::DropAllPages() {
    for(Page &page : _pages) {
        if(page.Texture) {
            page.Texture->Release();
            page.Texture = nullptr;
        }
    }
    _pages.clear();
    _entries.clear();
    _byIdentity.clear();
    _holes.clear();
    _stats.pages = 0;
    _stats.entries = 0;
    _stats.bytes = 0;
}

//---------------------------------------------------------------------------
void tTVPGlyphAtlas::InvalidateAll() {
    DropAllPages();
    ++_generation; // 旧 region 一律失效
    // 只清"当前状态"三项；命中/淘汰/上传这些累计计数留着——它们是 C6 的诊断
    // 数字，字体重映射一次就把历史抹掉反而看不见问题。
    _stats.pages = 0;
    _stats.entries = 0;
    _stats.bytes = 0;
}

//---------------------------------------------------------------------------
void tTVPGlyphAtlas::SetBudget(std::size_t bytes) {
    _config.budgetBytes = bytes;
}

//---------------------------------------------------------------------------
int tTVPGlyphAtlas::PageSide(std::size_t index) const {
    return index < _pages.size() ? _pages[index].Side : 0;
}

//---------------------------------------------------------------------------
bool tTVPGlyphAtlas::MatchesGlyph(const Entry &entry,
                                  const tTVPCharacterData &glyph) {
    return entry.BlackBoxX == glyph.BlackBoxX &&
        entry.BlackBoxY == glyph.BlackBoxY && entry.Pitch == glyph.Pitch &&
        entry.FullColored == glyph.FullColored &&
        entry.BlurLevel == glyph.BlurLevel &&
        entry.BlurWidth == glyph.BlurWidth && entry.Blured == glyph.Blured;
}

//---------------------------------------------------------------------------
void tTVPGlyphAtlas::FillEntry(Entry &entry,
                               const tTVPCharacterData &glyph) const {
    entry.BlackBoxX = glyph.BlackBoxX;
    entry.BlackBoxY = glyph.BlackBoxY;
    entry.Pitch = glyph.Pitch;
    entry.FullColored = glyph.FullColored;
    entry.BlurLevel = glyph.BlurLevel;
    entry.BlurWidth = glyph.BlurWidth;
    entry.Blured = glyph.Blured;
}

//---------------------------------------------------------------------------
std::size_t tTVPGlyphAtlas::FindByIdentity(tjs_uint64 identity) const {
    const auto it = _byIdentity.find(identity);
    return it == _byIdentity.end() ? kNoIndex : it->second;
}

//---------------------------------------------------------------------------
bool tTVPGlyphAtlas::AllocateInPageData(Page &page, int /*gutter*/, int w,
                                        int h, tTVPRect &found) {
    // ① 先吃被淘汰条目归还的空闲区域（同尺寸字形的复用就靠这一条）。
    for(std::size_t i = 0; i < page.Free.size(); ++i) {
        if(SplitFreeRect(page.Free, i, w, h, found))
            return true;
    }
    // ② 再看已有的 shelf（按高度分桶：矮字形可以塞进更高的行）。
    for(auto &shelf : page.Shelves) {
        if(shelf.Height >= h && shelf.CursorX + w <= page.Side) {
            found = tTVPRect(shelf.CursorX, shelf.Y, shelf.CursorX + w,
                             shelf.Y + h);
            shelf.CursorX += w;
            return true;
        }
    }
    // ③ 新开一行。
    if(page.ShelfY + h <= page.Side) {
        found = tTVPRect(0, page.ShelfY, w, page.ShelfY + h);
        page.Shelves.push_back(Page::Shelf{ page.ShelfY, h, w });
        page.ShelfY += h;
        return true;
    }
    return false;
}

//---------------------------------------------------------------------------
bool tTVPGlyphAtlas::AllocateInPage(std::size_t pageIndex, int w, int h,
                                    tTVPRect &found) {
    if(pageIndex >= _pages.size())
        return false;
    return AllocateInPageData(_pages[pageIndex], _config.gutter, w, h, found);
}

//---------------------------------------------------------------------------
std::size_t tTVPGlyphAtlas::AddPage(int needSide) {
    // 页边长候选：大字形用大页，然后按 1024 → 512 → 256 降级。
    std::vector<int> candidates;
    const int first = needSide > _config.largeGlyphThreshold
        ? std::max(_config.largePageSide, _config.maxPageSide)
        : _config.maxPageSide;
    candidates.push_back(first);
    for(int side = _config.maxPageSide / 2; side >= _config.minPageSide;
        side /= 2) {
        if(side != first)
            candidates.push_back(side);
    }
    std::sort(candidates.begin(), candidates.end(), std::greater<>());
    candidates.erase(std::unique(candidates.begin(), candidates.end()),
                     candidates.end());

    bool downgraded = false;
    for(int side : candidates) {
        if(side < needSide)
            continue;
        if(_stats.pages >= static_cast<tjs_uint64>(_config.maxPages))
            break;
        const std::size_t pageBytes =
            static_cast<std::size_t>(side) * static_cast<std::size_t>(side);
        if(_stats.bytes + pageBytes > _config.budgetBytes) {
            // 这一档放不进预算，但更小的页可能放得进，继续试下一档。
            downgraded = true;
            continue;
        }
        iTVPTexture2D *texture = _factory(side);
        if(!texture) {
            downgraded = true;
            continue;
        }
        Page page;
        page.Texture = texture;
        page.Side = side;
        page.ShelfY = 0;
        _pages.push_back(std::move(page));
        ++_stats.pages;
        _stats.bytes += pageBytes;
        if(downgraded)
            ++_stats.downgrades;
        return _pages.size() - 1;
    }
    return kNoPage;
}

//---------------------------------------------------------------------------
void tTVPGlyphAtlas::ReleaseEntry(std::size_t index) {
    if(index >= _entries.size())
        return;
    Entry &entry = _entries[index];
    if(entry.Identity == 0)
        return;
    if(entry.Page < _pages.size()) {
        Page &page = _pages[entry.Page];
        // 归还整格（含 gutter），供后续同尺寸字形复用。
        const int gutter = _config.gutter;
        page.Free.emplace_back(
            entry.Glyph.left - gutter, entry.Glyph.top - gutter,
            entry.Glyph.right + gutter, entry.Glyph.bottom + gutter);
        if(page.Live)
            --page.Live;
    }
    _byIdentity.erase(entry.Identity);
    entry.Identity = 0;
    _holes.push_back(index);
    if(_stats.entries)
        --_stats.entries;
}

//---------------------------------------------------------------------------
bool tTVPGlyphAtlas::EvictOne(std::size_t onlyPage) {
    std::size_t victim = kNoIndex;
    tjs_uint64 oldest = 0;
    for(std::size_t i = 0; i < _entries.size(); ++i) {
        const Entry &entry = _entries[i];
        if(entry.Identity == 0)
            continue;
        if(onlyPage != kNoPage && entry.Page != onlyPage)
            continue;
        if(victim == kNoIndex || entry.LastUse < oldest) {
            victim = i;
            oldest = entry.LastUse;
        }
    }
    if(victim == kNoIndex)
        return false;
    ReleaseEntry(victim);
    ++_stats.evictions;
    return true;
}

//---------------------------------------------------------------------------
bool tTVPGlyphAtlas::RepackPage(std::size_t pageIndex) {
    if(pageIndex >= _pages.size())
        return false;
    Page &page = _pages[pageIndex];
    // 收集本页存活条目，按高度降序（shelf 的装箱顺序）。
    std::vector<std::size_t> live;
    for(std::size_t i = 0; i < _entries.size(); ++i) {
        const Entry &entry = _entries[i];
        if(entry.Identity != 0 && entry.Page == pageIndex)
            live.push_back(i);
    }
    if(live.size() < 2)
        return false;
    std::sort(live.begin(), live.end(), [this](std::size_t a, std::size_t b) {
        return _entries[a].Glyph.get_height() > _entries[b].Glyph.get_height();
    });

    // 重新装箱：先在一份**副本**上算出全部新位置，全部成功才落地——否则装箱
    // 中途失败会把页留在"半新半旧"的状态，后续分配就可能压到存活字形上。
    const int gutter = _config.gutter;
    Page scratch;
    scratch.Side = page.Side;
    scratch.Texture = page.Texture;
    std::vector<tTVPRect> targets(live.size());
    for(std::size_t i = 0; i < live.size(); ++i) {
        const Entry &entry = _entries[live[i]];
        const int w = entry.Glyph.get_width() + gutter * 2;
        const int h = entry.Glyph.get_height() + gutter * 2;
        if(!AllocateInPageData(scratch, gutter, w, h, targets[i]))
            return false; // 装不下就别动，保持原状
    }

    // 落地：搬像素（同一张页纹理内部搬，逐字形走临时行缓冲）+ 更新条目矩形。
    page.Shelves = scratch.Shelves;
    page.Free = scratch.Free;
    page.ShelfY = scratch.ShelfY;
    bool moved = false;
    std::vector<tjs_uint8> buffer;
    for(std::size_t i = 0; i < live.size(); ++i) {
        Entry &entry = _entries[live[i]];
        const int newLeft = targets[i].left + gutter;
        const int newTop = targets[i].top + gutter;
        if(newLeft == entry.Glyph.left && newTop == entry.Glyph.top)
            continue;
        moved = true;
        const int glyphW = entry.Glyph.get_width();
        const int glyphH = entry.Glyph.get_height();
        buffer.resize(static_cast<std::size_t>(glyphW) * glyphH);
        for(int y = 0; y < glyphH; ++y) {
            const auto *src =
                static_cast<const tjs_uint8 *>(page.Texture->GetScanLineForRead(
                    static_cast<tjs_uint>(entry.Glyph.top + y)));
            std::memcpy(buffer.data() + static_cast<std::size_t>(y) * glyphW,
                        src + entry.Glyph.left,
                        static_cast<std::size_t>(glyphW));
        }
        for(int y = 0; y < glyphH; ++y) {
            auto *dst =
                static_cast<tjs_uint8 *>(page.Texture->GetScanLineForWrite(
                    static_cast<tjs_uint>(newTop + y)));
            std::memcpy(dst + newLeft,
                        buffer.data() + static_cast<std::size_t>(y) * glyphW,
                        static_cast<std::size_t>(glyphW));
        }
        entry.Glyph =
            tTVPRect(newLeft, newTop, newLeft + glyphW, newTop + glyphH);
    }
    if(moved)
        ++_stats.repacks;
    return moved;
}

//---------------------------------------------------------------------------
void tTVPGlyphAtlas::CopyGlyphIntoPage(Page &page,
                                       const tTVPCharacterData &glyph,
                                       const tTVPRect &rect) {
    // 契约（t6）：源缓冲是子图自身的行数据，rc 是页内目标矩形；
    // 纹理自己决定 CPU 镜像/GPU 镜像怎么同步。
    page.Texture->Update(glyph.GetData(), TVPTextureFormat::Gray, glyph.Pitch,
                         rect);
    _stats.uploadBytes +=
        static_cast<tjs_uint64>(rect.get_width()) * rect.get_height();
}

//---------------------------------------------------------------------------
bool tTVPGlyphAtlas::Lookup(tTVPCharacterData *data,
                            tTVPGlyphAtlasRegion &out) {
    if(!data) {
        ++_stats.rejected;
        return false;
    }
    ++_frame;
    // 多色字形（RGBA 数据）与空字形一律不进图集：前者按 8 位灰度算会得到另一种
    // 结果（既有语义：交给软件合成并计数），后者没有可画的东西。
    if(data->FullColored || data->BlackBoxX == 0 || data->BlackBoxY == 0) {
        ++_stats.rejected;
        return false;
    }

    const int gutter = _config.gutter;
    auto fill_out = [&](const Entry &entry) {
        const Page &page = _pages[entry.Page];
        out.Texture = page.Texture;
        out.Source.Page = entry.Glyph;
        out.Generation = _generation;
    };

    const std::size_t existing = FindByIdentity(data->Identity);
    if(existing != kNoIndex) {
        Entry &entry = _entries[existing];
        if(MatchesGlyph(entry, *data)) {
            ++_stats.hits;
            entry.LastUse = _frame;
            fill_out(entry);
            return true;
        }
        // 身份号一样但内容/几何变了：正常路径应该已经 RenewIdentity()，这里兜底
        // 作废旧条目，避免把旧像素当命中。
        ReleaseEntry(existing);
    }

    ++_stats.misses;
    const int needW = static_cast<int>(data->BlackBoxX) + gutter * 2;
    const int needH = static_cast<int>(data->BlackBoxY) + gutter * 2;
    tTVPRect slot;
    std::size_t pageIndex = kNoPage;

    for(std::size_t i = 0; i < _pages.size() && pageIndex == kNoPage; ++i) {
        if(_pages[i].Side < needW || _pages[i].Side < needH)
            continue;
        if(AllocateInPage(i, needW, needH, slot))
            pageIndex = i;
    }

    if(pageIndex == kNoPage) {
        // ① 开新页（含预算与页数上限），失败再走淘汰。
        pageIndex = AddPage(std::max(needW, needH));
        if(pageIndex != kNoPage) {
            if(!AllocateInPage(pageIndex, needW, needH, slot)) {
                // 新页都放不下（needW/needH 超过页边长）→ 放弃这一页
                Page &page = _pages.back();
                if(page.Texture) {
                    _stats.bytes -=
                        static_cast<std::size_t>(page.Side) * page.Side;
                    page.Texture->Release();
                }
                _pages.pop_back();
                --_stats.pages;
                pageIndex = kNoPage;
            }
        }
    }

    if(pageIndex == kNoPage) {
        // ② 条目 LRU：腾出页内区域后复用。
        while(EvictOne()) {
            for(std::size_t i = 0; i < _pages.size(); ++i) {
                if(_pages[i].Side < needW || _pages[i].Side < needH)
                    continue;
                if(AllocateInPage(i, needW, needH, slot)) {
                    pageIndex = i;
                    break;
                }
            }
            if(pageIndex != kNoPage)
                break;
        }
    }

    if(pageIndex == kNoPage) {
        // ③ 页重打包：碎片率高时重排存活条目再试一次。
        for(std::size_t i = 0; i < _pages.size(); ++i) {
            if(_pages[i].Side < needW || _pages[i].Side < needH)
                continue;
            if(RepackPage(i) && AllocateInPage(i, needW, needH, slot)) {
                pageIndex = i;
                break;
            }
        }
    }

    if(pageIndex == kNoPage) {
        ++_stats.rejected; // 彻底放不下：调用方退回单张纹理
        return false;
    }

    // 插入新条目
    std::size_t index;
    if(!_holes.empty()) {
        index = _holes.back();
        _holes.pop_back();
        _entries[index] = Entry{};
    } else {
        index = _entries.size();
        _entries.emplace_back();
    }
    Entry &entry = _entries[index];
    entry.Identity = data->Identity;
    entry.LastUse = _frame;
    entry.Page = pageIndex;
    entry.Glyph = tTVPRect(slot.left + gutter, slot.top + gutter,
                           slot.right - gutter, slot.bottom - gutter);
    FillEntry(entry, *data);
    _byIdentity[entry.Identity] = index;
    ++_stats.entries;
    ++_stats.inserts;
    ++_pages[pageIndex].Live;

    CopyGlyphIntoPage(_pages[pageIndex], *data, entry.Glyph);
    fill_out(entry);
    return true;
}

//---------------------------------------------------------------------------
namespace {
    tTVPGlyphAtlas *gGlyphAtlas = nullptr;

    // 退出时打一次图集统计（KRKR2_GPU_STATS 下）。这是 C6 的"不静默失效"口径：
    // 页数/条目/命中/淘汰/重打包/降级/上传字节都能看到，收益与抖动可量化。
    void PrintGlyphAtlasStatsAtExit() {
        if(!gGlyphAtlas)
            return;
        if(!krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_STATS", false))
            return;
        const tTVPGlyphAtlasStats &s = gGlyphAtlas->Stats();
        std::fprintf(stderr,
                     "[glyph-atlas] pages=%llu entries=%llu bytes=%lluKB "
                     "hits=%llu misses=%llu inserts=%llu evictions=%llu "
                     "repacks=%llu downgrades=%llu rejected=%llu "
                     "upload=%lluKB\n",
                     static_cast<unsigned long long>(s.pages),
                     static_cast<unsigned long long>(s.entries),
                     static_cast<unsigned long long>(s.bytes >> 10),
                     static_cast<unsigned long long>(s.hits),
                     static_cast<unsigned long long>(s.misses),
                     static_cast<unsigned long long>(s.inserts),
                     static_cast<unsigned long long>(s.evictions),
                     static_cast<unsigned long long>(s.repacks),
                     static_cast<unsigned long long>(s.downgrades),
                     static_cast<unsigned long long>(s.rejected),
                     static_cast<unsigned long long>(s.uploadBytes >> 10));
    }

    tTVPGlyphAtlas *CreateGlyphAtlas() {
        tTVPGlyphAtlasConfig config;
        config.budgetBytes = BudgetBytesFromEnv(config.budgetBytes);
        config.maxPages = static_cast<int>(std::max<std::size_t>(
            1, config.budgetBytes >> 20)); // 每页 1MB，预算决定页数
        std::atexit(&PrintGlyphAtlasStatsAtExit);
        return new tTVPGlyphAtlas(config, &DefaultPageFactory);
    }
} // namespace

bool TVPGlyphAtlasEnabled() {
    // 显式开关优先：KRKR2_GLYPH_ATLAS=1/0 直接生效（对拍用），双向语义保留。
    const auto state = krkr::sdl::ReadEnvSwitch("KRKR2_GLYPH_ATLAS");
    if(state == krkr::sdl::EnvSwitchState::On)
        return true;
    if(state == krkr::sdl::EnvSwitchState::Off)
        return false;
    // 默认：软件后端开（页内子矩形写入只搬字形本身，无 GPU 副本要传）。
    //
    // GPU 合成后端默认**仍关**——t12（`c6eca558`）的子矩形转发已经落地，按字形算
    // 的增量上传确实只剩字形本身（实测 -80%：4440 次重画 / 888 个不同字形时
    // localUploads 4422→887、localKB 1211→243），但**页自身的首次上传是固定
    // 1MB**（1024x1024 R8 的 GPU 副本），三个场景实测总上传字节都是净增：
    //   text-clip（4 个字形）：7KB → 1MB+2KB
    //   300 字 x 6 行 x 10 帧（240 个不同字形）：11MB → 12MB
    //   300 字 x 4 字号（888 个不同字形）：12MB → 13MB（省 968KB，付 1MB）
    // 即盈亏平衡点 ≈ 一页装满（1024² 页在 height 16~19 下约 1400
    // 个字形）才算赚， 常见"一屏几百个不同字形"的场景会净亏 ~1MB。
    //
    // 让这条默认值能翻正的做法是**页从 256x256（64KB）起步、装满再长大**，
    // 而不是一上来就 1MB 页——那会把固定成本从 1MB 降到 64KB（盈亏点 ~60 个
    // 字形）。那是一次页尺寸策略改动（AddPage/RepackPage），不在"翻默认值"这一笔里。
    return !TVPGetRenderManager()->IsGpuComposited();
}

tTVPGlyphAtlas *TVPGetGlyphAtlas() {
    if(!gGlyphAtlas)
        gGlyphAtlas = CreateGlyphAtlas();
    return gGlyphAtlas;
}

bool TVPGlyphAtlasLookup(tTVPCharacterData *data, tTVPGlyphAtlasRegion &out) {
    if(!TVPGlyphAtlasEnabled())
        return false;
    return TVPGetGlyphAtlas()->Lookup(data, out);
}

void TVPGlyphAtlasInvalidateAll() {
    if(gGlyphAtlas)
        gGlyphAtlas->InvalidateAll();
}
