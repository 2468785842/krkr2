#include "SystemFonts.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreText/CoreText.h>

#include <climits>
#include <cstddef>

namespace {
    void AddFamily(std::vector<std::string> &result, CFStringRef family) {
        CTFontRef font = CTFontCreateWithName(family, 12.0, nullptr);
        if(!font)
            return;
        CFStringRef actual = CTFontCopyFamilyName(font);
        const bool matches = actual &&
            CFStringCompare(actual, family, kCFCompareCaseInsensitive) ==
                kCFCompareEqualTo;
        if(actual)
            CFRelease(actual);
        if(matches) {
            CFTypeRef attribute =
                CTFontCopyAttribute(font, kCTFontURLAttribute);
            if(attribute && CFGetTypeID(attribute) == CFURLGetTypeID()) {
                CFStringRef path = CFURLCopyFileSystemPath(
                    static_cast<CFURLRef>(attribute), kCFURLPOSIXPathStyle);
                if(path) {
                    char buffer[PATH_MAX];
                    if(CFStringGetFileSystemRepresentation(path, buffer,
                                                           sizeof(buffer)))
                        result.emplace_back(buffer);
                    CFRelease(path);
                }
            }
            if(attribute)
                CFRelease(attribute);
        }
        CFRelease(font);
    }
} // namespace

std::vector<std::string> TVPGetSystemFontFiles() {
    // 优先中文/日文系统默认面；Arial Unicode MS 覆盖最广，作为兜底。
    static const CFStringRef families[] = {
        CFSTR("PingFang SC"),      CFSTR("Hiragino Sans GB"),
        CFSTR("Hiragino Sans"),    CFSTR("Heiti SC"),
        CFSTR("STHeiti"),          CFSTR("Songti SC"),
        CFSTR("Arial Unicode MS"), CFSTR("Helvetica"),
    };
    std::vector<std::string> result;
    for(const CFStringRef family : families)
        AddFamily(result, family);
    return result;
}
