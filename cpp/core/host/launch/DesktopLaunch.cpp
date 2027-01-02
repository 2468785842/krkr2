#include "DesktopLaunch.h"
#include "DialogChannel.h"
#include "LaunchTarget.h"
#include "GameProbe.h"
#include "LauncherEvents.h"
#include "cli/LaunchParser.h"

#include "tjsCommHead.h"
#include "TVPPlatform.h"
#include "SysInitIntf.h"
#include "DebugIntf.h"
#include "log/TVPInitLog.h"
#include "log/TVPFileLog.h"
#include "log/TVPLog.h"
#include "log/TVPLogArchive.h"
#include "TVPVersion.h"
#include <krkr2/BuildInfo.hpp>
#include <krkr2/Version.hpp>
#include <SDL3/SDL.h>
#if defined(TVP_PLATFORM_ANDROID)
#include <sys/system_properties.h>
#endif
#include <mutex>
#include <nlohmann/json.hpp>
#include <chrono>
#include "tjsString.h"

#include <charconv>
#include <cstdio>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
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
            FinishDialogChannel();
            exitCode = 2;
            launchError = message;
            std::fprintf(stderr, "krkr2: %s\n", message.c_str());
            std::fflush(stderr);
            TVPWriteFileLog(TVPLogLevel::Error, "startup", message);
        }

        bool HasDialogPipes() {
#ifdef _WIN32
            return GetFileType(GetStdHandle(STD_INPUT_HANDLE)) ==
                FILE_TYPE_PIPE &&
                GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_PIPE;
#else
            for(int fd : { STDIN_FILENO, STDOUT_FILENO }) {
                struct stat info{};
                if(fstat(fd, &info) != 0 ||
                   !(S_ISFIFO(info.st_mode) || S_ISSOCK(info.st_mode)))
                    return false;
            }
            return true;
#endif
        }

        const std::string *FindEngineOption(const settings::Settings &settings,
                                            const char *name) {
            const auto &options = settings.launch.engineOptions;
            for(auto option = options.rbegin(); option != options.rend();
                ++option) {
                if(option->name == name)
                    return &option->value;
            }
            return nullptr;
        }

        bool ParseUnsigned(const std::string &text, unsigned &value) {
            value = 0;
            if(text.empty())
                return false;
            const auto *begin = text.data();
            const auto *end = begin + text.size();
            const auto result = std::from_chars(begin, end, value);
            return result.ec == std::errc{} && result.ptr == end;
        }

        TVPFileLogOptions
        StartupFileLogOptions(const settings::Settings &settings) {
            TVPFileLogOptions options;
            unsigned value = 0;
            if(const auto *size = FindEngineOption(settings, "-log-max-size");
               size && ParseUnsigned(*size, value) && value >= 1 &&
               value <= 1024)
                options.maxBytes = static_cast<size_t>(value) * 1024 * 1024;
            if(const auto *count = FindEngineOption(settings, "-log-max-files");
               count && ParseUnsigned(*count, value) && value <= 100)
                options.backups = value;
            return options;
        }

        std::filesystem::path
        StartupLogDirectory(const settings::Settings &settings,
                            const std::filesystem::path &resolved) {
            if(const auto *directory = FindEngineOption(settings, "-log-dir");
               directory && !directory->empty())
                return std::filesystem::u8path(*directory);
            if(std::filesystem::is_directory(resolved))
                return resolved / "savedata";
            return resolved.parent_path() / "savedata";
        }

        void InitializeStartupFileLog(const settings::Settings &settings,
                                      const std::filesystem::path &resolved) {
            const auto *force = FindEngineOption(settings, "-forcelog");
            if(!force || (*force != "yes" && *force != "clear") ||
               TVPIsFileLogEnabled())
                return;
            const auto directory = StartupLogDirectory(settings, resolved);
            if(!TVPStartFileLogAt(directory, *force == "clear",
                                  StartupFileLogOptions(settings)))
                TVPLog(TVPLogLevel::Warn, "startup",
                       "Cannot open launch log: " + directory.u8string());
        }

#if defined(TVP_PLATFORM_ANDROID)
        std::string AndroidProperty(const char *name) {
            char value[PROP_VALUE_MAX] = {};
            const int length = __system_property_get(name, value);
            if(length <= 0)
                return {};
            return std::string(value, static_cast<size_t>(length));
        }
