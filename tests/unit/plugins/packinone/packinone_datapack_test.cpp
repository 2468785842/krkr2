#include <catch2/catch_test_macros.hpp>

#include "packinone_datapack.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

using krkr::packinone::AttachDataPackToImage;
using krkr::packinone::DataPackOptions;
using krkr::packinone::DataPackValue;
using krkr::packinone::DecodeTjsDataPack;
using krkr::packinone::EncodeTjsDataPack;
using krkr::packinone::FindTjsDataPack;
using krkr::packinone::IVBytesFromString;
using krkr::packinone::MakeDataPackDigest;

namespace {
    using Bytes = std::vector<std::uint8_t>;

    DataPackValue MakeDictionary(
        std::vector<std::pair<std::u16string, DataPackValue>> entries) {
        return DataPackValue::MakeDictionary(std::move(entries));
    }

    DataPackValue SampleValue() {
        // Dictionary entries are kept in the sorted order the container writes.
        return MakeDictionary({
            { u"core",
              MakeDictionary({
                  { u"flag", DataPackValue::MakeVoid() },
                  { u"name", DataPackValue::MakeString(u"あ") },
                  { u"none", DataPackValue::MakeNullObject() },
                  { u"ratio", DataPackValue::MakeReal(1.5) },
                  { u"storeTime", DataPackValue::MakeInteger(1) },
              }) },
            { u"id", DataPackValue::MakeString(u"probe") },
            { u"list",
              DataPackValue::MakeArray({
                  DataPackValue::MakeInteger(-2),
                  DataPackValue::MakeOctet({ 0x01, 0x02, 0xff }),
                  DataPackValue::MakeArray({}),
                  DataPackValue::MakeDictionary({}),
              }) },
        });
    }

    bool Equal(const DataPackValue &left, const DataPackValue &right) {
        if(left.type != right.type)
            return false;
        switch(left.type) {
            case DataPackValue::Type::Void:
            case DataPackValue::Type::NullObject:
                return true;
            case DataPackValue::Type::String:
                return left.string == right.string;
            case DataPackValue::Type::Octet:
                return left.octet == right.octet;
            case DataPackValue::Type::Integer:
                return left.integer == right.integer;
            case DataPackValue::Type::Real:
                return left.real == right.real;
            case DataPackValue::Type::Array:
                if(left.array.size() != right.array.size())
                    return false;
                for(std::size_t i = 0; i < left.array.size(); ++i)
                    if(!Equal(left.array[i], right.array[i]))
                        return false;
                return true;
            case DataPackValue::Type::Dictionary:
                if(left.dictionary.size() != right.dictionary.size())
                    return false;
                for(std::size_t i = 0; i < left.dictionary.size(); ++i) {
                    if(left.dictionary[i].first != right.dictionary[i].first ||
                       !Equal(left.dictionary[i].second,
                              right.dictionary[i].second))
                        return false;
                }
                return true;
        }
        return false;
    }

    Bytes MinimalJpeg() {
        // SOI, SOS with 6 payload bytes, one entropy byte, then EOI.
        return { 0xff, 0xd8, 0xff, 0xda, 0x00, 0x08, 0x01, 0x02,
                 0x03, 0x04, 0x05, 0x06, 0x01, 0xff, 0xd9 };
    }

    Bytes MinimalPng() {
        // PNG signature + an empty IEND chunk with its standard CRC.
        return { 0x89, 'P',  'N', 'G', '\r', '\n', 0x1a, 0x0a, 0x00, 0x00,
                 0x00, 0x00, 'I', 'E', 'N',  'D',  0xae, 0x42, 0x60, 0x82 };
    }

    Bytes SamplePack(std::size_t size) {
        Bytes pack = { 'T', 'J', 'S', '/', 'n', 's', '0', 0,
                       1,   2,   3,   4,   0,   0,   2,   0 };
        while(pack.size() < size) {
            const std::uint8_t next =
                static_cast<std::uint8_t>(pack.size() * 37 + 11);
            pack.push_back(next);
            if(next == 0xff)
                pack.push_back(0x00);
        }
        return pack;
    }
} // namespace

