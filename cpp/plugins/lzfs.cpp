//---------------------------------------------------------------------------
// lzfs : 存储媒体 "lzfs://" の実装
//
// ゲーム側は lzfs://./xxx.psb のような名前で、LZ4 frame で圧縮された
// リソースを通常のストレージと同じ感覚で開く。ここでは
//   TVPCreateStream で実体を開く
//   → 先頭 4 バイトが LZ4 frame magic なら LZ4F_decompress で伸長する流れに包む
//   → そうでなければ元のストリームをそのまま返す
// という透過的な動作にする。
//
// 参考 out/upstream/krkrsdl3/plugins/lzfs.cpp（krkrsdl3 c774f5e）。
//---------------------------------------------------------------------------

#include "tp_stub.h"
#include "ncbind.hpp"

#include "StorageIntf.h"

#include "lzfs.h"

#include <lz4frame.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>

#define NCB_MODULE_NAME TJS_W("lzfs.dll")

namespace Lzfs {
    namespace {
        constexpr std::size_t kInputBufferSize = 64 * 1024;
        constexpr std::size_t kOutputBufferSize = 64 * 1024;
    } // namespace

    bool IsLz4Frame(const std::uint8_t *signature) {
        return signature[0] == 0x04 && signature[1] == 0x22 &&
            signature[2] == 0x4d && signature[3] == 0x18;
    }

    FrameStream::FrameStream(std::unique_ptr<tTJSBinaryStream> source) :
        source_(std::move(source)), input_(kInputBufferSize),
        output_(kOutputBufferSize) {
        Reset();
    }

    FrameStream::~FrameStream() {
        if(context_)
            LZ4F_freeDecompressionContext(static_cast<LZ4F_dctx *>(context_));
    }

    void FrameStream::Reset() {
        if(context_) {
            LZ4F_freeDecompressionContext(static_cast<LZ4F_dctx *>(context_));
            context_ = nullptr;
        }
        LZ4F_dctx *context = nullptr;
        const std::size_t created =
            LZ4F_createDecompressionContext(&context, LZ4F_VERSION);
        if(LZ4F_isError(created))
            TVPThrowExceptionMessage(
                TJS_W("lzfs: cannot create LZ4 decompression context"));
        context_ = context;

        source_->SetPosition(0);
        inputPos_ = 0;
        inputSize_ = 0;
        outputPos_ = 0;
        outputSize_ = 0;
        position_ = 0;
        frameDone_ = false;
    }

    bool FrameStream::Fill() {
        if(outputPos_ < outputSize_)
            return true;
        outputPos_ = 0;
        outputSize_ = 0;
        if(frameDone_)
            return false;

        for(;;) {
            if(inputPos_ == inputSize_) {
                inputSize_ = source_->Read(
                    input_.data(), static_cast<tjs_uint>(input_.size()));
                inputPos_ = 0;
                if(inputSize_ == 0) {
                    // 截断的 frame：已解出的数据照常返回
                    frameDone_ = true;
                    return false;
                }
            }

            std::size_t dstSize = output_.size();
            std::size_t srcSize = inputSize_ - inputPos_;
            const std::size_t hint = LZ4F_decompress(
                static_cast<LZ4F_dctx *>(context_), output_.data(), &dstSize,
                input_.data() + inputPos_, &srcSize, nullptr);
            if(LZ4F_isError(hint)) {
                frameDone_ = true;
                return false;
            }

            inputPos_ += srcSize;
            outputSize_ = dstSize;
            if(hint == 0) {
                // frame 完了。後続のバイト列は無視する。
                frameDone_ = true;
            }
            if(dstSize > 0)
                return true;
            if(frameDone_)
                return false;
        }
    }

    tjs_uint FrameStream::Read(void *buffer, tjs_uint read_size) {
        if(!buffer || read_size == 0)
            return 0;

        auto *dest = static_cast<tjs_uint8 *>(buffer);
        tjs_uint total = 0;
        while(total < read_size) {
            if(outputPos_ == outputSize_ && !Fill())
                break;
            const std::size_t available = outputSize_ - outputPos_;
            const tjs_uint chunk = static_cast<tjs_uint>(
                std::min<std::size_t>(available, read_size - total));
            std::memcpy(dest + total, output_.data() + outputPos_, chunk);
            outputPos_ += chunk;
            total += chunk;
        }
        position_ += total;
        return total;
    }

    tjs_uint FrameStream::Write(const void *, tjs_uint) { return 0; }

