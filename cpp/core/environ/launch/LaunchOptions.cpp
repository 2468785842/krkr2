#include "LaunchOptions.h"
#include "DesktopSettings.h"

#include <stdexcept>

namespace krkr::launch {
    namespace {
        void setGame(LaunchOptions &options, const std::string &value) {
            if(options.game || value.empty())
                throw std::invalid_argument("Specify exactly one game path");
            options.game = std::filesystem::u8path(value);
        }

        EngineOption engineOption(const std::string &argument) {
            if(argument.size() < 2 || argument[0] != '-' || argument[1] == '-')
                throw std::invalid_argument(
                    "Expected an engine option: -name[=value]");
            const auto equal = argument.find('=');
            auto name = argument.substr(0, equal);
            if(name.size() < 2)
                throw std::invalid_argument("Empty engine option name");
            return { name,
                     equal == std::string::npos ? "yes"
                                                : argument.substr(equal + 1) };
        }

        // Both backends are linked into one binary; this is the per-run choice.
        void addScriptBackend(LaunchOptions &options,
                              const std::string &value) {
            if(value != "tjs2" && value != "ciallang")
                throw std::invalid_argument(
                    "Script backend must be tjs2 or ciallang: " + value);
            options.engineOptions.push_back({ "-scriptbackend", value });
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
    } // namespace

    LaunchOptions Parse(const std::vector<std::string> &arguments,
                        DesktopHost defaultHost) {
        LaunchOptions options;
        options.host = defaultHost;
        bool engineOnly = false;
        bool hostSpecified = false;
        for(std::size_t i = 0; i < arguments.size(); ++i) {
            const auto &arg = arguments[i];
            if(engineOnly) {
                options.engineOptions.push_back(engineOption(arg));
            } else if(arg == "--") {
                engineOnly = true;
            } else if(arg == "--help" || arg == "-h") {
                options.help = true;
            } else if(arg == "--list-settings") {
                options.listSettings = true;
            } else if(arg == "--set") {
                if(i + 1 == arguments.size())
                    throw std::invalid_argument("Expected --set KEY=VALUE");
                AddDesktopSetting(options.settings, arguments[++i]);
            } else if(arg.rfind("--set=", 0) == 0) {
                AddDesktopSetting(options.settings, arg.substr(6));
            } else if(arg == "--script-backend") {
                if(i + 1 == arguments.size())
                    throw std::invalid_argument(
                        "Expected --script-backend NAME");
                addScriptBackend(options, arguments[++i]);
            } else if(arg.rfind("--script-backend=", 0) == 0) {
                addScriptBackend(options, arg.substr(17));
            } else if(arg == "--headless") {
                options.headless = true;
            } else if(arg == "--virtual-clock") {
                options.virtualClock = true;
            } else if(arg == "--rpc=stdio") {
                options.control = true;
            } else if(arg.rfind("--rpc=", 0) == 0) {
                throw std::invalid_argument(
                    "Only --rpc=stdio is supported, got: " + arg.substr(6));
            } else if(arg.rfind("--frames=", 0) == 0) {
                options.frames = parseFrames(arg.substr(9));
            } else if(arg == "--frames") {
                if(i + 1 == arguments.size())
                    throw std::invalid_argument("Expected --frames N");
                options.frames = parseFrames(arguments[++i]);
            } else if(arg == "--language") {
                if(i + 1 == arguments.size())
                    throw std::invalid_argument("Expected --language CODE");
                options.language = parseLanguage(arguments[++i]);
            } else if(arg.rfind("--language=", 0) == 0) {
                options.language = parseLanguage(arg.substr(11));
            } else if(arg.rfind("--seed=", 0) == 0) {
                options.seed = parseSeed(arg.substr(7));
            } else if(arg == "--seed") {
                if(i + 1 == arguments.size())
                    throw std::invalid_argument("Expected --seed N");
                options.seed = parseSeed(arguments[++i]);
            } else if(arg.rfind("--host=", 0) == 0) {
                if(hostSpecified)
                    throw std::invalid_argument("Specify at most one host");
                hostSpecified = true;
                if(arg == "--host=sdl3")
                    options.host = DesktopHost::SDL3;
                else
                    throw std::invalid_argument("Unknown desktop host: " +
                                                arg.substr(7));
            } else if(arg == "--game" || arg == "--xp3") {
                if(i + 1 == arguments.size() || arguments[i + 1].empty() ||
                   arguments[i + 1][0] == '-')
                    throw std::invalid_argument("Missing game path after " +
                                                arg);
                setGame(options, arguments[++i]);
            } else if(arg.rfind("--game=", 0) == 0 ||
                      arg.rfind("--xp3=", 0) == 0) {
                setGame(options, arg.substr(arg.find('=') + 1));
            } else if(arg == "-loglevel" || arg == "--loglevel") {
                if(i + 1 == arguments.size() || arguments[i + 1].empty() ||
                   arguments[i + 1][0] == '-')
                    throw std::invalid_argument("Missing log level");
                options.engineOptions.push_back(
                    { "-loglevel", arguments[++i] });
            } else if(arg.rfind("--loglevel=", 0) == 0) {
                options.engineOptions.push_back(
                    { "-loglevel", arg.substr(11) });
            } else if(arg.rfind("--", 0) == 0) {
                throw std::invalid_argument("Unknown launch option: " + arg);
            } else if(!arg.empty() && arg[0] == '-') {
                options.engineOptions.push_back(engineOption(arg));
            } else {
                setGame(options, arg);
            }
        }
        if(options.language)
            options.settings["user_language"] = *options.language;
        const auto renderer = options.settings.find("renderer");
        if(options.host == DesktopHost::SDL3 &&
           renderer != options.settings.end() &&
           renderer->second != "software" && renderer->second != "hardware")
            throw std::invalid_argument(
                "SDL3 requires renderer=software or renderer=hardware");
        return options;
    }

