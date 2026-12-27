// TJS data pack ("TJS/ns0" / "TJS/4s0") codec.
//
// Behavior follows the reference PackinOne/tjsDataPack container:
//   header : "TJS/" or "TJS\\" (big endian) + "ns0\0" or "4s0\0",
//            u32 seed, u16 cryptmode, u16 ivlen, iv bytes
//   body   : seeded value stream (tags with check bytes and a trailing check
//            word), optionally raw-block LZ4 framed ("4s0") and ChaCha
//            encrypted (keyed BLAKE2s-256 key, XXH32 nonce).
//   images : JPEG APP11 segments after the first scan or one PNG tjSs chunk
//            carry the container; a comment may live in JPEG COM / PNG iTXt.

#include "packinone_datapack.h"

#include <lz4.h>
#include <xxhash.h>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace krkr::packinone {
    namespace {
        using Bytes = std::vector<std::uint8_t>;
        using Words = std::array<std::uint32_t, 16>;
        using Hash = std::array<std::uint32_t, 8>;

        constexpr std::uint32_t kDefaultSeedLEValue = 0x00534A54u;
        constexpr std::uint32_t kDefaultSeedBEValue = 0x544A5300u;
        constexpr std::size_t kHeaderSize = 16;
        constexpr int kLz4BlockSize = 4096;
        constexpr std::size_t kMaxValueDepth = 128;
        constexpr std::size_t kJpegBlockSize = 0x4000;

        [[noreturn]] void Fail(const char *message) {
            throw std::runtime_error(message);
        }

        std::uint16_t ReadLE16(const std::uint8_t *p) {
            return static_cast<std::uint16_t>(
                static_cast<unsigned>(p[0]) |
                (static_cast<unsigned>(p[1]) << 8));
        }

        void AppendLE16(Bytes &out, unsigned value) {
            out.push_back(static_cast<std::uint8_t>(value));
            out.push_back(static_cast<std::uint8_t>(value >> 8));
        }

        void AppendBE16(Bytes &out, unsigned value) {
            if(value > 0xffff)
                Fail("value does not fit in 16 bits");
            out.push_back(static_cast<std::uint8_t>(value >> 8));
            out.push_back(static_cast<std::uint8_t>(value));
        }

        std::uint32_t ReadLE32(const std::uint8_t *p) {
            return static_cast<std::uint32_t>(p[0]) |
                (static_cast<std::uint32_t>(p[1]) << 8) |
                (static_cast<std::uint32_t>(p[2]) << 16) |
                (static_cast<std::uint32_t>(p[3]) << 24);
        }

        void WriteLE32(std::uint8_t *p, std::uint32_t value) {
            for(unsigned i = 0; i < 4; ++i)
                p[i] = static_cast<std::uint8_t>(value >> (8 * i));
        }

        void AppendU16(Bytes &out, std::uint16_t value, bool bigEndian) {
            if(bigEndian) {
                out.push_back(static_cast<std::uint8_t>(value >> 8));
                out.push_back(static_cast<std::uint8_t>(value));
            } else {
                out.push_back(static_cast<std::uint8_t>(value));
                out.push_back(static_cast<std::uint8_t>(value >> 8));
            }
        }

        void AppendU32(Bytes &out, std::uint32_t value, bool bigEndian) {
            if(bigEndian) {
                out.push_back(static_cast<std::uint8_t>(value >> 24));
                out.push_back(static_cast<std::uint8_t>(value >> 16));
                out.push_back(static_cast<std::uint8_t>(value >> 8));
                out.push_back(static_cast<std::uint8_t>(value));
            } else {
                out.push_back(static_cast<std::uint8_t>(value));
                out.push_back(static_cast<std::uint8_t>(value >> 8));
                out.push_back(static_cast<std::uint8_t>(value >> 16));
                out.push_back(static_cast<std::uint8_t>(value >> 24));
            }
        }

        void AppendU64(Bytes &out, std::uint64_t value, bool bigEndian) {
            if(bigEndian) {
                for(int i = 7; i >= 0; --i)
                    out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
            } else {
                for(int i = 0; i < 8; ++i)
                    out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
            }
        }

        // ------------------------------------------------------------ BLAKE2s
        constexpr Hash BlakeIV = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372,
                                   0xa54ff53a, 0x510e527f, 0x9b05688c,
                                   0x1f83d9ab, 0x5be0cd19 };

        constexpr std::uint8_t BlakeOrder[10][16] = {
            { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 },
            { 14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3 },
            { 11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4 },
            { 7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8 },
            { 9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13 },
            { 2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9 },
            { 12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11 },
            { 13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10 },
            { 6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5 },
            { 10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0 },
        };

        inline std::uint32_t RotateLeft(std::uint32_t word, unsigned bits) {
            return (word << bits) | (word >> (32 - bits));
        }

        void BlakeBlock(Hash &hash, const std::uint8_t *block,
                        std::uint64_t counter, bool last) {
            Words message;
            Words working;
            for(unsigned i = 0; i < 16; ++i)
                message[i] = ReadLE32(block + 4 * i);
            for(unsigned i = 0; i < 8; ++i) {
                working[i] = hash[i];
                working[i + 8] = BlakeIV[i];
            }
            working[12] ^= static_cast<std::uint32_t>(counter);
            working[13] ^= static_cast<std::uint32_t>(counter >> 32);
            if(last)
                working[14] = ~working[14];
            const auto mix = [&](int a, int b, int c, int d, int x, int y) {
                working[a] += working[b] + message[x];
                working[d] = RotateLeft(working[d] ^ working[a], 16);
                working[c] += working[d];
                working[b] = RotateLeft(working[b] ^ working[c], 20);
                working[a] += working[b] + message[y];
                working[d] = RotateLeft(working[d] ^ working[a], 24);
                working[c] += working[d];
                working[b] = RotateLeft(working[b] ^ working[c], 25);
            };
            for(const auto &order : BlakeOrder) {
                mix(0, 4, 8, 12, order[0], order[1]);
                mix(1, 5, 9, 13, order[2], order[3]);
                mix(2, 6, 10, 14, order[4], order[5]);
                mix(3, 7, 11, 15, order[6], order[7]);
                mix(0, 5, 10, 15, order[8], order[9]);
                mix(1, 6, 11, 12, order[10], order[11]);
                mix(2, 7, 8, 13, order[12], order[13]);
                mix(3, 4, 9, 14, order[14], order[15]);
            }
            for(unsigned i = 0; i < 8; ++i)
                hash[i] ^= working[i] ^ working[i + 8];
        }

        std::array<std::uint8_t, 32> Blake2s(const std::uint8_t *bytes,
                                             std::size_t size,
                                             const std::uint8_t *key,
                                             std::size_t keySize,
                                             std::size_t digestSize) {
            if(keySize > 32 || !digestSize || digestSize > 32)
                Fail("invalid BLAKE2s parameters");
            Hash hash = BlakeIV;
            hash[0] ^= 0x01010000u |
                (static_cast<std::uint32_t>(keySize) << 8) |
                static_cast<std::uint32_t>(digestSize);
            std::uint64_t count = 0;
            if(keySize) {
                std::uint8_t pad[64] = {};
                std::memcpy(pad, key, keySize);
                count = sizeof(pad);
                BlakeBlock(hash, pad, count, size == 0);
            }
            if(size || !keySize) {
                while(size > 64) {
                    count += 64;
                    BlakeBlock(hash, bytes, count, false);
                    bytes += 64;
                    size -= 64;
                }
                std::uint8_t tail[64] = {};
                if(size)
                    std::memcpy(tail, bytes, size);
                BlakeBlock(hash, tail, count + size, true);
            }
            std::array<std::uint8_t, 32> result{};
            for(std::size_t i = 0; i < digestSize; ++i)
                result[i] =
                    static_cast<std::uint8_t>(hash[i / 4] >> (8 * (i % 4)));
            return result;
        }

        // ------------------------------------------------------------ ChaCha
        Words ChaChaBlock(const Words &input, unsigned rounds) {
            Words working = input;
            const auto quarter = [&](int a, int b, int c, int d) {
                working[a] += working[b];
                working[d] = RotateLeft(working[d] ^ working[a], 16);
                working[c] += working[d];
                working[b] = RotateLeft(working[b] ^ working[c], 12);
                working[a] += working[b];
                working[d] = RotateLeft(working[d] ^ working[a], 8);
                working[c] += working[d];
                working[b] = RotateLeft(working[b] ^ working[c], 7);
            };
            for(unsigned i = 0; i < rounds; i += 2) {
                quarter(0, 4, 8, 12);
                quarter(1, 5, 9, 13);
                quarter(2, 6, 10, 14);
                quarter(3, 7, 11, 15);
                quarter(0, 5, 10, 15);
                quarter(1, 6, 11, 12);
                quarter(2, 7, 8, 13);
                quarter(3, 4, 9, 14);
            }
            for(unsigned i = 0; i < 16; ++i)
                working[i] += input[i];
            return working;
        }

        void CryptBody(Bytes &body, std::uint32_t seed, unsigned mode,
                       const Bytes &iv, const Bytes &outeriv) {
            if(mode == 0)
                return;
            if(mode > 6)
                Fail("unsupported data pack crypt mode");
            static constexpr unsigned rounds[] = { 0, 8, 12, 20, 8, 12, 20 };
            static constexpr unsigned groups[] = { 0, 16, 8, 4, 1, 1, 1 };
            const Bytes &salt = outeriv.empty() ? iv : outeriv;
            std::uint8_t seedBytes[4];
            WriteLE32(seedBytes, seed);
            const auto key = Blake2s(salt.data(), salt.size(), seedBytes,
                                     sizeof(seedBytes), 32);
            Words state = { 0x61707865, 0x3320646e, 0x79622d32, 0x6b206574 };
            for(unsigned i = 0; i < 8; ++i)
                state[4 + i] = ReadLE32(key.data() + i * 4);
            state[14] = XXH32(salt.empty() ? seedBytes : salt.data(),
                              salt.size(), seed);
            state[15] = seed;
            std::uint32_t fallback = state[14] ^ seed;
            if(!fallback)
                fallback = seed ? seed : 0xffffffffu;
            std::size_t position = 0;
            while(position < body.size()) {
                Words block = ChaChaBlock(state, rounds[mode]);
                if(++state[12] == 0)
                    ++state[13];
                for(unsigned group = 0;
                    group < groups[mode] && position < body.size(); ++group) {
                    for(auto &word : block) {
                        if(group) {
                            word ^= word << 13;
                            word ^= word >> 17;
                            word ^= word << 5;
                            if(!word)
                                word = fallback;
                        }
                        for(unsigned shift = 0;
                            shift < 32 && position < body.size();
                            shift += 8, ++position)
                            body[position] ^=
                                static_cast<std::uint8_t>(word >> shift);
                    }
                }
            }
        }

        // ------------------------------------------------------------ LZ4
        // frame
        Bytes Lz4Frame(const Bytes &body) {
            Bytes out;
            out.reserve(body.size() + body.size() / 255 + 16);
            std::array<char, LZ4_COMPRESSBOUND(kLz4BlockSize)> block{};
            for(std::size_t offset = 0; offset < body.size();) {
                const int chunk = static_cast<int>(
                    std::min<std::size_t>(kLz4BlockSize, body.size() - offset));
                const int written = LZ4_compress_default(
                    reinterpret_cast<const char *>(body.data() + offset),
                    block.data(), chunk, static_cast<int>(block.size()));
                if(written <= 0)
                    Fail("data pack compression failed");
                AppendLE16(out, static_cast<unsigned>(written));
                out.insert(out.end(), block.begin(), block.begin() + written);
                offset += static_cast<std::size_t>(chunk);
            }
            return out;
        }

        Bytes Lz4Deframe(const Bytes &framed) {
            Bytes out;
            std::size_t position = 0;
            while(position < framed.size()) {
                if(framed.size() - position < 2)
                    Fail("data pack LZ4 frame length is truncated");
                const unsigned length = ReadLE16(framed.data() + position);
                position += 2;
                if(!length) {
                    if(position == framed.size())
                        break;
                    Fail("data pack has an empty LZ4 frame");
                }
                if(length > framed.size() - position)
                    Fail("data pack LZ4 frame is truncated");
                const std::size_t offset = out.size();
                if(offset > std::numeric_limits<std::size_t>::max() -
                       static_cast<std::size_t>(kLz4BlockSize))
                    Fail("data pack is too large");
                out.resize(offset + static_cast<std::size_t>(kLz4BlockSize));
                const std::size_t history =
                    std::min<std::size_t>(offset, 65536);
                char *destination =
                    reinterpret_cast<char *>(out.data() + offset);
                const int written = LZ4_decompress_safe_usingDict(
                    reinterpret_cast<const char *>(framed.data() + position),
                    destination, static_cast<int>(length), kLz4BlockSize,
                    reinterpret_cast<const char *>(out.data() + offset -
                                                   history),
                    static_cast<int>(history));
                if(written <= 0)
                    Fail("data pack LZ4 frame is invalid");
                out.resize(offset + static_cast<std::size_t>(written));
                position += length;
            }
            return out;
        }

        // ------------------------------------------------------------ tag
        // check
        class TagChecker {
            std::array<std::uint8_t, 4> state{};

            void Advance() {
                const std::uint8_t a =
                    static_cast<std::uint8_t>(state[0] ^ (state[0] << 1));
                const std::uint8_t c = state[2];
                const std::uint8_t next =
                    static_cast<std::uint8_t>(a ^ (a >> 5) ^ c ^ (c >> 3));
                state = { state[1], c, next, state[3] };
            }

        public:
            explicit TagChecker(std::uint32_t seed) {
                for(unsigned i = 0; i < state.size(); ++i)
                    state[i] = static_cast<std::uint8_t>(seed >> (8 * i));
                state[0] ^= state[3];
            }

            std::uint8_t Check(std::uint8_t tag) {
                if(tag != 0)
                    Advance();
                return state[2];
            }

            std::uint32_t Finish() {
                for(unsigned i = 0; i < 3; ++i)
                    Advance();
                return static_cast<std::uint32_t>(state[2]) |
                    (static_cast<std::uint32_t>(state[1]) << 8) |
                    (static_cast<std::uint32_t>(state[0]) << 16);
            }
        };

        // ------------------------------------------------------------ writing
        class ValueWriter {
            Bytes &out;
            bool bigEndian;
            bool digestOnly;
            TagChecker checker;

            void WriteTag(DataPackValue::Type type) {
                const auto tag = static_cast<std::uint8_t>(type);
                out.push_back(tag);
                out.push_back(digestOnly ? 0 : checker.Check(tag));
            }

            void WriteString(const std::u16string &text) {
                if(text.size() > std::numeric_limits<std::uint32_t>::max())
                    Fail("data pack string is too long");
                AppendU32(out, static_cast<std::uint32_t>(text.size()),
                          bigEndian);
                for(char16_t unit : text) {
                    out.push_back(static_cast<std::uint8_t>(unit));
                    out.push_back(static_cast<std::uint8_t>(unit >> 8));
                }
            }

            void WriteValue(const DataPackValue &value, std::size_t depth) {
                if(depth > kMaxValueDepth)
                    Fail("data pack is nested too deeply");
                switch(value.type) {
                    case DataPackValue::Type::Void:
                        WriteTag(value.type);
                        break;
                    case DataPackValue::Type::NullObject:
                        WriteTag(value.type);
                        break;
                    case DataPackValue::Type::String:
                        WriteTag(value.type);
                        WriteString(value.string);
                        break;
                    case DataPackValue::Type::Octet: {
                        WriteTag(value.type);
                        if(value.octet.size() >
                           std::numeric_limits<std::uint32_t>::max())
                            Fail("data pack octet is too large");
                        AppendU32(
                            out, static_cast<std::uint32_t>(value.octet.size()),
                            bigEndian);
                        out.insert(out.end(), value.octet.begin(),
                                   value.octet.end());
                        break;
                    }
                    case DataPackValue::Type::Integer:
                        WriteTag(value.type);
                        AppendU64(out,
                                  static_cast<std::uint64_t>(
                                      static_cast<std::int64_t>(value.integer)),
                                  bigEndian);
                        break;
                    case DataPackValue::Type::Real: {
                        WriteTag(value.type);
                        std::uint64_t bits = 0;
                        std::memcpy(&bits, &value.real, sizeof(bits));
                        AppendU64(out, bits, bigEndian);
                        break;
                    }
                    case DataPackValue::Type::Array: {
                        WriteTag(value.type);
                        if(value.array.size() >
                           std::numeric_limits<std::uint32_t>::max())
                            Fail("data pack array is too large");
                        AppendU32(
                            out, static_cast<std::uint32_t>(value.array.size()),
                            bigEndian);
                        for(const auto &item : value.array)
                            WriteValue(item, depth + 1);
                        break;
                    }
                    case DataPackValue::Type::Dictionary: {
                        WriteTag(value.type);
                        if(value.dictionary.size() >
                           std::numeric_limits<std::uint32_t>::max())
                            Fail("data pack dictionary is too large");
                        std::vector<std::size_t> order(value.dictionary.size());
                        for(std::size_t i = 0; i < order.size(); ++i)
                            order[i] = i;
                        std::sort(order.begin(), order.end(),
                                  [&](std::size_t left, std::size_t right) {
                                      return value.dictionary[left].first <
                                          value.dictionary[right].first;
                                  });
                        AppendU32(
                            out,
                            static_cast<std::uint32_t>(value.dictionary.size()),
                            bigEndian);
                        for(std::size_t index : order) {
                            const auto &entry = value.dictionary[index];
                            WriteString(entry.first);
                            WriteValue(entry.second, depth + 1);
                        }
                        break;
                    }
                }
            }

        public:
            ValueWriter(Bytes &destination, bool useBigEndian, bool digest,
                        std::uint32_t seed = 0) :
                out(destination), bigEndian(useBigEndian), digestOnly(digest),
                checker(seed) {}

            void Write(const DataPackValue &value) { WriteValue(value, 0); }

            std::uint32_t Finish() { return checker.Finish(); }
        };

        // ------------------------------------------------------------ reading
        class ValueReader {
            const Bytes &bytes;
            std::size_t position = 0;
            bool bigEndian;
            TagChecker checker;

            std::uint8_t ReadByte() {
                if(position >= bytes.size())
                    Fail("data pack is truncated");
                return bytes[position++];
            }

            std::uint16_t ReadU16(bool useBigEndian) {
                if(bytes.size() - position < 2)
                    Fail("data pack is truncated");
                const std::uint16_t value = useBigEndian
                    ? static_cast<std::uint16_t>(
                          (static_cast<unsigned>(bytes[position]) << 8) |
                          bytes[position + 1])
                    : ReadLE16(bytes.data() + position);
                position += 2;
                return value;
            }

            std::uint32_t ReadU32(bool useBigEndian) {
                if(bytes.size() - position < 4)
                    Fail("data pack is truncated");
                const auto *p = bytes.data() + position;
                std::uint32_t value;
                if(useBigEndian) {
                    value = (static_cast<std::uint32_t>(p[0]) << 24) |
                        (static_cast<std::uint32_t>(p[1]) << 16) |
                        (static_cast<std::uint32_t>(p[2]) << 8) | p[3];
                } else {
                    value = ReadLE32(p);
                }
                position += 4;
                return value;
            }

            std::uint64_t ReadU64(bool useBigEndian) {
                if(bytes.size() - position < 8)
                    Fail("data pack is truncated");
                const auto *p = bytes.data() + position;
                std::uint64_t value = 0;
                if(useBigEndian) {
                    for(unsigned i = 0; i < 8; ++i)
                        value = (value << 8) | p[i];
                } else {
                    for(unsigned i = 0; i < 8; ++i)
                        value |= static_cast<std::uint64_t>(p[i]) << (8 * i);
                }
                position += 8;
                return value;
            }

            std::u16string ReadString() {
                const std::uint32_t length = ReadU32(bigEndian);
                if(length > (bytes.size() - position) / 2)
                    Fail("data pack string exceeds input");
                std::u16string text;
                text.resize(length);
                for(std::uint32_t i = 0; i < length; ++i) {
                    const auto *p = bytes.data() + position;
                    text[i] = static_cast<char16_t>(
                        static_cast<unsigned>(p[0]) |
                        (static_cast<unsigned>(p[1]) << 8));
                    position += 2;
                }
                return text;
            }

            DataPackValue ReadValue(std::size_t depth) {
                if(depth > kMaxValueDepth)
                    Fail("data pack is nested too deeply");
                const std::uint8_t tag = ReadByte();
                const std::uint8_t expected = checker.Check(tag);
                const std::uint8_t actual = ReadByte();
                if(actual != expected)
                    checkFailed = true;
                DataPackValue value;
                value.type = static_cast<DataPackValue::Type>(tag);
                switch(tag) {
                    case 0x00:
                        value.type = DataPackValue::Type::Void;
                        return value;
                    case 0x01:
                        value.type = DataPackValue::Type::NullObject;
                        return value;
                    case 0x02:
                        value.type = DataPackValue::Type::String;
                        value.string = ReadString();
                        return value;
                    case 0x03: {
                        value.type = DataPackValue::Type::Octet;
                        const std::uint32_t length = ReadU32(bigEndian);
                        if(length > bytes.size() - position)
                            Fail("data pack octet exceeds input");
                        value.octet.assign(bytes.begin() + position,
                                           bytes.begin() + position + length);
                        position += length;
                        return value;
                    }
                    case 0x04: {
                        value.type = DataPackValue::Type::Integer;
                        value.integer =
                            static_cast<std::int64_t>(ReadU64(bigEndian));
                        return value;
                    }
                    case 0x05: {
                        value.type = DataPackValue::Type::Real;
                        const std::uint64_t bits = ReadU64(bigEndian);
                        std::memcpy(&value.real, &bits, sizeof(value.real));
                        return value;
                    }
                    case 0x81: {
                        value.type = DataPackValue::Type::Array;
                        const std::uint32_t count = ReadU32(bigEndian);
                        if(count > (bytes.size() - position) / 2)
                            Fail("data pack array count exceeds input");
                        value.array.reserve(count);
                        for(std::uint32_t i = 0; i < count; ++i)
                            value.array.push_back(ReadValue(depth + 1));
                        return value;
                    }
                    case 0xC1: {
                        value.type = DataPackValue::Type::Dictionary;
                        const std::uint32_t count = ReadU32(bigEndian);
                        if(count > (bytes.size() - position) / 6)
                            Fail("data pack dictionary count exceeds input");
                        value.dictionary.reserve(count);
                        for(std::uint32_t i = 0; i < count; ++i) {
                            auto key = ReadString();
                            auto item = ReadValue(depth + 1);
                            value.dictionary.emplace_back(std::move(key),
                                                          std::move(item));
                        }
                        return value;
                    }
                    default:
                        Fail("data pack has an unsupported value type");
                }
            }

        public:
            bool checkFailed = false;

            ValueReader(const Bytes &source, bool useBigEndian,
                        std::uint32_t seed) :
                bytes(source), bigEndian(useBigEndian), checker(seed) {}

            DataPackValue Read() { return ReadValue(0); }

            std::uint32_t ReadFinalCheck() {
                // The reference stores the trailing check word little endian
                // even in big-endian containers.
                return ReadU32(false);
            }

            std::uint32_t FinishCheck() { return checker.Finish(); }

            bool AtEnd() const { return position == bytes.size(); }
        };

        // ------------------------------------------------------------
        // thumbnail images
        constexpr std::uint8_t kPngSignature[8] = { 0x89, 'P',  'N',  'G',
                                                    '\r', '\n', 0x1a, 0x0a };

        bool IsPng(const Bytes &image) {
            return image.size() >= sizeof(kPngSignature) &&
                std::memcmp(image.data(), kPngSignature,
                            sizeof(kPngSignature)) == 0;
        }

        bool IsJpeg(const Bytes &image) {
            return image.size() >= 2 && image[0] == 0xff && image[1] == 0xd8;
        }

        [[noreturn]] void InvalidImage() {
            Fail("invalid or unsupported data pack thumbnail");
        }

        std::uint32_t ReadBE32(const std::uint8_t *p) {
            return (static_cast<std::uint32_t>(p[0]) << 24) |
                (static_cast<std::uint32_t>(p[1]) << 16) |
                (static_cast<std::uint32_t>(p[2]) << 8) | p[3];
        }

        void AppendBE32(Bytes &out, std::uint32_t value) {
            AppendBE16(out, value >> 16);
            AppendBE16(out, value & 0xffff);
        }

        std::size_t ScanPng(const Bytes &image, Bytes *pack) {
            std::size_t offset = sizeof(kPngSignature);
            std::size_t prefix = 0;
            while(image.size() - offset >= 12) {
                const auto *chunk = image.data() + offset;
                const std::size_t size = ReadBE32(chunk);
                if(size > 0x7fffffff || size > image.size() - offset - 12)
                    InvalidImage();
                const auto *type = chunk + 4;
                const auto *data = chunk + 8;
                if(crc32(0, type, static_cast<uInt>(size + 4)) !=
                   ReadBE32(data + size))
                    InvalidImage();
                if(std::memcmp(type, "tjSs", 4) == 0) {
                    if(prefix || !size)
                        InvalidImage();
                    prefix = offset;
                    if(pack)
                        pack->assign(data, data + size);
                }
                if(std::memcmp(type, "IEND", 4) == 0) {
                    if(size != 0 || offset + 12 != image.size())
                        InvalidImage();
                    return prefix ? prefix : offset;
                }
                offset += size + 12;
            }
            InvalidImage();
        }

        void AppendPngChunk(Bytes &out, const char name[5], const Bytes &data) {
            if(data.size() > 0x7fffffff)
                InvalidImage();
            AppendBE32(out, static_cast<std::uint32_t>(data.size()));
            const std::size_t type = out.size();
            out.insert(out.end(), name, name + 4);
            out.insert(out.end(), data.begin(), data.end());
            AppendBE32(
                out,
                static_cast<std::uint32_t>(crc32(
                    0, out.data() + type, static_cast<uInt>(data.size() + 4))));
        }

        // Returns the position where a pack begins or, when no attachment is
        // present, the EOI marker. APP11 data is accepted only after the first
        // scan (matching the reference writer); COM and APP11 may follow it.
        std::size_t ScanJpeg(const Bytes &image, Bytes *pack) {
            if(image.size() < 4 || image[0] != 0xff || image[1] != 0xd8)
                InvalidImage();
            std::size_t offset = 2;
            std::size_t prefix = 0;
            bool seenScan = false;
            bool inScan = false;
            while(offset < image.size()) {
                if(inScan)
                    while(offset < image.size() && image[offset] != 0xff)
                        ++offset;
                const std::size_t marker = offset;
                while(offset < image.size() && image[offset] == 0xff)
                    ++offset;
                if(marker == offset || offset == image.size())
                    InvalidImage();
                const std::uint8_t code = image[offset++];
                if(inScan && (!code || (code >= 0xd0 && code <= 0xd7)))
                    continue;
                if(code == 0xd9) {
                    if(!seenScan || offset != image.size())
                        InvalidImage();
                    return prefix ? prefix : marker;
                }
                if(prefix && code != 0xeb && code != 0xfe)
                    InvalidImage();
                if(!code || (code >= 0xd0 && code <= 0xd8) ||
                   image.size() - offset < 2)
                    InvalidImage();
                const std::size_t size =
                    (static_cast<std::size_t>(image[offset]) << 8) |
                    image[offset + 1];
                if(size < 2 || size > image.size() - offset)
                    InvalidImage();
                if(code == 0xeb && seenScan) {
                    if(!prefix)
                        prefix = marker;
                    for(std::size_t i = offset + 2; i < offset + size; ++i) {
                        const std::uint8_t byte = image[i];
                        if(byte == 0xff &&
                           (++i == offset + size || image[i] != 0))
                            InvalidImage();
                        if(pack)
                            pack->push_back(byte);
                    }
                }
                inScan = code == 0xda;
                if(inScan)
                    seenScan = true;
                offset += size;
            }
            InvalidImage();
        }

        void AppendJpegData(Bytes &out, const Bytes &pack) {
            for(std::size_t offset = 0; offset < pack.size();) {
                const std::size_t end =
                    offset + std::min(kJpegBlockSize, pack.size() - offset);
                out.insert(out.end(), { 0xff, 0xeb });
                const std::size_t length = out.size();
                AppendBE16(out, 0);
                while(offset < end) {
                    const std::uint8_t byte = pack[offset++];
                    out.push_back(byte);
                    if(byte == 0xff)
                        out.push_back(0);
                }
                const std::size_t stuffed = out.size() - length;
                out[length] = static_cast<std::uint8_t>(stuffed >> 8);
                out[length + 1] = static_cast<std::uint8_t>(stuffed);
            }
        }

        bool HasPackSignature(const std::uint8_t *p, std::size_t size) {
            if(size < kHeaderSize)
                return false;
            if(p[0] != 'T' || p[1] != 'J' || p[2] != 'S' ||
               (p[3] != '/' && p[3] != '\\'))
                return false;
            if(p[4] != 'n' && p[4] != '4')
                return false;
            return p[5] == 's' && p[6] == '0' && p[7] == 0;
        }

        bool TryExtractPackFromImage(const Bytes &image, Bytes &pack) {
            try {
                Bytes found;
                if(IsPng(image))
                    ScanPng(image, &found);
                else if(IsJpeg(image))
                    ScanJpeg(image, &found);
                else
                    return false;
                if(found.empty() ||
                   !HasPackSignature(found.data(), found.size()))
                    return false;
                pack = std::move(found);
                return true;
            } catch(const std::exception &) {
                return false;
            }
        }
    } // namespace

    std::vector<std::uint8_t> IVBytesFromString(const std::u16string &text) {
        Bytes out((text.size() + 1) * 2, 0);
        for(std::size_t i = 0; i < text.size(); ++i) {
            out[2 * i] = static_cast<std::uint8_t>(text[i]);
            out[2 * i + 1] = static_cast<std::uint8_t>(text[i] >> 8);
        }
        return out;
    }

    bool FindTjsDataPack(const std::vector<std::uint8_t> &bytes,
                         std::vector<std::uint8_t> &pack) {
        if(HasPackSignature(bytes.data(), bytes.size())) {
            pack = bytes;
            return true;
        }
        if(IsPng(bytes) || IsJpeg(bytes)) {
            Bytes extracted;
            if(TryExtractPackFromImage(bytes, extracted)) {
                pack = std::move(extracted);
                return true;
            }
        }
        // Legacy files may carry the container without a thumbnail wrapper.
        for(std::size_t i = 0; i + kHeaderSize <= bytes.size(); ++i) {
            if(bytes[i] == 'T' &&
               HasPackSignature(bytes.data() + i, bytes.size() - i)) {
                pack.assign(bytes.begin() + i, bytes.end());
                return true;
            }
        }
        return false;
    }

    DataPackValue DecodeTjsDataPack(const std::vector<std::uint8_t> &pack,
                                    const DataPackOptions &options,
                                    DataPackContainerInfo *info) {
        if(pack.size() < kHeaderSize ||
           !HasPackSignature(pack.data(), pack.size()))
            Fail("not a TJS data pack");
        const bool bigEndian = pack[3] == '\\';
        const auto *header = pack.data();
        std::uint32_t seed;
        std::uint16_t cryptmode;
        std::uint16_t ivLength;
        if(bigEndian) {
            seed = ReadBE32(header + 8);
            cryptmode = static_cast<std::uint16_t>(
                (static_cast<unsigned>(header[12]) << 8) | header[13]);
            ivLength = static_cast<std::uint16_t>(
                (static_cast<unsigned>(header[14]) << 8) | header[15]);
        } else {
            seed = ReadLE32(header + 8);
            cryptmode = ReadLE16(header + 12);
            ivLength = ReadLE16(header + 14);
        }
        if(cryptmode > 6)
            Fail("data pack uses an unsupported crypt mode");
        if(kHeaderSize + static_cast<std::size_t>(ivLength) > pack.size())
            Fail("data pack IV is truncated");
        Bytes iv(pack.begin() + kHeaderSize,
                 pack.begin() + kHeaderSize + ivLength);
        Bytes body(pack.begin() + kHeaderSize + ivLength, pack.end());
        const bool compressed = header[4] == '4';
        if(cryptmode)
            CryptBody(body, seed, cryptmode, iv, options.outeriv);
        if(compressed)
            body = Lz4Deframe(body);
        ValueReader reader(body, bigEndian, seed);
        DataPackValue value = reader.Read();
        const std::uint32_t expected = reader.FinishCheck();
        if(reader.AtEnd())
            Fail("data pack is missing the trailing check");
        const std::uint32_t actual = reader.ReadFinalCheck();
        if(actual != expected)
            reader.checkFailed = true;
        if(!reader.AtEnd())
            Fail("data pack has trailing bytes");
        if(info) {
            info->bigendian = bigEndian;
            info->compress = compressed ? 1 : 0;
            info->cryptmode = cryptmode;
            info->seed = seed;
            info->iv = iv;
            info->checkFailed = reader.checkFailed;
        }
        if(reader.checkFailed && !options.nocheck)
            Fail("data pack checksum mismatch");
        return value;
    }

    std::vector<std::uint8_t>
    EncodeTjsDataPack(const DataPackValue &value,
                      const DataPackOptions &options) {
        if(options.compress != 0 && options.compress != 1)
            Fail("invalid data pack compression mode");
        if(options.cryptmode > 6)
            Fail("invalid data pack crypt mode");
        if(options.iv.size() > 0xffff)
            Fail("data pack IV is too long");
        const bool bigEndian = options.bigendian;
        std::uint32_t seed = options.seed;
        if(!seed)
            seed = bigEndian ? kDefaultSeedBEValue : kDefaultSeedLEValue;
        Bytes body;
        {
            ValueWriter writer(body, bigEndian, false, seed);
            writer.Write(value);
            AppendU32(body, writer.Finish(), false);
        }
        if(options.compress)
            body = Lz4Frame(body);
        if(options.cryptmode)
            CryptBody(body, seed, options.cryptmode, options.iv,
                      options.outeriv);
        Bytes out;
        out.reserve(kHeaderSize + options.iv.size() + body.size());
        out.push_back('T');
        out.push_back('J');
        out.push_back('S');
        out.push_back(bigEndian ? '\\' : '/');
        out.push_back(options.compress ? '4' : 'n');
        out.push_back('s');
        out.push_back('0');
        out.push_back(0);
        AppendU32(out, seed, bigEndian);
        AppendU16(out, static_cast<std::uint16_t>(options.cryptmode),
                  bigEndian);
        AppendU16(out, static_cast<std::uint16_t>(options.iv.size()),
                  bigEndian);
        out.insert(out.end(), options.iv.begin(), options.iv.end());
        out.insert(out.end(), body.begin(), body.end());
        return out;
    }

    std::int64_t MakeDataPackDigest(const DataPackValue &subject,
                                    const DataPackValue &key,
                                    std::uint32_t seed, int algorithm) {
        if(algorithm != 0 && algorithm != 1)
            return -1;
        // The digest stream is the big-endian value serialization with zero
        // check bytes, no trailing check, and both operands sharing the
        // estimator state.
        Bytes input;
        {
            ValueWriter writer(input, true, true);
            writer.Write(subject);
            writer.Write(key);
        }
        if(algorithm == 0)
            return static_cast<std::int64_t>(
                XXH32(input.data(), input.size(), seed));
        std::uint8_t seedBytes[4];
        WriteLE32(seedBytes, seed);
        const auto hash = Blake2s(input.data(), input.size(), seedBytes,
                                  sizeof(seedBytes), 8);
        std::uint64_t digest = 0;
        for(unsigned i = 0; i < 8; ++i)
            digest |= static_cast<std::uint64_t>(hash[i]) << (8 * i);
        return static_cast<std::int64_t>(digest);
    }

    std::vector<std::uint8_t>
    AttachDataPackToImage(const std::vector<std::uint8_t> &image,
                          const std::vector<std::uint8_t> &pack,
                          const std::string &commentUtf8) {
        if(pack.empty())
            InvalidImage();
        if(IsPng(image)) {
            const std::size_t prefix = ScanPng(image, nullptr);
            Bytes out(image.begin(), image.begin() + prefix);
            AppendPngChunk(out, "tjSs", pack);
            if(!commentUtf8.empty()) {
                Bytes text{ 'C', 'o', 'm', 'm', 'e', 'n', 't', 0, 0, 0, 0, 0 };
                text.insert(text.end(), commentUtf8.begin(), commentUtf8.end());
                text.push_back(0);
                AppendPngChunk(out, "iTXt", text);
            }
            AppendPngChunk(out, "IEND", {});
            return out;
        }
        if(IsJpeg(image)) {
            const std::size_t prefix = ScanJpeg(image, nullptr);
            Bytes out(image.begin(), image.begin() + prefix);
            AppendJpegData(out, pack);
            if(!commentUtf8.empty()) {
                out.insert(out.end(), { 0xff, 0xfe });
                AppendBE16(out, commentUtf8.size() + 3);
                out.insert(out.end(), commentUtf8.begin(), commentUtf8.end());
                out.push_back(0);
            }
            out.insert(out.end(), { 0xff, 0xd9 });
            return out;
        }
        InvalidImage();
    }

} // namespace krkr::packinone
