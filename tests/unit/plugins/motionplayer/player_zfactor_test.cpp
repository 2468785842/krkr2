//
// z→Y coefficient defaults after the narrow (R2) split.
//
// The retail non-D3D EmotePlayer runs player+0x268 at 0 (runtime oracle: all
// vertex passes read 0, no writer of 0 exists in the binary), while
// Motion.Player is a public class also used by non-emote titles and keeps the
// historical 1.0. D3DEmotePlayer was not part of the -d3dmode=no oracle and
// keeps 1.0 until measured.
//
#include <catch2/catch_test_macros.hpp>

#include "EmotePlayer.h"
#include "Player.h"

// clone() wraps the copy in a TJS adaptor, which the unit-test host cannot
// create (no script engine). createDetachedCopy() is the same copy
// construction clone() uses, so the assertions below exercise the real state
// copy rather than a comment.

TEST_CASE("Motion.Player keeps the historical zFactor default",
          "[motionplayer][zfactor]") {
    motion::Player player;
    CHECK(player.getZFactor() == 1.0);

    player.setZFactor(2.5);
    CHECK(player.getZFactor() == 2.5);
    player.setZFactor(0.0);
    CHECK(player.getZFactor() == 0.0);
    player.setZFactor(1.0);
    CHECK(player.getZFactor() == 1.0);
}

TEST_CASE("EmotePlayer narrows its inner player to zFactor 0 (non-D3D)",
          "[motionplayer][zfactor]") {
    motion::EmotePlayer player{ motion::ResourceManager{} };
    CHECK(player.getPlayer().getZFactor() == 0.0);
}

TEST_CASE("D3DEmotePlayer keeps the unmeasured zFactor 1.0",
          "[motionplayer][zfactor]") {
    motion::D3DEmotePlayer player{ motion::ResourceManager{} };
    CHECK(player.getPlayer().getZFactor() == 1.0);
}

TEST_CASE("EmotePlayer clone keeps the non-D3D zFactor 0",
          "[motionplayer][zfactor]") {
    motion::EmotePlayer source{ motion::ResourceManager{} };
    REQUIRE(source.getPlayer().getZFactor() == 0.0);

    const auto copy = source.createDetachedCopy();
    REQUIRE(copy != nullptr);
    CHECK(copy->getPlayer().getZFactor() == 0.0);
}

TEST_CASE("D3DEmotePlayer clone keeps zFactor 1.0 instead of the base default",
          "[motionplayer][zfactor]") {
    motion::D3DEmotePlayer source{ motion::ResourceManager{} };
    REQUIRE(source.getPlayer().getZFactor() == 1.0);

    // clone() builds a base EmotePlayer (inner coefficient 0) and must copy
    // the source value back, otherwise a D3D clone would silently become 0.
    const auto copy = source.createDetachedCopy();
    REQUIRE(copy != nullptr);
    CHECK(copy->getPlayer().getZFactor() == 1.0);
}
