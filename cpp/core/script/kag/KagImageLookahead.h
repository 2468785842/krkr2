#pragma once
#include <string_view>

namespace krkr::kag {
    using Text = std::u16string_view;
    inline bool Space(char16_t ch) { return ch == u' ' || ch == u'\t'; }

    // Recognize a deliberately small literal subset. Never ask KAG to expand
    // a macro, parse an expression, probe an object or follow a branch.
    inline Text LiteralImage(Text text, bool lineStart) {
        if(text.empty() || text.size() > 512)
            return {};
        if(text.front() == u'[') {
            auto close = text.find(u']');
            if(close == Text::npos)
                return {};
            text = text.substr(1, close - 1);
        } else if(lineStart && text.front() == u'@') {
            text.remove_prefix(1);
        } else
            return {};
        auto end = text.find_first_of(u" \t");
        if(end == Text::npos ||
           (text.substr(0, end) != u"image" && text.substr(0, end) != u"img"))
            return {};
        text.remove_prefix(end);
        Text storage;
        while(!text.empty()) {
            if(!Space(text.front()))
                return {};
            while(!text.empty() && Space(text.front()))
                text.remove_prefix(1);
            if(text.empty())
                break;
            auto eq = text.find(u'=');
            if(eq == Text::npos)
                return {};
            auto key = text.substr(0, eq);
            if(key != u"storage" && key != u"layer" && key != u"page" &&
               key != u"visible" && key != u"left" && key != u"top" &&
               key != u"opacity")
                return {};
            text.remove_prefix(eq + 1);
            if(text.empty())
                return {};
            bool quoted = text.front() == u'"';
            if(quoted)
                text.remove_prefix(1);
            auto length = quoted ? text.find(u'"') : text.find_first_of(u" \t");
            if(quoted && length == Text::npos)
                return {};
            auto value = text.substr(0, length);
            if(value.empty() ||
               value.find_first_of(u"&%`*[]\\\"'=:|<>?") != Text::npos)
                return {};
            text.remove_prefix(value.size() + (quoted ? 1 : 0));
            if(key == u"storage") {
                if(!storage.empty())
                    return {};
                storage = value;
            }
        }
        if(storage.empty() || storage.front() == u'/' ||
           storage.back() == u'/' || storage.find(u"..") != Text::npos ||
           storage.find(u"//") != Text::npos)
            return {};
        auto dot = storage.rfind(u'.');
        if(dot != Text::npos && storage.substr(dot) != u".png")
            return {};
        return storage;
    }

    struct Candidate {
        Text storage;
        int line = 0, column = 0;
    };

    template <class Lines>
    Candidate AfterWait(const Lines &lines, int count, int line, int column) {
        if(line < 0 || line >= count || column < 0 ||
           column >= lines[line].Length)
            return {};
        Text tail(lines[line].Start + column, lines[line].Length - column);
        if(tail.substr(0, 3) == u"[p]" || tail.substr(0, 3) == u"[l]") {
            tail.remove_prefix(3);
            column += 3;
            if(!tail.empty())
                return { LiteralImage(tail, false), line, column };
        } else if(column || (tail != u"@p" && tail != u"@l"))
            return {};
        const int start = line;
        while(++line < count && line - start <= 8) {
            Text next(lines[line].Start, lines[line].Length);
            if(next.empty() || next.front() == u';')
                continue;
            return { LiteralImage(next, true), line, 0 };
        }
        return {};
    }
} // namespace krkr::kag
