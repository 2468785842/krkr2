#include "ProbeTitle.h"
#include "../../storage/text/TextEncoding.h"
#include <boost/locale/encoding.hpp>
#include <string_view>
namespace krkr::launch {
    namespace {
        // 仅接受独立的 System.title 字面量语句。动态赋值或歧义使整个候选失效。
        std::string literal(std::string_view &text) {
            char quote = text.front();
            text.remove_prefix(1);
            std::string result;
            while(!text.empty()) {
                char c = text.front();
                text.remove_prefix(1);
                if(c == quote)
                    return result;
                if(c == '\\') {
                    if(text.empty())
                        break;
                    c = text.front();
                    text.remove_prefix(1);
                    if(c != '\\' && c != '"' && c != '\'')
                        result.push_back(0);
                }
                result += c;
            }
            return {};
        }
        bool skip(std::string_view &text) {
            for(;;) {
                auto first = text.find_first_not_of(" \t\r\n");
                if(first == text.npos) {
                    text = {};
                    return true;
                }
                text.remove_prefix(first);
                if(text.substr(0, 2) == "//") {
                    auto end = text.find_first_of("\r\n");
                    text.remove_prefix(end == text.npos ? text.size() : end);
                } else if(text.substr(0, 2) == "/*") {
                    size_t depth = 1;
                    text.remove_prefix(2);
                    while(depth) {
                        if(text.empty())
                            return false;
                        if(text.substr(0, 2) == "/*") {
                            ++depth;
                            text.remove_prefix(2);
                        } else if(text.substr(0, 2) == "*/") {
                            --depth;
                            text.remove_prefix(2);
                        } else
                            text.remove_prefix(1);
                    }
                } else
                    return true;
            }
        }
        std::string scan(std::string_view text) {
            std::string title;
            bool boundary = true;
            int depth = 0;
            while(!text.empty()) {
                if(!skip(text))
                    return {};
                if(text.empty())
                    break;
                if(boundary && !depth && text.substr(0, 12) == "System.title") {
                    text.remove_prefix(12);
                    if(!skip(text) || text.empty() || text.front() != '=')
                        return {};
                    text.remove_prefix(1);
                    if(!skip(text) || text.empty() ||
                       (text.front() != '"' && text.front() != '\''))
                        return {};
                    auto candidate = literal(text);
                    if(candidate.empty() || candidate.size() > 512 ||
                       candidate.find_first_of("\0\r\n", 0, 3) != text.npos ||
                       !skip(text) || text.empty() || text.front() != ';' ||
                       (!title.empty() && title != candidate))
                        return {};
                    title = candidate;
                } else if(text.front() == '"' || text.front() == '\'') {
                    literal(text);
                    boundary = false;
                    continue;
                }
                if(text.front() == '{')
                    ++depth;
                if(text.front() == '}')
                    --depth;
                boundary = text.front() == ';';
                text.remove_prefix(1);
            }
            return title;
        }
    } // namespace
    std::string ProbeTitle(const std::string &bytes) {
        return scan(DecodeProbeText(bytes));
    }
    std::string DecodeProbeText(const std::string &bytes) {
        if(bytes.empty() || bytes.size() > 1048576)
            return {};
        const auto detected = TVPDetectTextEncoding(bytes.data(), bytes.size());
        if(!detected.confident ||
           (detected.charset != "UTF-8" && detected.charset != "UTF-16LE" &&
            detected.charset != "UTF-16BE" && detected.charset != "cp932"))
            return {};
        try {
            auto begin = bytes.data() + detected.bomSize;
            return boost::locale::conv::to_utf<char>(
                begin, bytes.data() + bytes.size(), detected.charset,
                boost::locale::conv::stop);
        } catch(const boost::locale::conv::conversion_error &) {
            return {};
        } catch(const boost::locale::conv::invalid_charset_error &) {
            return {};
        }
    }
} // namespace krkr::launch
