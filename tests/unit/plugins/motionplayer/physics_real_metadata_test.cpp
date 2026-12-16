//
// Control metadata parsing against real E-mote 3.0 values.
//
// The dictionaries below reproduce the entries of
// tests/unit/data/emote/e-mote3.0バニラパジャマa.json (metadata/bustControl[0],
// metadata/hairControl[0], metadata/eyeControl[0]) field for field, so the
// collectors are exercised with the real field names, array shapes and
// magnitudes instead of synthetic placeholders.
//
#include <memory>
#include <string>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "RuntimeSupport.h"
#include "psbfile/BitConverter.h"

namespace {
    using Dictionary = PSB::PSBDictionary;
    using List = PSB::PSBList;

    std::shared_ptr<PSB::PSBNumber> num(double value) {
        return std::make_shared<PSB::PSBNumber>(
            BitConverter::toByteArray(value), PSB::PSBNumberType::Double);
    }

    std::shared_ptr<PSB::PSBString> str(const char *value) {
        return std::make_shared<PSB::PSBString>(value);
    }

    std::shared_ptr<Dictionary> vector3(double x, double y, double z) {
        auto dic = std::make_shared<Dictionary>();
        dic->emplace("x", num(x));
        dic->emplace("y", num(y));
        dic->emplace("z", num(z));
        return dic;
    }

    std::shared_ptr<List> numbers(std::initializer_list<double> values) {
        auto list = std::make_shared<List>(values.size());
        for(double value : values) {
            list->push_back(num(value));
        }
        return list;
    }

    std::shared_ptr<List> vectors(std::initializer_list<std::shared_ptr<Dictionary>> items) {
        auto list = std::make_shared<List>(items.size());
        for(const auto &item : items) {
            list->push_back(item);
        }
        return list;
    }
}

TEST_CASE("real bustControl entry becomes a spring rule",
          "[motionplayer][physics]") {
    // metadata/bustControl[0] from the sample.
    auto param = std::make_shared<Dictionary>();
    param->emplace("ofs", num(19.200079));
    param->emplace("op", vector3(0.0, 0.0, 0.0));
    param->emplace("p", vector3(0.0, 19.200079, 0.0));
    param->emplace("pv", vector3(0.0, -2.7e-05, 0.0));

    auto bust = std::make_shared<Dictionary>();
    bust->emplace("baseLayer", str("center_bust"));
    bust->emplace("enabled", num(1));
    bust->emplace("friction", num(0.125));
    bust->emplace("gravity", num(0.3));
    bust->emplace("label", str("胸揺れ"));
    bust->emplace("scale_x", num(1.0));
    bust->emplace("scale_y", num(1.0));
    bust->emplace("spring", num(0.015625));
    bust->emplace("var_lr", str("bust_LR"));
    bust->emplace("var_ud", str("bust_UD"));
    bust->emplace("param", param);

    auto list = std::make_shared<List>(1);
    list->push_back(bust);
    auto metadata = std::make_shared<Dictionary>();
    metadata->emplace("bustControl", list);

    motion::detail::MotionSnapshot snapshot;
    motion::detail::collectPhysicsMetadata(metadata, snapshot);

    REQUIRE(snapshot.bustRules.size() == 1);
    const auto &rule = snapshot.bustRules.front();
    CHECK(rule.baseLayer == "center_bust");
    CHECK(rule.varLr == "bust_LR");
    CHECK(rule.varUd == "bust_UD");
    CHECK(rule.spring == Catch::Approx(0.015625));
    CHECK(rule.friction == Catch::Approx(0.125));
    CHECK(rule.gravity == Catch::Approx(0.3));
    CHECK(rule.offset == Catch::Approx(19.200079));
    CHECK(rule.p.y == Catch::Approx(19.200079));
    CHECK(rule.pv.y == Catch::Approx(-2.7e-05));
}

