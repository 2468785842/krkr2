#include "LauncherEvents.h"
#include "DialogChannel.h"
#include "dialog/Win32DialogStdio.h"
#include "sdl3/MenuBridge.h"
#include <nlohmann/json.hpp>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#ifndef _WIN32
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#ifdef __APPLE__
#include <fcntl.h>
#endif
#include <unistd.h>
#else
#include <io.h>
#include <windows.h>
#endif
namespace krkr::launch {
    namespace {
        // Only read the launcher's pipe. A user running the CLI in a terminal
        // should never have keystrokes consumed by the event stream.
        int ReadCommands(char *buffer, int size) {
#ifdef _WIN32
            HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
            DWORD available = 0, read = 0;
            if(GetFileType(input) != FILE_TYPE_PIPE ||
               !PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr))
                return -1;
            if(!available)
                return 0;
            if(!ReadFile(input, buffer, (std::min)(DWORD(size), available),
                         &read, nullptr))
                return -1;
            return static_cast<int>(read);
#else
            struct stat info{};
            if(fstat(STDIN_FILENO, &info) != 0 || !S_ISFIFO(info.st_mode))
                return -1;
            pollfd input{ STDIN_FILENO, POLLIN, 0 };
            if(poll(&input, 1, 0) <= 0)
                return 0;
            const auto n = read(STDIN_FILENO, buffer, size);
            return n > 0 ? static_cast<int>(n) : -1;
#endif
        }

        void Click(tTJSNI_Window *target, const std::string &line) {
            const auto msg = nlohmann::json::parse(line, nullptr, false);
            if(!msg.is_object() || !msg.contains("v") || msg["v"] != 1 ||
               !msg.contains("command") || msg["command"] != "menu_click")
                return;
            for(auto key : { "session", "window", "version", "id" })
                if(!msg.contains(key) || !msg[key].is_number_unsigned())
                    return;
            menu::Click(target, msg["session"], msg["window"], msg["version"],
                        msg["id"]);
        }

        struct Channel {
            bool shared = false;
            std::mutex mutex;
            std::condition_variable ready;
            std::deque<std::string> pending;
            std::string last;
            unsigned sequence = 0;
            bool closed = false, done = false;
            // These fields are accessed only from the engine thread.
            std::string input;
            bool eof = false, retryMenu = true;
            void pump(tTJSNI_Window *target) {
                char buffer[4096];
                if(shared) {
                    // The dialog protocol is the sole reader, including
                    // frames with no open dialogs. It also validates clicks.
                    dialog::PumpDialogCommands();
                } else if(!eof) {
                    const int n = ReadCommands(buffer, sizeof(buffer));
                    eof = n < 0;
                    for(int i = 0; i < n; ++i) {
                        if(buffer[i] == '\n') {
                            if(target && input.size() <= 512)
                                Click(target, input);
                            input.clear();
                        } else if(input.size() <= 512) {
                            input.push_back(buffer[i]);
                        }
                    }
                }
                if(auto snapshot = menu::Poll(target, retryMenu))
                    retryMenu = !emit("menu", {}, {}, &*snapshot);
            }
            void write() {
#ifndef _WIN32
                sigset_t signals;
                sigemptyset(&signals);
                sigaddset(&signals, SIGPIPE);
                pthread_sigmask(SIG_BLOCK, &signals, nullptr);
#endif
                std::unique_lock lock(mutex);
                for(;;) {
                    ready.wait(lock,
                               [&] { return closed || !pending.empty(); });
                    if(pending.empty())
                        break;
                    auto line = std::move(pending.front());
                    pending.pop_front();
                    lock.unlock();
                    // 避免慢读端持有 stdout 的 FILE
                    // 锁，进程退出时无需等待刷新。
#ifdef _WIN32
                    auto n = _write(_fileno(stdout), line.data(),
                                    static_cast<unsigned>(line.size()));
#else
                    auto n = ::write(STDOUT_FILENO, line.data(), line.size());
#endif
                    bool ok = n >= 0 && static_cast<size_t>(n) == line.size();
                    lock.lock();
                    if(!ok)
                        break;
                }
                done = true;
                ready.notify_all();
            }
            bool emit(const char *name, const std::string &title = {},
                      const std::string &version = {},
                      nlohmann::json *snapshot = nullptr) {
                std::lock_guard lock(mutex);
                if(done || closed || pending.size() >= 64 ||
                   (!title.empty() && title == last))
                    return false;
                nlohmann::json message = { { "event", name } };
                if(!title.empty()) {
                    message["title"] = last = title;
                }
                if(!version.empty())
                    message["version"] = version;
                if(snapshot)
                    message["menu"] = std::move(*snapshot);
                if(shared)
                    return SendDialogEvent({ { "event", "launcher" },
                                             { "data", std::move(message) } });
                message["v"] = 1;
                message["seq"] = ++sequence;
                pending.push_back(
                    message.dump(-1, ' ', false,
                                 nlohmann::json::error_handler_t::replace) +
                    "\n");
                ready.notify_one();
                return true;
            }
        };
        std::shared_ptr<Channel> channel;
    } // namespace
    void StartEvents(const std::string &version, bool shareDialogChannel) {
#ifdef __APPLE__
        // Darwin 可将管道信号投递给其他线程，按文件描述符禁用以免终止游戏。
        if(fcntl(STDOUT_FILENO, F_SETNOSIGPIPE, 1) < 0)
            return;
#endif
        auto writer = std::make_shared<Channel>();
        writer->shared = shareDialogChannel;
        if(!writer->shared)
            std::thread([writer] { writer->write(); }).detach();
        writer->emit("started", {}, version);
        std::atomic_store(&channel, writer);
    }
    void Event(const char *name) {
        if(auto writer = std::atomic_load(&channel))
            writer->emit(name);
    }
    void PumpLauncherMenu(tTJSNI_Window *foreground) {
        if(auto writer = std::atomic_load(&channel))
            writer->pump(foreground);
    }
    void Title(const std::string &title) {
        if(title.empty() || title.size() > 512 || title == "krkr2")
            return;
        if(auto writer = std::atomic_load(&channel))
            writer->emit("title_changed", title);
    }
    void FinishEvents() {
        auto writer =
            std::atomic_exchange(&channel, std::shared_ptr<Channel>{});
        if(!writer || writer->shared)
            return;
        writer->emit("exiting");
        std::unique_lock lock(writer->mutex);
        writer->closed = true;
        writer->ready.notify_one();
        writer->ready.wait_for(lock, std::chrono::milliseconds(100),
                               [&] { return writer->done; });
    }
} // namespace krkr::launch
