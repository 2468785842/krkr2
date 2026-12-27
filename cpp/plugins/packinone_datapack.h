#pragma once
// TJS data pack ("TJS/ns0" and "TJS/4s0") codec shared by PackinOne's
// Scripts.saveDataPack/loadDataPack and its unit tests.  The declarations are
// independent of the TJS runtime so the container, transforms and thumbnail
// embedding can be verified without initializing the engine.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace krkr::packinone {

    struct DataPackValue {
        enum class Type : std::uint8_t {
            Void = 0x00,
            NullObject = 0x01,
            String = 0x02,
            Octet = 0x03,
            Integer = 0x04,
            Real = 0x05,
            Array = 0x81,
            Dictionary = 0xC1,
        };

        Type type = Type::Void;
        std::u16string string;
        std::vector<std::uint8_t> octet;
        std::int64_t integer = 0;
        double real = 0.0;
        std::vector<DataPackValue> array;
        std::vector<std::pair<std::u16string, DataPackValue>> dictionary;

        static DataPackValue MakeVoid() { return {}; }
        static DataPackValue MakeNullObject() {
            DataPackValue value;
            value.type = Type::NullObject;
            return value;
        }
        static DataPackValue MakeString(std::u16string text) {
            DataPackValue value;
            value.type = Type::String;
            value.string = std::move(text);
            return value;
        }
        static DataPackValue MakeOctet(std::vector<std::uint8_t> bytes) {
            DataPackValue value;
            value.type = Type::Octet;
            value.octet = std::move(bytes);
            return value;
        }
        static DataPackValue MakeInteger(std::int64_t number) {
            DataPackValue value;
            value.type = Type::Integer;
            value.integer = number;
            return value;
        }
        static DataPackValue MakeReal(double number) {
            DataPackValue value;
            value.type = Type::Real;
            value.real = number;
            return value;
        }
        static DataPackValue MakeArray(std::vector<DataPackValue> items) {
            DataPackValue value;
            value.type = Type::Array;
            value.array = std::move(items);
            return value;
        }
        static DataPackValue MakeDictionary(
            std::vector<std::pair<std::u16string, DataPackValue>> items) {
            DataPackValue value;
            value.type = Type::Dictionary;
            value.dictionary = std::move(items);
            return value;
        }
    };

    struct DataPackOptions {
        std::uint32_t seed = 0;
        int compress = 0; // 0: stored ("ns0"), 1: raw-block LZ4 ("4s0")
        unsigned cryptmode = 0; // 0: none, 1..6: ChaCha variants
        std::vector<std::uint8_t> iv;
        std::vector<std::uint8_t> outeriv;
        bool bigendian = false;
        std::string comment; // UTF-8 text stored in JPEG COM / PNG iTXt
        bool nocheck = false; // accept a mismatched ns0 check word
    };

    struct DataPackContainerInfo {
        bool bigendian = false;
        int compress = 0;
        unsigned cryptmode = 0;
        std::uint32_t seed = 0;
        std::vector<std::uint8_t> iv;
        bool checkFailed = false;
    };

    // A string IV is stored as UTF-16LE including its NUL terminator.
    std::vector<std::uint8_t> IVBytesFromString(const std::u16string &text);

    // Extracts a TJS container from a raw pack, a thumbnail image carrying the
    // pack (JPEG APP11 after the first scan / PNG tjSs chunk), or a legacy
    // layout with the container following the image bytes.
    bool FindTjsDataPack(const std::vector<std::uint8_t> &bytes,
                         std::vector<std::uint8_t> &pack);

    // Decodes a TJS/ns0 or TJS/4s0 container.  Throws std::runtime_error with
    // a diagnostic when the stream is malformed or the check word mismatches
    // without options.nocheck.
    DataPackValue DecodeTjsDataPack(const std::vector<std::uint8_t> &pack,
                                    const DataPackOptions &options,
                                    DataPackContainerInfo *info = nullptr);

    // Encodes a TJS/ns0 or TJS/4s0 container (header, IV and transformed body).
    std::vector<std::uint8_t> EncodeTjsDataPack(const DataPackValue &value,
                                                const DataPackOptions &options);

    // Scripts.makeDataPackDigest(subject, seed, key[, algorithm]).
    // algorithm 0 is XXH32 over the big-endian ns0 digest stream; algorithm 1
    // is the 64-bit keyed BLAKE2s digest.
    std::int64_t MakeDataPackDigest(const DataPackValue &subject,
                                    const DataPackValue &key,
                                    std::uint32_t seed, int algorithm);

    // Embeds the container into a thumbnail image (JPEG APP11 after the scan,
    // PNG tjSs chunk before IEND) or extracts it again.
    std::vector<std::uint8_t>
    AttachDataPackToImage(const std::vector<std::uint8_t> &image,
                          const std::vector<std::uint8_t> &pack,
                          const std::string &commentUtf8);

} // namespace krkr::packinone
