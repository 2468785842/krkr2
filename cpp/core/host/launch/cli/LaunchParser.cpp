#include "LaunchParser.h"
#include "ArgumentSplit.h"
#include "SettingsArguments.h"

#include <argparse/argparse.hpp>
#include <krkr2/Version.hpp>

#include <algorithm>
#include <charconv>
#include <limits>
#include <stdexcept>
#include <string>

namespace krkr::launch {
    namespace {
        void addFlag(argparse::ArgumentParser &parser, const char *name,
                     const char *help, bool defaultValue = false) {
            parser.add_argument(name)
                .nargs(0)
                .implicit_value(true)
                .default_value(defaultValue)
                .help(help);
        }

        void configureParser(argparse::ArgumentParser &parser) {
            parser.add_argument("-h", "--help")
                .nargs(0)
                .implicit_value(true)
                .default_value(false)
                .help("Show this help without opening a window");
            parser.add_argument("--probe-image")
                .metavar("ID")
                .help("Write one probe image to stdout");
            addFlag(parser, "--probe",
                    "Inspect game without executing scripts");
            addFlag(parser, "--probe-images",
                    "Append length-prefixed images to --probe output");
            parser.add_argument("--launcher-events")
                .metavar("MODE")
                .help("Real-time launcher events: stdio (dedicated) or "
                      "dialog (share --dialog=stdio)");
            parser.add_argument("--dialog")
                .metavar("MODE")
                .help("Dialog host: auto (default), native, "
#ifdef KRKR2_ENABLE_TGUI_DIALOG
                      "tgui (default for supported desktop dialogs), "
#endif
                      "headless or stdio "
                      "(requires a client on dedicated pipes)");
            parser.add_argument("--dialog-result")
                .metavar("N")
                .help("Default modal result for --dialog=headless");
            addFlag(parser, "--list-settings",
                    "List the command-line settings schema and exits");
            addFlag(parser, "--version", "Print the KRKR2 version and exit");
            addFlag(parser, "--build-info",
                    "Print KRKR2 build information as JSON and exit");
            parser.add_argument("--game").metavar("PATH").help(
                "Game directory or archive");
            parser.add_argument("--xp3").metavar("PATH").help(
                "Game archive (equivalent to --game)");
            parser.add_argument("--script-backend")
                .metavar("NAME")
                .help("Script backend: tjs2 (default) or ciallang");
            addFlag(parser, "--headless",
                    "Run without a window, display or audio device");
            addFlag(parser, "--virtual-clock",
                    "Advance one fixed clock step per frame");
            parser.add_argument("--rpc")
                .metavar("TRANSPORT")
                .help("Control channel transport; only stdio is supported");
            parser.add_argument("--frames")
                .metavar("N")
                .help("Stop after N frames");
            parser.add_argument("--seed").metavar("N").help(
                "Run deterministically with this seed");
            addFlag(parser, "--log-file",
                    "Write a rotating UTF-8 engine log (enabled by default)",
                    true);
            parser.add_argument("--log-dir")
                .metavar("DIR")
                .help("Write logs in DIR");
            parser.add_argument("--log-max-size")
                .metavar("MB")
                .help("Log rotation size in MiB (1-1024)");
            parser.add_argument("--log-max-files")
                .metavar("N")
                .help("Keep N rotated logs (1-100)");
            parser.add_argument("--export-logs")
                .metavar("ZIP")
                .help("Write a new diagnostic ZIP after shutdown");
            parser.add_argument("--loglevel")
                .metavar("LEVEL")
                .help("Forward a log level to the engine");
            parser.add_argument("--language")
                .metavar("CODE")
                .help("Alias for --user-language (e.g. zh_cn)");
            parser.add_argument("game")
                .nargs(argparse::nargs_pattern::optional)
                .metavar("PATH")
                .help("Game directory or archive");
            RegisterSettingsArguments(parser);
        }

        std::string readOption(const argparse::ArgumentParser &parser,
                               const char *name) {
            return parser.get<std::string>(name);
        }

