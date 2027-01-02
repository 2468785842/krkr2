#include "launch/DialogChannel.h"
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <vector>

namespace {
    using namespace krkr::launch;
    using Json = nlohmann::json;

    struct Client {
        static inline std::vector<std::string> frames;
        static inline std::string input;
        static inline bool blocked = false, paused = false;

        static DialogTransfer Post(std::string_view frame) {
            if(blocked)
                return DialogTransfer::Busy;
            frames.emplace_back(frame);
            return DialogTransfer::Accepted;
        }
        static DialogTransfer Poll(std::string &frame) {
            if(paused)
                return DialogTransfer::Closed;
            if(input.empty())
                return DialogTransfer::Busy;
            frame.swap(input);
            return DialogTransfer::Accepted;
        }
        Client() {
            blocked = paused = false;
            frames.clear();
            input.clear();
            StartLocalDialogChannel({ Post, Poll });
        }
        ~Client() {
            blocked = false;
            FinishDialogChannel();
        }
    };
} // namespace

TEST_CASE("dialog local endpoint retries complete frames in sequence") {
    Client client;
    client.blocked = true;
    const std::string text = u8"中文\n画像🖼";
    REQUIRE(SendDialogEvent({ { "event", "create" }, { "title", text } }));
    REQUIRE(SendDialogEvent({ { "event", "close" }, { "result", 57 } }));
    REQUIRE_FALSE(FlushDialogOutput());
    CHECK(client.frames.empty());
    client.blocked = false;
    REQUIRE(FlushDialogOutput());
    REQUIRE(client.frames.size() == 2);
    CHECK(client.frames[0].find('\n') == std::string::npos);
    const auto created = Json::parse(client.frames[0]);
    CHECK(created.at("v") == 1);
    CHECK(created.at("seq") == 1);
    CHECK(created.at("title") == text);
    const auto closed = Json::parse(client.frames[1]);
    CHECK(closed.at("seq") == 2);
    CHECK(closed.at("result") == 57);
    CHECK(closed.at("session") == created.at("session"));
    FinishDialogChannel();
    REQUIRE(client.frames.size() == 3);
    CHECK(Json::parse(client.frames.back()).at("event") == "exiting");
}

TEST_CASE(
    "dialog local endpoint validates requests and retires a paused session") {
    Client client;
    REQUIRE(SendDialogEvent({ { "event", "create" } }));
    const auto session = Json::parse(client.frames.front()).at("session");
    const Json click{ { "v", 1 },
                      { "session", session },
                      { "request", 1 },
                      { "command", "click" },
                      { "id", 1 } };
    client.input = click.dump();
    CHECK(ReadDialogCommand() == click);
    CHECK(ReadDialogCommand().is_null());
    SECTION("repeat") { client.input = click.dump(); }
    SECTION("multiple frames") {
        client.input = click.dump() + "\n" + click.dump();
    }
    SECTION("pause") { client.paused = true; }
    CHECK(ReadDialogCommand().is_null());
    REQUIRE_FALSE(DialogChannelActive());
    client.paused = false;
    StartLocalDialogChannel({ Client::Post, Client::Poll });
    REQUIRE(SendDialogEvent({ { "event", "create" } }));
    const auto reopened = Json::parse(client.frames.back());
    CHECK(reopened.at("session") != session);
    CHECK(reopened.at("seq") == 1);
}