#endif

        void LogStartupPlatformInfo() {
            TVPLogFmt(TVPLogLevel::Info, "startup",
                      "Platform: {} process_bits={} logical_cpus={} "
                      "RAM_MiB={}",
                      SDL_GetPlatform(), sizeof(void *) * 8,
                      SDL_GetNumLogicalCPUCores(), SDL_GetSystemRAM());
#if defined(TVP_PLATFORM_ANDROID)
            const auto manufacturer =
                AndroidProperty("ro.product.manufacturer");
            const auto model = AndroidProperty("ro.product.model");
            const auto release = AndroidProperty("ro.build.version.release");
            TVPLogFmt(TVPLogLevel::Info, "startup",
                      "Android device: {} {} Android {} (API {})",
                      manufacturer.empty() ? std::string("unknown")
                                           : manufacturer,
                      model.empty() ? std::string("unknown") : model,
                      release.empty() ? std::string("unknown") : release,
                      SDL_GetAndroidSDKVersion());
#endif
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
                const bool batch = options.launch.probeImages;
                std::vector<std::string> images;
                auto output = Probe(*options.launch.game, entry, {}, image,
                                    batch ? &images : nullptr);
#ifdef _WIN32
                if(image || batch)
                    _setmode(_fileno(stdout), _O_BINARY);
#endif
                if(image) {
                    if(output.empty() ||
                       std::fwrite(output.data(), 1, output.size(), stdout) !=
                           output.size())
                        return 2;
                } else if(std::puts(output.c_str()) == EOF) {
                    return 2;
                }
                // 按 metadata.images 顺序写入，每张前缀为小端 u32 字节数。
                for(const auto &bytes : images) {
                    for(unsigned shift = 0; shift < 32; shift += 8)
                        if(std::fputc((bytes.size() >> shift) & 255, stdout) ==
                           EOF)
                            return 2;
                    if(std::fwrite(bytes.data(), 1, bytes.size(), stdout) !=
                       bytes.size())
                        return 2;
                }
                return std::fflush(stdout) == 0 ? 0 : 2;
            }
            const bool dialogStdio =
                options.launch.dialog == settings::DialogMode::Stdio;
            if(options.run.control || options.launch.launcherEvents ||
               dialogStdio)
                TVPRedirectLogsToStderr();
            if(dialogStdio) {
                if(!HasDialogPipes())
                    throw std::invalid_argument(
                        "--dialog=stdio requires a client with stdin and "
                        "stdout pipes");
                StartDialogChannel();
            }
            if(options.launch.launcherEvents)
                StartEvents(TVPGetVersionString().AsU8String(), dialogStdio);
            auto resolved = ResolveTarget(*options.launch.game);
            // An explicitly selected loose script is passed as both --game
            // and -startup. Mount its parent, even beside a data.xp3.
            bool allowLoose = options.launch.launcherEvents &&
                SDL_strcasecmp(resolved.extension().u8string().c_str(),
                               ".tjs") == 0;
#if defined(__ANDROID__)
            allowLoose = true;
#endif
            if(allowLoose && std::filesystem::is_regular_file(resolved)) {
                for(const auto &option : options.launch.engineOptions) {
                    if(option.name == "-startup" &&
                       option.value == resolved.filename().u8string()) {
                        looseEntry = option.value;
                        resolved = resolved.parent_path() / "";
                        break;
                    }
                }
            }
            target = resolved.generic_u8string();
            desktopSettings =
                std::make_shared<const settings::Settings>(std::move(options));
            settings::SetActiveSettings(desktopSettings);
            if(prepareServices)
                prepareServices();
            for(const auto &option : desktopSettings->launch.engineOptions)
                TVPSetCommandLine(ttstr(option.name).c_str(),
                                  ttstr(option.value));
            // 核心在启动早期自行打开文件日志并写入构建与平台信息，不依赖
            // 启动器预先写日志；归档校验和 GPU 初始化也都落在这份日志里。
            InitializeStartupFileLog(*desktopSettings, resolved);
            LogStartupPlatformInfo();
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
        FinishDialogChannel();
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
