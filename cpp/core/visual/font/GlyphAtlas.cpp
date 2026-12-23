//---------------------------------------------------------------------------
// 页式字形图集（G5-B2）实现。设计与取舍见 GlyphAtlas.h 顶部注释与
// .agents/notes/proposed/architecture/2026-12-08-glyph-atlas-gpu.md。
//---------------------------------------------------------------------------
#include "GlyphAtlas.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "FrameDiagnostics.h"
#include "RenderManager.h"
#include "EnvSwitch.h"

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
            static_cast<unsigned>(side), TVPTextureFormat::Gray,
            RENDER_CREATE_TEXTURE_FLAG_KEEP_CPU);
    }

    iTVPTexture2D *DefaultRgbaPageFactory(int side) {
        return TVPGetRenderManager()->CreateTexture2D(
            nullptr, 0, static_cast<unsigned>(side),
            static_cast<unsigned>(side), TVPTextureFormat::RGBA,
            RENDER_CREATE_TEXTURE_FLAG_KEEP_CPU);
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
    _bytesPerPixel = _config.FullColored ? 4 : 1;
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
    if(_stats.bytes)
        krkr::render_metrics::AdjustGlyphAtlasBytes(
            -static_cast<long long>(_stats.bytes));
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
int tTVPGlyphAtlas::PreferredPageSide(int needW, int needH) const {
    if(_config.firstPageSide > 0)
        return _config.firstPageSide;
    // 大字形仍然一步到位用大页（降级链另有兜底）。
    const int need = std::max(needW, needH);
    if(need > _config.largeGlyphThreshold)
        return std::max(_config.largePageSide, _config.maxPageSide);
    // 从小档往上涨：能装下首个字形就停——小场景里页的 GPU 副本首传就是全部成本。
    int side = std::max(16, _config.sizeLadderBottom);
    while(side < need && side < _config.maxPageSide)
        side *= 2;
    return std::min(side, _config.maxPageSide);
}

//---------------------------------------------------------------------------
std::size_t tTVPGlyphAtlas::AddPage(int needSide) {
    // ① 首选"够用的最小档"（t41）：小页起步，页的 GPU 副本首传跟着变小。
    int preferred =
        _pageSide > 0 ? _pageSide : PreferredPageSide(needSide, needSide);
    if(preferred > 0 && preferred < needSide)
        preferred = PreferredPageSide(needSide, needSide);

    std::vector<int> candidates;
    if(preferred >= needSide)
        candidates.push_back(preferred);

    // ② 工厂/预算拒绝时的降级链保持原样（1024 → 512 → 256，大字形先试 2048），
    //    这样设备上限与"退回单张纹理"的语义不变。
    std::vector<int> fallback;
    const int first = needSide > _config.largeGlyphThreshold
        ? std::max(_config.largePageSide, _config.maxPageSide)
        : _config.maxPageSide;
    fallback.push_back(first);
    for(int side = _config.maxPageSide / 2; side >= _config.minPageSide;
        side /= 2) {
        if(side != first)
            fallback.push_back(side);
    }
    std::sort(fallback.begin(), fallback.end(), std::greater<>());
    fallback.erase(std::unique(fallback.begin(), fallback.end()),
                   fallback.end());
    for(int side : fallback) {
        if(std::find(candidates.begin(), candidates.end(), side) ==
           candidates.end())
            candidates.push_back(side);
    }

    bool downgraded = false;
    for(int side : candidates) {
        if(side < needSide)
            continue;
        if(_stats.pages >= static_cast<tjs_uint64>(_config.maxPages))
            break;
        const std::size_t pageBytes = static_cast<std::size_t>(side) *
            static_cast<std::size_t>(side) *
            static_cast<std::size_t>(_bytesPerPixel);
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
        krkr::render_metrics::AdjustGlyphAtlasBytes(
            static_cast<long long>(pageBytes));
        if(downgraded)
            ++_stats.downgrades;
        if(_pageSide == 0)
            _pageSide = side; // 后续页沿用同一档，避免尺寸抖动
        return _pages.size() - 1;
    }
    return kNoPage;
}

//---------------------------------------------------------------------------
bool tTVPGlyphAtlas::Consolidate(int needW, int needH) {
    krkr::render::TransferSourceScope transferSource(
        krkr::render::TransferSource::GlyphAtlas);
    const int gutter = _config.gutter;
    const auto slot_bytes = [this, gutter](const tTVPRect &glyph) {
        return static_cast<std::size_t>(glyph.get_width() + gutter * 2) *
            static_cast<std::size_t>(glyph.get_height() + gutter * 2) *
            static_cast<std::size_t>(_bytesPerPixel);
    };

    // ① 存活负载（含 gutter）+ 新字形 + 25% 余量。
    std::size_t payload = static_cast<std::size_t>(needW) *
        static_cast<std::size_t>(needH) *
        static_cast<std::size_t>(_bytesPerPixel);
    std::size_t live = 0;
    for(const Entry &entry : _entries) {
        if(!entry.Identity)
            continue;
        payload += slot_bytes(entry.Glyph);
        ++live;
    }
    if(payload == 0)
        return false;
    // 余量取 100%：整合一次要重传整张新页，太抠门会变成"填满就整合"的抖动。
    const std::size_t target = payload * 2;
    if(target > _config.budgetBytes)
        return false; // 连预算都装不下：交给 LRU 淘汰，不要整合

    // ② 选 (页边长, 页数)：总字节最小、且不超过页数与预算。
    int bestSide = 0, bestK = 0;
    std::size_t bestBytes = static_cast<std::size_t>(-1);
    for(int side = std::max(16, _config.sizeLadderBottom);
        side <= _config.maxPageSide; side *= 2) {
        const std::size_t pageBytes = static_cast<std::size_t>(side) * side *
            static_cast<std::size_t>(_bytesPerPixel);
        int k = static_cast<int>((target + pageBytes - 1) / pageBytes);
        if(k < 1)
            k = 1;
        if(k > _config.maxPages)
            continue;
        const std::size_t total = static_cast<std::size_t>(k) * pageBytes;
        if(total > _config.budgetBytes)
            continue;
        if(total < bestBytes) {
            bestBytes = total;
            bestSide = side;
            bestK = k;
        }
    }
    if(bestSide == 0)
        return false;

    // 已经是这个形态就不折腾（避免反复整合）。
    if(_pages.size() == static_cast<std::size_t>(bestK)) {
        bool same = true;
        for(const Page &page : _pages) {
            if(page.Side != bestSide) {
                same = false;
                break;
            }
        }
        if(same)
            return false;
    }

    // ③ 先分配新页与全部目标格（两阶段：任何一步失败都保持原状）。
    std::vector<Page> fresh;
    fresh.reserve(bestK);
    for(int i = 0; i < bestK; ++i) {
        iTVPTexture2D *texture = _factory(bestSide);
        if(!texture) {
            for(Page &page : fresh)
                page.Texture->Release();
            return false;
        }
        Page page;
        page.Texture = texture;
        page.Side = bestSide;
        fresh.push_back(std::move(page));
    }
    struct Move {
        std::size_t entry;
        std::size_t page;
        tTVPRect slot;
    };
    std::vector<Move> moves;
    moves.reserve(live);
    for(std::size_t i = 0; i < _entries.size(); ++i) {
        const Entry &entry = _entries[i];
        if(!entry.Identity)
            continue;
        const int w = entry.Glyph.get_width() + gutter * 2;
        const int h = entry.Glyph.get_height() + gutter * 2;
        tTVPRect slot;
        std::size_t dst = kNoPage;
        for(std::size_t pi = 0; pi < fresh.size(); ++pi) {
            if(AllocateInPageData(fresh[pi], gutter, w, h, slot)) {
                dst = pi;
                break;
            }
        }
        if(dst == kNoPage) {
            for(Page &page : fresh)
                page.Texture->Release();
            return false;
        }
        moves.push_back(Move{ i, dst, slot });
    }

    // ④ 搬像素（旧页还在，读得到），再换页表。
    std::vector<tjs_uint8> buffer;
    const auto pageFormat =
        _config.FullColored ? TVPTextureFormat::RGBA : TVPTextureFormat::Gray;
    for(const Move &move : moves) {
        Entry &entry = _entries[move.entry];
        const int glyphW = entry.Glyph.get_width();
        const int glyphH = entry.Glyph.get_height();
        const int rowBytes = glyphW * _bytesPerPixel;
        const Page &src = _pages[entry.Page];
        buffer.resize(static_cast<std::size_t>(rowBytes) * glyphH);
        for(int y = 0; y < glyphH; ++y) {
            const auto *row =
                static_cast<const tjs_uint8 *>(src.Texture->GetScanLineForRead(
                    static_cast<tjs_uint>(entry.Glyph.top + y)));
            std::memcpy(buffer.data() + static_cast<std::size_t>(y) * rowBytes,
                        row + entry.Glyph.left * _bytesPerPixel,
                        static_cast<std::size_t>(rowBytes));
        }
        const tTVPRect dest(move.slot.left + gutter, move.slot.top + gutter,
                            move.slot.left + gutter + glyphW,
                            move.slot.top + gutter + glyphH);
        fresh[move.page].Texture->Update(buffer.data(), pageFormat, rowBytes,
                                         dest);
        _stats.uploadBytes +=
            static_cast<tjs_uint64>(rowBytes) * static_cast<tjs_uint64>(glyphH);
        entry.Page = move.page;
        entry.Glyph = dest;
        ++fresh[move.page].Live;
    }

    // ⑤ 释放旧页，换上新页表。
    std::size_t oldBytes = 0;
    for(Page &page : _pages) {
        oldBytes += static_cast<std::size_t>(page.Side) * page.Side *
            static_cast<std::size_t>(_bytesPerPixel);
        if(page.Texture)
            page.Texture->Release();
    }
    _pages = std::move(fresh);
    _stats.bytes = _stats.bytes - oldBytes + bestBytes;
    krkr::render_metrics::AdjustGlyphAtlasBytes(
        static_cast<long long>(bestBytes) - static_cast<long long>(oldBytes));
    _stats.pages = static_cast<tjs_uint64>(bestK);
    _pageSide = bestSide;
    ++_stats.consolidations;
    return true;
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

    // 落地：先把所有要移动的字形像素读进临时缓冲，再逐块 Update 到新位置
    // （同一页内的自搬运不能边读边写；同时走 Update/queued staging 避免整页
    // CPU 脏上传，并把上传记到 GlyphAtlas 归因）。先读后写也避免重叠区域互相
    // 覆盖。
    page.Shelves = scratch.Shelves;
    page.Free = scratch.Free;
    page.ShelfY = scratch.ShelfY;
    bool moved = false;
    krkr::render::TransferSourceScope transferSource(
        krkr::render::TransferSource::GlyphAtlas);
    const auto pageFormat =
        _config.FullColored ? TVPTextureFormat::RGBA : TVPTextureFormat::Gray;
    struct Pending {
        std::vector<tjs_uint8> bytes;
        tTVPRect dest;
    };
    std::vector<Pending> pending;
    pending.reserve(live.size());
    for(std::size_t i = 0; i < live.size(); ++i) {
        Entry &entry = _entries[live[i]];
        const int newLeft = targets[i].left + gutter;
        const int newTop = targets[i].top + gutter;
        if(newLeft == entry.Glyph.left && newTop == entry.Glyph.top)
            continue;
        moved = true;
        const int glyphW = entry.Glyph.get_width();
        const int glyphH = entry.Glyph.get_height();
        const int rowBytes = glyphW * _bytesPerPixel;
        Pending item;
        item.bytes.resize(static_cast<std::size_t>(rowBytes) * glyphH);
        for(int y = 0; y < glyphH; ++y) {
            const auto *src =
                static_cast<const tjs_uint8 *>(page.Texture->GetScanLineForRead(
                    static_cast<tjs_uint>(entry.Glyph.top + y)));
            std::memcpy(item.bytes.data() +
                            static_cast<std::size_t>(y) * rowBytes,
                        src + entry.Glyph.left * _bytesPerPixel,
                        static_cast<std::size_t>(rowBytes));
        }
        item.dest =
            tTVPRect(newLeft, newTop, newLeft + glyphW, newTop + glyphH);
        pending.push_back(std::move(item));
        entry.Glyph = pending.back().dest;
    }
    for(Pending &item : pending) {
        page.Texture->Update(item.bytes.data(), pageFormat,
                             item.dest.get_width() * _bytesPerPixel, item.dest);
        _stats.uploadBytes += static_cast<tjs_uint64>(item.bytes.size());
    }
    if(moved)
        ++_stats.repacks;
    return moved;
}

//---------------------------------------------------------------------------
void tTVPGlyphAtlas::CopyGlyphIntoPage(Page &page,
                                       const tTVPCharacterData &glyph,
                                       const tTVPRect &rect) {
    krkr::render::TransferSourceScope transferSource(
        krkr::render::TransferSource::GlyphAtlas);
    // 契约（t6）：源缓冲是子图自身的行数据，rc 是页内目标矩形；
    // 纹理自己决定 CPU 镜像/GPU 镜像怎么同步。
    const auto pageFormat =
        _config.FullColored ? TVPTextureFormat::RGBA : TVPTextureFormat::Gray;
    page.Texture->Update(glyph.GetData(), pageFormat, glyph.Pitch, rect);
    _stats.uploadBytes += static_cast<tjs_uint64>(rect.get_width()) *
        rect.get_height() * static_cast<tjs_uint64>(_bytesPerPixel);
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
    if(data->FullColored != _config.FullColored || data->BlackBoxX == 0 ||
       data->BlackBoxY == 0) {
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
                    const std::size_t pageBytes =
                        static_cast<std::size_t>(page.Side) * page.Side;
                    _stats.bytes -= pageBytes;
                    krkr::render_metrics::AdjustGlyphAtlasBytes(
                        -static_cast<long long>(pageBytes));
                    page.Texture->Release();
                }
                _pages.pop_back();
                --_stats.pages;
                pageIndex = kNoPage;
            }
        }
    }

    if(pageIndex == kNoPage) {
        // ② 小页撑不住时的整合（t41）：**先整合、后淘汰**。页只按"够用的最小档"
        //    起步，所以页数上限会比需求先到；这时按存活负载换成更大的页（可能多张），
        //    一次性搬完，避免"淘汰一个、下一帧又插回来"的抖动。
        if(Consolidate(needW, needH)) {
            for(std::size_t i = 0; i < _pages.size(); ++i) {
                if(_pages[i].Side < needW || _pages[i].Side < needH)
                    continue;
                if(AllocateInPage(i, needW, needH, slot)) {
                    pageIndex = i;
                    break;
                }
            }
        }
    }

    if(pageIndex == kNoPage) {
        // ③ 条目 LRU：腾出页内区域后复用。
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
        // ④ 页重打包：碎片率高时重排存活条目再试一次。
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
    tTVPGlyphAtlas *gGlyphAtlasRGBA = nullptr;

    // 退出时打一次图集统计（KRKR2_GPU_STATS 下）。这是 C6 的"不静默失效"口径：
    // 页数/条目/命中/淘汰/重打包/整合/降级/上传字节都能看到，收益与抖动可量化。
    // Gray 与 RGBA 图集各自一行，用 kind=gray|rgba 区分。
    void PrintGlyphAtlasStatsAtExit() {
        if(!krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_STATS", false))
            return;
        if(gGlyphAtlas) {
            const std::string line =
                FormatGlyphAtlasStatsLine("gray", gGlyphAtlas->Stats());
            std::fputs(line.c_str(), stderr);
        }
        if(gGlyphAtlasRGBA) {
            const std::string line =
                FormatGlyphAtlasStatsLine("rgba", gGlyphAtlasRGBA->Stats());
            std::fputs(line.c_str(), stderr);
        }
    }

    tTVPGlyphAtlas *CreateGlyphAtlas(bool fullColored) {
        tTVPGlyphAtlasConfig config;
        config.FullColored = fullColored;
        config.budgetBytes = BudgetBytesFromEnv(config.budgetBytes);
        config.maxPages = static_cast<int>(std::max<std::size_t>(
            1, config.budgetBytes >> 20)); // 每页 1MB，预算决定页数
        static bool atexitRegistered = false;
        if(!atexitRegistered) {
            atexitRegistered = true;
            std::atexit(&PrintGlyphAtlasStatsAtExit);
        }
        return new tTVPGlyphAtlas(config,
                                  fullColored ? &DefaultRgbaPageFactory
                                              : &DefaultPageFactory);
    }
} // namespace

std::string FormatGlyphAtlasStatsLine(const char *kind,
                                      const tTVPGlyphAtlasStats &s) {
    const char *label = (kind && *kind) ? kind : "unknown";
    char buffer[512];
    std::snprintf(
        buffer, sizeof(buffer),
        "[glyph-atlas] kind=%s pages=%llu entries=%llu bytes=%lluKB "
        "hits=%llu misses=%llu inserts=%llu evictions=%llu repacks=%llu "
        "consolidations=%llu downgrades=%llu rejected=%llu uploadKB=%llu\n",
        label, static_cast<unsigned long long>(s.pages),
        static_cast<unsigned long long>(s.entries),
        static_cast<unsigned long long>(s.bytes >> 10),
        static_cast<unsigned long long>(s.hits),
        static_cast<unsigned long long>(s.misses),
        static_cast<unsigned long long>(s.inserts),
        static_cast<unsigned long long>(s.evictions),
        static_cast<unsigned long long>(s.repacks),
        static_cast<unsigned long long>(s.consolidations),
        static_cast<unsigned long long>(s.downgrades),
        static_cast<unsigned long long>(s.rejected),
        static_cast<unsigned long long>(s.uploadBytes >> 10));
    return buffer;
}

bool TVPGlyphAtlasEnabled() {
    // 显式开关优先：KRKR2_GLYPH_ATLAS=1/0 直接生效，双向语义保留；
    // `=0` 是逃生口（怀疑图集出问题时可整体退回"每字形一张纹理"的老路）。
    const auto state = krkr::sdl::ReadEnvSwitch("KRKR2_GLYPH_ATLAS");
    if(state == krkr::sdl::EnvSwitchState::On)
        return true;
    if(state == krkr::sdl::EnvSwitchState::Off)
        return false;

    // 默认：**两个后端都开**（G10 / t16 的评估结论，2026-12-13）。
    //
    // 页尺寸自 t41 起是「小页起步 + 按需整合」：起页取能装下首个字形的最小档
    // （64 起、按需整合到 256/512/1024），所以页的 GPU 副本首传不再是固定 1MB。
    // 三场景实测（hardware，`KRKR2_GPU_STATS=1`，图集开 vs 关）：
    //
    //   A text-clip（4 个字形）：        8KB  vs 7KB      →
    //   **+1KB（已知代价）** B 240 个不同字形：        ~264KB vs 546KB  → -52%
    //   C 888 个不同字形：       ~1.09MB vs 1.21MB → -10%
    //
    // 首屏页内存：A 4KB / B 3×256²=192KB / C 3×512²=768KB（t41 前统一 1MB）。
    // 盈亏平衡点 ≈ 30–50 个不同字形；真实对话场景（几百到上千字形）省一半上传
    // 且内存更小，最坏情况的绝对浪费只有 1KB —— 所以翻为默认开。
    //
    // 刻意**不加**「按首帧字形数自动选页边长」的阈值：最多再省几 KB，却会引入
    // 首帧依赖与迟滞（同一场景前后帧的页尺寸可能不同），收益不抵复杂度；
    // 需要回归旧行为时用 `KRKR2_GLYPH_ATLAS=0`。
    return true;
}

tTVPGlyphAtlas *TVPGetGlyphAtlas() {
    if(!gGlyphAtlas)
        gGlyphAtlas = CreateGlyphAtlas(false);
    return gGlyphAtlas;
}

tTVPGlyphAtlas *TVPGetGlyphAtlasRGBA() {
    if(!gGlyphAtlasRGBA)
        gGlyphAtlasRGBA = CreateGlyphAtlas(true);
    return gGlyphAtlasRGBA;
}

bool TVPGlyphAtlasLookup(tTVPCharacterData *data, tTVPGlyphAtlasRegion &out) {
    if(!TVPGlyphAtlasEnabled())
        return false;
    if(data && data->FullColored)
        return TVPGetGlyphAtlasRGBA()->Lookup(data, out);
    return TVPGetGlyphAtlas()->Lookup(data, out);
}

void TVPGlyphAtlasInvalidateAll() {
    if(gGlyphAtlas)
        gGlyphAtlas->InvalidateAll();
    if(gGlyphAtlasRGBA)
        gGlyphAtlasRGBA->InvalidateAll();
}
