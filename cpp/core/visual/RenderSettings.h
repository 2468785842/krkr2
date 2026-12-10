#pragma once

namespace krkr::render {
    enum class TextureStorage { Normal, HalfRows, Lz4, Lz4Tlg5 };

    inline const char *StorageName(TextureStorage storage) {
        switch(storage) {
            case TextureStorage::HalfRows:
                return "halfline";
            case TextureStorage::Lz4:
                return "lz4";
            case TextureStorage::Lz4Tlg5:
                return "lz4+tlg5";
            default:
                return "none";
        }
    }
} // namespace krkr::render
