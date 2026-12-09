#pragma once

#include <functional>
#include <memory>
#include <thread>

#include <nlohmann/json.hpp>

namespace krkr::control {
    // Engine-side operations the control channel exposes. Implemented by the
    // host's session; the transport knows nothing about the engine.
    class Host {
    public:
        virtual ~Host() = default;

        // Run one engine frame including event delivery and presentation.
        virtual void StepFrames(int count) = 0;

        // Ask the session to stop after the current command.
        virtual void RequestQuit(int exitCode) = 0;

        // Execute one mutually exclusive method and return its JSON result.
        // Throw std::runtime_error for client errors: the message is reported
        // back to the caller as a JSON-RPC error.
        virtual nlohmann::json Dispatch(const std::string &method,
                                        const nlohmann::json &params) = 0;
    };

    // Newline-delimited JSON-RPC 2.0 over this process's stdin and stdout.
    // A reader thread collects request lines so a host with a real window can
    // keep serving its own events while it waits for the next command;
    // dispatch itself always runs on the caller's thread, which is the engine
    // main thread.
    class Channel {
    public:
        explicit Channel(Host &host);
        ~Channel();
        Channel(const Channel &) = delete;
        Channel &operator=(const Channel &) = delete;

        // Block until one request arrives, dispatch it and answer. Returns
        // false once stdin is closed and no request is left.
        bool WaitAndDispatch();

        // Dispatch one queued request without blocking. Returns false when the
        // queue is empty.
        bool TryDispatch();

        // True once stdin reached EOF and nothing is left to dispatch.
        [[nodiscard]] bool Closed() const;

        // Optional: called from the reader thread when a request is queued.
        // A host that blocks in an event wait uses this to wake up promptly
        // instead of paying its full wait per command.
        void SetWakeup(std::function<void()> wakeup);

    private:
        struct Queue;
        static void ReadLoop(std::shared_ptr<Queue> queue);
        bool Take(std::string &line);
        void HandleLine(const std::string &line);
        void Handle(const nlohmann::json &request);
        static void Reply(const nlohmann::json &response);

        std::shared_ptr<Queue> queue;
        std::thread reader;
        Host &host;
    };
} // namespace krkr::control
