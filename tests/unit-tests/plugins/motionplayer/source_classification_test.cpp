//
// Frame sources that describe structure instead of a picture.
//
// E-mote 3.0 PSBs mix real image sources ("src/<group>/<name>") with
// structural ones: "layout", "blank/w:h:ox:oy" and motion cross references.
// The blank form carries its parameters after a colon, so handing it to the
// storage layer reads "blank/32" as a media scheme and raises
// `Not supported media type "blank/32"` — which aborted every frame of
// AffineSourceMotion.drawAffine. Reference behaviour:
// out/upstream/krkrsdl3/plugins/emoteplayer/emoterunner.cpp:234-262 treats
// blank/shape sources as regions and never loads them.
//
#include <catch2/catch_test_macros.hpp>

#include "PlayerInternal.h"

using motion::internal::isStructuralSource;

TEST_CASE("blank, layout and motion sources are structural",
          "[motionplayer][source]") {
    CHECK(isStructuralSource("blank/32:32:16:16"));
    CHECK(isStructuralSource("blank/1830:1800:915:900"));
    CHECK(isStructuralSource("src/blank/32:32:16:16"));
    CHECK(isStructuralSource("layout"));
    CHECK(isStructuralSource("layout/child"));
    CHECK(isStructuralSource("motion/title_bg/char_move"));
    CHECK(isStructuralSource("shape/rect"));
    CHECK(isStructuralSource("src/shape/hit"));
}

TEST_CASE("image sources stay resolvable", "[motionplayer][source]") {
    CHECK_FALSE(isStructuralSource("src/body_parts/tail"));
    CHECK_FALSE(isStructuralSource("src/face/icon/eye"));
    CHECK_FALSE(isStructuralSource("title_bg.png"));
    CHECK_FALSE(isStructuralSource(""));
}
