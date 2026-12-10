#include "JniStrings.h"
#include "launch/LaunchTarget.h"
#include "launch/cli/LaunchParser.h"

#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    using namespace krkr::android;

    void report(JNIEnv *env, const std::exception &error) {
        if(env->ExceptionCheck())
            return;
        auto type = env->FindClass("java/lang/IllegalArgumentException");
        if(!type)
            return;
        auto constructor =
            env->GetMethodID(type, "<init>", "(Ljava/lang/String;)V");
        auto message = ToJava(env, std::string_view(error.what()));
        auto exception =
            static_cast<jthrowable>(env->NewObject(type, constructor, message));
        if(exception)
            env->Throw(exception);
    }
} // namespace

extern "C" JNIEXPORT jobjectArray JNICALL
Java_org_github_krkr2_EngineSettings_schema(JNIEnv *env, jclass) {
    try {
        std::istringstream input(krkr::launch::ListSettings());
        std::vector<std::string> rows;
        for(std::string line; std::getline(input, line);)
            rows.push_back(std::move(line));
        return ToJava(env, rows);
    } catch(const std::exception &error) {
        report(env, error);
        return nullptr;
    }
}

extern "C" JNIEXPORT void JNICALL
Java_org_github_krkr2_EngineSettings_checkLaunch(JNIEnv *env, jclass,
                                                 jobjectArray arguments) {
    try {
        const auto settings = krkr::launch::Parse(FromJava(env, arguments));
        if(settings.launch.game)
            krkr::launch::ResolveTarget(*settings.launch.game);
    } catch(const std::exception &error) {
        report(env, error);
    }
}
