#include "SystemFonts.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreText/CoreText.h>

#include <algorithm>
#include <climits>
#include <cstddef>
#include <iterator>

std::vector<std::string> TVPGetSystemFontFiles() {
    // 优先中文/日文系统默认面；Arial Unicode MS 覆盖最广，作为兜底。
    static const CFStringRef families[] = {
        CFSTR("PingFang SC"),      CFSTR("Hiragino Sans GB"),
        CFSTR("Hiragino Sans"),    CFSTR("Heiti SC"),
        CFSTR("STHeiti"),          CFSTR("Songti SC"),
        CFSTR("Arial Unicode MS"), CFSTR("Helvetica"),
    };

    // 按名称创建字体可能同步等待系统下载（例如 STHeiti）。
    // 仅从本机可用字体描述符取文件路径，避免触发下载界面。
    std::vector<std::string> result;
    auto collection = CTFontCollectionCreateFromAvailableFonts(nullptr);
    if(!collection)
        return result;
    auto fonts = CTFontCollectionCreateMatchingFontDescriptors(collection);
    CFRelease(collection);
    if(!fonts)
        return result;

    std::vector<std::string> paths[std::size(families)];
    for(CFIndex i = 0; i < CFArrayGetCount(fonts); ++i) {
        auto desc =
            static_cast<CTFontDescriptorRef>(CFArrayGetValueAtIndex(fonts, i));
        auto family = static_cast<CFStringRef>(
            CTFontDescriptorCopyAttribute(desc, kCTFontFamilyNameAttribute));
        if(!family)
            continue;
        for(std::size_t j = 0; j < std::size(families); ++j) {
            if(CFStringCompare(family, families[j],
                               kCFCompareCaseInsensitive) != kCFCompareEqualTo)
                continue;
            auto url = static_cast<CFURLRef>(
                CTFontDescriptorCopyAttribute(desc, kCTFontURLAttribute));
            if(url) {
                UInt8 buffer[PATH_MAX];
                if(CFURLGetFileSystemRepresentation(url, true, buffer,
                                                    sizeof(buffer)))
                    paths[j].emplace_back(
                        reinterpret_cast<const char *>(buffer));
                CFRelease(url);
            }
            break;
        }
        CFRelease(family);
    }
    CFRelease(fonts);
    for(const auto &group : paths) {
        for(const auto &path : group) {
            if(std::find(result.begin(), result.end(), path) == result.end())
                result.push_back(path);
        }
    }
    return result;
}
