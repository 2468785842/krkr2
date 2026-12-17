#include "SystemFonts.h"

#include <fontconfig/fontconfig.h>

#include <algorithm>
#include <cstddef>

namespace {
    void AddFontFiles(std::vector<std::string> &result, FcPattern *pattern,
                      std::size_t limit) {
        FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
        FcDefaultSubstitute(pattern);
        FcResult match = FcResultNoMatch;
        FcFontSet *fonts =
            FcFontSort(nullptr, pattern, FcTrue, nullptr, &match);
        if(!fonts)
            return;
        for(int i = 0; i < fonts->nfont && result.size() < limit; ++i) {
            FcChar8 *file = nullptr;
            FcChar8 *family = nullptr;
            if(FcPatternGetString(fonts->fonts[i], FC_FILE, 0, &file) !=
                   FcResultMatch ||
               !file)
                continue;
            // .LastResort 只有缺字占位方块，不是可用字体。
            if(FcPatternGetString(fonts->fonts[i], FC_FAMILY, 0, &family) ==
                   FcResultMatch &&
               family && family[0] == '.')
                continue;
            std::string path(reinterpret_cast<const char *>(file));
            if(std::find(result.begin(), result.end(), path) == result.end())
                result.push_back(std::move(path));
        }
        FcFontSetDestroy(fonts);
    }
} // namespace

std::vector<std::string> TVPGetSystemFontFiles() {
    std::vector<std::string> result;
    if(!FcInit())
        return result;

    // 先按实际缺字探测挑字体：拉丁 + 日文假名/汉字 + 中文 + 韩文。
    FcPattern *pattern = FcPatternCreate();
    if(pattern) {
        FcPatternAddString(pattern, FC_FAMILY,
                           reinterpret_cast<const FcChar8 *>("sans-serif"));
        FcPatternAddBool(pattern, FC_SCALABLE, FcTrue);
        FcCharSet *charset = FcCharSetCreate();
        if(charset) {
            constexpr FcChar32 probes[] = { 'W',    'A',    'K',    'E',
                                            0x65E5, 0x672C, 0x8A9E, 0x3042,
                                            0x30A2, 0x4E2D, 0x6E2F, 0xAC00 };
            for(const FcChar32 probe : probes)
                FcCharSetAddChar(charset, probe);
            FcPatternAddCharSet(pattern, FC_CHARSET, charset);
            FcCharSetDestroy(charset);
        }
        AddFontFiles(result, pattern, 8);
        FcPatternDestroy(pattern);
    }

    // 系统没有覆盖探测字符集的字体时，仍保留通用 sans-serif 兜底。
    FcPattern *fallback =
        FcNameParse(reinterpret_cast<const FcChar8 *>("sans-serif"));
    if(fallback) {
        AddFontFiles(result, fallback, result.size() + 2);
        FcPatternDestroy(fallback);
    }
    return result;
}
