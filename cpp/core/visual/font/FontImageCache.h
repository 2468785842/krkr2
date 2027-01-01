/*
        Risa [りさ]      alias 吉里吉里3 [kirikiri-3]
         stands for "Risa Is a Stagecraft Architecture"
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
//! @file
//! @brief フォントファイル全体のメモリイメージキャッシュ
//---------------------------------------------------------------------------
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

// フォントファイル全体を読み込んだメモリイメージを複数の Face で共有する。
// - キャッシュキーはフォント名ではなく、解決済みのフォント資源と
//   フォント名マッピング代次（同名族の addFont 置換・デフォルトフォールバック
//   後の登録でも古いイメージを返さないため）。
// - エントリ数と総バイト数にハード上限を持つ。上限超過時は他の Face から
//   参照されていない（use_count()==1）エントリだけを追い出す。追い出せない
//   場合や単体で上限を超えるフォントはキャッシュに入れず、その Face にだけ
//   イメージを返す。呼び出し側が保持している間は use_count() が増えるため、
//   キャッシュ側から勝手に破棄されることはない。
inline std::string MakeFontImageCacheKey(const std::string &storagePath,
                                         const std::string &nativePath,
                                         std::uint64_t generation) {
    std::string key = nativePath.empty() ? "storage:" : "native:";
    key += nativePath.empty() ? storagePath : nativePath;
    key += '#';
    key += std::to_string(generation);
    return key;
}

// 使用已打开的文件描述符，避免路径被替换后把旧文件内容记到新版本下。
// 无法确认版本时返回空键，调用方只在本次 Face 生命周期中持有镜像。
std::string MakeLocalFontImageCacheKey(const std::string &storagePath,
                                       const std::string &nativePath,
                                       std::uint64_t generation, int fd);

class tTVPFontImageCache {
public:
    using Image = std::shared_ptr<const std::vector<unsigned char>>;

    static constexpr std::size_t DefaultMaxEntries = 8;
    static constexpr std::size_t DefaultMaxBytes = 64u * 1024u * 1024u;

    explicit tTVPFontImageCache(std::size_t maxEntries = DefaultMaxEntries,
                                std::size_t maxBytes = DefaultMaxBytes) :
        MaxEntries(maxEntries), MaxBytes(maxBytes) {}

    Image Find(const std::string &key) {
        std::lock_guard<std::mutex> lock(Mutex);
        const auto it = Entries.find(key);
        return it == Entries.end() ? nullptr : it->second.Data;
    }

    Image Admit(const std::string &key, const Image &image) {
        if(!image)
            return image;
        std::lock_guard<std::mutex> lock(Mutex);
        const auto existing = Entries.find(key);
        if(existing != Entries.end())
            return existing->second.Data;
        const std::size_t bytes = image->size();
        if(bytes > MaxBytes)
            return image;
        while(Entries.size() >= MaxEntries || TotalBytes + bytes > MaxBytes) {
            bool evicted = false;
            for(auto it = Entries.begin(); it != Entries.end(); ++it) {
                if(it->second.Data.use_count() == 1) {
                    TotalBytes -= it->second.Bytes;
                    Entries.erase(it);
                    evicted = true;
                    break;
                }
            }
            if(!evicted)
                return image;
        }
        Entries.emplace(key, Entry{ image, bytes });
        TotalBytes += bytes;
        return image;
    }

    std::size_t CachedEntryCount() const {
        std::lock_guard<std::mutex> lock(Mutex);
        return Entries.size();
    }

    std::size_t CachedBytes() const {
        std::lock_guard<std::mutex> lock(Mutex);
        return TotalBytes;
    }

private:
    struct Entry {
        Image Data;
        std::size_t Bytes = 0;
    };

    mutable std::mutex Mutex;
    std::unordered_map<std::string, Entry> Entries;
    std::size_t MaxEntries;
    std::size_t MaxBytes;
    std::size_t TotalBytes = 0;
};
