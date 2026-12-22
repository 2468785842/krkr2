// iOS: the engine runs inside a host app (no windows or menus of its own), so
// the desktop's native menus and dialogs have no counterpart here. Menus and
// file pickers do nothing; message boxes answer with their first button and
// are logged, until the host app shows its own.
#include "tjsCommHead.h"
#include "NativeDialogs.h"
#include "MenuItemImpl.h"
#include "DebugIntf.h"
#include <algorithm>
#include <string>
#include <vector>
#import <Foundation/Foundation.h>
#include <cctype>
#include <sys/sysctl.h>

ttstr TVPGetPlatformName() { return TJS_W("iOS"); }

// Folders under which file names are matched case-insensitively (games are
// written for Windows; iOS file systems are case-sensitive): the app's home
// (its data, where downloaded games live) and its bundle.
const std::vector<std::string> &TVPGetApplicationHomeDirectory() {
    static const std::vector<std::string> folders = [] {
        std::vector<std::string> out;
        // Each folder as the system spells it and resolved: /var is a link
        // to /private/var, and paths from the host app may use either. A
        // path matching none would be searched from the root, which apps
        // can't list.
        const auto add = [&](NSString *folder) {
            if(!folder)
                return;
            for(NSString *spelling :
                @[ folder, [folder stringByResolvingSymlinksInPath],
                   [folder hasPrefix:@"/var/"]
                       ? [@"/private" stringByAppendingString:folder]
                       : folder ]) {
                const std::string path = [spelling UTF8String];
                if(std::find(out.begin(), out.end(), path) == out.end())
                    out.push_back(path);
            }
        };
        @autoreleasepool {
            add(NSHomeDirectory());
            add([[NSBundle mainBundle] bundlePath]);
        }
        return out;
    }();
    return folders;
}
// The device kind, as Kirikiroid2 reported it ("iPhone", "iPad"): game
// patches made for phones look for these names in System.osName.
ttstr TVPGetOSName() {
    static const ttstr name = [] {
        char machine[64] = {};
        size_t size = sizeof(machine) - 1;
        if(sysctlbyname("hw.machine", machine, &size, nullptr, 0) == 0) {
            std::string kind;
            for(const char *c = machine; *c && std::isalpha((unsigned char)*c); ++c)
                kind += *c;
            if(kind == "iPhone" || kind == "iPad" || kind == "iPod")
                return ttstr(kind.c_str());
        }
        return ttstr(TJS_W("iPhone"));
    }();
    return name;
}

void TVPShowPopMenu(tTJSNI_MenuItem *) {}

std::string TVPShowFileSelector(const std::string &title,
                                const std::string &filename,
                                std::string directory, bool save) {
    return krkr::sdl::ShowFileSelector(title, filename, directory, save);
}

namespace krkr::sdl {
    void PumpNativeDialogs() {}
    void CloseNativeDialogs() {}

    std::string ShowFileSelector(const std::string &, const std::string &,
                                 const std::string &, bool) {
        return {};
    }

    int ShowMessage(const std::string &text, const std::string &caption,
                    const std::vector<std::string> &) {
        NSLog(@"krkr2 message: %s: %s", caption.c_str(), text.c_str());
        return 0;
    }

    int ShowInputBox(std::string &, const std::string &caption,
                     const std::string &prompt,
                     const std::vector<std::string> &) {
        NSLog(@"krkr2 input box: %s: %s", caption.c_str(), prompt.c_str());
        return 0;
    }
} // namespace krkr::sdl
