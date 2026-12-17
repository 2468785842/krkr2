#include "tjsCommHead.h"
#include "SdlHost.h"
#include <filesystem>
#include <stdexcept>
#import <Foundation/Foundation.h>

namespace krkr::sdl {
    std::unique_ptr<krkr::host::LocalServices> CreateHostServices() {
        @autoreleasepool {
            NSURL *support = [[[NSFileManager defaultManager]
                URLsForDirectory:NSApplicationSupportDirectory
                       inDomains:NSUserDomainMask] firstObject];
            if(!support)
                throw std::runtime_error("Cannot resolve Application Support");
            const auto writable =
                std::filesystem::u8path([[support path] UTF8String]) / "krkr2";
            return std::make_unique<krkr::host::LocalServices>(
                writable.u8string());
        }
    }
} // namespace krkr::sdl
