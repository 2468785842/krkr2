#include <algorithm>
#include <cstdint>
#include <limits>
#include <zlib.h>
#include <optional>

#include "TextStream.h"

#include <boost/locale/encoding.hpp>
#include <boost/locale/encoding_utf.hpp>
#include "TVPLog.h"

#include "MsgIntf.h"
#include "UtilStreams.h"
#include "tjsError.h"
#include "CharacterSet.h"
#include "BinaryStream.h"
#include "TextEncoding.h"

/*
 *  note: encryption of mode 0 or 1 ( simple crypt ) does never
 *  intend data pretection security.
 */
class tTVPTextReadStream : public iTJSTextReadStream {
    std::unique_ptr<tTJSBinaryStream> _stream{};
    std::u16string _buffer; // 全部文本，UTF-16
    size_t _pos = 0; // 当前读取位置

public:
    tTVPTextReadStream(const ttstr &name, const ttstr &mode) {
        _stream.reset(TVPCreateStream(name, TJS_BS_READ));
        size_t ofs = parseModeNumber(mode.c_str(), TJS_W('o'), 255, 0).value();
        const auto fileSize = _stream->GetSize();
        if(ofs > fileSize ||
           fileSize - ofs > std::numeric_limits<size_t>::max())
            TVPThrowExceptionMessage(TVPReadError);
        _stream->SetPosition(ofs);

        auto size = static_cast<size_t>(fileSize - ofs);
        if(size == 0)
            return;
        std::vector<std::uint8_t> raw(size);
        _stream->ReadBuffer(raw.data(), size);

        // ---------- 检查是否加密/压缩 ----------
        if(size >= 2 && raw[0] == 0xFE && raw[1] == 0xFE) {
            // The three-byte mode signature is followed by the UTF-16LE BOM,
            // matching this file's writer and Kirikiroid2's text stream format.
            constexpr size_t headerSize = 5;
            if(size < headerSize || raw[3] != 0xff || raw[4] != 0xfe)
                TVPThrowExceptionMessage(TVPUnsupportedCipherMode, name);
            std::uint8_t m = raw[2];
            if(m == 0 || m == 1) {
                if((size - headerSize) % 2 != 0)
                    TVPThrowExceptionMessage(TVPUnsupportedCipherMode, name);
                const size_t len = (size - headerSize) / 2;
                _buffer.resize(len);
                for(size_t i = 0; i < len; i++) {
                    // The payload starts at an odd offset; do not dereference
                    // an unaligned char16_t pointer or depend on host byte
                    // order.
                    const size_t offset = headerSize + i * 2;
                    char16_t ch = static_cast<char16_t>(
                        raw[offset] |
                        (static_cast<unsigned int>(raw[offset + 1]) << 8));
                    if(m == 0) {
                        if(ch >= 0x20)
                            ch ^= (((ch & 0xfe) << 8) ^ 1);
                    } else if(m == 1) {
                        ch =
                            ((ch & 0xaaaaaaaa) >> 1) | ((ch & 0x55555555) << 1);
                    }
                    _buffer[i] = ch;
                }
                return;
            }
            if(m == 2) {
                // 压缩流
                if(size < 3 + 2 + 16)
                    TVPThrowExceptionMessage(TVPUnsupportedCipherMode, name);

                // 读压缩大小和解压大小
                std::uint8_t *ptr = raw.data() + 5;
                std::uint64_t compressed =
                    *reinterpret_cast<std::uint64_t *>(ptr);
                ptr += 8;
                std::uint64_t uncompressed =
                    *reinterpret_cast<std::uint64_t *>(ptr);
                ptr += 8;

                std::vector<std::uint8_t> compBuf(compressed);
                memcpy(compBuf.data(), ptr, compressed);

                std::vector<std::uint8_t> uncompBuf(uncompressed);
                auto destLen = static_cast<unsigned long>(uncompressed);
                int ret = uncompress(uncompBuf.data(), &destLen, compBuf.data(),
                                     static_cast<unsigned long>(compressed));
                if(ret != Z_OK || destLen != uncompressed)
                    TVPThrowExceptionMessage(TVPUnsupportedCipherMode, name);

                // 解压得到 UTF-16 数据
                _buffer.assign(reinterpret_cast<char16_t *>(uncompBuf.data()),
                               reinterpret_cast<char16_t *>(uncompBuf.data() +
                                                            uncompressed));
                return;
            }
            TVPThrowExceptionMessage(TVPUnsupportedCipherMode, name);
        }
        const TVPTextEncodingResult detected =
            TVPDetectTextEncoding(raw.data(), size);
        const std::uint8_t bomSize = detected.bomSize;
        const std::string &encoding = detected.charset;
        if(detected.confident)
            G_CoreLog.debug("text encoding {} for {}", encoding,
                            name.AsU8String());
        else
            G_CoreLog.warn("text encoding guessed as {} for {} ({} bytes)",
                           encoding, name.AsU8String(), size);
        raw.erase(raw.begin(), raw.begin() + bomSize);
        size = raw.size();
        if(size == 0)
            return;

        if(encoding == "UTF-8") {
            _buffer = boost::locale::conv::utf_to_utf<char16_t>(
                reinterpret_cast<const char *>(raw.data()),
                reinterpret_cast<const char *>(raw.data() + size));
            return;
        }

        if(encoding == "UTF-16" || encoding == "UTF-16LE" ||
           encoding == "UTF-16BE") {
            _buffer.assign(
                reinterpret_cast<const char16_t *>(raw.data()),
                reinterpret_cast<const char16_t *>(raw.data() + raw.size()));

            if(encoding == "UTF-16BE") {
                size_t len = raw.size() / 2;
                _buffer.resize(len);
                auto src = reinterpret_cast<const char16_t *>(raw.data());
                for(size_t i = 0; i < len; i++) {
                    char16_t ch = src[i];
                    _buffer[i] = (ch >> 8) | (ch << 8);
                }
            }

            return;
        }

        if(encoding == "UTF-32" || encoding == "UTF-32LE" ||
           encoding == "UTF-32BE") {
            _buffer = boost::locale::conv::utf_to_utf<char16_t>(
                reinterpret_cast<const char32_t *>(raw.data()),
                reinterpret_cast<const char32_t *>(raw.data() + size));
            return;
        }

        // 其他文本字符
        try {
            std::wstring wide = boost::locale::conv::to_utf<wchar_t>(
                reinterpret_cast<const char *>(raw.data()),
                reinterpret_cast<const char *>(raw.data() + raw.size()),
                encoding);
            _buffer = boost::locale::conv::utf_to_utf<char16_t>(wide);
        } catch(const std::exception &e) {
            G_CoreLog.error(e.what());
            TVPThrowExceptionMessage(TJSNarrowToWideConversionError);
        }
    }

