#include "launch/cli/ArgumentSplit.h"

#include <catch2/catch_test_macros.hpp>

#include <stdexcept>

using namespace krkr::launch;

TEST_CASE("argument split keeps parser tokens and engine options separate",
          "[launch]") {
    const auto split =
        SplitRawArguments({ "--game", "game", "-debug", "--handled",
                            "-name=a=b", "--", "-empty=", "-debug=no" });
    REQUIRE(split.parserArguments ==
            std::vector<std::string>{ "--game", "game", "--handled" });
    REQUIRE(split.engineOptions.size() == 4);
    REQUIRE(split.engineOptions[0].name == "-debug");
    REQUIRE(split.engineOptions[0].value == "yes");
    REQUIRE(split.engineOptions[1].name == "-name");
    REQUIRE(split.engineOptions[1].value == "a=b");
    REQUIRE(split.engineOptions[2].name == "-empty");
    REQUIRE(split.engineOptions[2].value.empty());
    REQUIRE(split.engineOptions[3].name == "-debug");
    REQUIRE(split.engineOptions[3].value == "no");
}

TEST_CASE("argument split handles log level and rejects malformed engine "
          "tokens",
          "[launch]") {
    const auto split = SplitRawArguments({ "-loglevel", "warn", "game" });
    REQUIRE(split.parserArguments == std::vector<std::string>{ "game" });
    REQUIRE(split.engineOptions.size() == 1);
    REQUIRE(split.engineOptions[0].name == "-loglevel");
    REQUIRE(split.engineOptions[0].value == "warn");

    for(const auto &arguments :
        std::vector<std::vector<std::string>>{ { "-loglevel" },
                                               { "--", "--game" },
                                               { "--", "path" },
                                               { "--", "-=x" },
                                               { "-" } })
        REQUIRE_THROWS_AS(SplitRawArguments(arguments), std::invalid_argument);
}
