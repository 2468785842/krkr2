#include "DesktopLaunch.h"
#include "LaunchTarget.h"
#include "GameProbe.h"
#include "LauncherEvents.h"
#include "cli/LaunchParser.h"

#include "tjsCommHead.h"
#include "SysInitIntf.h"
#include "log/TVPInitLog.h"
#include "log/TVPFileLog.h"
#include "log/TVPLog.h"
#include "log/TVPLogArchive.h"
#include "TVPVersion.h"
#include <krkr2/BuildInfo.hpp>
#include <krkr2/Version.hpp>
#include <SDL3/SDL.h>
#include <mutex>
#include <nlohmann/json.hpp>
#include <chrono>
#include "tjsString.h"

#include <cstdio>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
#include <exception>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <utility>

int TVPCheckArchive(const ttstr &localname);

namespace krkr::launch {
    namespace {
        std::string target;
        std::string looseEntry;
        std::string engineVersion;
        std::mutex diagnosticsMutex;
        nlohmann::json renderer;
        std::chrono::steady_clock::time_point started;
        int exitCode = 0;
        std::string launchError;
        std::shared_ptr<const settings::Settings> desktopSettings;

        void fail(const std::string &message) {
            Event("error");
            FinishEvents();
            exitCode = 2;
            launchError = message;
            std::fprintf(stderr, "krkr2: %s\n", message.c_str());
            std::fflush(stderr);
            TVPWriteFileLog(TVPLogLevel::Error, "startup", message);
        }
    } // namespace

    int PrepareDesktopLaunch(int argc, char **argv,
                             const PrepareServices &prepareServices) {
        target.clear();
        looseEntry = "startup.tjs";
        launchError.clear();
        exitCode = 0;
        desktopSettings.reset();
        try {
            std::vector<std::string> arguments;
            for(int i = 1; i < argc; ++i)
                arguments.emplace_back(argv[i]);
            auto options = Parse(arguments);
            if(options.launch.help) {
                std::fputs(HelpText().c_str(), stdout);
                return 0;
            }
            if(options.launch.listSettings) {
                std::fputs(ListSettings().c_str(), stdout);
                return 0;
            }
            if(options.launch.version) {
                const auto version = krkr2::build::Version;
                if(std::fwrite(version.data(), 1, version.size(), stdout) !=
                       version.size() ||
                   std::fputc('\n', stdout) == EOF)
                    return 2;
                return 0;
            }
            if(options.launch.buildInfo) {
#ifdef _WIN32
                _setmode(_fileno(stdout), _O_BINARY);
#endif
                const auto info = krkr2::build::Json();
                if(std::fwrite(info.data(), 1, info.size(), stdout) !=
                       info.size() ||
                   std::fputc('\n', stdout) == EOF)
                    return 2;
                return 0;
            }
            if(!options.launch.game) {
                fail("Launch requires --game PATH");
                std::fputs(Usage(), stderr);
                return exitCode;
            }
            // 探测在设置、服务和归档挂载之前返回。
            if(options.launch.probe) {
                std::string entry = "startup.tjs";
                for(const auto &option : options.launch.engineOptions)
                    if(option.name == "-startup")
                        entry = option.value;
                auto image = options.launch.probeImage;
                auto output = Probe(*options.launch.game, entry, {}, image);
                if(image) {
#ifdef _WIN32
                    _setmode(_fileno(stdout), _O_BINARY);
#endif
                    if(output.empty() ||
                       std::fwrite(output.data(), 1, output.size(), stdout) !=
                           output.size())
                        return 2;
                } else
                    std::puts(output.c_str());
                return 0;
            }
            if(options.run.control || options.launch.launcherEvents)
                TVPRedirectLogsToStderr();
            if(options.launch.launcherEvents)
                StartEvents(TVPGetVersionString().AsU8String());
            auto resolved = ResolveTarget(*options.launch.game);
#if defined(__ANDROID__)
            // An explicitly selected loose script is passed as both --game
            // and -startup. Mount its parent, even beside a data.xp3.
            if(std::filesystem::is_regular_file(resolved)) {
                for(const auto &option : options.launch.engineOptions) {
                    if(option.name == "-startup" &&
                       option.value == resolved.filename().u8string()) {
                        looseEntry = option.value;
                        resolved = resolved.parent_path() / "";
                        break;
                    }
                }
            }
#endif
            target = resolved.generic_u8string();
            desktopSettings =
                std::make_shared<const settings::Settings>(std::move(options));
            settings::SetActiveSettings(desktopSettings);
            if(prepareServices)
                prepareServices();
            for(const auto &option : desktopSettings->launch.engineOptions)
                TVPSetCommandLine(ttstr(option.name).c_str(),
                                  ttstr(option.value));
            // The desktop launcher passes the game's savedata directory.
            // Open it before archive validation/GPU startup, like Android's
            // entry point. Preserve the standalone CLI's logging options.
            if(desktopSettings->launch.launcherEvents &&
               !TVPIsFileLogEnabled()) {
                const auto &engineOptions =
                    desktopSettings->launch.engineOptions;
                for(auto option = engineOptions.rbegin();
                    option != engineOptions.rend(); ++option) {
                    if(option->name == "-log-dir") {
                        if(!TVPStartFileLog(
                               std::filesystem::u8path(option->value), false))
                            TVPLog(TVPLogLevel::Warn, "startup",
                                   "Cannot open launch log");
                        break;
                    }
                }
            }
            if(desktopSettings->launch.logArchive) {
                renderer = nlohmann::json::object();
                engineVersion = TVPGetVersionString().AsU8String();
                started = std::chrono::steady_clock::now();
            }
            if(!ValidateDesktopArchive())
                return exitCode;
            return -1;
        } catch(const std::exception &error) {
            fail(error.what());
            return exitCode;
        }
    }

