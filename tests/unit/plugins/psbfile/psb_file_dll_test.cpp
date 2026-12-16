//
// Created by lidong on 25-6-21.
//

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "psbfile/PSBFile.h"
#include "psbfile/resources/ImageMetadata.h"
#include "test_config.h"
#include "UtilStreams.h"

TEST_CASE("read psbfile ezsave.pimg") {
    PSB::PSBFile f;
    REQUIRE(f.loadPSBFile(KRKR2_TEST_DATA_DIR "/emote/ezsave.pimg"));
    const PSB::PSBHeader &header = f.getPSBHeader();
    REQUIRE(f.getType() == PSB::PSBType::Pimg);
    CAPTURE(header.version, f.getType());

    auto objs = f.getObjects();

    SECTION("check width height") {
        int width = static_cast<int>(
            *std::dynamic_pointer_cast<PSB::PSBNumber>((*objs)["width"]));
        int height = static_cast<int>(
            *std::dynamic_pointer_cast<PSB::PSBNumber>((*objs)["height"]));
        REQUIRE(width == 1280);
        REQUIRE(height == 720);
    }

    SECTION("get layers") {
        auto layers =
            std::dynamic_pointer_cast<PSB::PSBList>((*objs)["layers"]);
        REQUIRE(layers->size() == 32);

        SECTION("check layer properties") {
            std::vector group_layer_ids = { 3093, 3093, 3093, 2174, 2174, 2174,
                                            2174, 2158, 2158, 2158, 2158, 2158,
                                            2158, 2158, 2158, 2158, 2158, 2158,
                                            2158, 2158, 0,    2142, 2142, 2142,
                                            2135, 2135, 0,    0,    0,    0,
                                            0,    0 };

            std::vector heights = { 42,  42,  54,  43, 49,  49, 51, 51,
                                    51,  51,  51,  51, 51,  51, 51, 51,
                                    51,  51,  51,  51, 612, 42, 42, 54,
                                    612, 720, 720, 0,  0,   0,  0,  0 };

            std::vector widths = { 27, 27, 36, 34, 41,   41, 40, 36, 36, 36, 36,
                                   36, 36, 36, 36, 36,   36, 36, 36, 36, 40, 27,
                                   27, 36, 72, 80, 1280, 0,  0,  0,  0,  0 };

            std::vector names = { "@pageup:over",
                                  "@pageup:off",
                                  "@pageup:rect",
                                  "@item:thumb:rect",
                                  "@item:over",
                                  "@item:off",
                                  "@item:rect",
                                  "@item0/cp:item",
                                  "@item1/cp:item",
                                  "@item2/cp:item",
                                  "@item3/cp:item",
                                  "@item4/cp:item",
                                  "@item5/cp:item",
                                  "@item6/cp:item",
                                  "@item7/cp:item",
                                  "@item8/cp:item",
                                  "@item9/cp:item",
                                  "@item10/cp:item",
                                  "@item11/cp:item",
                                  "@item12/cp:item",
                                  "@scroll/lay:rect",
                                  "@pagedown:over",
                                  "@pagedown:off",
                                  "@pagedown:rect",
                                  "@base:open:rect",
                                  "@base:rect",
                                  "レイヤー 1",
                                  "pageup",
                                  "item",
                                  "items",
                                  "pagedown",
                                  "範囲情報" };

            std::vector layer_ids = { 3092, 3087, -1,   -1,   2168, 2164, -1,
                                      2157, 2156, 2155, 2154, 2153, 2152, 2151,
                                      2150, 2149, 2148, 2147, 2146, 2145, -1,
                                      2139, 2138, -1,   -1,   -1,   2036, 3093,
                                      2174, 2158, 2142, 2135 };

            std::vector layer_types = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                        0, 0, 0, 0, 0, 2, 2, 2, 2, 2 };

            std::vector lefts = {
                1249, 1249, 1244, 1246, 1239, 1239, 1240, 1244,
                1244, 1244, 1244, 1244, 1244, 1244, 1244, 1244,
                1244, 1244, 1244, 1244, 1240, 1248, 1248, 1244,
                1208, 1200, 0,    0,    0,    0,    0,    0,
            };

            std::vector tops = {
                7,   7,   0,   58,  55,  55,  54,  54,  105, 156, 207,
                258, 309, 360, 411, 462, 513, 564, 615, 666, 54,  671,
                671, 666, 54,  0,   0,   0,   0,   0,   0,   0,
            };

            std::vector visibles = {
                1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
                1, 1, 1, 0, 0, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1,
            };

            std::vector same_images = { 0,    0,    0,    0,    0,    0,
                                        0,    0,    2157, 2157, 2157, 2157,
                                        2157, 2157, 2157, 2157, 2157, 2157,
                                        2157, 2157, 0,    0,    0,    0,
                                        0,    0,    0,    0,    0,    0,
                                        0,    0 };

            for(int i = 0; i < layers->size(); i++) {
                auto layer =
                    std::dynamic_pointer_cast<PSB::PSBDictionary>((*layers)[i]);

                // height width opacity name layer_id layer_type left top type
                // visible  same_image
                {
                    auto group_layer_id =
                        std::dynamic_pointer_cast<PSB::PSBNumber>(
                            (*layer)["group_layer_id"]);
                    if(!(group_layer_id == nullptr &&
                         group_layer_ids[i] == 0)) {
                        REQUIRE(static_cast<int>(*group_layer_id) ==
                                group_layer_ids[i]);
                    }
                }
                {
                    auto height = std::dynamic_pointer_cast<PSB::PSBNumber>(
                        (*layer)["height"]);
                    REQUIRE(static_cast<int>(*height) == heights[i]);
                }
                {
                    auto width = std::dynamic_pointer_cast<PSB::PSBNumber>(
                        (*layer)["width"]);
                    REQUIRE(static_cast<int>(*width) == widths[i]);
                }
                {
                    auto opacity = std::dynamic_pointer_cast<PSB::PSBNumber>(
                        (*layer)["opacity"]);
                    REQUIRE(static_cast<int>(*opacity) == 255);
                }
                {
                    auto name = std::dynamic_pointer_cast<PSB::PSBString>(
                        (*layer)["name"]);
                    REQUIRE(name->value == names[i]);
                }
                {
                    auto layer_id = std::dynamic_pointer_cast<PSB::PSBNumber>(
                        (*layer)["layer_id"]);
                    REQUIRE(static_cast<int>(*layer_id) == layer_ids[i]);
                }
                {
                    auto layer_type = std::dynamic_pointer_cast<PSB::PSBNumber>(
                        (*layer)["layer_type"]);
                    REQUIRE(static_cast<int>(*layer_type) == layer_types[i]);
                }
                {
                    auto left = std::dynamic_pointer_cast<PSB::PSBNumber>(
                        (*layer)["left"]);
                    REQUIRE(static_cast<int>(*left) == lefts[i]);
                }
                {
                    auto top = std::dynamic_pointer_cast<PSB::PSBNumber>(
                        (*layer)["top"]);
                    REQUIRE(static_cast<int>(*top) == tops[i]);
                }
                {
                    auto type = std::dynamic_pointer_cast<PSB::PSBNumber>(
                        (*layer)["type"]);
                    REQUIRE(static_cast<int>(*type) == 13);
                }
                {
                    auto visible = std::dynamic_pointer_cast<PSB::PSBNumber>(
                        (*layer)["visible"]);
                    REQUIRE(static_cast<int>(*visible) == visibles[i]);
                }
                {
                    auto same_image = std::dynamic_pointer_cast<PSB::PSBNumber>(
                        (*layer)["same_image"]);
                    if(!(same_image == nullptr && same_images[i] == 0)) {
                        REQUIRE(static_cast<int>(*same_image) ==
                                same_images[i]);
                    }
                }
            }
        }
    }

    SECTION("collect resources") {
        auto resMetadata = f.getTypeHandler()->collectResources(f, true);
        REQUIRE(!resMetadata.empty());
        for(auto &res : resMetadata) {
            auto imgMetadata = dynamic_cast<PSB::ImageMetadata *>(res.get());
            REQUIRE(imgMetadata != nullptr);
        }
    }
}

