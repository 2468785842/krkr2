#include "tjsCommHead.h"
#include "AndroidActivity.h"
#include "MenuItemImpl.h"
#include "NativeDialogs.h"
#include "sdl3/MenuBridge.h"
#include "sdl3/SdlHost.h"
#include "launch/cli/SettingSpec.h"

#include <android/log.h>
#include <functional>
#include <mutex>
#include <nlohmann/json.hpp>
#include <utility>

namespace {
    using namespace krkr::android;
    enum class DialogMode { Message, Text, Menu, Open, Save };

    std::pair<int, std::string>
    Dialog(DialogMode mode, const std::string &title, const std::string &text,
           const std::string &initial, const std::vector<std::string> &labels) {
        try {
            ActivityCall call;
            if(call) {
                auto *env = call.Environment();
                auto method = call.Method(
                    "showEngineDialog",
                    "(ILjava/lang/String;Ljava/lang/String;Ljava/lang/String;"
                    "[Ljava/lang/String;)[Ljava/lang/String;");
                auto result = static_cast<jobjectArray>(env->CallObjectMethod(
                    call.Activity(), method, static_cast<jint>(mode),
                    ToJava(env, std::string_view(title)),
                    ToJava(env, std::string_view(text)),
                    ToJava(env, std::string_view(initial)),
                    ToJava(env, labels)));
                call.Check();
                auto values = FromJava(env, result);
                if(values.size() == 2)
                    return { std::stoi(values[0]), std::move(values[1]) };
            }
        } catch(const std::exception &error) {
            __android_log_write(ANDROID_LOG_ERROR, "KrKr2", error.what());
        }
        return { -1, {} };
    }

    // JNI only queues values. Window and TJS lifetimes belong to the engine
    // thread, including during nested modal message loops.
    using MenuRequest = std::function<void(tTJSNI_Window *)>;
    std::mutex menuMutex;
    std::vector<MenuRequest> menuRequests;
    bool panelOpen = false;
    bool refreshPanel = false;

    void Queue(MenuRequest request) {
        std::lock_guard<std::mutex> lock(menuMutex);
        menuRequests.emplace_back(std::move(request));
    }

    bool ApplySettings(const std::vector<std::string> &values) {
        if(values.size() % 2)
            return false;
        std::vector<std::pair<std::string, std::string>> applied;
        try {
            for(std::size_t i = 0; i < values.size(); i += 2) {
                auto previous = krkr::sdl::GameSettingValue(values[i]);
                if(previous.empty() ||
                   !krkr::sdl::ApplyGameSetting(values[i], values[i + 1]))
                    break;
                applied.emplace_back(values[i], std::move(previous));
            }
        } catch(const std::exception &error) {
            __android_log_write(ANDROID_LOG_ERROR, "KrKr2", error.what());
        }
        if(applied.size() * 2 == values.size())
            return true;
        for(auto it = applied.rbegin(); it != applied.rend(); ++it)
            if(!krkr::sdl::ApplyGameSetting(it->first, it->second))
                __android_log_print(ANDROID_LOG_ERROR, "KrKr2",
                                    "Cannot restore %s", it->first.c_str());
        return false;
    }

    void PushKey(const std::string &name) {
        auto *window = SDL_GetKeyboardFocus();
        if(!window)
            return;
        const auto code = SDL_GetScancodeFromName(name.c_str());
        if(code == SDL_SCANCODE_UNKNOWN)
            return;
        SDL_Event key{};
        key.type = SDL_EVENT_KEY_DOWN;
        key.common.timestamp = SDL_GetTicksNS();
        key.key.windowID = SDL_GetWindowID(window);
        key.key.scancode = code;
        key.key.key = SDL_GetKeyFromScancode(code, SDL_KMOD_NONE, false);
        key.key.down = true;
        if(SDL_PushEvent(&key)) {
            key.type = SDL_EVENT_KEY_UP;
            key.key.down = false;
            SDL_PushEvent(&key);
        }
    }
} // namespace

namespace krkr::android {
    void PumpGameMenu(tTJSNI_Window *foreground) {
        std::vector<MenuRequest> pending;
        {
            std::lock_guard<std::mutex> lock(menuMutex);
            pending.swap(menuRequests);
        }
        for(auto &request : pending) {
            try {
                request(foreground);
            } catch(const std::exception &error) {
                __android_log_write(ANDROID_LOG_ERROR, "KrKr2", error.what());
            }
        }
        try {
            if(!panelOpen)
                return;
            auto snapshot = menu::Poll(foreground, refreshPanel);
            if(!snapshot)
                return;
            ActivityCall call;
            if(!call)
                return;
            if(refreshPanel) {
                auto &live = (*snapshot)["live"];
                live = nlohmann::json::array();
                for(const auto &spec : launch::SettingSpecs()) {
                    if(!sdl::GameSettingValue(std::string(spec.id)).empty())
                        live.push_back(spec.id);
                }
            }
            auto *env = call.Environment();
            auto method = call.Method("onGameMenu", "(Ljava/lang/String;)V");
            env->CallVoidMethod(
                call.Activity(), method,
                ToJava(env, std::string_view(snapshot->dump())));
            call.Check();
            refreshPanel = false;
        } catch(const std::exception &error) {
            __android_log_write(ANDROID_LOG_ERROR, "KrKr2", error.what());
        }
    }

