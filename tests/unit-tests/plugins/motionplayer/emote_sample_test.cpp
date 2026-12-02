//
// End-to-end checks against the real E-mote 3.0 sample.
//
// The PSB is seed-encrypted; 742877301 is the seed the sample was produced
// with (same value the psbfile test uses). With it the file decodes into the
// metadata the collectors and the mesh reader are supposed to consume, so this
// test validates them on real data instead of reconstructed dictionaries.
//
#include <cstdint>
#include <memory>
#include <string>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "BezierPatch.h"
#include "RuntimeSupport.h"
#include "psbfile/PSBFile.h"
#include "test_config.h"

namespace {
    using Dictionary = PSB::PSBDictionary;

    std::string stripNul(std::string key) {
        while(!key.empty() && key.back() == '\0') {
            key.pop_back();
        }
        return key;
    }

    std::shared_ptr<PSB::IPSBValue>
    findValue(const std::shared_ptr<const Dictionary> &dic,
              const std::string &key) {
        if(!dic) {
            return nullptr;
        }
        for(const auto &[rawKey, value] : *dic) {
            if(stripNul(rawKey) == key) {
                return value;
            }
        }
        return nullptr;
    }

    std::shared_ptr<const Dictionary>
    findDict(const std::shared_ptr<const Dictionary> &dic, const std::string &key) {
        return std::dynamic_pointer_cast<const Dictionary>(findValue(dic, key));
    }

    std::shared_ptr<PSB::PSBList>
    findList(const std::shared_ptr<const Dictionary> &dic, const std::string &key) {
        return std::dynamic_pointer_cast<PSB::PSBList>(findValue(dic, key));
    }

    struct LoadedSample {
        PSB::PSBFile file;
        std::shared_ptr<const Dictionary> root;
    };

    std::shared_ptr<LoadedSample> loadSample() {
        auto sample = std::make_shared<LoadedSample>();
        sample->file.setSeed(742877301);
        if(!sample->file.loadPSBFile(
               KRKR2_TEST_DATA_DIR "/emote/e-mote3.0バニラパジャマa.psb")) {
            return nullptr;
        }
        sample->root = sample->file.getObjects();
        return sample->root ? sample : nullptr;
    }
}

TEST_CASE("decrypted sample yields the physics control rules",
          "[motionplayer][physics][sample]") {
    const auto sample = loadSample();
    REQUIRE(sample);

    const auto metadata = findDict(sample->root, "metadata");
    REQUIRE(metadata);

    motion::detail::MotionSnapshot snapshot;
    motion::detail::collectPhysicsMetadata(metadata, snapshot);

    CAPTURE(snapshot.bustRules.size(), snapshot.hairRules.size(),
            snapshot.partsRules.size());
    CHECK(snapshot.bustRules.size() == 1);
    CHECK(snapshot.hairRules.size() == 4);
    CHECK(snapshot.partsRules.size() == 2);

    REQUIRE(!snapshot.bustRules.empty());
    const auto &bust = snapshot.bustRules.front();
    CHECK(bust.baseLayer == "center_bust");
    CHECK(bust.varLr == "bust_LR");
    CHECK(bust.varUd == "bust_UD");
    CHECK(bust.spring == Catch::Approx(0.015625));
    CHECK(bust.friction == Catch::Approx(0.125));
    CHECK(bust.gravity == Catch::Approx(0.3));

    // Every hair chain must carry at least one segment with a positive length.
    for(const auto &hair : snapshot.hairRules) {
        CHECK_FALSE(hair.segments.empty());
        CHECK(hair.segments.front().length > 0.0);
    }
}

TEST_CASE("decrypted sample yields the blinking eye", "[motionplayer][blink][sample]") {
    const auto sample = loadSample();
    REQUIRE(sample);

    const auto metadata = findDict(sample->root, "metadata");
    REQUIRE(metadata);

    motion::detail::MotionSnapshot snapshot;
    motion::detail::collectEyeBlinkMetadata(metadata, snapshot);

    REQUIRE(snapshot.eyeBlinkControls.size() == 1);
    const auto &eye = snapshot.eyeBlinkControls.front();
    CHECK(eye.label == "face_eye_open");
    CHECK(eye.blink.frameCount == 16);
    CHECK(eye.blink.intervalMin == 30);
    CHECK(eye.blink.intervalMax == 180);
    CHECK(eye.blink.closedFrame == Catch::Approx(10.0));
    CHECK(eye.openFrame == Catch::Approx(0.0));
}

TEST_CASE("decrypted sample carries real mesh control nets",
          "[motionplayer][bezier][sample]") {
    const auto sample = loadSample();
    REQUIRE(sample);

    const auto objects = findDict(sample->root, "object");
    REQUIRE(objects);

    int layersSeen = 0;
    int netsSeen = 0;
    double sampledX = 0.0;
    double sampledY = 0.0;

    for(const auto &[charaKey, charaValue] : *objects) {
        auto chara = std::dynamic_pointer_cast<const Dictionary>(charaValue);
        const auto motions = findDict(chara, "motion");
        if(!motions) {
            continue;
        }
        for(const auto &[motionKey, motionValue] : *motions) {
            auto motion = std::dynamic_pointer_cast<const Dictionary>(motionValue);
            auto layers = findList(motion, "layer");
            if(!layers) {
                continue;
            }
            for(const auto &layerValue : *layers) {
                auto layer = std::dynamic_pointer_cast<PSB::PSBDictionary>(layerValue);
                if(!layer) {
                    continue;
                }
                ++layersSeen;
                std::array<float, 32> net{};
                if(!motion::detail::readMeshControlNet(layer, net)) {
                    continue;
                }
                ++netsSeen;
                if(netsSeen == 1) {
                    motion::detail::evalBezierPatch(net.data(), 0.5f, 0.5f,
                                                    sampledX, sampledY);
                }
            }
        }
    }

    CAPTURE(layersSeen, netsSeen);
    CHECK(layersSeen > 0);
    CHECK(netsSeen > 0);
    CHECK(std::abs(sampledX) < 100000.0);
    CHECK(std::abs(sampledY) < 100000.0);
}
