//
// Created by lidong on 25-6-21.
//

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "psbfile/PSBFile.h"
#include "psbfile/PSBMediaRegistry.h"
#include "StorageIntf.h"
#include "psbfile/resources/ImageMetadata.h"
#include "test_config.h"
#include "tjsArray.h"
#include "UtilStreams.h"

TEST_CASE("PSB alias registration keeps independent data and container order",
          "[psbfile]") {
    auto root = std::make_shared<PSB::PSBDictionary>();
    auto direct = std::make_shared<PSB::PSBResource>();
    auto nested = std::make_shared<PSB::PSBResource>();
    direct->data = { 11 };
    nested->data = { 22 };
    auto list = std::make_shared<PSB::PSBList>(3);
    list->push_back(std::make_shared<PSB::PSBString>("ignored"));
    list->push_back(nested);
    root->emplace("item", direct);
    root->emplace("group", list);
    // The nested item under unit.psb overrides the direct item registered
    // by the first container, independently of dictionary traversal order.
    const std::vector<ttstr> containers{ TJS_W("unit.psb/group/2"),
                                         TJS_W("unit.PSB"), TJS_W("unit.psb"),
                                         TJS_W("alias.psb") };
    auto child = std::make_shared<PSB::PSBDictionary>();
    child->emplace("item", nested);
    list->push_back(child);
    PSB::registerRootResources(containers, root);
    direct->data.front() = 33;
    nested->data.front() = 44;
    auto read = [](const ttstr &path) {
        std::unique_ptr<tTJSBinaryStream> stream(
            TVPCreateStream(path, TJS_BS_READ));
        REQUIRE(stream);
        REQUIRE(stream->GetSize() == 1);
        return stream->ReadI8LE();
    };
    CHECK(read(TJS_W("psb://unit.psb/item")) == 11);
    CHECK(read(TJS_W("psb://alias.psb/group/1")) == 22);
    CHECK(read(TJS_W("psb://unit.psb/group/2/item")) == 22);
    CHECK(read(TJS_W("psb://unit.psb/group/2/group/1")) == 22);
}

TEST_CASE("PSB preparation keeps the active alias until publication",
          "[psbfile]") {
    const ttstr name(TJS_W("pending.psb"));
    auto read = [] {
        std::unique_ptr<tTJSBinaryStream> stream(
            TVPCreateStream(TJS_W("psb://pending.psb/item"), TJS_BS_READ));
        REQUIRE(stream);
        return stream->ReadI8LE();
    };
    auto root = std::make_shared<PSB::PSBDictionary>();
    auto item = std::make_shared<PSB::PSBResource>();
    item->data = { 7 };
    root->emplace("item", item);
    PSB::registerRootResources(name, root);
    item->data.front() = 9;
    const auto entries = PSB::prepareRootResources(root);
    root.reset();
    CHECK(read() == 7);
    PSB::registerPreparedResources({ name }, entries);
    item->data.front() = 11;
    CHECK(read() == 9);
}

TEST_CASE("PSB conversion preserves nested TJS bindings and signed words",
          "[psbfile][tjs]") {
    auto words = std::make_shared<PSB::PSBArray>();
    words->value = { 0x7fffffffu, 0x80000000u, 0xffffffffu };
    auto dict = std::make_shared<PSB::PSBDictionary>();
    dict->emplace("数值", words);
    PSB::PSBList list(2);
    list.push_back(dict);
    list.push_back(dict);

    const auto bound = [](const tTJSVariant &value) {
        REQUIRE(value.Type() == tvtObject);
        auto *object = value.AsObjectNoAddRef();
        REQUIRE(object != nullptr);
        CHECK(value.AsObjectThisNoAddRef() == object);
        return object;
    };
    const auto element = [](iTJSDispatch2 *array, int index) {
        tTJSVariant value;
        REQUIRE(TJS_SUCCEEDED(array->PropGetByNum(0, index, &value, array)));
        return value;
    };
    const auto converted = list.toTJSVal();
    auto *outer = bound(converted);
    REQUIRE(TJSGetArrayElementCount(outer) == 2);
    const auto first = element(outer, 0);
    const auto second = element(outer, 1);
    REQUIRE(bound(first) != bound(second));
    const auto readWords = [&](const tTJSVariant &item) {
        auto *object = bound(item);
        tTJSVariant value;
        REQUIRE(TJS_SUCCEEDED(
            object->PropGet(0, TJS_W("数值"), nullptr, &value, object)));
        return value;
    };
    const auto left = readWords(first);
    const auto right = readWords(second);
    auto *array = bound(left);
    REQUIRE(array != bound(right));
    REQUIRE(TJSGetArrayElementCount(array) == 3);
    CHECK(element(array, 0).AsInteger() == 2147483647);
    CHECK(element(array, 1).AsInteger() == -2147483647 - 1);
    CHECK(element(array, 2).AsInteger() == -1);
    tTJSVariant added(42);
    tTJSVariant *args[] = { &added };
    REQUIRE(TJS_SUCCEEDED(
        array->FuncCall(0, TJS_W("add"), nullptr, nullptr, 1, args, array)));
    CHECK(TJSGetArrayElementCount(array) == 4);
    CHECK(TJSGetArrayElementCount(bound(right)) == 3);
}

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