TEST_CASE("read psbfile e-mote3.0 psb") {
    constexpr int key = 742877301;
    PSB::PSBFile f;
    f.setSeed(key);
    REQUIRE(f.loadPSBFile(KRKR2_TEST_DATA_DIR
                          "/emote/e-mote3.0バニラパジャマa.psb"));
    REQUIRE(f.getType() == PSB::PSBType::Motion);
    auto objs = f.getObjects();
    REQUIRE(objs != nullptr);
}

TEST_CASE("texture index parsing preserves digit and overflow behavior",
          "[texture-index]") {
    const auto parse = [](const std::string &name) {
        PSB::ImageMetadata metadata;
        metadata.setPart(name);
        return metadata.getTextureIndex();
    };
    REQUIRE(parse("prefixtex") == 0);
    REQUIRE(parse("tex#000") == 0);
    REQUIRE(parse("tex000") == 0);
    REQUIRE(parse("tex#001") == 1);
    REQUIRE(parse("tex-no-digits-42-tail") == 42);
    REQUIRE(parse("tex12tex7") == 7);
    REQUIRE(parse("tex4294967295") == UINT32_MAX);
    REQUIRE_FALSE(parse("tex4294967296"));
    REQUIRE_FALSE(parse("tex999999999999999999999"));
    REQUIRE_FALSE(parse("tex-without-digits"));
    REQUIRE_FALSE(parse("other123"));
}

TEST_CASE("PSB v4 reads extra chunks alongside empty regular tables") {
    // Three empty name arrays, one extra resource as root, empty string
    // and chunk tables, then an extra chunk at relative offset one.
    std::vector<std::uint8_t> bytes(56);
    bytes[0] = 'P';
    bytes[1] = 'S';
    bytes[2] = 'B';
    bytes[4] = 4;
    bytes[8] = bytes[12] = 56;
    bytes[36] = 65;
    bytes[16] = 67;
    bytes[20] = bytes[24] = 70;
    bytes[28] = 73;
    bytes[32] = 86;
    bytes[44] = 76;
    bytes[48] = 80;
    bytes[52] = 84;
    bytes.insert(bytes.end(),
                 {
                     13, 0,  12, 13, 0,  12, 13, 0,  12, 0x22, 0, 13, 0, 12, 13,
                     0,  12, 13, 0,  12, 13, 1,  13, 1,  13,   1, 13, 1, 0,  42,
                 });
    PSB::PSBFile file;
    auto load = [&] {
        tTVPMemoryStream stream(bytes.data(),
                                static_cast<tjs_uint>(bytes.size()));
        return file.loadPSBStream(&stream);
    };
    REQUIRE(load());
    REQUIRE(file.extraResources.size() == 1);
    REQUIRE(file.extraResources.front()->data ==
            std::vector<std::uint8_t>{ 42 });

    SECTION("reject nonempty zero-width arrays") {
        bytes[68] = 1;
        REQUIRE_FALSE(load());
    }
    SECTION("reject out-of-range extra table") {
        bytes[44] = 87;
        REQUIRE_FALSE(load());
    }
    SECTION("reject unsupported versions") {
        bytes[4] = 5;
        REQUIRE_FALSE(load());
    }
}
