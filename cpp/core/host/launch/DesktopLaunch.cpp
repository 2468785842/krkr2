#include "DesktopLaunch.h"
#include "LaunchTarget.h"
#include "cli/LaunchParser.h"

#include "tjsCommHead.h"
#include "SysInitIntf.h"
#include "log/TVPInitLog.h"
#include "tjsString.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <utility>

int TVPCheckArchive(const ttstr &localname);

namespace krkr::launch {
    namespace {
        std::string target;
        int exitCode = 0;
        std::string launchError;
        std::shared_ptr<const settings::Settings> desktopSettings;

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
            if(!options.launch.game) {
                fail("Launch requires --game PATH");
                std::fputs(Usage(), stderr);
                return exitCode;
            }
            // Archive validation below logs, and control mode owns stdout from
            // here on. Redirect before anything can write a startup line.
            if(options.run.control)
                TVPRedirectLogsToStderr();
            target = ResolveTarget(*options.launch.game).generic_u8string();
            desktopSettings =
                std::make_shared<const settings::Settings>(std::move(options));
            settings::SetActiveSettings(desktopSettings);
            if(prepareHost)
                prepareHost(desktopSettings->launch.host);
            for(const auto &option : desktopSettings->launch.engineOptions)
                TVPSetCommandLine(ttstr(option.name).c_str(),
                                  ttstr(option.value));
            if(!ValidateDesktopArchive())
                return exitCode;
            return -1;
        } catch(const std::exception &error) {
            fail(error.what());
            return exitCode;
        }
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