    ~tTVPTextReadStream() override = default;

    tjs_uint Read(tTJSString &targ, tjs_uint size) override {
        static_assert(sizeof(tjs_char) == sizeof(char16_t),
                      "Char size mismatch");
        if(_pos >= _buffer.size()) {
            targ.Clear();
            return 0;
        }
        size_t remain = _buffer.size() - _pos;
        size_t n = size ? std::min<size_t>(size, remain) : remain;
        tjs_char *buf = targ.AllocBuffer(n);
        std::copy_n(_buffer.data() + _pos, n, buf);
        buf[n] = 0;
        _pos += n;
        targ.FixLen();
        return n;
    }

    void Destruct() override { delete this; }
};


class tTVPTextWriteStream : public iTJSTextWriteStream {
    // TODO: 32bit wchar_t support

    static constexpr size_t COMPRESSION_BUFFER_SIZE = 1024 * 1024;

    tTJSBinaryWriteStreamPtr _stream{};
    tjs_int _cryptMode{};
    // -1 for no-crypt
    // 0: (unused)	(old buggy crypt mode)
    // 1: simple crypt
    // 2: complessed
    int _compressionLevel{}; // compression level of zlib

    struct EndCompression {
        void operator()(z_stream_s *stream) const noexcept {
            if(stream) {
                deflateEnd(stream);
                delete stream;
            }
        }
    };
    std::unique_ptr<z_stream_s, EndCompression> _zStream{};
    tjs_uint _compressionSizePosition{ 0 };
    std::vector<Bytef> _compressionBuffer =
        std::vector<Bytef>(COMPRESSION_BUFFER_SIZE);
    bool _compressionFailed{ false };

public:
    tTVPTextWriteStream(const ttstr &name, const ttstr &mode) {
        // mode supports following modes:
        // dN: deflate(compress) at mode N ( currently not implemented
        // ) cN: write in cipher at mode N ( currently n is ignored )
        // zN: write with compress at mode N ( N is compression level
        // ) oN: write from binary offset N (in bytes)

        // check c/z mode
        _cryptMode =
            parseModeNumber(mode.c_str(), TJS_W('c'), 1, -1).value_or(1);

        if(auto z = parseModeNumber(mode.c_str(), TJS_W('z'), 1,
                                    Z_DEFAULT_COMPRESSION)) {
            _compressionLevel = z.value();
        } else {
            _cryptMode = 2;
        }

        if(_cryptMode != -1 && _cryptMode != 1 && _cryptMode != 2)
            TVPThrowExceptionMessage(TVPUnsupportedModeString,
                                     TJS_W("unsupported cipher mode"));

        // check o mode
        int ofs = parseModeNumber(mode.c_str(), TJS_W('o'), 255, 0).value();
        if(ofs != 0) {
            _stream.reset(TVPCreateStream(name, TJS_BS_UPDATE));
            _stream->SetPosition(ofs);
        } else {
            _stream.reset(TVPCreateStream(name, TJS_BS_WRITE));
        }

        if(_cryptMode == 1 || _cryptMode == 2) {
            // simple crypt or compressed
            tjs_uint8 crypt_mode_sig[4];
            crypt_mode_sig[0] = crypt_mode_sig[1] = 0xfe;
            crypt_mode_sig[2] = static_cast<tjs_uint8>(_cryptMode);
            crypt_mode_sig[3] = 0;
            _stream->WriteBuffer(crypt_mode_sig, 3);
        }

        // now output text stream will write unicode texts
        static tjs_uint8 bommark[2] = { 0xff, 0xfe };
        _stream->WriteBuffer(bommark, 2);

        if(_cryptMode == 2) {
            // allocate and initialize zlib straem
            auto zStream = std::make_unique<z_stream_s>();
            zStream->zalloc = Z_NULL;
            zStream->zfree = Z_NULL;
            zStream->opaque = Z_NULL;
            if(deflateInit(zStream.get(), _compressionLevel) != Z_OK)
                TVPThrowExceptionMessage(TVPCompressionFailed);
            _zStream.reset(zStream.release());

            _zStream->next_in = nullptr;
            _zStream->avail_in = 0;
            _zStream->next_out = _compressionBuffer.data();
            _zStream->avail_out = COMPRESSION_BUFFER_SIZE;

            // Compression Size (write dummy)
            _compressionSizePosition =
                static_cast<tjs_uint>(_stream->GetPosition());
            WriteI64LE(0);
            WriteI64LE(0);
        }
    }

