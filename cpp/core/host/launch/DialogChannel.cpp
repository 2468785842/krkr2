#include "DialogChannel.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <thread>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#endif

namespace krkr::launch {
    namespace {
        using Json = nlohmann::json;
        using Clock = std::chrono::steady_clock;
        using namespace std::chrono_literals;
        constexpr size_t maxInput = 64 * 1024;
        constexpr size_t maxOutput = 1024 * 1024;
        constexpr size_t maxBuffered = 4 * maxOutput;
        constexpr auto handshakeTimeout = 15s;
        constexpr auto writeStallTimeout = 15s;
        constexpr auto drainTimeout = 30s;
        struct Connection {
            bool active = false;
            bool inputClosed = false;
            DialogEndpoint local{};
            uint64_t session = 0, sequence = 0, request = 0;
            std::string input;
            std::string output;
            size_t offset = 0;
            Clock::time_point lastProgress;
#ifdef _WIN32
            HANDLE out = INVALID_HANDLE_VALUE;
            DWORD previous = 0;
#else
            int previous = 0;
#ifdef __APPLE__
            int previousNoSigPipe = 0;
#endif
#endif
        } channel;

        uint64_t NewSession() {
            static uint64_t previous = 0;
            const auto time =
                std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::system_clock::now().time_since_epoch());
            return previous = (std::max)(previous + 1, uint64_t(time.count()));
        }

        void RestorePipe() {
#ifdef _WIN32
            SetNamedPipeHandleState(channel.out, &channel.previous, nullptr,
                                    nullptr);
#else
            fcntl(STDOUT_FILENO, F_SETFL, channel.previous);
#ifdef __APPLE__
            fcntl(STDOUT_FILENO, F_SETNOSIGPIPE, channel.previousNoSigPipe);
#endif
#endif
        }

        void Disconnect(const char *reason) {
            if(!channel.active)
                return;
            if(reason)
                std::fprintf(stderr, "krkr2: dialog %s: %s\n",
                             LocalDialogChannel() ? "local" : "stdio", reason);
            if(!LocalDialogChannel())
                RestorePipe();
            channel.active = false;
            channel.input.clear();
            channel.output.clear();
            channel.offset = 0;
        }

