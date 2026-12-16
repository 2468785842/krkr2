#include "LocaleFormat.h"

#include <nlohmann/json.hpp>

namespace krkr::locale {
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

    Values ReadLocale(std::string_view text) {
        const auto json = Json::parse(text, nullptr, false);
        Values result;
        if(!StringValues(json, result))
            return {};
        return result;
    }
} // namespace krkr::locale
