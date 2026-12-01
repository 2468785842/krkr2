#include <SDL3/SDL_main.h>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>

#include "log/TVPInitLog.h"
#include "environ/ConfigManager/LocalHostServices.h"
#include "environ/headless/HeadlessHost.h"
#include "environ/launch/DesktopLaunch.h"
#include "environ/sdl3/SdlHost.h"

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

    const auto &headless = krkr::launch::DesktopHeadless();
    if(headless.headless) {
        krkr::headless::Options options;
        options.control = headless.control;
        options.frames = headless.frames;
        options.seed = static_cast<std::uint32_t>(headless.seed);
        return krkr::headless::Run(krkr::launch::DesktopTarget(), options);
    }
    return krkr::sdl::Run(krkr::launch::DesktopTarget());
}