        // Pipe reads are single-consumer. Never issue a blocking read on an
        // empty pipe, including during modeless updates.
        int Read(char *data, int size) {
#ifdef _WIN32
            HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
            DWORD available = 0, count = 0;
            if(!PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr))
                return -1;
            if(!available)
                return 0;
            if(!ReadFile(input, data, (std::min)(DWORD(size), available),
                         &count, nullptr))
                return -1;
            return count ? int(count) : -1;
#else
            pollfd input{ STDIN_FILENO, POLLIN, 0 };
            const int ready = poll(&input, 1, 0);
            if(!ready || (ready < 0 && errno == EINTR))
                return 0;
            if(ready < 0)
                return -1;
            const auto count = read(STDIN_FILENO, data, size);
            if(count < 0 && (errno == EAGAIN || errno == EINTR))
                return 0;
            return count > 0 ? int(count) : -1;
#endif
        }

        // A full pipe is temporary. Keep the unused suffix, including the LF,
        // so the next pump resumes the same frame before any later event.
        bool TryWrite(const std::string &line, size_t &offset) {
            if(LocalDialogChannel()) {
                while(offset < line.size()) {
                    const auto end = line.find('\n', offset);
                    if(end == std::string::npos)
                        return false;
                    const auto result = channel.local.post(
                        std::string_view(line).substr(offset, end - offset));
                    if(result != DialogTransfer::Accepted)
                        return result == DialogTransfer::Busy;
                    offset = end + 1;
                }
                return true;
            }
#if !defined(_WIN32) && !defined(__APPLE__)
            // Consume only the SIGPIPE produced by this write. Don't change
            // signal handling on the game's other threads.
            sigset_t blocked, previous, pending;
            sigemptyset(&blocked);
            sigaddset(&blocked, SIGPIPE);
            if(pthread_sigmask(SIG_BLOCK, &blocked, &previous) != 0)
                return false;
            sigpending(&pending);
#endif
            bool connected = true;
#ifdef _WIN32
            DWORD chunk = 4096;
#endif
            while(offset < line.size()) {
#ifdef _WIN32
                DWORD count = 0;
                // PIPE_NOWAIT can report success with zero bytes if the
                // entire write doesn't fit. Retry in small bounded chunks.
                const DWORD size =
                    DWORD((std::min)(line.size() - offset, size_t(chunk)));
                if(!WriteFile(channel.out, line.data() + offset, size, &count,
                              nullptr)) {
                    connected = false;
                    break;
                }
                if(!count && size > 1) {
                    chunk = size / 2;
                    continue;
                }
                chunk = 4096;
#else
                auto count = write(STDOUT_FILENO, line.data() + offset,
                                   line.size() - offset);
                if(count < 0) {
                    if(errno != EINTR && errno != EAGAIN &&
                       errno != EWOULDBLOCK) {
#ifndef __APPLE__
                        if(errno == EPIPE && !sigismember(&pending, SIGPIPE)) {
                            timespec zero{};
                            while(sigtimedwait(&blocked, nullptr, &zero) < 0 &&
                                  errno == EINTR) {
                            }
                        }
#endif
                        connected = false;
                    }
                    break;
                }
#endif
                if(!count)
                    break;
                offset += count;
            }
#if !defined(_WIN32) && !defined(__APPLE__)
            pthread_sigmask(SIG_SETMASK, &previous, nullptr);
#endif
            return connected;
        }

        // Only startup, shutdown and a producer exceeding the bounded buffer
        // need to wait. Ordinary pumps never sleep inside a pipe write.
        bool DrainOutput() {
            const auto deadline = Clock::now() + drainTimeout;
            while(channel.active && !FlushDialogOutput()) {
                if(Clock::now() >= deadline) {
                    Disconnect("output drain timed out");
                    return false;
                }
                std::this_thread::sleep_for(1ms);
            }
            return channel.active;
        }
    } // namespace

    bool DialogChannelActive() { return channel.active; }

    bool LocalDialogChannel() { return channel.local.post != nullptr; }

    void StartLocalDialogChannel(DialogEndpoint endpoint) {
        if(channel.active || !endpoint.post || !endpoint.poll)
            throw std::logic_error("Invalid local dialog endpoint");
        channel = {};
        channel.local = endpoint;
        channel.session = NewSession();
        channel.active = true;
    }

    bool FlushDialogOutput() {
        if(!channel.active || channel.output.empty())
            return channel.active;
        const auto before = channel.offset;
        if(!TryWrite(channel.output, channel.offset)) {
            Disconnect("output pipe disconnected");
            return false;
        }
        if(channel.offset == channel.output.size()) {
            channel.output.clear();
            channel.offset = 0;
            return true;
        }
        const auto now = Clock::now();
        if(channel.offset != before)
            channel.lastProgress = now;
        else if(now - channel.lastProgress >= writeStallTimeout)
            Disconnect("output pipe stalled");
        return false;
    }

    bool SendDialogEvent(Json event) {
        if(!channel.active)
            return false;
        event["v"] = 1;
        event["session"] = channel.session;
        event["seq"] = ++channel.sequence;
        auto line = event.dump(-1, ' ', false, Json::error_handler_t::replace);
        if(line.size() > maxOutput) {
            Disconnect("output frame too large");
            return false;
        }
        line.push_back('\n');
        if(channel.output.size() - channel.offset + line.size() > maxBuffered &&
           !DrainOutput())
            return false;
        if(channel.output.empty()) {
            channel.output = std::move(line);
            channel.lastProgress = Clock::now();
            FlushDialogOutput();
        } else {
            if(channel.offset) {
                channel.output.erase(0, channel.offset);
                channel.offset = 0;
            }
            channel.output += line;
        }
        return channel.active;
    }

    DialogInputState GetDialogInputState() {
        if(!channel.active || channel.inputClosed)
            return DialogInputState::Closed;
        // Leave headroom for callbacks that create or close other dialogs.
        // Let the client's input pipe exert backpressure until we catch up.
        if(channel.output.size() - channel.offset >= maxOutput)
            return DialogInputState::Backpressure;
        return DialogInputState::Ready;
    }

    Json ReadDialogCommand() {
        if(GetDialogInputState() != DialogInputState::Ready)
            return {};
        auto &input = channel.input;
        if(LocalDialogChannel()) {
            const auto result = channel.local.poll(input);
            if(result == DialogTransfer::Closed) {
                // A paused or destroyed activity must cancel even a vetoed
                // modal and must never deliver queued taps after resuming.
                Disconnect(nullptr);
                return {};
            }
            if(result == DialogTransfer::Busy)
                return {};
            if(input.empty() || input.find('\n') != std::string::npos) {
                Disconnect("invalid local dialog frame");
                return {};
            }
            input.push_back('\n');
        }
        auto end = input.find('\n');
        if(end == std::string::npos) {
            char buffer[8192];
            const auto n = Read(buffer, sizeof(buffer));
            if(n < 0) {
                // A client may close its sending end immediately after the
                // last command. Preserve that command and any pending output.
                channel.inputClosed = true;
                return {};
            }
            input.append(buffer, n);
            end = input.find('\n');
        }
        if((std::min)(end, input.size()) > maxInput) {
            Disconnect("input frame too large");
            return {};
        }
        if(end == std::string::npos)
            return {};
        Json message;
        try {
            message = Json::parse(input.begin(), input.begin() + end,
                                  [](int depth, Json::parse_event_t, Json &) {
                                      if(depth > 8)
                                          throw std::invalid_argument(
                                              "excessive nesting");
                                      return true;
                                  });
        } catch(const std::exception &) {
            Disconnect("malformed input frame");
            return {};
        }
        input.erase(0, end + 1);
        if(!message.is_object() || !message["v"].is_number_unsigned() ||
           message["v"] != 1 || !message["session"].is_number_unsigned() ||
           message["session"] != channel.session ||
           !message["command"].is_string() ||
           !message["request"].is_number_unsigned() ||
           message["request"].get<uint64_t>() <= channel.request) {
            Disconnect("invalid version, session or request sequence");
            return {};
        }
        channel.request = message["request"].get<uint64_t>();
        return message;
    }

    void StartDialogChannel() {
        FinishDialogChannel();
        channel = {};
#ifdef _WIN32
        channel.out = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD mode = PIPE_NOWAIT;
        if(!GetNamedPipeHandleState(channel.out, &channel.previous, nullptr,
                                    nullptr, nullptr, nullptr, 0) ||
           !SetNamedPipeHandleState(channel.out, &mode, nullptr, nullptr))
            throw std::runtime_error("dialog stdio: cannot configure pipe");
#else
        channel.previous = fcntl(STDOUT_FILENO, F_GETFL);
        if(channel.previous < 0 ||
           fcntl(STDOUT_FILENO, F_SETFL, channel.previous | O_NONBLOCK) < 0)
            throw std::runtime_error("dialog stdio: cannot configure pipe");
#ifdef __APPLE__
        channel.previousNoSigPipe = fcntl(STDOUT_FILENO, F_GETNOSIGPIPE);
        if(channel.previousNoSigPipe < 0 ||
           fcntl(STDOUT_FILENO, F_SETNOSIGPIPE, 1) < 0) {
            fcntl(STDOUT_FILENO, F_SETFL, channel.previous);
            throw std::runtime_error("dialog stdio: cannot configure SIGPIPE");
        }
#endif
#endif
        channel.active = true;
        channel.session = NewSession();
        const Json capabilities = { "template", "rgba8" };
        SendDialogEvent(
            { { "event", "hello" }, { "capabilities", capabilities } });
        const auto deadline = Clock::now() + handshakeTimeout;
        while(channel.active && !channel.inputClosed &&
              Clock::now() < deadline) {
            if(!FlushDialogOutput()) {
                std::this_thread::sleep_for(2ms);
                continue;
            }
            auto hello = ReadDialogCommand();
            if(!hello.is_null()) {
                const auto &caps = hello["capabilities"];
                if(hello["command"] != "hello" || !caps.is_array() ||
                   !std::all_of(capabilities.begin(), capabilities.end(),
                                [&](const Json &cap) {
                                    return std::find(caps.begin(), caps.end(),
                                                     cap) != caps.end();
                                }))
                    break;
                if(SendDialogEvent({ { "event", "ready" },
                                     { "request", channel.request } }) &&
                   DrainOutput())
                    return;
                break;
            }
            std::this_thread::sleep_for(2ms);
        }
        Disconnect(nullptr);
        throw std::runtime_error("dialog stdio: handshake failed or timed out");
    }

    void FinishDialogChannel() {
        if(channel.active && SendDialogEvent({ { "event", "exiting" } }))
            DrainOutput();
        Disconnect(nullptr);
    }
} // namespace krkr::launch
