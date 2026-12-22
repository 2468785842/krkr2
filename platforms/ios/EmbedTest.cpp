// Desktop check of the iOS bridge: start a game through the same C calls the
// host app uses, then run a list of actions:
//   krkr2_embed_test RESOURCES WRITABLE GAME [ACTION]...
// ACTION: restart:GAME | click:X,Y | rclick:X,Y | step:N | shot:FILE.bmp | text | screen | eval:SCRIPT
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <string>
#include <thread>

extern "C" {
char *krkr2_ios_start(const char *, const char *, const char *);
char *krkr2_ios_command(const char *, const char *);
void krkr2_ios_step(int);
int krkr2_ios_live();
char *krkr2_ios_error();
void krkr2_ios_stop();
void krkr2_ios_abort();
void krkr2_ios_free(char *);
}

// KRKR2_ABORT_AFTER_MS: give up on the game that long after each start (as
// the host app does with a game stuck starting).
static void AbortLater() {
    if(const char *ms = std::getenv("KRKR2_ABORT_AFTER_MS")) {
        const int wait = std::atoi(ms);
        std::thread([wait] {
            std::this_thread::sleep_for(std::chrono::milliseconds(wait));
            krkr2_ios_abort();
            std::printf("abort requested\n");
        }).detach();
    }
}

static void Run(const std::string &method, const std::string &params) {
    char *reply = krkr2_ios_command(method.c_str(), params.c_str());
    std::printf("%s %s -> %s\n", method.c_str(), params.c_str(), reply);
    krkr2_ios_free(reply);
}

static std::string Quote(const std::string &text) {
    std::string out = "\"";
    for(char c : text) {
        if(c == '"' || c == '\\')
            out += '\\';
        out += c;
    }
    return out + "\"";
}

int main(int argc, char **argv) {
    if(argc < 4) {
        std::fprintf(stderr, "usage: %s RESOURCES WRITABLE GAME [ACTION]...\n", argv[0]);
        return 2;
    }
    AbortLater();
    if(char *error = krkr2_ios_start(argv[1], argv[2], argv[3])) {
        std::printf("start failed: %s\n", error);
        krkr2_ios_free(error);
        // Go on to a restart action, if any (the host app opens another).
    } else {
        std::printf("started\n");
    }
    for(int i = 4; i < argc; ++i) {
        const std::string action = argv[i];
        // A game that ended takes no more actions until another starts.
        if(!krkr2_ios_live() && action.rfind("restart:", 0) != 0)
            continue;
        const auto colon = action.find(':');
        const std::string name = action.substr(0, colon);
        const std::string arg = colon == std::string::npos ? "" : action.substr(colon + 1);
        if(name == "click" || name == "rclick") {
            const auto comma = arg.find(',');
            Run("click", "{\"x\":" + arg.substr(0, comma) + ",\"y\":" + arg.substr(comma + 1) +
                             (name == "rclick" ? ",\"button\":\"right\"}" : "}"));
        } else if(name == "tap") {
            const auto comma = arg.find(',');
            const std::string at = "\"x\":" + arg.substr(0, comma) + ",\"y\":" + arg.substr(comma + 1);
            Run("pointer", "{\"phase\":\"down\"," + at + "}");
            Run("pointer", "{\"phase\":\"up\",\"click\":true," + at + "}");
        } else if(name == "play") {
            // N frames in real time (one per 1/60 s), as the host app runs.
            for(int n = std::atoi(arg.c_str()); n > 0 && krkr2_ios_live(); --n) {
                krkr2_ios_step(1);
                std::this_thread::sleep_for(std::chrono::microseconds(16667));
            }
            std::printf("played %s\n", arg.c_str());
        } else if(name == "type") {
            // UTF-8 text, one keypress per UTF-16 unit (as the host app).
            std::u16string units;
            for(size_t i = 0; i < arg.size();) {
                unsigned char c = arg[i];
                char32_t cp; int len;
                if(c < 0x80) { cp = c; len = 1; }
                else if((c >> 5) == 6) { cp = c & 0x1f; len = 2; }
                else if((c >> 4) == 14) { cp = c & 0x0f; len = 3; }
                else { cp = c & 0x07; len = 4; }
                for(int k = 1; k < len; ++k) cp = (cp << 6) | (arg[i + k] & 0x3f);
                i += len;
                if(cp > 0xffff) { cp -= 0x10000; units += char16_t(0xd800 + (cp >> 10)); units += char16_t(0xdc00 + (cp & 0x3ff)); }
                else units += char16_t(cp);
            }
            for(char16_t u : units)
                Run("keypress", "{\"code\":" + std::to_string(int(u)) + "}");
        } else if(name == "key") {
            Run("key", "{\"vk\":" + arg + ",\"down\":true}");
            Run("key", "{\"vk\":" + arg + ",\"down\":false}");
        } else if(name == "restart") {
            // Close this game and open another in the same process, as the
            // host app does when the player picks a second game.
            if(char *error = krkr2_ios_error()) {
                std::printf("ended with error: %s\n", error);
                krkr2_ios_free(error);
            }
            krkr2_ios_stop();
            std::printf("stopped\n");
            if(char *error = krkr2_ios_start(argv[1], argv[2], arg.c_str())) {
                std::printf("restart failed: %s\n", error);
                krkr2_ios_free(error);
                return 1;
            }
            std::printf("restarted %s\n", arg.c_str());
        } else if(name == "step") {
            krkr2_ios_step(std::atoi(arg.c_str()));
            std::printf("stepped %s\n", arg.c_str());
        } else if(name == "shot") {
            Run("screenshot", "{\"path\":" + Quote(arg) + "}");
        } else if(name == "text") {
            Run("text", "");
        } else if(name == "screen") {
            Run("screen_text", "{}");
        } else if(name == "eval") {
            Run("eval", "{\"script\":" + Quote(arg) + "}");
        }
    }
    std::printf("live=%d\n", krkr2_ios_live());
    if(char *error = krkr2_ios_error()) {
        std::printf("ended with error: %s\n", error);
        krkr2_ios_free(error);
    }
    krkr2_ios_stop();
    std::printf("stopped cleanly\n");
    return 0;
}