    std::filesystem::path ResolveTarget(const std::filesystem::path &input) {
        namespace fs = std::filesystem;
        if(input.empty())
            throw std::invalid_argument("Empty game path");
        const auto path = fs::absolute(input).lexically_normal();
        if(fs::is_directory(path)) {
            if(fs::is_regular_file(path / "startup.tjs"))
                return path / "";
            if(fs::is_regular_file(path / "data.xp3"))
                return path / "data.xp3";
            throw std::invalid_argument(
                "Game directory needs startup.tjs or data.xp3: " +
                path.u8string());
        }
        if(!fs::is_regular_file(path))
            throw std::invalid_argument(
                "Game path is not a regular file or directory: " +
                path.u8string());
        return path;
    }

    const char *Usage() {
        return "Usage: krkr2 (--game PATH | --xp3 PATH | PATH) [--set "
               "KEY=VALUE] "
               "[-- -name=value ...]\n"
               "PATH: game directory (startup.tjs or data.xp3), or a supported "
               "archive.\n"
               "  --host=NAME    Select sdl3 (the default host)\n"
               "  --script-backend=NAME  Run scripts on tjs2 (default) or "
               "ciallang\n"
               "  --headless     Run without a window, display or audio "
               "device\n"
               "  --rpc=stdio    Serve the JSON-RPC control channel on stdio "
               "(windowed or headless)\n"
               "  --frames N     Stop after N frames\n"
               "  --seed N       Run deterministically with this seed\n"
               "  --virtual-clock  Advance one fixed clock step per frame "
               "(windowed too)\n"
               "  --language CODE  Override the message language (e.g. zh_cn)\n"
               "  --set KEY=VALUE  Override a setting for this run "
               "(repeatable)\n"
               "  --list-settings  List desktop setting keys and values\n"
               "  -h, --help       Show this help without opening a window\n";
    }
} // namespace krkr::launch
