#include "TVPPlatform.h"
#include "ControlChannel.h"

#include <cerrno>
#include <condition_variable>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <utility>

#if defined(TVP_PLATFORM_WINDOWS)
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace krkr::control {
    namespace {
        constexpr int kParseError = -32700;
        constexpr int kInvalidRequest = -32600;
        constexpr int kHostError = -32000;

        nlohmann::json Error(int code, const std::string &message) {
            return { { "code", code }, { "message", message } };
        }

        void PrepareStdin() {
#if defined(TVP_PLATFORM_WINDOWS)
            // Text mode would turn every '\n' into "\r\n" inside the payload.
            _setmode(_fileno(stdin), _O_BINARY);
            _setmode(_fileno(stdout), _O_BINARY);
#endif
        }

        // Raw descriptor reads keep the reader thread independent of the
        // iostream objects, whose lifetime ends with the process.
        std::ptrdiff_t ReadStdin(char *buffer, std::size_t size) {
#if defined(TVP_PLATFORM_WINDOWS)
            return _read(_fileno(stdin), buffer, static_cast<unsigned>(size));
#else
            return ::read(STDIN_FILENO, buffer, size);
#endif
        }

        bool ReadInterrupted(std::ptrdiff_t result) {
#if !defined(TVP_PLATFORM_WINDOWS)
            return result < 0 && errno == EINTR;
#else
            (void)result;
            return false;
#endif
        }
    } // namespace

    struct Channel::Queue {
        std::mutex mutex;
        std::condition_variable ready;
        std::deque<std::string> lines;
        std::function<void()> wakeup;
        bool closed = false;
    };

    void Channel::ReadLoop(std::shared_ptr<Queue> queue) {
        std::string pending;
        char buffer[8192];
        while(true) {
            const auto count = ReadStdin(buffer, sizeof(buffer));
            if(count < 0) {
                if(ReadInterrupted(count))
                    continue;
                break;
            }
            if(count == 0)
                break;
            pending.append(buffer, static_cast<std::size_t>(count));
            std::size_t start = 0;
            while(true) {
                const auto newline = pending.find('\n', start);
                if(newline == std::string::npos)
                    break;
                std::string line = pending.substr(start, newline - start);
                start = newline + 1;
                if(!line.empty() && line.back() == '\r')
                    line.pop_back();
                if(line.empty())
                    continue;
                std::function<void()> wakeup;
                {
                    std::lock_guard lock(queue->mutex);
                    queue->lines.push_back(std::move(line));
                    wakeup = queue->wakeup;
                }
                queue->ready.notify_one();
                if(wakeup)
                    wakeup();
            }
            pending.erase(0, start);
        }
        {
            std::lock_guard lock(queue->mutex);
            queue->closed = true;
        }
        queue->ready.notify_all();
    }

    Channel::Channel(Host &host) :
        queue(std::make_shared<Queue>()), host(host) {
        PrepareStdin();
        reader = std::thread(ReadLoop, queue);
    }

    Channel::~Channel() {
        // The reader blocks on stdin until the client closes the pipe, which
        // may happen only as this process exits; stop waiting for it.
        if(reader.joinable())
            reader.detach();
    }

    bool Channel::Take(std::string &line) {
        {
            std::unique_lock lock(queue->mutex);
            queue->ready.wait(lock, [this] {
                return !queue->lines.empty() || queue->closed;
            });
            if(queue->lines.empty())
                return false;
            line = std::move(queue->lines.front());
            queue->lines.pop_front();
        }
        return true;
    }

    bool Channel::WaitAndDispatch() {
        std::string line;
        if(!Take(line))
            return false;
        HandleLine(line);
        return true;
    }

    bool Channel::TryDispatch() {
        std::string line;
        {
            std::lock_guard lock(queue->mutex);
            if(queue->lines.empty())
                return false;
            line = std::move(queue->lines.front());
            queue->lines.pop_front();
        }
        HandleLine(line);
        return true;
    }

    bool Channel::Closed() const {
        std::lock_guard lock(queue->mutex);
        return queue->closed && queue->lines.empty();
    }

    void Channel::SetWakeup(std::function<void()> wakeup) {
        std::lock_guard lock(queue->mutex);
        queue->wakeup = std::move(wakeup);
    }

    void Channel::HandleLine(const std::string &line) {
        nlohmann::json request;
        try {
            request = nlohmann::json::parse(line);
        } catch(const std::exception &error) {
            Reply({ { "jsonrpc", "2.0" },
                    { "id", nullptr },
                    { "error", Error(kParseError, error.what()) } });
            return;
        }
        Handle(request);
    }

    void Channel::Handle(const nlohmann::json &request) {
        if(!request.is_object()) {
            Reply({ { "jsonrpc", "2.0" },
                    { "id", nullptr },
                    { "error",
                      Error(kInvalidRequest, "Request must be an object") } });
            return;
        }

        const bool hasId = request.contains("id") && !request["id"].is_null();
        const nlohmann::json id =
            hasId ? request["id"] : nlohmann::json(nullptr);

        if(!request.contains("method") || !request["method"].is_string()) {
            Reply({ { "jsonrpc", "2.0" },
                    { "id", id },
                    { "error", Error(kInvalidRequest, "Missing method") } });
            return;
        }

        const auto method = request["method"].get<std::string>();
        const auto params =
            request.contains("params") && !request["params"].is_null()
            ? request["params"]
            : nlohmann::json::object();

        nlohmann::json response = { { "jsonrpc", "2.0" }, { "id", id } };
        try {
            response["result"] = host.Dispatch(method, params);
        } catch(const std::exception &error) {
            response["error"] = Error(kHostError, error.what());
        } catch(...) {
            response["error"] = Error(kHostError, "Unknown engine failure");
        }

        // A notification has no id and expects no answer.
        if(hasId)
            Reply(response);
    }

    void Channel::Reply(const nlohmann::json &response) {
        const auto text = response.dump();
        std::fwrite(text.data(), 1, text.size(), stdout);
        std::fputc('\n', stdout);
        std::fflush(stdout);
    }
} // namespace krkr::control
