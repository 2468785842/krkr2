// lzfs の LZ4 frame 伸長テスト。
// 圧縮データはテスト内で LZ4F_compressFrame を使って組み立てるので、
// バイナリのフィクスチャは持たない。

#include <catch2/catch_test_macros.hpp>

#include <lz4frame.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "lzfs.h"
#include "UtilStreams.h"

namespace {

    std::vector<tjs_uint8> CompressFrame(const std::string &payload) {
        std::vector<tjs_uint8> compressed(
            LZ4F_compressFrameBound(payload.size(), nullptr));
        const std::size_t written =
            LZ4F_compressFrame(compressed.data(), compressed.size(),
                               payload.data(), payload.size(), nullptr);
        REQUIRE(!LZ4F_isError(written));
        compressed.resize(written);
        return compressed;
    }

    std::string ReadAll(tTJSBinaryStream &stream) {
        std::string result;
        // 端数が出るサイズで読み、部分読みの経路も通す。
        tjs_uint8 buffer[7];
        for(;;) {
            const tjs_uint got = stream.Read(buffer, sizeof buffer);
            if(got == 0)
                break;
            result.append(reinterpret_cast<const char *>(buffer), got);
        }
        return result;
    }

    std::string MakePayload() {
        std::string payload;
        for(int i = 0; i < 4000; ++i) {
            payload += "KrKr2 lzfs roundtrip line ";
            payload += std::to_string(i);
            payload += "\n";
        }
        return payload;
    }

} // namespace

TEST_CASE("lzfs detects the lz4 frame magic", "[lzfs]") {
    const tjs_uint8 frameMagic[Lzfs::kFrameMagicSize] = { 0x04, 0x22, 0x4d,
                                                          0x18 };
    const tjs_uint8 plain[Lzfs::kFrameMagicSize] = { 'a', 'b', 'c', 'd' };
    REQUIRE(Lzfs::IsLz4Frame(frameMagic));
    REQUIRE_FALSE(Lzfs::IsLz4Frame(plain));
}

TEST_CASE("lzfs decompresses a compressed lz4 frame", "[lzfs]") {
    const std::string payload = MakePayload();
    const std::vector<tjs_uint8> compressed = CompressFrame(payload);

    std::unique_ptr<tTJSBinaryStream> source(new tTVPMemoryStream(
        compressed.data(), static_cast<tjs_uint>(compressed.size())));
    std::unique_ptr<tTJSBinaryStream> stream(
        Lzfs::CreateStream(std::move(source)));
    REQUIRE(stream);

    SECTION("size is the decompressed size") {
        REQUIRE(stream->GetSize() == payload.size());
    }

    SECTION("whole content round trips") {
        REQUIRE(ReadAll(*stream) == payload);
        // 末尾まで読んだ後は 0 バイト
        tjs_uint8 tail[16];
        REQUIRE(stream->Read(tail, sizeof tail) == 0);
    }

    SECTION("partial reads stop at the decompressed end") {
        std::string head(payload.size() / 2, '\0');
        REQUIRE(stream->Read(head.data(), static_cast<tjs_uint>(head.size())) ==
                head.size());
        REQUIRE(head == payload.substr(0, head.size()));
    }

    SECTION("seek forward and backward inside the frame") {
        constexpr tjs_int64 offset = 1000;
        REQUIRE(stream->Seek(offset, TJS_BS_SEEK_SET) == offset);
        tjs_uint8 chunk[32];
        REQUIRE(stream->Read(chunk, sizeof chunk) == sizeof chunk);
        REQUIRE(
            std::string(reinterpret_cast<const char *>(chunk), sizeof chunk) ==
            payload.substr(offset, sizeof chunk));

        REQUIRE(stream->Seek(0, TJS_BS_SEEK_SET) == 0);
        REQUIRE(ReadAll(*stream) == payload);

        const tjs_int64 tailOffset = -16;
        REQUIRE(stream->Seek(tailOffset, TJS_BS_SEEK_END) ==
                static_cast<tjs_uint64>(payload.size() - 16));
        REQUIRE(ReadAll(*stream) == payload.substr(payload.size() - 16));

        // 末尾を越えるシークは末尾に丸められる
        REQUIRE(stream->Seek(static_cast<tjs_int64>(payload.size()) + 128,
                             TJS_BS_SEEK_SET) == payload.size());
        REQUIRE(stream->GetPosition() == payload.size());
    }

    SECTION("empty frame round trips") {
        const std::string empty;
        const std::vector<tjs_uint8> compressedEmpty = CompressFrame(empty);
        std::unique_ptr<tTJSBinaryStream> emptySource(new tTVPMemoryStream(
            compressedEmpty.data(),
            static_cast<tjs_uint>(compressedEmpty.size())));
        std::unique_ptr<tTJSBinaryStream> emptyStream(
            Lzfs::CreateStream(std::move(emptySource)));
        REQUIRE(emptyStream);
        REQUIRE(emptyStream->GetSize() == 0);
        REQUIRE(ReadAll(*emptyStream).empty());
    }
}

TEST_CASE("lzfs returns non lz4 input untouched", "[lzfs]") {
    const std::string plain = "this is not an lz4 frame, just plain text";
    auto *raw =
        new tTVPMemoryStream(plain.data(), static_cast<tjs_uint>(plain.size()));
    std::unique_ptr<tTJSBinaryStream> source(raw);
    std::unique_ptr<tTJSBinaryStream> stream(
        Lzfs::CreateStream(std::move(source)));

    // 元のストリームがそのまま返り、所有権も移っていること
    REQUIRE(stream.get() == raw);
    REQUIRE(stream->GetSize() == plain.size());
    REQUIRE(ReadAll(*stream) == plain);
}

TEST_CASE("lzfs tolerates input shorter than the magic", "[lzfs]") {
    const std::string truncated = "\x04\x22";
    auto *raw = new tTVPMemoryStream(truncated.data(),
                                     static_cast<tjs_uint>(truncated.size()));
    std::unique_ptr<tTJSBinaryStream> source(raw);
    std::unique_ptr<tTJSBinaryStream> stream(
        Lzfs::CreateStream(std::move(source)));
    REQUIRE(stream.get() == raw);
    REQUIRE(ReadAll(*stream) == truncated);
}

TEST_CASE("lzfs stops at a truncated frame", "[lzfs]") {
    const std::string payload = MakePayload();
    std::vector<tjs_uint8> compressed = CompressFrame(payload);
    // 途中で切っても、解けた分までは読めること（例外や無限ループにしない）。
    compressed.resize(compressed.size() / 2);

    std::unique_ptr<tTJSBinaryStream> source(new tTVPMemoryStream(
        compressed.data(), static_cast<tjs_uint>(compressed.size())));
    std::unique_ptr<tTJSBinaryStream> stream(
        Lzfs::CreateStream(std::move(source)));
    REQUIRE(stream);
    const std::string decoded = ReadAll(*stream);
    REQUIRE(decoded.size() < payload.size());
    REQUIRE(payload.compare(0, decoded.size(), decoded) == 0);
}
