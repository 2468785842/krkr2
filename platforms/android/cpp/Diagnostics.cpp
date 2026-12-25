#include "JniStrings.h"
#include "TVPLogArchive.h"

#include <krkr2/BuildInfo.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    namespace fs = std::filesystem;

    void report(JNIEnv *env, const std::exception &error) {
        if(env->ExceptionCheck())
            return;
        auto type = env->FindClass("java/lang/IllegalArgumentException");
        if(!type)
            return;
        const auto constructor =
            env->GetMethodID(type, "<init>", "(Ljava/lang/String;)V");
        if(!constructor)
            return;
        const auto message =
            krkr::android::ToJava(env, std::string_view(error.what()));
        const auto exception =
            static_cast<jthrowable>(env->NewObject(type, constructor, message));
        if(exception)
            env->Throw(exception);
    }

    fs::path pathFromJava(JNIEnv *env, jstring value) {
        const auto text = krkr::android::FromJava(env, value);
        if(text.empty())
            throw std::invalid_argument("Missing path");
        return fs::u8path(text);
    }

    unsigned long logIndex(const fs::path &path) {
        const auto name = path.filename().u8string();
        if(name == "krkr.console.log")
            return 0;
        auto index = name.substr(std::string("krkr.console.").size());
        index.resize(index.size() - 4);
        return std::stoul(index);
    }

    std::vector<fs::path> findLogs(const fs::path &directory) {
        std::vector<fs::path> files;
        if(directory.empty() || !fs::is_directory(directory))
            return files;
        static const std::regex rotated(
            R"(krkr\.console\.([1-9][0-9]{0,2})\.log)");
        for(const auto &entry : fs::directory_iterator(directory)) {
            const auto &path = entry.path();
            if(entry.is_symlink() || !entry.is_regular_file())
                continue;
            const auto name = path.filename().u8string();
            std::smatch match;
            if(name == "krkr.console.log" ||
               (std::regex_match(name, match, rotated) &&
                std::stoul(match[1].str()) <= 100))
                files.push_back(path);
        }
        std::sort(files.begin(), files.end(),
                  [](const fs::path &left, const fs::path &right) {
                      return logIndex(left) < logIndex(right);
                  });
        return files;
    }
} // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_org_github_krkr2_EngineSettings_nativeGetBuildInfo(JNIEnv *env, jclass) {
    try {
        return krkr::android::ToJava(env, krkr2::build::Json());
    } catch(const std::exception &error) {
        report(env, error);
        return nullptr;
    }
}

extern "C" JNIEXPORT void JNICALL
Java_org_github_krkr2_EngineSettings_nativeExportDiagnostics(
    JNIEnv *env, jclass, jstring logDirectory, jstring output,
    jstring details) {
    try {
        const auto directory = krkr::android::FromJava(env, logDirectory);
        const auto files = directory.empty() ? std::vector<fs::path>{}
                                             : findLogs(fs::u8path(directory));
        nlohmann::json build = nlohmann::json::object();
        try {
            build = nlohmann::json::parse(krkr2::build::Json());
        } catch(...) {
            build = nlohmann::json::object();
        }
        nlohmann::json manifest = {
            { "schema", 1 },
            { "engine", build.value("version", "") },
            { "platform", "Android" },
            { "arch", build.value("target_arch", build.value("abi", "")) },
            { "revision", build.value("commit", "") },
            { "configuration", build.value("configuration", "") },
            { "sdl", "3.4.8" },
            { "host", "android-launcher" },
            { "source", files.empty() ? "manifest-only" : "session-logs" },
            { "logs_available", !files.empty() },
            { "build", build }
        };
        if(details) {
            const auto text = krkr::android::FromJava(env, details);
            if(!text.empty()) {
                auto extra = nlohmann::json::parse(text);
                if(extra.is_object()) {
                    if(extra.contains("device"))
                        manifest["device"] = extra["device"];
                    if(extra.contains("exit"))
                        manifest["exit"] = extra["exit"];
                }
            }
        }
        TVPExportLogArchive(
            pathFromJava(env, output), files,
            manifest.dump(2, ' ', false,
                          nlohmann::json::error_handler_t::replace),
            true);
    } catch(const std::exception &error) {
        report(env, error);
    }
}