    ~tTVPTextWriteStream() override = default;

    void Finalize() {
        if(_cryptMode == 2) {
            if(_compressionFailed)
                TVPThrowExceptionMessage(TVPCompressionFailed);
            int result;
            do {
                result = deflate(_zStream.get(), Z_FINISH);
                if(result != Z_OK && result != Z_STREAM_END)
                    TVPThrowExceptionMessage(TVPCompressionFailed);
                _stream->WriteBuffer(_compressionBuffer.data(),
                                     COMPRESSION_BUFFER_SIZE -
                                         _zStream->avail_out);
                _zStream->next_out = _compressionBuffer.data();
                _zStream->avail_out = COMPRESSION_BUFFER_SIZE;
            } while(result != Z_STREAM_END);

            // Roll back and write compression sizes, preserving the on-disk
            // header and payload layout.
            _stream->SetPosition(_compressionSizePosition);
            WriteI64LE(_zStream->total_out);
            WriteI64LE(_zStream->total_in);
            _zStream.reset();
        }
        _stream->Finalize();
    }

    void WriteI64LE(tjs_uint64 v) {
        // write 64bit little endian value to the file.
        tjs_uint8 buf[8];
        for(int i = 0; i < 8; i++) {
            buf[i] = static_cast<tjs_uint8>(v >> (i * 8));
        }
        _stream->WriteBuffer(buf, 8);
    }

