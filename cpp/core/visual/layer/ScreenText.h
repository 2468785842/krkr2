#pragma once
//---------------------------------------------------------------------------
// The text a game shows: every character drawn with Layer.drawText, where it
// is on its layer, kept until that part of the layer is drawn over (a
// fill, an image copied or loaded in) or the layer goes. A host asks for the
// characters on screen now (on visible layers, in screen pixels) to let the
// player read and look up the game's own text.
//---------------------------------------------------------------------------
#include <cstdint>
#include <string>
#include <vector>

#include "tjsString.h"

class tTJSNI_BaseLayer;
struct tTVPRect;

/** A character on screen: its box in the primary layer's pixels. */
struct tTVPScreenGlyph {
    std::string text; // UTF-8, one character
    tjs_int x, y, w, h;
    bool vertical;
    std::uint64_t order;   // when it was drawn (reading order)
    std::uintptr_t layer;  // which layer (lines don't span layers)
};

/** Characters drawn at (x, y) of the layer's image, `height` pixels high,
 * each `advances` wide (or tall, written vertically). */
void TVPScreenTextDrawn(tTJSNI_BaseLayer *layer, tjs_int x, tjs_int y,
                        tjs_int height, bool vertical, const TJS::tTJSString &text,
                        const std::vector<tjs_int> &advances);
/** That part of the layer's image was drawn over (image pixels). */
void TVPScreenTextCovered(tTJSNI_BaseLayer *layer, const tTVPRect &rect);
/** The layer's whole image was replaced (or the layer is gone). */
void TVPScreenTextReset(tTJSNI_BaseLayer *layer);
/** The layer's image became a copy of `src`'s. */
void TVPScreenTextCopied(tTJSNI_BaseLayer *layer, tTJSNI_BaseLayer *src);
/** Part of `src`'s image (`from`, its image pixels) was drawn into the
 * layer at `to` (scaled to fit): the text in it goes along. */
void TVPScreenTextTransfer(tTJSNI_BaseLayer *layer, const tTVPRect &to,
                           tTJSNI_BaseLayer *src, const tTVPRect &from);
/** The characters seen now, in drawing order. */
std::vector<tTVPScreenGlyph> TVPScreenTextNow();
/** Forget everything (the engine restarts for another game). */
void TVPScreenTextClear();
