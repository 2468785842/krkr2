#include "AndroidActivity.h"
#include "services/WritableStorage.h"
#include "launch/DesktopLaunch.h"
#include "log/TVPInitLog.h"
#include "log/TVPFileLog.h"
#include "log/TVPLog.h"
#include "sdl3/NativeDialogs.h"
#include "sdl3/SdlHost.h"

#include <memory>
#include <SDL3/SDL_main.h>
#include <android/log.h>
extern "C" {
#include <libavcodec/jni.h>
}

int SDL_main(int, char **) {
    using namespace krkr::android;
    try {
        ActivityCall call;
        if(!call)
            throw std::runtime_error(
                "SDL did not provide the Android activity");
        auto *env = call.Environment();
        auto tokens = static_cast<jobjectArray>(env->CallObjectMethod(
            call.Activity(),
            call.Method("launchArguments", "()[Ljava/lang/String;")));
        call.Check();
        // SDL's default argv bridge uses Modified UTF-8. Take the UTF-16
        // strings directly so supplementary characters survive in paths.
        auto arguments = FromJava(env, tokens);
        arguments.insert(arguments.begin(), "krkr2");
        std::vector<char *> argv;
        for(auto &argument : arguments)
            argv.push_back(argument.data());
        const auto argc = static_cast<int>(argv.size());
        argv.push_back(nullptr);
        TVPInitLogging({ TVPLogInitLevel::Info, nullptr,
                         TVPExtractLogLevelFromArgv(argc, argv.data()) });

        const auto logDirectory = static_cast<jstring>(env->CallObjectMethod(
            call.Activity(),
            call.Method("launchLogDirectory", "()Ljava/lang/String;")));
        call.Check();
        const auto logPath = FromJava(env, logDirectory);
        if(!logPath.empty() &&
           !TVPStartFileLog(std::filesystem::u8path(logPath), false))
            __android_log_write(ANDROID_LOG_ERROR, "KrKr2",
                                "Cannot open savedata log");
        TVPLog(TVPLogLevel::Info, "startup", "Android native startup");

        const auto *files = SDL_GetAndroidInternalStoragePath();
        if(!files)
            throw std::runtime_error("Cannot open Android runtime storage");
        JavaVM *vm = nullptr;
        if(env->GetJavaVM(&vm) == JNI_OK)
            av_jni_set_java_vm(vm, nullptr);

        krkr::host::ScopedWritableStorage storage(
            std::make_shared<krkr::host::LocalWritableStorage>(files));
        const auto result =
            krkr::launch::PrepareDesktopLaunch(argc, argv.data());
        if(result < 0) {
            const auto exit = krkr::sdl::Run(krkr::launch::DesktopTarget());
            TVPWriteFileLog(exit == 0 ? TVPLogLevel::Info : TVPLogLevel::Error,
                            "startup",
                            "Engine exit code: " + std::to_string(exit));
            return exit;
        }
        if(result != 0) {
            TVPLog(TVPLogLevel::Error, "startup",
                   krkr::launch::DesktopLaunchError());
            krkr::sdl::ShowMessage(krkr::launch::DesktopLaunchError(), "KrKr2",
                                   {});
        }
        return result;
    } catch(const std::exception &error) {
        __android_log_write(ANDROID_LOG_ERROR, "KrKr2", error.what());
        TVPWriteFileLog(TVPLogLevel::Error, "startup", error.what());
        krkr::sdl::ShowMessage(error.what(), "KrKr2", {});
        return 1;
    }
}
