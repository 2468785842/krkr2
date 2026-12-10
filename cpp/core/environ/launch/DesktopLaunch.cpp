#include "DesktopLaunch.h"
#include "DesktopSettings.h"
#include "LaunchOptions.h"

#include "tjsCommHead.h"
#include "ConfigManager/GlobalConfigManager.h"
#include "SysInitIntf.h"
#include "log/TVPInitLog.h"
#include "tjsString.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <utility>

int TVPCheckArchive(const ttstr &localname);

namespace krkr::launch {
    namespace {
        std::string target;
        int exitCode = 0;
        std::string launchError;
        RunOptions run;

        void fail(const std::string &message) {
            exitCode = 2;
            launchError = message;
            std::fprintf(stderr, "krkr2: %s\n", message.c_str());
            std::fflush(stderr);
        }
    } // namespace

    int PrepareDesktopLaunch(int argc, char **argv,
                             const PrepareHost &prepareHost) {
        target.clear();
        launchError.clear();
        exitCode = 0;
        run = {};
        try {
            std::vector<std::string> arguments;
            for(int i = 1; i < argc; ++i)
                arguments.emplace_back(argv[i]);
            auto options = Parse(arguments);
            if(options.help) {
                std::fputs(Usage(), stdout);
                return 0;
            }
            if(options.listSettings) {
                std::fputs(ListDesktopSettings().c_str(), stdout);
                return 0;
            }
            if(!options.game) {
                fail("Launch requires --game PATH");
                std::fputs(Usage(), stderr);
                return exitCode;
            }
            // Archive validation below logs, and control mode owns stdout from
            // here on. Redirect before anything can write a startup line.
            if(options.control)
                TVPRedirectLogsToStderr();
            target = ResolveTarget(*options.game).generic_u8string();
            run.headless = options.headless;
            run.control = options.control;
            run.frames = options.frames;
            run.seed = options.seed;
            run.virtualClock = options.virtualClock;
            if(prepareHost)
                prepareHost(options.host);
            for(const auto &option : options.engineOptions)
                TVPSetCommandLine(ttstr(option.name).c_str(),
                                  ttstr(option.value));
            if(!ValidateDesktopArchive())
                return exitCode;
            iSysConfigManager::SetLaunchOverrides(std::move(options.settings));
            return -1;
        } catch(const std::exception &error) {
            fail(error.what());
            return exitCode;
        }
    }

    const std::string &DesktopTarget() { return target; }
    int DesktopExitCode() { return exitCode; }
    const std::string &DesktopLaunchError() { return launchError; }
    const RunOptions &DesktopRunOptions() { return run; }

    bool ValidateDesktopArchive() {
        if(target.empty())
            return true;
        try {
            if(std::filesystem::is_directory(std::filesystem::u8path(target))) {
                // Recheck after parsing, before scheduling the game.
                if(std::filesystem::is_regular_file(
                       std::filesystem::u8path(target) / "startup.tjs"))
                    return true;
            } else if(TVPCheckArchive(ttstr(target)) == 1) {
                return true;
            }
            fail("No startup.tjs in launch target: " + target);
        } catch(const std::exception &error) {
            fail(error.what());
        } catch(...) {
            fail("Cannot read launch target: " + target);
        }
        return false;
    }
} // namespace krkr::launch
