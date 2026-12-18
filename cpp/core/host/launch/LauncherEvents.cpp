#include "LauncherEvents.h"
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
#include <signal.h>
#ifdef __APPLE__
#include <fcntl.h>
#endif
#include <unistd.h>
#else
#include <io.h>
#endif
namespace krkr::launch {
    namespace {
        struct Channel {
            std::mutex mutex;
            std::condition_variable ready;
            std::deque<std::string> pending;
            std::string last;
            unsigned sequence = 0;
            bool closed = false, done = false;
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
            void emit(const char *name, const std::string &title = {},
                      const std::string &version = {}) {
                std::lock_guard lock(mutex);
                if(done || closed || pending.size() >= 64 ||
                   (!title.empty() && title == last))
                    return;
                nlohmann::json message = { { "v", 1 },
                                           { "seq", ++sequence },
                                           { "event", name } };
                if(!title.empty()) {
                    message["title"] = last = title;
                }
                if(!version.empty())
                    message["version"] = version;
                pending.push_back(
                    message.dump(-1, ' ', false,
                                 nlohmann::json::error_handler_t::replace) +
                    "\n");
                ready.notify_one();
            }
        };
        std::shared_ptr<Channel> channel;
    } // namespace
    void StartEvents(const std::string &version) {
#ifdef __APPLE__
        // Darwin 可将管道信号投递给其他线程，按文件描述符禁用以免终止游戏。
        if(fcntl(STDOUT_FILENO, F_SETNOSIGPIPE, 1) < 0)
            return;
#endif
        auto writer = std::make_shared<Channel>();
        std::thread([writer] { writer->write(); }).detach();
        writer->emit("started", {}, version);
        std::atomic_store(&channel, writer);
    }
    void Event(const char *name) {
        if(auto writer = std::atomic_load(&channel))
            writer->emit(name);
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
        if(!writer)
            return;
        writer->emit("exiting");
        std::unique_lock lock(writer->mutex);
        writer->closed = true;
        writer->ready.notify_one();
        writer->ready.wait_for(lock, std::chrono::milliseconds(100),
                               [&] { return writer->done; });
    }
} // namespace krkr::launch