    // 在资源仍有效时读取白名单字段；退出打包时 SDL 设备可能已销毁。
    void CaptureLogGpu(SDL_GPUDevice *device) {
        if(!desktopSettings || !desktopSettings->launch.logArchive)
            return;
        std::lock_guard lock(diagnosticsMutex);
        auto props = SDL_GetGPUDeviceProperties(device);
        renderer["backend"] = SDL_GetGPUDeviceDriver(device);
        renderer["gpu"] =
            SDL_GetStringProperty(props, SDL_PROP_GPU_DEVICE_NAME_STRING, "");
        renderer["driver"] = SDL_GetStringProperty(
            props, SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING, "");
    }

    void CaptureLogWindow(SDL_Window *window) {
        if(!desktopSettings || !desktopSettings->launch.logArchive)
            return;
        std::lock_guard lock(diagnosticsMutex);
        int w = 0, h = 0;
        if(SDL_GetWindowSizeInPixels(window, &w, &h))
            renderer["window_pixels"] = { w, h };
        if(const auto *mode =
               SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window)))
            renderer["display_pixels"] = { mode->w, mode->h };
    }

    int FinishDesktopLaunch(int result) {
        FinishEvents();
        if(!desktopSettings || !desktopSettings->launch.logArchive)
            return result;
        const auto &settings = *desktopSettings;
        try {
            using namespace std::chrono;
            const auto elapsed =
                duration_cast<milliseconds>(steady_clock::now() - started);
            const nlohmann::json build =
                nlohmann::json::parse(krkr2::build::Json());
            nlohmann::json manifest = {
                { "schema", 2 },
                { "engine", engineVersion },
                { "platform", SDL_GetPlatform() },
                { "build", build },
                { "arch", build.at("target_arch") },
                { "revision", build.at("commit") },
                { "sdl", SDL_GetVersion() },
                { "pointer_bits", sizeof(void *) * 8 },
                { "host", settings.run.headless ? "headless" : "sdl3" },
                { "elapsed_ms", elapsed.count() },
                { "exit_code", result },
                { "level", settings.launch.logLevel.value_or("default") }
            };
            {
                std::lock_guard lock(diagnosticsMutex);
                manifest["renderer"] = renderer;
            }
            TVPExportLogArchive(
                *settings.launch.logArchive, TVPFinishFileLog(),
                manifest.dump(2, ' ', false,
                              nlohmann::json::error_handler_t::replace));
        } catch(const std::exception &error) {
            std::fprintf(stderr, "krkr2 log export: %s\n", error.what());
            return result ? result : 1;
        }
        return result;
    }

    const std::string &DesktopTarget() { return target; }
    int DesktopExitCode() { return exitCode; }
    const std::string &DesktopLaunchError() { return launchError; }

    const settings::Settings &DesktopSettings() {
        if(!desktopSettings)
            throw std::logic_error("Desktop settings are not initialized");
        return *desktopSettings;
    }

    const settings::RunSettings &DesktopRunOptions() {
        return DesktopSettings().run;
    }

    bool ValidateDesktopArchive() {
        if(target.empty())
            return true;
        try {
            if(std::filesystem::is_directory(std::filesystem::u8path(target))) {
                // Recheck after parsing, before scheduling the game.
                if(std::filesystem::is_regular_file(
                       std::filesystem::u8path(target) /
                       std::filesystem::u8path(looseEntry)))
                    return true;
            } else {
                const int status = TVPCheckArchive(ttstr(target));
                if(status == 1)
                    return true;
                if(status == 0) {
                    fail("Cannot open or recognize game archive: " + target);
                    return false;
                }
            }
            fail("No " + looseEntry + " in launch target: " + target);
        } catch(const std::exception &error) {
            fail(error.what());
        } catch(...) {
            fail("Cannot read launch target: " + target);
        }
        return false;
    }
} // namespace krkr::launch