    void Write(const ttstr &targ) override {
        tjs_int len = targ.GetLen();
        auto buf = std::make_unique<tjs_uint16[]>(len + 1);
        const tjs_char *src = targ.c_str();
        tjs_int i;
        for(i = 0; i < len; i++) {
            buf[i] = src[i];
        }
        buf[i] = 0;

        if(_cryptMode == 1) {
            // simple crypt
            if(tjs_uint16 *p = buf.get()) {
                while(*p) {
                    tjs_char ch = *p;
                    ch = (ch & 0xaaaaaaaa) >> 1 | (ch & 0x55555555) << 1;
                    *p = ch;
                    p++;
                }
            }

            WriteRawData(buf.get(), len * sizeof(tjs_uint16));
        } else {
            WriteRawData(buf.get(), len * sizeof(tjs_uint16));
        }
    }

    void WriteRawData(void *ptr, size_t size) {
        if(_cryptMode == 2) {
            // compressed with zlib stream.
            _zStream->next_in = static_cast<Bytef *>(ptr);
            _zStream->avail_in = size;

            while(_zStream->avail_in > 0) {
                int result = deflate(_zStream.get(), Z_NO_FLUSH);
                if(result != Z_OK) {
                    _compressionFailed = true;
                    TVPThrowExceptionMessage(TVPCompressionFailed);
                }
                if(_zStream->avail_out == 0) {
                    _stream->WriteBuffer(_compressionBuffer.data(),
                                         COMPRESSION_BUFFER_SIZE);
                    _zStream->next_out = _compressionBuffer.data();
                    _zStream->avail_out = COMPRESSION_BUFFER_SIZE;
                }
            }
        } else {
            _stream->WriteBuffer(ptr, size); // write directly
        }
    }

    void Destruct() override {
        // Explicitly finish before destruction; on failure release both the
        // compression state and underlying stream while propagating the error.
        std::unique_ptr<tTVPTextWriteStream> self(this);
        Finalize();
    }
};

// 定义在 cpp/core/storage/impl/CreateStream.cpp（L1 轨迹）
void TVPTraceStorageOpen(const ttstr &name, bool write);

iTJSTextReadStream *TVPCreateTextStreamForRead(const ttstr &name,
                                               const ttstr &mode) {
    TVPTraceStorageOpen(name, false);
    return new tTVPTextReadStream(name, mode);
}

iTJSTextWriteStream *TVPCreateTextStreamForWrite(const ttstr &name,
                                                 const ttstr &mode) {
    return new tTVPTextWriteStream(name, mode);
}

//---------------------------------------------------------------------------
void TVPSetDefaultReadEncoding(const ttstr &encoding) {
    ttstr codestr = encoding;
    codestr.ToLowerCase();
    if(codestr == TJS_W("sjis") || codestr == TJS_W("shiftjis") ||
       codestr == TJS_W("shift_jis") || codestr == TJS_W("shift-jis")) {
        TVPSetDefaultTextEncoding("cp932");
    } else if(codestr == TJS_W("utf8") || codestr == TJS_W("utf-8")) {
        TVPSetDefaultTextEncoding("UTF-8");
    } else {
        TVPSetDefaultTextEncoding(encoding.AsU8String());
    }
}

//---------------------------------------------------------------------------
void TVPForceReadEncoding(const ttstr &encoding) {
    TVPSetDefaultReadEncoding(encoding);
    TVPSetForcedTextEncoding(TVPDefaultTextEncoding());
}

//---------------------------------------------------------------------------
const tjs_char *TVPGetDefaultReadEncoding() {
    // 脚本属性 getter 直接拿返回的指针，不能指向临时对象。
    static ttstr cached;
    cached = ttstr{ TVPDefaultTextEncoding() };
    return cached.c_str();
}
