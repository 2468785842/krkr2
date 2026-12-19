//
// Reproduction for the NEKOPARA Vol.0 "blink / mouth / body swing do not move"
// symptom (t1, out/motion-repro/p4-cur24).
//
// Runtime evidence (debug build, non-D3D path, checkpoint cur=26 with the
// characters on screen): the difference timeline 差分用_waiting_loop IS
// playing (currentTime advances 5.76 -> 72.0, flags=3) and its only keyed
// channel body_UD does reach the parameter table, but every parameter sits at
// 30.000 at load time and the frame stays pixel-identical for 41 consecutive
// frames. The reference seeds every "variableList" entry to 0.0f
// (krkrsdl3@78ed499 plugins/emoteplayer/emotefile.cpp:1050-1062:
// `_varList.insert(std::pair<std::string, float>(key, 0.0f))`), so the
// +/-10 difference swing around 0 is visible; ours seeds from the first
// frameList entry, which for these labelled range tables is not a default.
//
// This case pins the reference rule on the real sample PSB.
//
#include <memory>
#include <string>

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "Player.h"
#include "RuntimeSupport.h"
#include "test_config.h"

TEST_CASE("variableList entries seed to 0 like the reference _varList",
          "[motionplayer][variables][varlist-zero-seed]") {
    const auto snapshot = motion::detail::loadMotionSnapshot(
        KRKR2_TEST_DATA_DIR "/emote/e-mote3.0バニラパジャマa.psb", 742877301);
    REQUIRE(snapshot);

    // The sample's variableList is a labelled range table per variable, e.g.
    // body_LR: [-30 左, 0 正面, 30 右]. The reference never reads those
    // numbers as a default value.
    const auto bodyLr = snapshot->variableFrames.find("body_LR");
    REQUIRE(bodyLr != snapshot->variableFrames.end());
    REQUIRE(bodyLr->second.size() == 3);

    constexpr const char *labels[] = {
        "move_UD",     "move_LR",     "head_UD",       "head_LR",
        "head_slant",  "body_UD",     "body_LR",       "body_slant",
        "face_eye_UD", "face_eye_LR", "face_eye_open", "face_mouth",
        "face_talk",   "act_sp"
    };

    // Bind-only path (EmotePlayer.setModule / set_motionKey): the reference
    // has `_varList` at 0.0f as soon as the file is loaded
    // (emotefile.cpp:1061) and getVariable returns that, so a declared
    // variable reads 0 before any play() call. Ours used to fall through to
    // the range table's first entry (-30).
    SECTION("bind-only loadFromSnapshot reads 0, never the range table") {
        motion::Player player;
        player.loadFromSnapshot(snapshot);
        for(const char *label : labels) {
            INFO("label = " << label);
            CHECK(player.getVariable(label) == Catch::Approx(0.0).margin(1e-9));
        }
    }

    // Script play path (system/AffineSourceMotion.tjs createPlayer:
    // `_player.play(_metadata.base.motion, Motion.PlayFlagForce)` ->
    // EmotePlayer::play -> Player::playMotionLike), which builds the tree and
    // seeds the variable defaults.
    SECTION("play path keeps the 0 default") {
        motion::Player player;
        player.loadFromSnapshot(snapshot);
        REQUIRE(
            player.playMotion(ttstr(snapshot->mainTimelineLabels.empty()
                                        ? std::string()
                                        : snapshot->mainTimelineLabels.front()),
                              motion::PlayFlagForce));
        for(const char *label : labels) {
            INFO("label = " << label);
            CHECK(player.getVariable(label) == Catch::Approx(0.0).margin(1e-9));
        }
    }

    // The declared-variable shortcut must not swallow a real variable: after
    // setVariable the stored value wins, and an undeclared name still reads 0.
    SECTION("setVariable value wins and unknown labels still read 0") {
        motion::Player player;
        player.loadFromSnapshot(snapshot);
        player.setVariable("body_LR", 12.0);
        CHECK(player.getVariable("body_LR") == Catch::Approx(12.0));
        CHECK(player.getVariable("not_a_variable") == Catch::Approx(0.0));
    }
}
