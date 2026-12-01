//
// Regression tests for the PSB metadata level policy in
// cpp/plugins/motionplayer.
//
// e-mote 3 writes every controller list directly under "metadata" and keeps
// only chara/motion in "metadata/base"; older exports put the whole block under
// "metadata/base". Reading only the latter left variableLabels and every
// controller empty, which disabled variables, timelines, physics and face
// control for real PSB files.
//

#include <memory>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "RuntimeSupport.h"

namespace {

    using Dictionary = PSB::PSBDictionary;

    std::shared_ptr<Dictionary>
    makeDictionary(std::initializer_list<const char *> keys) {
        auto dictionary = std::make_shared<Dictionary>();
        for(const char *key : keys) {
            dictionary->emplace(std::string(key),
                                std::make_shared<PSB::PSBList>(0));
        }
        return dictionary;
    }

} // namespace

TEST_CASE("control metadata is read from the metadata level", "[motionplayer]") {
    const auto metadata =
        makeDictionary({ "base", "variableList", "timelineControl", "eyeControl" });
    const auto base = makeDictionary({ "chara", "motion" });

    const auto source =
        motion::detail::resolveControlMetadataSource(metadata, base);
    CHECK(source == metadata);
}

TEST_CASE("control metadata falls back to metadata/base", "[motionplayer]") {
    const auto metadata = makeDictionary({ "base" });
    const auto base = makeDictionary({ "variableList", "hairControl" });

    const auto source =
        motion::detail::resolveControlMetadataSource(metadata, base);
    CHECK(source == base);
}

TEST_CASE("base level is used when metadata carries no control lists",
          "[motionplayer]") {
    const auto metadata = makeDictionary({ "base", "scale" });
    const auto base = makeDictionary({ "chara", "motion" });

    const auto source =
        motion::detail::resolveControlMetadataSource(metadata, base);
    CHECK(source == base);
}

TEST_CASE("missing metadata yields no control source", "[motionplayer]") {
    CHECK(motion::detail::resolveControlMetadataSource(nullptr, nullptr) ==
          nullptr);
}
