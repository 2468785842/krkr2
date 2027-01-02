#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "jsonFormat.h"

namespace {
    using krkr::json::Parse;
    using krkr::json::ParseError;
    using krkr::json::Serialize;
    using krkr::json::Value;

    const char *const Sample = "{"
                               "\"name\": \"日本語\","
                               "\"count\": 42,"
                               "\"ratio\": 1.5,"
                               "\"enabled\": true,"
                               "\"nothing\": null,"
                               "\"items\": [1, 2.25, \"three\"],"
                               "\"nested\": {\"deep\": [false, null]}"
                               "}";

    std::vector<std::string> KeysOf(const Value &value) {
        std::vector<std::string> keys;
        for(const auto &item : value.items())
            keys.push_back(item.key());
        return keys;
    }
} // namespace

TEST_CASE("json: parses nested containers and round trips") {
    const Value value = Parse(Sample);
    REQUIRE(value.is_object());

    const std::vector<std::string> expected_keys = {
        "name", "count", "ratio", "enabled", "nothing", "items", "nested"
    };
    REQUIRE(KeysOf(value) == expected_keys);

    REQUIRE(value.at("name").get<std::string>() == "日本語");
    REQUIRE(value.at("count") == 42);
    REQUIRE(value.at("ratio").get<double>() == 1.5);
    REQUIRE(value.at("enabled") == true);
    REQUIRE(value.at("nothing").is_null());
    REQUIRE(value.at("items").size() == 3);
    REQUIRE(value.at("items").at(1).get<double>() == 2.25);
    REQUIRE(value.at("nested").at("deep").is_array());
    REQUIRE(value.at("nested").at("deep").at(0) == false);
    REQUIRE(value.at("nested").at("deep").at(1).is_null());

    const Value reparsed = Parse(Serialize(value));
    REQUIRE(reparsed == value);
}

TEST_CASE("json: keeps integers and reals apart") {
    const Value value = Parse("[0, -17, 1.5, 2.0]");
    REQUIRE(value.at(0).is_number_integer());
    REQUIRE(value.at(0) == 0);
    REQUIRE(value.at(1).is_number_integer());
    REQUIRE(value.at(1) == -17);
    REQUIRE(value.at(2).is_number_float());
    REQUIRE(value.at(2).get<double>() == 1.5);
    REQUIRE(value.at(3).is_number_float());

    // A real keeps its ".0" so a round trip cannot demote it to an integer.
    REQUIRE(Serialize(value, 1).find("2.0") != std::string::npos);
}

TEST_CASE("json: decodes escapes and unicode") {
    const std::string escaped_unicode = "\"\\u3042\\u3044\"";
    REQUIRE(Parse(escaped_unicode).get<std::string>() == "あい");

    // A UTF-16 surrogate pair becomes a single code point.
    const std::string escaped_pair = "\"\\ud83d\\ude00\"";
    const std::string grinning = "\xF0\x9F\x98\x80";
    REQUIRE(Parse(escaped_pair).get<std::string>() == grinning);

    const std::string escaped_hex = "\"\\x41\\x30\"";
    REQUIRE(Parse(escaped_hex).get<std::string>() == "A0");

    const std::string escaped_controls = "\"a\\tb\\nc\\\\d\\\"e\"";
    const std::string expected_controls = "a\tb\nc\\d\"e";
    REQUIRE(Parse(escaped_controls).get<std::string>() == expected_controls);

    // Text that is already UTF-8 passes through untouched in both directions.
    const std::string raw_utf8 = "\"日本語\"";
    const Value value = Parse(raw_utf8);
    REQUIRE(value.get<std::string>() == "日本語");
    REQUIRE(Serialize(value, 1) == raw_utf8);
}

