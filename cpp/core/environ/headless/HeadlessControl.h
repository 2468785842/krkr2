#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace krkr::headless {
    // Engine-side operations the control channel exposes. Implemented by the
    // headless session; the transport knows nothing about the engine.
    class ControlHost {
    public:
        virtual ~ControlHost() = default;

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
    // Reads block, so the engine is paused between commands and never burns
    // CPU while the caller decides what to do next.
    class ControlServer {
    public:
        explicit ControlServer(ControlHost &host);

        // Block until one message arrives, dispatch it and answer. Returns
        // false once stdin is closed.
        bool WaitAndDispatch();

    private:
        void Handle(const nlohmann::json &request);
        void Reply(const nlohmann::json &response);

        ControlHost &host;
    };
} // namespace krkr::headless
