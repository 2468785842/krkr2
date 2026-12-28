//---------------------------------------------------------------------------
// Message formatting and script exception throwing
//---------------------------------------------------------------------------
#include "tjsCommHead.h"

#include <fmt/format.h>

#include <string>
#include <string_view>

#include "tjsError.h"
#include "MsgI18n.h"
#include "TVPError.h"

namespace {
    std::string NormalizeLegacyPlaceholders(std::string text) {
        std::string normalized;
        normalized.reserve(text.size());
        for(std::size_t i = 0; i < text.size(); ++i) {
            const char ch = text[i];
            if(ch != '%' || i + 1 >= text.size()) {
                normalized.push_back(ch);
                continue;
            }
            const char next = text[i + 1];
            if(next == '%') {
                normalized.push_back('%');
                ++i;
                continue;
            }
            if(next >= '1' && next <= '9') {
                normalized.push_back('{');
                normalized.push_back(static_cast<char>('0' + (next - '1')));
                normalized.push_back('}');
                ++i;
                if(i + 1 < text.size() && text[i + 1] == '$') {
                    ++i;
                    if(i + 1 < text.size() &&
                       (text[i + 1] == 's' || text[i + 1] == 'd' ||
                        text[i + 1] == 'f')) {
                        ++i;
                    }
                }
                continue;
            }
            normalized.push_back(ch);
        }
        return normalized;
    }

    template <typename... Args>
    ttstr FormatUtf8(const tjs_char *msg, Args &&...args) {
        std::string template_text =
            NormalizeLegacyPlaceholders(TJS::encoding::ToUtf8(msg));
        try {
            return ttstr(fmt::format(fmt::runtime(template_text),
                                     std::forward<Args>(args)...));
        } catch(const fmt::format_error &) {
            return ttstr(template_text);
        }
    }
} // namespace

ttstr TVPFormatMessage(const tjs_char *msg, const ttstr &p1) {
    return FormatUtf8(msg, p1.AsU8String());
}

ttstr TVPFormatMessage(const tjs_char *msg, const ttstr &p1, const ttstr &p2) {
    return FormatUtf8(msg, p1.AsU8String(), p2.AsU8String());
}

ttstr TVPResolveMessage(const tTJSMessageHolder &msg) {
    if(msg.HasAssignedMessage())
        return ttstr(msg.GetAssignedMessage());
    if(const tjs_char *name = msg.GetName()) {
        const std::string key = TJS::encoding::ToUtf8(name);
        if(krkr::i18n::Has(key))
            return krkr::i18n::GetTjs(key);
    }
    if(const tjs_char *fallback = msg.GetDefaultMessage())
        return ttstr(fallback);
    return ttstr();
}

void TVPThrowExceptionMessage(const tjs_char *msg) { throw eTJSError(msg); }

void TVPThrowExceptionMessage(const tjs_char *msg, const ttstr &p1,
                              tjs_int num) {
    throw eTJSError(TVPFormatMessage(msg, p1, ttstr(num)));
}

void TVPThrowExceptionMessage(const tjs_char *msg, const ttstr &p1) {
    throw eTJSError(TVPFormatMessage(msg, p1));
}

void TVPThrowExceptionMessage(const tjs_char *msg, const ttstr &p1,
                              const ttstr &p2) {
    throw eTJSError(TVPFormatMessage(msg, p1, p2));
}

void TVPThrowExceptionMessage(const tTJSMessageHolder &msg) {
    throw eTJSError(TVPResolveMessage(msg));
}

void TVPThrowExceptionMessage(const tTJSMessageHolder &msg, const ttstr &p1) {
    const ttstr template_text = TVPResolveMessage(msg);
    throw eTJSError(TVPFormatMessage(template_text.c_str(), p1));
}

void TVPThrowExceptionMessage(const tTJSMessageHolder &msg, const ttstr &p1,
                              tjs_int num) {
    const ttstr template_text = TVPResolveMessage(msg);
    throw eTJSError(TVPFormatMessage(template_text.c_str(), p1, ttstr(num)));
}

void TVPThrowExceptionMessage(const tTJSMessageHolder &msg, const ttstr &p1,
                              const ttstr &p2) {
    const ttstr template_text = TVPResolveMessage(msg);
    throw eTJSError(TVPFormatMessage(template_text.c_str(), p1, p2));
}
