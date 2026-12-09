//
// Script setRotate takes radians; the root mesh transform consumes degrees.
//
// Script evidence: system/MotionAffineSourceLayer.tjs:899 calls
// `_player.setRotate(- +src._imagerotate * Math.PI * 2 / 360)`, i.e. the game
// converts its degree value to radians before the call, so the API input unit
// is radians. The reference converts back at the API boundary
// (krkrsdl3@78ed499 plugins/emoteplayer/emoteplayerclass.cpp:1055-1061:
// `rotate = glm::degrees(rotate)`), keeps `currAngle` in degrees for the root
// node and feeds `glm::radians(currAngle)` to physics
// (emoteplayerclass.cpp:842-868). `Player::getAngleRad()`/`getAngleDeg()` stay
// on the radian channel, so these cases pin both sides of the conversion.
//
#include <cmath>

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "EmotePlayer.h"
#include "Player.h"
#include "RuntimeSupport.h"

namespace {
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kTwentyDegreesRad = 20.0 * kPi / 180.0;

    motion::detail::PlayerRuntime *mutableRuntime(motion::Player &player) {
        return const_cast<motion::detail::PlayerRuntime *>(player.runtime());
    }
} // namespace

TEST_CASE("setRotate converts the script radian angle into a degree root delta",
          "[motionplayer][root-transform][setRotate-radians-to-degrees]") {
    motion::Player player;
    auto *runtime = mutableRuntime(player);
    REQUIRE(runtime != nullptr);
    runtime->nodes.emplace_back();

    player.setRotate(kTwentyDegreesRad);

    // Root delta is consumed as degrees by applyLocalTransform
    // (PlayerUpdateLayersInternal.h:289-303), so 20 degrees must survive as
    // 20.0 and not as 0.349 (the radian value used to leak through here).
    CHECK(runtime->nodes.front().delta.angle ==
          Catch::Approx(20.0).margin(1e-9));
    CHECK(runtime->nodes.front().delta.dirty);

    // The radian channel is unchanged: physics.rotation and getAngleRad read
    // it.
    CHECK(player.getAngleRad() == Catch::Approx(kTwentyDegreesRad));
    CHECK(player.getAngleDeg() == Catch::Approx(20.0));
}

TEST_CASE("EmotePlayer.setRotate keeps the script sign and stores degrees",
          "[motionplayer][root-transform][setRotate-radians-to-degrees]") {
    motion::EmotePlayer emote{ motion::ResourceManager{} };
    auto *runtime = mutableRuntime(emote.getPlayer());
    REQUIRE(runtime != nullptr);
    runtime->nodes.emplace_back();

    // バニラ hands the player a negative 20 degrees (radians in the call).
    emote.setRotate(-kTwentyDegreesRad);

    CHECK(runtime->nodes.front().delta.angle ==
          Catch::Approx(-20.0).margin(1e-9));
    CHECK(emote.getPlayer().getAngleRad() == Catch::Approx(-kTwentyDegreesRad));
}