    tjs_uint64 FrameStream::GetSize() {
        if(sizeKnown_)
            return size_;

        // frame header の content size は任意項目なので、無い場合は
        // 一度だけ最後まで伸長して長さを数える（結果はキャッシュする）。
        const tjs_uint64 saved = position_;
        Reset();
        tjs_uint8 scratch[16 * 1024];
        while(Read(scratch, sizeof scratch) > 0)
            ;
        size_ = position_;
        sizeKnown_ = true;
        Seek(static_cast<tjs_int64>(saved), TJS_BS_SEEK_SET);
        return size_;
    }

    void FrameStream::Discard(tjs_uint64 size) {
        tjs_uint8 scratch[4 * 1024];
        while(size > 0) {
            const tjs_uint chunk = static_cast<tjs_uint>(
                std::min<tjs_uint64>(size, sizeof scratch));
            const tjs_uint got = Read(scratch, chunk);
            if(got == 0)
                break;
            size -= got;
        }
    }

    tjs_uint64 FrameStream::Seek(tjs_int64 offset, tjs_int whence) {
        // 長さを数えるには全伸長が必要なので、SEEK_END のときだけ GetSize
        // を引く （GetPosition 経由の SEEK_CUR が毎回全伸長しないように）。
        tjs_int64 target = static_cast<tjs_int64>(position_);
        switch(whence) {
            case TJS_BS_SEEK_SET:
                target = offset;
                break;
            case TJS_BS_SEEK_CUR:
                target = static_cast<tjs_int64>(position_) + offset;
                break;
            case TJS_BS_SEEK_END:
                target = static_cast<tjs_int64>(GetSize()) + offset;
                break;
            default:
                break;
        }
        if(target < 0)
            target = 0;
        if(sizeKnown_ && static_cast<tjs_uint64>(target) > size_)
            target = static_cast<tjs_int64>(size_);

        if(static_cast<tjs_uint64>(target) < position_)
            Reset(); // 後退シークは frame 先頭から伸長し直す
        Discard(static_cast<tjs_uint64>(target) - position_);
        // Discard が途中で終わった場合（末尾越え）は実際に進んだ位置を返す
        return position_;
    }

    tTJSBinaryStream *CreateStream(std::unique_ptr<tTJSBinaryStream> source) {
        if(!source)
            return nullptr;

        std::uint8_t signature[kFrameMagicSize] = {};
        const tjs_uint got = source->Read(signature, sizeof signature);
        source->SetPosition(0);
        if(got == kFrameMagicSize && IsLz4Frame(signature))
            return new FrameStream(std::move(source));
        return source.release();
    }

} // namespace Lzfs

//---------------------------------------------------------------------------
// lzfs ストレージメディア
//---------------------------------------------------------------------------
class LZFSMedia : public tTVPStorageMedia {
public:
    static ttstr Strip(const ttstr &name) {
        // 通常は media 名を除いた "domain/path" が渡ってくるが、
        // lzfs:// 付きで来た場合も受け付ける（上流実装と同じ扱い）。
        if(name.StartsWith(TJS_W("lzfs://./")))
            return name.SubString(9, name.GetLen() - 9);
        if(name.StartsWith(TJS_W("lzfs://")))
            return name.SubString(7, name.GetLen() - 7);
        return name;
    }

    void GetName(ttstr &name) override { name = TJS_W("lzfs"); }

    bool CheckExistentStorage(const ttstr &name) override {
        return TVPIsExistentStorage(Strip(name));
    }

    tTJSBinaryStream *Open(const ttstr &name, tjs_uint32 flags) override {
        ttstr path = Strip(name);
        std::unique_ptr<tTJSBinaryStream> source(TVPCreateStream(path, flags));
        if(!source)
            return nullptr;
        // LZ4 frame でなければ CreateStream が元のストリームをそのまま返す。
        // 例外時は unique_ptr が源ストリームを解放する。
        return Lzfs::CreateStream(std::move(source));
    }

    void GetListAt(const ttstr &, iTVPStorageLister *) override {}
};

static LZFSMedia *_lzfsMedia = nullptr;

static void LzfsInit() {
    if(_lzfsMedia == nullptr) {
        _lzfsMedia = new LZFSMedia();
        TVPRegisterStorageMedia(_lzfsMedia);
    }
}

static void LzfsDone() {
    if(_lzfsMedia != nullptr) {
        TVPUnregisterStorageMedia(_lzfsMedia);
        // Release は iTVPStorageMedia 側の公開メソッド（tTVPStorageMedia では
        // protected）
        static_cast<iTVPStorageMedia *>(_lzfsMedia)->Release();
        _lzfsMedia = nullptr;
    }
}

NCB_PRE_REGIST_CALLBACK(LzfsInit);
NCB_POST_UNREGIST_CALLBACK(LzfsDone);
