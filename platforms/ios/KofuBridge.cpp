// iOS: the engine as a static library a host app drives through this C
// interface. Every call must come from the same thread (the engine's main
// thread): the host runs a dedicated one.
//
// The session is the headless host's, driven call by call: game time moves
// only on `step`, so a host that steps once per display frame plays in real
// time. Commands are the control channel's (`step`, `click`, `text`,
// `state`...; see docs/subsystems/headless-host.md).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if TARGET_OS_IOS
// The host app has its own main(): SDL must be told before it initializes.
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_error.h>
#endif

#include "headless/HeadlessHost.h"
#include "tjs.h"
#include "launch/DesktopLaunch.h"
#include "log/TVPInitLog.h"
#include "services/LocalHostServices.h"
#include "tjsCommHead.h"

void TVPResetProgramArgumentsForRestart();
void TVPSetCommandLine(const tjs_char *name, const ttstr &value);

#if TARGET_OS_IOS
#include <csignal>
#include <execinfo.h>
#include <unistd.h>
#endif

namespace {
#if TARGET_OS_IOS
    // Why the app went away: a backtrace in engine.log when anything exits
    // the process or aborts (a game's script can end it, as on desktop).
    void Backtrace(const char *why) {
        void *frames[64];
        const int count = backtrace(frames, 64);
        std::fprintf(stderr, "krkr2: %s; backtrace:\n", why);
        std::fflush(stderr);
        backtrace_symbols_fd(frames, count, STDERR_FILENO);
    }
    void OnExit() { Backtrace("the process is exiting"); }
    void OnSignal(int signal) {
        Backtrace(signal == SIGABRT ? "abort" : "fatal signal");
        std::signal(signal, SIG_DFL);
        std::raise(signal);
    }
#endif

    // Installed once for the app's lifetime and never destroyed: at exit it
    // would outlive the engine globals it depends on.
    krkr::host::LocalServices *services = nullptr;
    bool loggingReady = false;
    // A game was started before in this process.
    bool startedBefore = false;

    char *Copy(const std::string &text) {
        auto *out = static_cast<char *>(std::malloc(text.size() + 1));
        if(out)
            std::memcpy(out, text.c_str(), text.size() + 1);
        return out;
    }
} // namespace

extern "C" {

// Call once on the app's main thread before krkr2_ios_start: SDL's video
// system touches UIKit as it starts, which only the main thread may do (the
// engine, on its own thread, then reuses it). Null on success, else an
// error message (free it).
char *krkr2_ios_prepare() {
#if TARGET_OS_IOS
    SDL_SetMainReady();
    // The host app decides whether the screen may sleep.
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
    if(!SDL_InitSubSystem(SDL_INIT_VIDEO))
        return Copy(std::string("SDL video: ") + SDL_GetError());
#endif
    return nullptr;
}

// Start `game` (a folder with startup.tjs, or an .xp3 archive). `resources`
// holds the runtime assets (fonts, locale), `writable` the engine's own data
// (saves). Returns null on success, else an error message (free it with
// krkr2_ios_free).
char *krkr2_ios_start(const char *resources, const char *writable,
                      const char *game) {
    try {
        if(!loggingReady) {
#if TARGET_OS_IOS
            SDL_SetMainReady();
            // No console on iOS: the engine's log goes to writable/engine.log.
            const auto log = (std::filesystem::u8path(writable) / "engine.log").u8string();
            std::freopen(log.c_str(), "w", stdout);
            std::freopen(log.c_str(), "a", stderr);
            std::setvbuf(stdout, nullptr, _IOLBF, 0);
            std::setvbuf(stderr, nullptr, _IONBF, 0);
            std::atexit(OnExit);
            for(int signal : {SIGABRT, SIGSEGV, SIGBUS, SIGILL, SIGTRAP})
                std::signal(signal, OnSignal);
#endif
            TVPLoggingOptions logging;
            TVPInitLogging(logging);
            loggingReady = true;
        }
        if(!services)
            services = new krkr::host::LocalServices(
                std::filesystem::u8path(resources), std::string(writable));
        if(startedBefore)
            TVPResetProgramArgumentsForRestart();
        startedBefore = true;
        std::vector<std::string> arguments = {"krkr2", "--game", game,
                                              "--headless"};
        std::vector<char *> argv;
        for(auto &argument : arguments)
            argv.push_back(argument.data());
        const int status = krkr::launch::PrepareDesktopLaunch(
            static_cast<int>(argv.size()), argv.data());
        if(status >= 0) {
            const auto &error = krkr::launch::DesktopLaunchError();
            return Copy(error.empty() ? "The game could not be prepared"
                                      : error);
        }
        // Games that take a language option play in Japanese (the app is
        // for reading Japanese; Steam releases read it when Steam is absent).
        TVPSetCommandLine(TJS_W("-language"), ttstr(TJS_W("japanese")));
        std::string error;
        if(!krkr::headless::StartEmbedded(krkr::launch::DesktopTarget(), 0,
                                          error))
            return Copy(error);
        return nullptr;
    } catch(const std::exception &error) {
        return Copy(error.what());
    } catch(...) {
        return Copy("The game could not start");
    }
}

// One command: returns {"result": ...} or {"error": "..."} as JSON (free it
// with krkr2_ios_free). `params` is a JSON object (null or "" for none).
char *krkr2_ios_command(const char *method, const char *params) {
    nlohmann::json reply;
    try {
        const auto arguments = (params && *params)
            ? nlohmann::json::parse(params)
            : nlohmann::json::object();
        reply["result"] = krkr::headless::DispatchEmbedded(method, arguments);
    } catch(const std::exception &error) {
        reply["error"] = error.what();
    } catch(...) {
        reply["error"] = "Command failed";
    }
    return Copy(reply.dump());
}

// The last presented frame: RGBA rows, top first; null when none yet. The
// pointer is valid until the next call into the engine.
const void *krkr2_ios_frame(unsigned *width, unsigned *height,
                            std::uint64_t *serial) {
    unsigned w = 0, h = 0;
    std::uint64_t s = 0;
    const void *pixels = nullptr;
    try {
        pixels = krkr::headless::EmbeddedFrame(w, h, s);
    } catch(...) {
        pixels = nullptr;
    }
    if(width)
        *width = w;
    if(height)
        *height = h;
    if(serial)
        *serial = s;
    return pixels;
}

// Advance `frames` frames of game time (one per display frame plays in real
// time).
void krkr2_ios_step(int frames) {
    try {
        krkr::headless::StepEmbedded(frames);
    } catch(...) {
    }
}

// Why the game ended when an error ended it, else null (free it).
char *krkr2_ios_error() {
    const auto error = krkr::headless::EmbeddedError();
    return error.empty() ? nullptr : Copy(error);
}

// True while the game runs.
int krkr2_ios_live() { return krkr::headless::EmbeddedLive() ? 1 : 0; }

void krkr2_ios_stop() { krkr::headless::StopEmbedded(); }

// From any thread: give up on the game (stuck in a script loop while it
// starts or plays). Its scripts stop; the engine's thread returns from its
// current call, and the game ends.
void krkr2_ios_abort() { TJS::TJSAbortRequested = true; }

void krkr2_ios_free(char *text) { std::free(text); }

} // extern "C"