        void parseDialog(const argparse::ArgumentParser &parser,
                         settings::Settings &settings) {
            auto &launch = settings.launch;
            if(parser.is_used("--dialog")) {
                const auto mode = readOption(parser, "--dialog");
                if(mode == "headless")
                    launch.dialog = settings::DialogMode::Headless;
                else if(mode == "native")
                    launch.dialog = settings::DialogMode::Native;
                else if(mode == "stdio")
                    launch.dialog = settings::DialogMode::Stdio;
                else if(mode == "tgui") {
#ifdef KRKR2_ENABLE_TGUI_DIALOG
                    if(settings.run.headless)
                        throw std::invalid_argument(
                            "--dialog=tgui requires a windowed game");
                    launch.dialog = settings::DialogMode::Tgui;
#else
                    throw std::invalid_argument(
                        "--dialog=tgui is not enabled in this build");
#endif
                } else if(mode != "auto")
                    throw std::invalid_argument(
                        "Invalid --dialog mode (see --help)");
            }
            if(parser.is_used("--dialog-result")) {
                if(launch.dialog != settings::DialogMode::Headless)
                    throw std::invalid_argument(
                        "--dialog-result requires --dialog=headless");
                const auto text = readOption(parser, "--dialog-result");
                const auto end = text.data() + text.size();
                int result = 0;
                const auto parsed = std::from_chars(text.data(), end, result);
                if(parsed.ec != std::errc{} || parsed.ptr != end)
                    throw std::invalid_argument(
                        "--dialog-result must be a signed 32-bit integer");
                launch.dialogResult = result;
            }
            if(launch.dialog == settings::DialogMode::Stdio &&
               (!launch.game || settings.run.headless || settings.run.control ||
                launch.probe || launch.help || launch.version ||
                launch.buildInfo || launch.listSettings))
                throw std::invalid_argument(
                    "--dialog=stdio requires a windowed game and exclusive "
                    "stdin/stdout (no --rpc or --probe)");
        }

        void setGame(settings::Settings &settings, const std::string &value) {
            if(settings.launch.game || value.empty())
                throw std::invalid_argument("Specify exactly one game path");
            settings.launch.game = std::filesystem::u8path(value);
        }

        long long parseFrames(const std::string &value) {
            if(value.empty())
                throw std::invalid_argument("Empty frame count");
            long long frames = 0;
            for(const char digit : value) {
                if(digit < '0' || digit > '9')
                    throw std::invalid_argument(
                        "Frame count must be a non-negative integer: " + value);
                frames = frames * 10 + (digit - '0');
                if(frames > 100000000)
                    throw std::invalid_argument("Frame count is too large");
            }
            return frames;
        }

        unsigned long long parseSeed(const std::string &value) {
            if(value.empty())
                throw std::invalid_argument("Empty seed");
            unsigned long long seed = 0;
            for(const char digit : value) {
                if(digit < '0' || digit > '9')
                    throw std::invalid_argument(
                        "Seed must be a non-negative integer: " + value);
                seed = seed * 10 + static_cast<unsigned>(digit - '0');
                if(seed > 0xFFFFFFFFull)
                    throw std::invalid_argument("Seed must fit in 32 bits");
            }
            return seed;
        }

        std::string parseLanguage(const std::string &value) {
            if(value.empty() || value.size() > 32)
                throw std::invalid_argument("Invalid language code: " + value);
            for(const char ch : value) {
                if(!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                     (ch >= '0' && ch <= '9') || ch == '_' || ch == '-'))
                    throw std::invalid_argument("Invalid language code: " +
                                                value);
            }
            return value;
        }

