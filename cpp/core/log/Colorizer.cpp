#include "TVPPlatform.h"
#include "Colorizer.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(TVP_PLATFORM_WINDOWS)
#include <io.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

    std::atomic<bool> G_ColorEnabled{ false };

    bool EnvironmentDisablesColor() {
        const char *noColor = std::getenv("NO_COLOR");
        return noColor != nullptr && noColor[0] != '\0';
    }

#if defined(TVP_PLATFORM_WINDOWS)
    bool EnableVirtualTerminal(FILE *stream) {
        const intptr_t raw = _get_osfhandle(_fileno(stream));
        if(raw == -1)
            return false;
        const HANDLE handle = reinterpret_cast<HANDLE>(raw);
        DWORD mode = 0;
        if(::GetConsoleMode(handle, &mode) == 0)
            return false;
        if((mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0)
            return true;
        return ::SetConsoleMode(handle,
                                mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
    }

    bool TerminalSupportsColor(FILE *stream) {
        if(_isatty(_fileno(stream)) == 0)
            return false;
        return EnableVirtualTerminal(stream);
    }
#else
    bool TerminalSupportsColor(FILE *stream) {
        if(isatty(fileno(stream)) == 0)
            return false;
        const char *term = std::getenv("TERM");
        return term != nullptr && term[0] != '\0' &&
            std::strcmp(term, "dumb") != 0;
    }
#endif

} // namespace

bool TVPLogColorEnabled() {
    return G_ColorEnabled.load(std::memory_order_relaxed);
}

void TVPSetLogColorEnabled(const bool enabled) {
    G_ColorEnabled.store(enabled, std::memory_order_relaxed);
}

bool TVPDetectLogColor(const bool useStderr) {
    const bool enabled = !EnvironmentDisablesColor() &&
        TerminalSupportsColor(useStderr ? stderr : stdout);
    TVPSetLogColorEnabled(enabled);
    return enabled;
}

std::string TVPColorize(const std::string_view text,
                        const TVPLogColor foreground) {
    if(text.empty() || !TVPLogColorEnabled())
        return std::string(text);
    std::string result;
    result.reserve(text.size() + 15);
    result += "\x1b[";
    result += std::to_string(static_cast<int>(foreground));
    result += 'm';
    result += text;
    result += "\x1b[0m";
    return result;
}

std::string TVPColorize(const std::string_view text,
                        const TVPLogColor foreground,
                        const TVPLogColor background) {
    if(text.empty() || !TVPLogColorEnabled())
        return std::string(text);
    std::string result;
    result.reserve(text.size() + 20);
    result += "\x1b[";
    result += std::to_string(static_cast<int>(foreground));
    result += ';';
    result += std::to_string(static_cast<int>(background) + 10);
    result += 'm';
    result += text;
    result += "\x1b[0m";
    return result;
}