TEST_CASE("IV strings keep their UTF-16LE NUL terminator", "[packinone]") {
    REQUIRE(IVBytesFromString(u"kiri") ==
            Bytes{ 'k', 0, 'i', 0, 'r', 0, 'i', 0, 0, 0 });
    REQUIRE(IVBytesFromString(u"") == Bytes{ 0, 0 });
}

TEST_CASE("TJS/ns0 container round trips all value types", "[packinone]") {
    DataPackOptions options;
    options.seed = 7;
    options.iv = IVBytesFromString(u"kiri");

    const DataPackValue value = SampleValue();
    const Bytes pack = EncodeTjsDataPack(value, options);
    REQUIRE(pack.size() > 16);
    REQUIRE(std::memcmp(pack.data(), "TJS/ns0\0", 8) == 0);
    REQUIRE(pack[8] == 7);
    REQUIRE(pack[9] == 0);
    REQUIRE(pack[10] == 0);
    REQUIRE(pack[11] == 0);
    REQUIRE(pack[12] == 0);
    REQUIRE(pack[13] == 0);
    REQUIRE(pack[14] == 10);
    REQUIRE(pack[15] == 0);

    krkr::packinone::DataPackContainerInfo info;
    const DataPackValue decoded = DecodeTjsDataPack(pack, options, &info);
    REQUIRE(Equal(decoded, value));
    REQUIRE_FALSE(info.checkFailed);
    REQUIRE_FALSE(info.bigendian);
    REQUIRE(info.compress == 0);
    REQUIRE(info.cryptmode == 0);
    REQUIRE(info.seed == 7);
    REQUIRE(info.iv == options.iv);
}

TEST_CASE("TJS/4s0 containers round trip LZ4 and every ChaCha mode",
          "[packinone]") {
    std::u16string longText(10000, u'あ');
    const DataPackValue value = MakeDictionary(
        { { u"items",
            DataPackValue::MakeArray(
                { DataPackValue::MakeInteger(1),
                  DataPackValue::MakeOctet({ 0x00, 0xff, 0x10, 0x00 }) }) },
          { u"text", DataPackValue::MakeString(longText) } });
    DataPackOptions options;
    options.seed = 0x12345678u;
    options.compress = 1;
    options.iv = IVBytesFromString(u"【拯救失足少女汉化组】少女世界");
    for(unsigned mode = 1; mode <= 6; ++mode) {
        options.cryptmode = mode;
        const Bytes pack = EncodeTjsDataPack(value, options);
        REQUIRE(std::memcmp(pack.data(), "TJS/4s0\0", 8) == 0);
        REQUIRE(pack[4] == '4');
        REQUIRE(pack[12] == static_cast<std::uint8_t>(mode));
        const DataPackValue decoded = DecodeTjsDataPack(pack, options);
        INFO("cryptmode=" << mode);
        REQUIRE(Equal(decoded, value));
    }
}

TEST_CASE("big-endian containers round trip", "[packinone]") {
    DataPackOptions options;
    options.bigendian = true;
    options.seed = 0x11223344u;
    options.compress = 1;
    options.cryptmode = 2;
    options.iv = IVBytesFromString(u"title");
    const DataPackValue value = SampleValue();
    const Bytes pack = EncodeTjsDataPack(value, options);
    REQUIRE(std::memcmp(pack.data(), "TJS\\", 4) == 0);
    REQUIRE(pack[4] == '4');
    REQUIRE(pack[8] == 0x11);
    REQUIRE(pack[9] == 0x22);
    REQUIRE(pack[10] == 0x33);
    REQUIRE(pack[11] == 0x44);
    krkr::packinone::DataPackContainerInfo info;
    const DataPackValue decoded = DecodeTjsDataPack(pack, options, &info);
    REQUIRE(Equal(decoded, value));
    REQUIRE(info.bigendian);
    REQUIRE(info.seed == 0x11223344u);
}

