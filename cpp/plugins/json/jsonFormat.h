#pragma once

#include <stdexcept>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace krkr {
    // JSON text handling for the json plugin. Nothing in this layer depends on
    // the script engine, so it stays unit testable outside a TJS environment.
    namespace json {
        // Member order follows the source text and the TJS enumeration order,
        // so the ordered container is the canonical representation here.
        using Value = nlohmann::ordered_json;

        class ParseError : public std::runtime_error {
        public:
            using std::runtime_error::runtime_error;
        };

        // Parses the dialect of the original json plugin: comments, single
        // quoted strings, '=' / '=>' key separators, ';' separators, '+' on
        // numbers, `$` hexadecimal integers and the null / void keywords.
        // Throws ParseError on failure.
        Value Parse(std::string_view text);

        // Serializes UTF-8 encoded text. newline 0 selects CRLF, anything else
        // LF; the result is indented by one space per nesting level.
        std::string Serialize(const Value &value, int newline = 0);
    } // namespace json
} // namespace krkr
