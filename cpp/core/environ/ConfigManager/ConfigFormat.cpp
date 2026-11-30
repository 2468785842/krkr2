#include "ConfigFormat.h"
#include <nlohmann/json.hpp>
#include <cstdint>
#include <limits>

namespace krkr::config {
    namespace {
        using Json = nlohmann::json;
        bool StringValues(const Json &object, Values &values) {
            if(!object.is_object())
                return false;
            for(const auto &[key, value] : object.items()) {
                if(!value.is_string())
                    return false;
                values[key] = value.get<std::string>();
            }
            return true;
        }
    } // namespace

    std::optional<Preferences> ReadPreferences(std::string_view text) {
        const auto json = Json::parse(text, nullptr, false);
        if(!json.is_object() || !json.contains("version") ||
           json["version"] != 1)
            return std::nullopt;
        Preferences result;
        if(!json.contains("values") ||
           !StringValues(json["values"], result.values))
            return std::nullopt;
        if(json.contains("arguments")) {
            if(!json["arguments"].is_array())
                return std::nullopt;
            for(const auto &pair : json["arguments"]) {
                if(!pair.is_array() || pair.size() != 2 ||
                   !pair[0].is_string() || !pair[1].is_string())
                    return std::nullopt;
                result.arguments.emplace_back(pair[0].get<std::string>(),
                                              pair[1].get<std::string>());
            }
        }
        if(json.contains("keyMap")) {
            if(!json["keyMap"].is_array())
                return std::nullopt;
            for(const auto &pair : json["keyMap"]) {
                if(!pair.is_array() || pair.size() != 2)
                    return std::nullopt;
                int numbers[2];
                for(int i = 0; i < 2; ++i) {
                    const auto &value = pair[i];
                    if(!value.is_number_integer() ||
                       (value.is_number_unsigned() &&
                        value.get<std::uint64_t>() >
                            static_cast<std::uint64_t>(
                                std::numeric_limits<int>::max())) ||
                       (!value.is_number_unsigned() &&
                        (value.get<std::int64_t>() <
                             std::numeric_limits<int>::min() ||
                         value.get<std::int64_t>() >
                             std::numeric_limits<int>::max())))
                        return std::nullopt;
                    numbers[i] = value.get<int>();
                }
                if(numbers[0] && numbers[1])
                    result.keyMap.emplace(numbers[0], numbers[1]);
            }
        }
        return result;
    }

    std::string WritePreferences(const Preferences &preferences) {
        Json json = { { "version", 1 },
                      { "values", preferences.values },
                      { "arguments", preferences.arguments },
                      { "keyMap", Json::array() } };
        for(const auto &[key, value] : preferences.keyMap)
            if(key && value)
                json["keyMap"].push_back({ key, value });
        return json.dump(2) + "\n";
    }

    Values ReadLocale(std::string_view text) {
        const auto json = Json::parse(text, nullptr, false);
        Values result;
        if(!StringValues(json, result))
            return {};
        return result;
    }
} // namespace krkr::config