TEST_CASE("PSB stream retains only referenced strings in index order") {
    // v2 dictionary with a single empty key whose value is a list.
    std::vector<std::uint8_t> bytes{ 'P', 'S', 'B', 0, 2 };
    bytes.resize(40);
    bytes[8] = bytes[12] = 40;
    bytes.insert(bytes.end(), { 13, 0, 12, 13, 1, 13, 0, 13, 1, 13, 0 });
    bytes[36] = static_cast<std::uint8_t>(bytes.size());
    bytes.insert(bytes.end(),
                 { 0x21, 13, 1, 13, 0, 13, 1, 13, 0, 0x20, 13, 6, 13, 0, 2, 4,
                   6, 8, 10 });
    const std::vector<std::uint8_t> refs{ 3, 0, 3, 2, 0, 4 };
    for(auto index : refs)
        bytes.insert(bytes.end(), { 0x15, index });
    const auto lastIndex = bytes.size() - 1;
    // Index 0 is empty, 1 is unused, and 3 and 4 share their string data.
    bytes[16] = static_cast<std::uint8_t>(bytes.size());
    bytes.insert(bytes.end(), { 13, 5, 13, 0, 1, 3, 5, 5 });
    bytes[20] = static_cast<std::uint8_t>(bytes.size());
    bytes.insert(bytes.end(), { 0, 'u', 0, 'b', 0, 'a', 0 });
    bytes[24] = bytes[28] = static_cast<std::uint8_t>(bytes.size());
    bytes.insert(bytes.end(), { 13, 0, 12 });
    bytes[32] = static_cast<std::uint8_t>(bytes.size());

    PSB::PSBFile file;
    auto load = [&] {
        tTVPMemoryStream stream(bytes.data(),
                                static_cast<tjs_uint>(bytes.size()));
        return file.loadPSBStream(&stream);
    };
    REQUIRE(load());
    const auto root = file.getObjects();
    REQUIRE(root);
    const auto list = std::dynamic_pointer_cast<PSB::PSBList>((*root)[""]);
    REQUIRE(list);
    CHECK(list->parent.lock() == root);
    REQUIRE(list->size() == refs.size());
    CHECK((*list)[0] != (*list)[2]);
    const std::vector<std::string> values{ "", "u", "b", "a", "a" };
    for(size_t i = 0; i < refs.size(); ++i) {
        const auto item = std::dynamic_pointer_cast<PSB::PSBString>(
            (*list)[static_cast<int>(i)]);
        REQUIRE(item);
        CHECK(item->index == refs[i]);
        CHECK(item->value == values[refs[i]]);
    }
    SECTION("out of range after valid references") { bytes[lastIndex] = 5; }
    SECTION("reference into an empty table") { bytes[16] = bytes[24]; }
    REQUIRE_FALSE(load());
    REQUIRE(file.getObjects() == root);
    const std::vector<unsigned> sorted{ 0, 2, 3, 4 };
    REQUIRE(file.strings.size() == sorted.size());
    for(size_t i = 0; i < sorted.size(); ++i) {
        CHECK(file.strings[i].index == sorted[i]);
        CHECK(file.strings[i].value == values[sorted[i]]);
    }
}

TEST_CASE(
    "PSB arrays decode little endian widths across a 256 entry boundary") {
    for(unsigned width = 1; width <= 4; ++width) {
        CAPTURE(width);
        std::vector<std::uint8_t> bytes{
            3, 1, static_cast<std::uint8_t>(12 + width)
        };
        std::vector<std::uint32_t> expected;
        for(unsigned i = 0; i < 259; ++i) {
            const auto word = 0xf0a15bc7u + i * 0x01030507u;
            expected.push_back(word & (UINT32_MAX >> (8 * (4 - width))));
            for(unsigned j = 0; j < width; ++j)
                bytes.push_back(static_cast<std::uint8_t>(word >> (8 * j)));
        }
        const auto end = static_cast<tjs_uint>(bytes.size());
        bytes.push_back(0x5a);
        tTVPMemoryStream stream(bytes.data(), end + 1);
        const PSB::PSBArray array(2, &stream);
        CHECK(array.entryLength == width);
        CHECK(array.value == expected);
        CHECK(stream.GetPosition() == end);
        tTVPMemoryStream truncated(bytes.data(), end - 1);
        REQUIRE_THROWS_AS(PSB::PSBArray(2, &truncated), std::runtime_error);
    }
    std::uint8_t invalid[]{ 1, 17, 0, 0, 0, 0, 0 };
    tTVPMemoryStream stream(invalid, sizeof(invalid));
    REQUIRE_THROWS_AS(PSB::PSBArray(1, &stream), std::runtime_error);
    REQUIRE_THROWS_AS(PSB::PSBArray(5, &stream), std::runtime_error);
}