        void addScriptBackend(settings::Settings &settings,
                              const std::string &value) {
            if(value != "tjs2" && value != "ciallang")
                throw std::invalid_argument(
                    "Script backend must be tjs2 or ciallang: " + value);
            settings.launch.scriptBackend = value == "tjs2"
                ? settings::ScriptBackend::Tjs2
                : settings::ScriptBackend::Ciallang;
            settings.launch.engineOptions.push_back(
                { "-scriptbackend", value });
        }
    } // namespace

    settings::Settings Parse(const std::vector<std::string> &arguments) {
        auto split = SplitRawArguments(arguments);
        std::vector<std::string> tokens{ "krkr2" };
        tokens.insert(tokens.end(), split.parserArguments.begin(),
                      split.parserArguments.end());

        argparse::ArgumentParser parser("krkr2",
                                        std::string(krkr2::build::Version),
                                        argparse::default_arguments::none);
        configureParser(parser);
        try {
            parser.parse_args(tokens);
        } catch(const std::exception &error) {
            throw std::invalid_argument(error.what());
        }

        settings::Settings settings;
        settings.launch.engineOptions = std::move(split.engineOptions);
        BuildSettings(parser, settings);
        if(parser.is_used("--language"))
            settings.locale.userLanguage =
                parseLanguage(readOption(parser, "--language"));

        settings.launch.help = parser.get<bool>("--help");
        settings.launch.listSettings = parser.get<bool>("--list-settings");
        settings.launch.version = parser.get<bool>("--version");
        settings.launch.buildInfo = parser.get<bool>("--build-info");
        settings.run.headless = parser.get<bool>("--headless");
        settings.run.virtualClock = parser.get<bool>("--virtual-clock");

        if(parser.is_used("--game"))
            setGame(settings, readOption(parser, "--game"));
        if(parser.is_used("--xp3"))
            setGame(settings, readOption(parser, "--xp3"));
        if(parser.is_used("game"))
            setGame(settings, parser.get<std::string>("game"));

        if(parser.is_used("--script-backend"))
            addScriptBackend(settings, readOption(parser, "--script-backend"));

        auto &launch = settings.launch;
        if(parser.is_used("--log-dir")) {
            auto dir = readOption(parser, "--log-dir");
            if(dir.empty())
                throw std::invalid_argument("Empty log directory");
            launch.engineOptions.push_back(
                { "-log-dir",
                  std::filesystem::absolute(std::filesystem::u8path(dir))
                      .generic_u8string() });
        }
        for(const char *option : { "--log-max-size", "--log-max-files" }) {
            if(!parser.is_used(option))
                continue;
            const auto text = readOption(parser, option);
            unsigned value = 0;
            const unsigned limit =
                std::string(option) == "--log-max-size" ? 1024 : 100;
            const auto end = text.data() + text.size();
            const auto parsed = std::from_chars(text.data(), end, value);
            if(parsed.ec != std::errc{} || parsed.ptr != end || !value ||
               value > limit)
                throw std::invalid_argument(std::string("Invalid ") + option);
            launch.engineOptions.push_back(
                { option + 1, std::to_string(value) });
        }
        if(parser.is_used("--export-logs")) {
            auto zip =
                std::filesystem::u8path(readOption(parser, "--export-logs"));
            if(zip.extension() != ".zip")
                throw std::invalid_argument("Expected a .zip output path");
            launch.logArchive = std::filesystem::absolute(zip);
        }
        if(parser.get<bool>("--log-file") || parser.is_used("--log-dir") ||
           launch.logArchive) {
            const bool clear =
                std::any_of(launch.engineOptions.begin(),
                            launch.engineOptions.end(), [](const auto &option) {
                                return option.name == "-forcelog" &&
                                    option.value == "clear";
                            });
            launch.engineOptions.push_back(
                { "-forcelog", clear ? "clear" : "yes" });
        }

        if(parser.is_used("--loglevel")) {
            const auto level = readOption(parser, "--loglevel");
            settings.launch.logLevel = level;
            settings.launch.engineOptions.push_back({ "-loglevel", level });
        }

        if(parser.is_used("--rpc")) {
            const auto transport = readOption(parser, "--rpc");
            if(transport != "stdio")
                throw std::invalid_argument(
                    "Only --rpc=stdio is supported, got: " + transport);
            settings.run.control = true;
        }

        if(parser.is_used("--frames"))
            settings.run.frames = parseFrames(readOption(parser, "--frames"));
        if(parser.is_used("--seed"))
            settings.run.seed = parseSeed(readOption(parser, "--seed"));

        if(parser.is_used("--probe-image")) {
            auto id = readOption(parser, "--probe-image");
            if(id.size() != 1 || id[0] < '1' || id[0] > '9' ||
               parser.get<bool>("--probe"))
                throw std::invalid_argument(
                    "Expected image ID 1..9 without --probe");
            launch.probeImage = id[0] - '0';
        }
        launch.probe = launch.probeImage || parser.get<bool>("--probe");
        launch.probeImages = parser.get<bool>("--probe-images");
        if(launch.probeImages && !parser.get<bool>("--probe"))
            throw std::invalid_argument("--probe-images requires --probe");
        launch.launcherEvents = parser.is_used("--launcher-events");
        parseDialog(parser, settings);
        if(launch.probe || launch.launcherEvents) {
            if(!launch.game || settings.run.control || settings.run.headless ||
               settings.run.virtualClock || parser.is_used("--frames") ||
               parser.is_used("--seed") || launch.help || launch.listSettings ||
               launch.version || launch.buildInfo || launch.logArchive)
                throw std::invalid_argument("Launcher mode needs a game and "
                                            "conflicts with runtime controls");
            if(launch.launcherEvents) {
                const bool shared =
                    launch.dialog == settings::DialogMode::Stdio;
                if(launch.probe ||
                   readOption(parser, "--launcher-events") !=
                       (shared ? "dialog" : "stdio"))
                    throw std::invalid_argument(
                        "Use --launcher-events=dialog with --dialog=stdio, "
                        "or --launcher-events=stdio alone, without --probe");
            }
        }
        return settings;
    }

    std::string HelpText() {
        argparse::ArgumentParser parser("krkr2",
                                        std::string(krkr2::build::Version),
                                        argparse::default_arguments::none);
        configureParser(parser);
        return parser.help().str();
    }

    std::string ListSettings() { return ListSettingsSchema(); }

    const char *Usage() {
        return "Usage: krkr2 (--game PATH | --xp3 PATH | PATH) [options]\n"
               "Use --help for the full option list and --list-settings for "
               "the engine settings schema.\n";
    }
} // namespace krkr::launch
