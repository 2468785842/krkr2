#include <SDL3/SDL_main.h>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>

#include "log/TVPInitLog.h"
#include "services/LocalHostServices.h"
#include "headless/HeadlessHost.h"
#include "launch/DesktopLaunch.h"
#include "sdl3/SdlHost.h"

int main(int argc, char **argv) {
    TVPLoggingOptions logging;
    logging.log_level = TVPExtractLogLevelFromArgv(argc, argv);
    TVPInitLogging(logging);
    std::unique_ptr<krkr::host::LocalServices> services;
    const auto prepare = [&](krkr::launch::DesktopHost) {
        services = krkr::sdl::CreateHostServices();
    };
    const int status = krkr::launch::PrepareDesktopLaunch(argc, argv, prepare);
    if(status >= 0)
        return status;

    const auto &run = krkr::launch::DesktopRunOptions();
    if(run.headless) {
        krkr::headless::Options options;
        options.control = run.control;
        options.frames = run.frames;
        options.seed = static_cast<std::uint32_t>(run.seed.value_or(0));
        return krkr::launch::FinishDesktopLaunch(
            krkr::headless::Run(krkr::launch::DesktopTarget(), options));
    }
    return krkr::launch::FinishDesktopLaunch(
        krkr::sdl::Run(krkr::launch::DesktopTarget(), run));
}
