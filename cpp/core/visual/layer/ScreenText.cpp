//---------------------------------------------------------------------------
// The text a game shows (see ScreenText.h). Everything runs on the engine's
// thread, as the layers do.
//---------------------------------------------------------------------------
#include "tjsCommHead.h"

#include "ScreenText.h"

#include <algorithm>
#include <unordered_map>

#include "ComplexRect.h"
#include "LayerIntf.h"

namespace {

    /** A character on its layer, in the layer's image pixels. */
    struct Glyph {
        tjs_char ch[3];
        tjs_int x, y, w, h;
        bool vertical;
        std::uint64_t order;
    };

    std::unordered_map<tTJSNI_BaseLayer *, std::vector<Glyph>> drawn;
    std::uint64_t counter = 0;

    bool CenterIn(const Glyph &g, tjs_int l, tjs_int t, tjs_int r, tjs_int b) {
        const tjs_int cx = g.x + g.w / 2, cy = g.y + g.h / 2;
        return cx >= l && cx < r && cy >= t && cy < b;
    }

    void Remove(std::vector<Glyph> &glyphs, tjs_int l, tjs_int t, tjs_int r,
                tjs_int b) {
        glyphs.erase(std::remove_if(glyphs.begin(), glyphs.end(),
                                    [&](const Glyph &g) {
                                        return CenterIn(g, l, t, r, b);
                                    }),
                     glyphs.end());
    }

    /** The layer is on screen: shown, not see-through, in a window's tree
     * whose every layer is shown. */
    bool Seen(tTJSNI_BaseLayer *layer) {
        if(!layer->IsSeen())
            return false;
        tTJSNI_BaseLayer *at = layer;
        while(at->GetParent()) {
            at = at->GetParent();
            if(!at->GetVisible())
                return false;
        }
        return at->IsPrimary();
    }

} // namespace

void TVPScreenTextDrawn(tTJSNI_BaseLayer *layer, tjs_int x, tjs_int y,
                        tjs_int height, bool vertical, const ttstr &text,
                        const std::vector<tjs_int> &advances) {
    if(height < 0)
        height = -height;
    auto &glyphs = drawn[layer];
    const tjs_char *p = text.c_str();
    const tjs_int length = text.GetLen();
    tjs_int at = 0;
    for(tjs_int i = 0; i < length; ++i) {
        Glyph g{};
        g.ch[0] = p[i];
        // A pair of UTF-16 halves is one character.
        if(p[i] >= 0xD800 && p[i] < 0xDC00 && i + 1 < length) {
            g.ch[1] = p[++i];
        }
        const tjs_int advance =
            static_cast<size_t>(i) < advances.size() ? advances[i] : height;
        if(vertical) {
            g.x = x - height, g.y = y + at, g.w = height, g.h = advance;
        } else {
            g.x = x + at, g.y = y, g.w = advance, g.h = height;
        }
        at += advance;
        g.vertical = vertical;
        g.order = ++counter;
        if(g.ch[0] == ' ' || g.ch[0] == '\t' || g.w <= 0 || g.h <= 0)
            continue;
        // Drawn again where one was (a fade-in, an outline): this one.
        Remove(glyphs, g.x, g.y, g.x + g.w, g.y + g.h);
        glyphs.push_back(g);
    }
}

void TVPScreenTextCovered(tTJSNI_BaseLayer *layer, const tTVPRect &rect) {
    auto found = drawn.find(layer);
    if(found == drawn.end())
        return;
    Remove(found->second, rect.left, rect.top, rect.right, rect.bottom);
    if(found->second.empty())
        drawn.erase(found);
}

void TVPScreenTextReset(tTJSNI_BaseLayer *layer) {
    drawn.erase(layer);
}

void TVPScreenTextCopied(tTJSNI_BaseLayer *layer, tTJSNI_BaseLayer *src) {
    if(layer == src)
        return;
    auto found = drawn.find(src);
    if(found == drawn.end()) {
        drawn.erase(layer);
        return;
    }
    drawn[layer] = found->second;
}

void TVPScreenTextTransfer(tTJSNI_BaseLayer *layer, const tTVPRect &to,
                           tTJSNI_BaseLayer *src, const tTVPRect &from) {
    if(!src)
        return;
    auto found = drawn.find(src);
    if(found == drawn.end())
        return;
    const tjs_int fw = from.right - from.left, fh = from.bottom - from.top;
    const tjs_int tw = to.right - to.left, th = to.bottom - to.top;
    if(fw <= 0 || fh <= 0 || tw <= 0 || th <= 0)
        return;
    std::vector<Glyph> moved;
    for(const auto &g : found->second) {
        if(!CenterIn(g, from.left, from.top, from.right, from.bottom))
            continue;
        Glyph c = g;
        c.x = to.left + (g.x - from.left) * tw / fw;
        c.y = to.top + (g.y - from.top) * th / fh;
        c.w = g.w * tw / fw;
        c.h = g.h * th / fh;
        moved.push_back(c);
    }
    auto &glyphs = drawn[layer];
    // Within one layer (scrolled, shifted): what was where it lands is gone
    // (between layers, the copy itself already said so).
    if(layer == src)
        Remove(glyphs, to.left, to.top, to.right, to.bottom);
    for(const auto &c : moved) {
        Remove(glyphs, c.x, c.y, c.x + c.w, c.y + c.h);
        glyphs.push_back(c);
    }
}

std::vector<tTVPScreenGlyph> TVPScreenTextNow() {
    std::vector<tTVPScreenGlyph> out;
    for(auto &[layer, glyphs] : drawn) {
        if(glyphs.empty() || !Seen(layer))
            continue;
        // Where the layer's image is on screen, and the part of it shown.
        tjs_int left = layer->GetImageLeft(), top = layer->GetImageTop();
        for(tTJSNI_BaseLayer *at = layer; at; at = at->GetParent()) {
            left += at->GetRect().left;
            top += at->GetRect().top;
        }
        const tTVPRect &own = layer->GetRect();
        const tjs_int shownLeft = -layer->GetImageLeft();
        const tjs_int shownTop = -layer->GetImageTop();
        const tjs_int shownRight = shownLeft + own.get_width();
        const tjs_int shownBottom = shownTop + own.get_height();
        for(const auto &g : glyphs) {
            if(!CenterIn(g, shownLeft, shownTop, shownRight, shownBottom))
                continue;
            tTVPScreenGlyph s;
            s.text = ttstr(g.ch).AsU8String();
            s.x = left + g.x;
            s.y = top + g.y;
            s.w = g.w;
            s.h = g.h;
            s.vertical = g.vertical;
            s.order = g.order;
            s.layer = reinterpret_cast<std::uintptr_t>(layer);
            out.push_back(std::move(s));
        }
    }
    std::sort(out.begin(), out.end(),
              [](const tTVPScreenGlyph &a, const tTVPScreenGlyph &b) {
                  return a.order < b.order;
              });
    return out;
}

void TVPScreenTextClear() {
    drawn.clear();
    counter = 0;
}
