#include "HeadlessControl.h"

#include <cstdio>
#include <iostream>
#include <stdexcept>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace krkr::headless {
    namespace {
        constexpr int kParseError = -32700;
        constexpr int kInvalidRequest = -32600;
        constexpr int kHostError = -32000;

        nlohmann::json Error(int code, const std::string &message) {
            return { { "code", code }, { "message", message } };
        }
    } // namespace

    ControlServer::ControlServer(ControlHost &host) : host(host) {
#ifdef _WIN32
        // Text mode would turn every '\n' into "\r\n" inside the payload.
        _setmode(_fileno(stdin), _O_BINARY);
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        std::ios::sync_with_stdio(false);
    }

    bool ControlServer::WaitAndDispatch() {
        std::string line;
        if(!std::getline(std::cin, line))
            return false;
        if(line.empty() || line == "\r")
            return true;
        if(!line.empty() && line.back() == '\r')
            line.pop_back();

        nlohmann::json request;
        try {
            request = nlohmann::json::parse(line);
        } catch(const std::exception &error) {
            Reply({ { "jsonrpc", "2.0" },
                    { "id", nullptr },
                    { "error", Error(kParseError, error.what()) } });
            return true;
        }
        Handle(request);
        return true;
    }

    void ControlServer::Handle(const nlohmann::json &request) {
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

    void ControlServer::Reply(const nlohmann::json &response) {
        const auto text = response.dump();
        std::fwrite(text.data(), 1, text.size(), stdout);
        std::fputc('\n', stdout);
        std::fflush(stdout);
    }
} // namespace krkr::headless