TEST_CASE("real hairControl entry becomes a two-segment chain",
          "[motionplayer][physics]") {
    // metadata/hairControl[0]: per-segment length/scale arrays plus param.
    auto param = std::make_shared<Dictionary>();
    param->emplace("bendR", num(0.355884));
    param->emplace("bendS", num(0.0));
    param->emplace("ofs", num(-53.89473));
    param->emplace("op", vector3(0.0, 0.0, 0.0));
    param->emplace("bp", vectors({ vector3(0.0, 64.0, 0.0), vector3(0.0, 112.0, 0.0) }));
    param->emplace("p", vectors({ vector3(0.0, 117.894691, 0.0),
                                 vector3(0.0, 166.270462, 0.0) }));
    param->emplace("pv", vectors({ vector3(0.0, 1.4e-05, 0.0),
                                  vector3(0.0, 0.375758, 0.0) }));

    auto hair = std::make_shared<Dictionary>();
    hair->emplace("b_rate", num(0.003711));
    hair->emplace("baseLayer", str("center_fronthair"));
    hair->emplace("bend_spd", num(0.392699));
    hair->emplace("bend_vol", num(3));
    hair->emplace("enabled", num(1));
    hair->emplace("friction_x", num(0.03125));
    hair->emplace("friction_y", num(0.03125));
    hair->emplace("gravity", num(0.2));
    hair->emplace("label", str("前髪揺れ"));
    hair->emplace("length", numbers({ 64.0, 48.0 }));
    hair->emplace("scale_x", numbers({ 0.75, 0.25 }));
    hair->emplace("scale_y", numbers({ 2.0, 3.0 }));
    hair->emplace("ud_eft", num(0));
    hair->emplace("v_bound", num(0.5));
    hair->emplace("var_lr", str("hair_LR_front"));
    hair->emplace("var_lrm", str("hair_LR_M_front"));
    hair->emplace("var_ud", str("hair_UD_front"));
    hair->emplace("param", param);

    auto list = std::make_shared<List>(1);
    list->push_back(hair);
    auto metadata = std::make_shared<Dictionary>();
    metadata->emplace("hairControl", list);

    motion::detail::MotionSnapshot snapshot;
    motion::detail::collectPhysicsMetadata(metadata, snapshot);

    REQUIRE(snapshot.hairRules.size() == 1);
    const auto &rule = snapshot.hairRules.front();
    CHECK(rule.baseLayer == "center_fronthair");
    CHECK(rule.varLr == "hair_LR_front");
    CHECK(rule.varLrm == "hair_LR_M_front");
    CHECK(rule.varUd == "hair_UD_front");
    CHECK(rule.bendRate == Catch::Approx(0.003711));
    CHECK(rule.bendSpeed == Catch::Approx(0.392699));
    CHECK(rule.bendVolume == 3.0);
    CHECK(rule.velocityBound == Catch::Approx(0.5));
    CHECK(rule.frictionX == Catch::Approx(0.03125));
    CHECK(rule.frictionY == Catch::Approx(0.03125));
    CHECK(rule.bendR == Catch::Approx(0.355884));
    CHECK(rule.offset == Catch::Approx(-53.89473));

    REQUIRE(rule.segments.size() == 2);
    CHECK(rule.segments[0].length == Catch::Approx(64.0));
    CHECK(rule.segments[1].length == Catch::Approx(48.0));
    CHECK(rule.segments[0].scaleX == Catch::Approx(0.75));
    CHECK(rule.segments[1].scaleX == Catch::Approx(0.25));
    CHECK(rule.segments[0].scaleY == Catch::Approx(2.0));
    CHECK(rule.segments[1].scaleY == Catch::Approx(3.0));
    CHECK(rule.segments[0].bp.y == Catch::Approx(64.0));
    CHECK(rule.segments[1].p.y == Catch::Approx(166.270462));
    CHECK(rule.segments[1].pv.y == Catch::Approx(0.375758));
}

TEST_CASE("real eyeControl entry becomes a blink binding",
          "[motionplayer][blink]") {
    // metadata/eyeControl[0] from the sample.
    auto eye = std::make_shared<Dictionary>();
    eye->emplace("beginFrame", num(0));
    eye->emplace("blinkEnabled", num(1));
    eye->emplace("blinkFrameCount", num(16));
    eye->emplace("blinkIntervalMax", num(180));
    eye->emplace("blinkIntervalMin", num(30));
    eye->emplace("enabled", num(1));
    eye->emplace("endFrame", num(10));
    eye->emplace("label", str("face_eye_open"));

    auto list = std::make_shared<List>(1);
    list->push_back(eye);
    auto metadata = std::make_shared<Dictionary>();
    metadata->emplace("eyeControl", list);

    motion::detail::MotionSnapshot snapshot;
    motion::detail::collectEyeBlinkMetadata(metadata, snapshot);

    REQUIRE(snapshot.eyeBlinkControls.size() == 1);
    const auto &binding = snapshot.eyeBlinkControls.front();
    CHECK(binding.label == "face_eye_open");
    CHECK(binding.openFrame == Catch::Approx(0.0));
    CHECK(binding.blink.closedFrame == Catch::Approx(10.0));
    CHECK(binding.blink.frameCount == 16);
    CHECK(binding.blink.intervalMin == 30);
    CHECK(binding.blink.intervalMax == 180);
}