    void NotifyFirstFrame() {
        try {
            ActivityCall call;
            auto *env = call.Environment();
            if(!call || !env)
                return;
            auto method = call.Method("onFirstFramePresented", "()V");
            env->CallVoidMethod(call.Activity(), method);
            call.Check();
        } catch(const std::exception &error) {
            __android_log_write(ANDROID_LOG_WARN, "KrKr2", error.what());
        }
    }
} // namespace krkr::android

extern "C" JNIEXPORT void JNICALL
Java_org_github_krkr2_GameActivity_setPanelOpen(JNIEnv *, jobject,
                                                jboolean open) {
    Queue([open](tTJSNI_Window *) {
        panelOpen = refreshPanel = open;
        krkr::sdl::SetGameMenuOpen(panelOpen);
    });
}

extern "C" JNIEXPORT void JNICALL
Java_org_github_krkr2_GameActivity_selectGameItem(JNIEnv *, jobject,
                                                  jlong session, jlong window,
                                                  jlong version, jlong id) {
    Queue([=](tTJSNI_Window *foreground) {
        if(panelOpen && foreground)
            krkr::menu::Click(foreground, session, window, version, id);
    });
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_github_krkr2_GameActivity_applyGameSettings(JNIEnv *env, jobject,
                                                     jobjectArray pairs) {
    try {
        Queue([values = krkr::android::FromJava(env, pairs)](tTJSNI_Window *) {
            const bool success = ApplySettings(values);
            krkr::android::ActivityCall call;
            if(call) {
                auto method = call.Method("onGameSettingsApplied", "(Z)V");
                call.Environment()->CallVoidMethod(
                    call.Activity(), method, success ? JNI_TRUE : JNI_FALSE);
                call.Check();
            }
        });
        return JNI_TRUE;
    } catch(const std::exception &error) {
        __android_log_write(ANDROID_LOG_ERROR, "KrKr2", error.what());
        return JNI_FALSE;
    }
}

extern "C" JNIEXPORT void JNICALL
Java_org_github_krkr2_GameActivity_requestGameClose(JNIEnv *, jobject) {
    Queue([](tTJSNI_Window *) {
        SDL_Event event{};
        event.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&event);
    });
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_github_krkr2_GameActivity_requestGameKey(JNIEnv *env, jobject,
                                                  jstring name) {
    if(!SDL_WasInit(SDL_INIT_VIDEO))
        return JNI_FALSE;
    try {
        Queue([key = krkr::android::FromJava(env, name)](tTJSNI_Window *) {
            PushKey(key);
        });
        return JNI_TRUE;
    } catch(const std::exception &error) {
        __android_log_write(ANDROID_LOG_ERROR, "KrKr2", error.what());
        return JNI_FALSE;
    }
}

namespace krkr::sdl {
    // Dialogs are owned by the Java UI thread and dismissed on Activity pause.
    void PumpNativeDialogs() {}
    void CloseNativeDialogs() {}

    void ShowPopupMenu(tTJSNI_MenuItem *root) {
        if(!root)
            return;
        const auto items = menu::PopupItems(root);
        if(items.empty())
            return;
        ttstr title;
        root->GetCaption(title);
        const auto result =
            Dialog(DialogMode::Menu, title.AsU8String(), items.dump(), {}, {});
        if(result.first == 0 && !result.second.empty())
            menu::ClickPopup(root, std::stoull(result.second));
    }

    std::string ShowFileSelector(const std::string &title,
                                 const std::string &filename,
                                 const std::string &directory, bool save) {
        return Dialog(save ? DialogMode::Save : DialogMode::Open, title,
                      directory, filename, {})
            .second;
    }

    int ShowMessage(const std::string &text, const std::string &caption,
                    const std::vector<std::string> &buttons) {
        return Dialog(DialogMode::Message, caption, text, {}, buttons).first;
    }

    int ShowInputBox(std::string &text, const std::string &caption,
                     const std::string &prompt,
                     const std::vector<std::string> &buttons) {
        auto result = Dialog(DialogMode::Text, caption, prompt, text, buttons);
        if(result.first == 0)
            text = std::move(result.second);
        return result.first;
    }
} // namespace krkr::sdl

void TVPShowPopMenu(tTJSNI_MenuItem *menu) { krkr::sdl::ShowPopupMenu(menu); }

std::string TVPShowFileSelector(const std::string &title,
                                const std::string &filename,
                                std::string directory, bool save) {
    return krkr::sdl::ShowFileSelector(title, filename, directory, save);
}

// SDL's pinned static Android build exposes this internal dispatch function
// within libkrkr2. It assigns keyboard focus and owns queued string storage.
extern "C" void SDL_SendKeyboardText(const char *text);

extern "C" JNIEXPORT void JNICALL
Java_org_libsdl_app_KrkrTextInput_commit(JNIEnv *env, jclass, jstring text) {
    try {
        const auto utf8 = krkr::android::FromJava(env, text);
        if(utf8.find('\0') == std::string::npos)
            SDL_SendKeyboardText(utf8.c_str());
    } catch(const std::exception &error) {
        __android_log_write(ANDROID_LOG_WARN, "KrKr2", error.what());
    }
}