TEST_CASE("a broken check word is rejected unless nocheck is set",
          "[packinone]") {
    DataPackOptions options;
    options.seed = 99;
    const DataPackValue value = SampleValue();
    Bytes pack = EncodeTjsDataPack(value, options);
    pack.back() ^= 0x01;
    REQUIRE_THROWS_AS(DecodeTjsDataPack(pack, options), std::runtime_error);

    DataPackOptions relaxed = options;
    relaxed.nocheck = true;
    krkr::packinone::DataPackContainerInfo info;
    const DataPackValue decoded = DecodeTjsDataPack(pack, relaxed, &info);
    REQUIRE(Equal(decoded, value));
    REQUIRE(info.checkFailed);
}

TEST_CASE("makeDataPackDigest matches the reference probe value",
          "[packinone]") {
    const DataPackValue data = MakeDictionary({
        { u"core",
          MakeDictionary({
              { u"name", DataPackValue::MakeString(u"あ") },
              { u"storeTime", DataPackValue::MakeInteger(1) },
          }) },
        { u"id", DataPackValue::MakeString(u"probe") },
        { u"list",
          DataPackValue::MakeArray({
              DataPackValue::MakeInteger(1),
              DataPackValue::MakeInteger(2),
              DataPackValue::MakeOctet({ 0x01, 0x02 }),
          }) },
    });
    REQUIRE(MakeDataPackDigest(data, DataPackValue::MakeString(u"probe"), 7,
                               0) == 882327524);
    REQUIRE(MakeDataPackDigest(data, DataPackValue::MakeString(u"probe"), 7,
                               2) == -1);
}

TEST_CASE("JPEG APP11 attachment stores and retrieves a large pack",
          "[packinone]") {
    const Bytes image = MinimalJpeg();
    const Bytes pack = SamplePack(20000);
    const Bytes attached = AttachDataPackToImage(image, pack, "save comment");
    REQUIRE(attached.size() > pack.size());
    REQUIRE(attached[0] == 0xff);
    REQUIRE(attached[1] == 0xd8);
    REQUIRE(attached[attached.size() - 2] == 0xff);
    REQUIRE(attached[attached.size() - 1] == 0xd9);

    std::size_t segments = 0;
    for(std::size_t i = 0; i + 1 < attached.size(); ++i)
        if(attached[i] == 0xff && attached[i + 1] == 0xeb)
            ++segments;
    REQUIRE(segments >= 2);

    Bytes extracted;
    REQUIRE(FindTjsDataPack(attached, extracted));
    REQUIRE(extracted == pack);

    // Rewriting an attached image replaces the old segment instead of
    // accumulating stale copies.
    const Bytes replacement = SamplePack(50);
    const Bytes rewritten = AttachDataPackToImage(attached, replacement, "");
    Bytes second;
    REQUIRE(FindTjsDataPack(rewritten, second));
    REQUIRE(second == replacement);
    std::size_t rewrittenSegments = 0;
    for(std::size_t i = 0; i + 1 < rewritten.size(); ++i)
        if(rewritten[i] == 0xff && rewritten[i + 1] == 0xeb)
            ++rewrittenSegments;
    REQUIRE(rewrittenSegments == 1);
}

TEST_CASE("PNG tjSs attachment stores and retrieves a pack", "[packinone]") {
    const Bytes image = MinimalPng();
    const Bytes pack = SamplePack(128);
    const Bytes attached = AttachDataPackToImage(image, pack, "png comment");
    REQUIRE(std::memcmp(attached.data(), image.data(), 8) == 0);
    REQUIRE(attached.size() > image.size());

    Bytes extracted;
    REQUIRE(FindTjsDataPack(attached, extracted));
    REQUIRE(extracted == pack);
}

TEST_CASE("FindTjsDataPack accepts a legacy trailing container",
          "[packinone]") {
    Bytes combined = { 'n', 'o', 't', ' ', 'a', 'n',
                       ' ', 'i', 'm', 'a', 'g', 'e' };
    const Bytes pack = SamplePack(32);
    combined.insert(combined.end(), pack.begin(), pack.end());
    Bytes found;
    REQUIRE(FindTjsDataPack(combined, found));
    REQUIRE(found == pack);
}
