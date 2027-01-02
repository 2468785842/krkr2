#include "ArgumentSplit.h"

#include <stdexcept>

namespace krkr::launch {
    settings::EngineOption ParseEngineOption(const std::string &argument) {
        if(argument.size() < 2 || argument[0] != '-' || argument[1] == '-')
            throw std::invalid_argument(
                "Expected an engine option: -name[=value]");
        const auto equal = argument.find('=');
        auto name = argument.substr(0, equal);
        if(name.size() < 2)
            throw std::invalid_argument("Empty engine option name");
        return { name,
                 equal == std::string::npos ? "yes"
                                            : argument.substr(equal + 1) };
    }

    SplitArguments
    SplitRawArguments(const std::vector<std::string> &arguments) {
        SplitArguments result;
        bool engineOnly = false;
        for(std::size_t i = 0; i < arguments.size(); ++i) {
            const auto &argument = arguments[i];
            if(engineOnly) {
                result.engineOptions.push_back(ParseEngineOption(argument));
                continue;
            }
            if(argument == "--") {
                engineOnly = true;
                continue;
            }
            // A signed dialog result may start with a single dash.
            if(argument == "-h" || argument.rfind("--", 0) == 0 ||
               (i && arguments[i - 1] == "--dialog-result")) {
                result.parserArguments.push_back(argument);
                continue;
            }
            if(argument == "-loglevel") {
                if(i + 1 == arguments.size() || arguments[i + 1].empty() ||
                   arguments[i + 1][0] == '-')
                    throw std::invalid_argument("Missing log level");
                result.engineOptions.push_back({ "-loglevel", arguments[++i] });
                continue;
            }
            if(!argument.empty() && argument[0] == '-') {
                if(argument.rfind("-loglevel=", 0) == 0) {
                    result.engineOptions.push_back(ParseEngineOption(argument));
                    continue;
                }
                result.engineOptions.push_back(ParseEngineOption(argument));
                continue;
            }
            result.parserArguments.push_back(argument);
        }
        return result;
    }
} // namespace krkr::launch