TEST_CASE("json: tolerates comments single quotes and separators") {
    const std::string text = "// line comment\n"
                             "{ 'a': 1, /* block comment */\n"
                             "  'b' = 2;\n"
                             "  'c' => [3, 4,] }";
    const Value value = Parse(text);
    REQUIRE(value.at("a") == 1);
    REQUIRE(value.at("b") == 2);
    REQUIRE(value.at("c").size() == 2);
    REQUIRE(value.at("c").at(1) == 4);

    const std::string hashed = "{# hash comment\n'k': true}";
    REQUIRE(Parse(hashed).at("k") == true);

    // An empty column keeps an unspecified entry, and a trailing separator is
    // accepted.
    const Value sparse = Parse("[1,,2]");
    REQUIRE(sparse.size() == 3);
    REQUIRE(sparse.at(1).is_null());
    const Value trailing = Parse("['x',]");
    REQUIRE(trailing.size() == 1);
}

TEST_CASE("json: accepts a leading plus and never writes one") {
    const Value value = Parse("[+1.5, -0.25]");
    REQUIRE(value.at(0).get<double>() == 1.5);
    REQUIRE(value.at(1).get<double>() == -0.25);
    REQUIRE(Serialize(value, 1).find('+') == std::string::npos);
}

TEST_CASE("json: parses dollar hexadecimal color literals") {
    REQUIRE(Parse("{\"idcolor\": $ffffff}").at("idcolor") == 16777215);
    REQUIRE(Parse("{\"c\": $000000}").at("c") == 0);
    REQUIRE(Parse("{\"c\": $0}").at("c") == 0);
    REQUIRE(Parse("{\"c\": $f}").at("c") == 15);
    REQUIRE(Parse("{\"c\": $F}").at("c") == 15);
    REQUIRE(Parse("{\"c\": $ABCDEF}").at("c") == 11259375);
    REQUIRE(Parse("{\"c\": $AbCdEf}").at("c") == 11259375);
    REQUIRE(Parse("{\"c\": $7fffffff}").at("c") == 2147483647LL);
    REQUIRE(Parse("{\"c\": $80000000}").at("c") == -2147483648LL);
    REQUIRE(Parse("{\"c\": $deadbeef}").at("c") == -559038737LL);
    REQUIRE(Parse("{\"c\": $ffffffff}").at("c") == -1);
    REQUIRE(Parse("{\"c\": $100000000}").at("c") == 0);
    REQUIRE(Parse("{\"c\": $100000001}").at("c") == 1);
    REQUIRE(Parse("{\"c\": $123456789}").at("c") == 591751049);
    REQUIRE(Parse("{\"c\": $ffffffffffffffff}").at("c") == -1);

    // A bare `$` before a delimiter or end of input is zero.
    REQUIRE(Parse("$") == 0);
    REQUIRE(Parse("$ ") == 0);
    REQUIRE(Parse("{\"c\": $}").at("c") == 0);
    REQUIRE(Parse("{\"c\": $ }").at("c") == 0);
    REQUIRE(Parse("{\"c\": $\n}").at("c") == 0);
    REQUIRE(Parse("{\"c\": $\t}").at("c") == 0);
    REQUIRE(Parse("{\"c\": $, \"d\": 1}").at("c") == 0);
    REQUIRE(Parse("{\"c\": $; \"d\": 1}").at("c") == 0);
    REQUIRE(Parse("[$]").at(0) == 0);
    REQUIRE(Parse("{\"c\": $ /* c */}").at("c") == 0);

    // Comments and separators around a value.
    REQUIRE(Parse("{\"c\": $ffffff /* c */}").at("c") == 16777215);
    REQUIRE(Parse("{\"c\": $ffffff // c\n}").at("c") == 16777215);
    REQUIRE(Parse("{\"c\": $ffffff/*c*/}").at("c") == 16777215);
    REQUIRE(Parse("[$ffffff, /* c */ $000000,]").size() == 2);

    // Strings stay untouched; top-level parsing ignores trailing text, like
    // the existing numeric parser.
    REQUIRE(Parse("\"$ffffff\"").get<std::string>() == "$ffffff");
    REQUIRE(Parse("{\"s\": \"$ffffff\"}").at("s") == "$ffffff");
    REQUIRE(Parse("$ffffffg") == 16777215);

    REQUIRE_THROWS_AS(Parse("{\"c\": $xyz}"), ParseError);
    REQUIRE_THROWS_AS(Parse("{\"c\": $fg}"), ParseError);
    REQUIRE_THROWS_AS(Parse("{\"c\": $ffffffg}"), ParseError);
    REQUIRE_THROWS_AS(Parse("{\"c\": $ 123}"), ParseError);
    REQUIRE_THROWS_AS(Parse("{\"c\": $ /* x */ 1}"), ParseError);
    REQUIRE_THROWS_AS(Parse("{\"c\": $_}"), ParseError);
    REQUIRE_THROWS_AS(Parse("{\"c\": 0xffffff}"), ParseError);
    REQUIRE_THROWS_AS(Parse("{\"c\": -$ffffff}"), ParseError);
    REQUIRE_THROWS_AS(Parse("{\"c\": +$ffffff}"), ParseError);
    REQUIRE_THROWS_AS(Parse("{\"c\": $"), ParseError);
    REQUIRE_THROWS_AS(Parse("[$"), ParseError);

    const Value value = Parse("{\"c\": $ffffff}");
    REQUIRE(Serialize(value, 1).find("16777215") != std::string::npos);
    const Value negative = Parse("{\"c\": $80000000}");
    REQUIRE(Serialize(negative, 1).find("-2147483648") != std::string::npos);
}

