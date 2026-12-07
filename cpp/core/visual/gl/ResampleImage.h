/******************************************************************************/
/**
 * ägëÂèkè¨Çé¿ëïÇ∑ÇÈ
 * ----------------------------------------------------------------------------
 * 	Copyright (C) T.Imoto <http://www.kaede-software.com>
 * ----------------------------------------------------------------------------
 * @author		T.Imoto
 * @date		2014/04/02
 * @note
 *****************************************************************************/

#pragma once

extern void TVPResampleImage(const tTVPRect &cliprect, iTVPBaseBitmap *dest,
                             const tTVPRect &destrect,
                             const iTVPBaseBitmap *src, const tTVPRect &srcrect,
                             tTVPBBStretchType type, tjs_real typeopt,
                             tTVPBBBltMethod method, tjs_int opa, bool hda);

