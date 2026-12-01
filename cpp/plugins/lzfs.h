#pragma once
// lzfs: 存储媒体 "lzfs://"，读取时透明识别 LZ4 frame 并解压。
//
// 参考 out/upstream/krkrsdl3/plugins/lzfs.cpp（krkrsdl3 c774f5e）。
// 上游一次性解出整个 frame 放进 tTVPMemoryStream，这里改成基于
// LZ4F_decompress 的流式解码流，避免大文件整段驻留内存。

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "tjsCommHead.h"

namespace Lzfs {

    // LZ4 frame magic : 0x184D2204 (little endian bytes 04 22 4D 18)
    constexpr std::size_t kFrameMagicSize = 4;

    // <signature> は kFrameMagicSize バイト以上あること。
    bool IsLz4Frame(const std::uint8_t *signature);

    // <source> の所有権を受け取り、LZ4 frame なら解压流で包んで返す。
    // LZ4 frame でなければ <source> をそのまま返す（所有権もそのまま移動）。
    tTJSBinaryStream *CreateStream(std::unique_ptr<tTJSBinaryStream> source);

    // LZ4 frame を読み出し時に伸長する読み取り専用ストリーム。
    class FrameStream : public tTJSBinaryStream {
    public:
        explicit FrameStream(std::unique_ptr<tTJSBinaryStream> source);

        ~FrameStream() override;

        tjs_uint64 Seek(tjs_int64 offset, tjs_int whence) override;

        tjs_uint Read(void *buffer, tjs_uint read_size) override;

        tjs_uint Write(const void *buffer, tjs_uint write_size) override;

        tjs_uint64 GetSize() override;

    private:
        // デコーダと入力元を frame 先頭に巻き戻す。
        void Reset();

        // 出力バッファが空なら次のチャンクを伸長する。解压できるデータが
        // 無くなったら false。
        bool Fill();

        // 現在位置から <size> バイト読み捨てる。
        void Discard(tjs_uint64 size);

        std::unique_ptr<tTJSBinaryStream> source_;
        void *context_ = nullptr;
        std::vector<tjs_uint8> input_;
        std::size_t inputPos_ = 0;
        std::size_t inputSize_ = 0;
        std::vector<tjs_uint8> output_;
        std::size_t outputPos_ = 0;
        std::size_t outputSize_ = 0;
        tjs_uint64 position_ = 0;
        bool frameDone_ = false;
        bool sizeKnown_ = false;
        tjs_uint64 size_ = 0;
    };

} // namespace Lzfs