TEST_CASE("json: dollar literals are values and keep numeric key behavior") {
    REQUIRE_THROWS_AS(Parse("{$ffffff: 1}"), ParseError);
    REQUIRE_THROWS_AS(Parse("$xyz"), ParseError);
    REQUIRE(Parse("{1: $a}").at("1") == 10);
    REQUIRE(Parse("[$,$; $\n, $\t, $ /* c */,$]") == Parse("[0,0,0,0,0,0]"));
    REQUIRE(Parse("[$ffffff/*c*/, // comment\n $000000,]") ==
            Parse("[16777215,0]"));
    REQUIRE(Parse("$ffffff").is_number_integer());
}

TEST_CASE("json: selects CRLF or LF") {
    const Value value = Parse("{\"a\": [1, 2]}");
    const std::string crlf = Serialize(value, 0);
    const std::string lf = Serialize(value, 1);

    REQUIRE(lf == "{\n \"a\": [\n  1,\n  2\n ]\n}");
    REQUIRE(crlf == "{\r\n \"a\": [\r\n  1,\r\n  2\r\n ]\r\n}");
    REQUIRE(Parse(crlf) == value);
    REQUIRE(Parse(lf) == value);
}

TEST_CASE("json: rejects malformed text") {
    REQUIRE_THROWS_AS(Parse(""), ParseError);
    REQUIRE_THROWS_AS(Parse("   "), ParseError);
    REQUIRE_THROWS_AS(Parse("{"), ParseError);
    REQUIRE_THROWS_AS(Parse("{\"a\" 1}"), ParseError);
    REQUIRE_THROWS_AS(Parse("[1 2]"), ParseError);
    REQUIRE_THROWS_AS(Parse("[1, 2"), ParseError);
    REQUIRE_THROWS_AS(Parse("\"unterminated"), ParseError);
    REQUIRE_THROWS_AS(Parse("\"bad \\u12\""), ParseError);
    REQUIRE_THROWS_AS(Parse("nope"), ParseError);
    // Unquoted keys only cover the null / void keywords, exactly like the
    // original plugin, so a bare identifier stays an error.
    REQUIRE_THROWS_AS(Parse("{plain: 1}"), ParseError);
}

TEST_CASE("json: round trips through a file") {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "krkr2_json_format_tests";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::filesystem::path file = dir / "sample.json";

    const Value value = Parse(Sample);
    const std::string text = Serialize(value, 0);
    {
        std::ofstream out(file, std::ios::binary);
        REQUIRE(out.good());
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
    }
    REQUIRE(std::filesystem::file_size(file) == text.size());

    std::string loaded;
    {
        std::ifstream in(file, std::ios::binary);
        REQUIRE(in.good());
        loaded.assign(std::istreambuf_iterator<char>(in),
                      std::istreambuf_iterator<char>());
    }
    REQUIRE(loaded == text);
    REQUIRE(loaded.find("\r\n") != std::string::npos);
    REQUIRE(loaded.find("日本語") != std::string::npos);
    REQUIRE(Parse(loaded) == value);

    std::filesystem::remove_all(dir);
}
