#include "jsonFormat.h"

#include <cstdint>
#include <cstdlib>
#include <utility>

namespace krkr {
    namespace json {
        namespace {
            constexpr int EndOfText = -1;

            [[noreturn]] void Fail(const char *message) {
                throw ParseError(message);
            }

            bool IsNumberFirst(int ch) {
                return (ch >= '0' && ch <= '9') || ch == '.' || ch == '-' ||
                    ch == '+';
            }

            bool IsNumberChar(int ch) {
                return (ch >= '0' && ch <= '9') || ch == '.' || ch == '-' ||
                    ch == '+' || ch == 'e' || ch == 'E';
            }

            void AppendUtf8(std::string &out, std::uint32_t codepoint) {
                // Unpaired surrogates have no UTF-8 form; the original plugin
                // pushed them through UTF-16 conversion, which also yielded a
                // replacement character.
                if(codepoint >= 0xd800 && codepoint <= 0xdfff)
                    codepoint = 0xfffd;
                if(codepoint < 0x80) {
                    out += static_cast<char>(codepoint);
                } else if(codepoint < 0x800) {
                    out += static_cast<char>(0xc0 | (codepoint >> 6));
                    out += static_cast<char>(0x80 | (codepoint & 0x3f));
                } else if(codepoint < 0x10000) {
                    out += static_cast<char>(0xe0 | (codepoint >> 12));
                    out += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f));
                    out += static_cast<char>(0x80 | (codepoint & 0x3f));
                } else {
                    out += static_cast<char>(0xf0 | (codepoint >> 18));
                    out += static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f));
                    out += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f));
                    out += static_cast<char>(0x80 | (codepoint & 0x3f));
                }
            }

            // Reads the dialect of the original plugin over UTF-8 bytes. Every
            // delimiter is ASCII, so multi byte sequences pass through as they
            // are and never need decoding.
            class Reader {
            public:
                explicit Reader(std::string_view text) : text_(text) {
                    constexpr std::string_view bom("\xEF\xBB\xBF");
                    if(text_.size() >= bom.size() &&
                       text_.substr(0, bom.size()) == bom)
                        text_.remove_prefix(bom.size());
                }

                Value Parse() {
                    Value value;
                    ParseValue(value);
                    return value;
                }

            private:
                int Get() {
                    if(pos_ >= text_.size())
                        return EndOfText;
                    return static_cast<unsigned char>(text_[pos_++]);
                }

                void Unget() {
                    if(pos_ > 0)
                        --pos_;
                }

                void SkipToEndOfLine() {
                    int ch;
                    do {
                        ch = Get();
                    } while(ch != EndOfText && ch != '\n' && ch != '\r');
                }

                // Returns the next significant character, skipping white space
                // and the comment forms inherited from the original plugin.
                int Next() {
                    for(;;) {
                        int ch = Get();
                        if(ch == '#') {
                            SkipToEndOfLine();
                        } else if(ch == '/') {
                            switch(Get()) {
                                case '/':
                                    SkipToEndOfLine();
                                    break;
                                case '*':
                                    SkipBlockComment();
                                    break;
                                default:
                                    Unget();
                                    return '/';
                            }
                        } else if(ch == EndOfText || ch > ' ') {
                            return ch;
                        }
                    }
                }

                void SkipBlockComment() {
                    for(;;) {
                        const int ch = Get();
                        if(ch == EndOfText)
                            Fail("コメントが閉じていません");
                        if(ch != '*')
                            continue;
                        if(Get() == '/')
                            return;
                        Unget();
                    }
                }

                std::uint32_t ParseHexDigits(int digits) {
                    std::uint32_t value = 0;
                    for(int i = 0; i < digits; ++i) {
                        const int ch = Get();
                        int digit;
                        if(ch >= '0' && ch <= '9')
                            digit = ch - '0';
                        else if(ch >= 'a' && ch <= 'f')
                            digit = ch - 'a' + 10;
                        else if(ch >= 'A' && ch <= 'F')
                            digit = ch - 'A' + 10;
                        else
                            Fail("16進数のエスケープが不正です");
                        value = value * 16 + static_cast<std::uint32_t>(digit);
                    }
                    return value;
                }

                std::string ParseUnicodeEscape() {
                    std::uint32_t codepoint = ParseHexDigits(4);
                    if(codepoint >= 0xd800 && codepoint <= 0xdbff &&
                       text_.substr(pos_, 2) == "\\u") {
                        const size_t rewind = pos_;
                        pos_ += 2;
                        const std::uint32_t low = ParseHexDigits(4);
                        if(low >= 0xdc00 && low <= 0xdfff) {
                            codepoint = 0x10000 + ((codepoint - 0xd800) << 10) +
                                (low - 0xdc00);
                        } else {
                            pos_ = rewind;
                        }
                    }
                    std::string out;
                    AppendUtf8(out, codepoint);
                    return out;
                }

                void ParseQuoted(int quote, std::string &out) {
                    for(;;) {
                        int ch = Get();
                        if(ch == EndOfText || ch == 0 || ch == '\n' ||
                           ch == '\r')
                            Fail("文字列が終端していません");
                        if(ch == quote)
                            return;
                        if(ch != '\\') {
                            out += static_cast<char>(ch);
                            continue;
                        }
                        ch = Get();
                        switch(ch) {
                            case 'b':
                                out += '\b';
                                break;
                            case 'f':
                                out += '\f';
                                break;
                            case 't':
                                out += '\t';
                                break;
                            case 'r':
                                out += '\r';
                                break;
                            case 'n':
                                out += '\n';
                                break;
                            case 'u':
                                out += ParseUnicodeEscape();
                                break;
                            case 'x':
                                AppendUtf8(out, ParseHexDigits(2));
                                break;
                            case EndOfText:
                                Fail("文字列が終端していません");
                            default:
                                out += static_cast<char>(ch);
                                break;
                        }
                    }
                }

                void ParseNumber(int ch, Value &value) {
                    bool real = false;
                    std::string token;
                    while(IsNumberChar(ch)) {
                        if(ch == '.')
                            real = true;
                        token += static_cast<char>(ch);
                        ch = Get();
                    }
                    Unget();
                    if(real) {
                        value = std::strtod(token.c_str(), nullptr);
                    } else {
                        // The original plugin never inspects the exponent, so
                        // "1e5" stops at 'e' and stays an integer.
                        value = static_cast<std::int64_t>(
                            std::strtoll(token.c_str(), nullptr, 10));
                    }
                }

                static int HexDigitValue(int ch) {
                    if(ch >= '0' && ch <= '9')
                        return ch - '0';
                    if(ch >= 'a' && ch <= 'f')
                        return ch - 'a' + 10;
                    if(ch >= 'A' && ch <= 'F')
                        return ch - 'A' + 10;
                    return -1;
                }

                static bool IsDollarTerminator(int ch) {
                    return ch == EndOfText || ch <= ' ' || ch == ',' ||
                        ch == '}' || ch == ']' || ch == ';';
                }

                // KAG color literals such as `$ffffff`. The reference json
                // plugin on the KRKR 2 / 1.4.4 runtime accepts `$` + hex digits
                // (any length), wraps the accumulation in 32 bits and stores
                // the result as a signed 32-bit integer. A bare `$` before a
                // delimiter or end of input is zero; `0x` and unary minus are
                // not supported.
                void ParseDollarHex(Value &value) {
                    std::uint32_t accumulated = 0;
                    int digits = 0;
                    for(;;) {
                        const int ch = Get();
                        const int digit = HexDigitValue(ch);
                        if(digit < 0) {
                            if(digits == 0 && !IsDollarTerminator(ch))
                                Fail("不明な文字です");
                            if(ch != EndOfText)
                                Unget();
                            break;
                        }
                        accumulated = accumulated * 16u +
                            static_cast<std::uint32_t>(digit);
                        ++digits;
                    }
                    std::int64_t result =
                        static_cast<std::int64_t>(accumulated);
                    if(accumulated > 0x7fffffffu)
                        result -= 0x100000000LL;
                    value = result;
                }

                void ParseKeyword(int ch, Value &value) {
                    std::string word;
                    while(ch >= 'a' && ch <= 'z') {
                        word += static_cast<char>(ch);
                        ch = Get();
                    }
                    Unget();
                    if(word == "true")
                        value = true;
                    else if(word == "false")
                        value = false;
                    else if(word == "null" || word == "void")
                        value = nullptr;
                    else
                        Fail("不明なキーワードです");
                }

                static std::string KeyString(const Value &key) {
                    if(key.is_string())
                        return key.get<std::string>();
                    if(key.is_boolean())
                        return key.get<bool>() ? "true" : "false";
                    if(key.is_null())
                        return "null";
                    if(key.is_number_integer())
                        return std::to_string(key.get<std::int64_t>());
                    if(key.is_number_unsigned())
                        return std::to_string(key.get<std::uint64_t>());
                    if(key.is_number_float())
                        return key.dump();
                    Fail("キーには文字列が必要です");
                }

                void ParseObject(Value &value) {
                    value = Value::object();
                    for(;;) {
                        int ch = Next();
                        if(ch == EndOfText)
                            Fail("オブジェクトは '}' で終了する必要があります");
                        if(ch == '}')
                            return;
                        if(ch == ',' || ch == ';') {
                            Unget();
                        } else {
                            Unget();
                            Value key;
                            ParseValue(key);
                            ch = Next();
                            if(ch == '=') {
                                if(Get() != '>')
                                    Unget();
                            } else if(ch != ':') {
                                Fail("キーの後には ':' または '=' または '=>' "
                                     "が必要です");
                            }
                            Value member;
                            ParseValue(member);
                            value[KeyString(key)] = std::move(member);
                        }
                        switch(Next()) {
                            case ';':
                            case ',':
                                break;
                            case '}':
                                return;
                            default:
                                Fail("',' または ';' または '}' が必要です");
                        }
                    }
                }

                void ParseArray(Value &value) {
                    value = Value::array();
                    for(;;) {
                        const int ch = Next();
                        if(ch == EndOfText)
                            Fail("配列は ']' で終了する必要があります");
                        if(ch == ']')
                            return;
                        if(ch == ',' || ch == ';') {
                            // An empty column stays in the result, exactly like
                            // the unspecified value the original plugin stored.
                            Unget();
                            value.push_back(nullptr);
                        } else {
                            Unget();
                            Value element;
                            ParseValue(element);
                            value.push_back(std::move(element));
                        }
                        switch(Next()) {
                            case ';':
                            case ',':
                                break;
                            case ']':
                                return;
                            default:
                                Fail("',' または ';' または ']' が必要です");
                        }
                    }
                }

                void ParseValue(Value &value) {
                    const int ch = Next();
                    if(ch == '"' || ch == '\'') {
                        std::string text;
                        ParseQuoted(ch, text);
                        value = std::move(text);
                    } else if(ch == '{') {
                        ParseObject(value);
                    } else if(ch == '[') {
                        ParseArray(value);
                    } else if(ch == '$') {
                        ParseDollarHex(value);
                    } else if(IsNumberFirst(ch)) {
                        ParseNumber(ch, value);
                    } else if(ch >= 'a' && ch <= 'z') {
                        ParseKeyword(ch, value);
                    } else {
                        Fail("不明な文字です");
                    }
                }

                std::string_view text_;
                size_t pos_ = 0;
            };
        } // namespace

        Value Parse(std::string_view text) { return Reader(text).Parse(); }

        std::string Serialize(const Value &value, int newline) {
            // Unpaired surrogates can reach a TJS string; replacing them keeps
            // serialization from failing on UTF-8 validation.
            std::string text =
                value.dump(1, ' ', false, Value::error_handler_t::replace);
            if(newline != 0)
                return text;
            std::string crlf;
            crlf.reserve(text.size() + text.size() / 8);
            for(const char ch : text) {
                if(ch == '\n')
                    crlf += '\r';
                crlf += ch;
            }
            return crlf;
        }
    } // namespace json
} // namespace krkr
