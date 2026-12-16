//---------------------------------------------------------------------------
// Embedded message translation and fmt formatting.
//
// Message text is generated from script/catalog.json and script/locales/*.json
// at build time. Runtime lookup never reads files or parses JSON.
//---------------------------------------------------------------------------
#pragma once

#include <fmt/format.h>

#include <string>
#include <string_view>
#include <type_traits>

#include "tjs.h"
#include "tjsEncoding.h"

namespace krkr::i18n {

    // Sets the active language. Accepts zh-CN, zh_CN, zh_CN.UTF-8, zh, etc.
    // Falls back to en_us when no compiled table matches.
    void SetLanguage(std::string_view code);

    // Normalized code of the active table, e.g. "zh_cn".
    std::string_view Language();

    // True when key exists in the active language or in the English fallback.
    bool Has(std::string_view key);

    // Active language text, then English, then the key itself.
    std::string_view Get(std::string_view key);

    // English text, then the key itself.
    std::string_view GetEnglish(std::string_view key);

    template <typename... Args>
    std::string Format(std::string_view key, Args &&...args) {
        const std::string_view template_text = Get(key);
        try {
            return fmt::format(fmt::runtime(template_text), args...);
        } catch(const fmt::format_error &) {
            // Keep the active-language template visible instead of silently
            // switching languages when a call site passes the wrong argument
            // count.
            return std::string(template_text);
        }
    }

    inline ttstr GetTjs(std::string_view key) {
        return ttstr(std::string(Get(key)));
    }

    namespace detail {
        inline std::string ToUtf8Arg(const ttstr &value) {
            return value.AsU8String();
        }
        inline std::string ToUtf8Arg(const tjs_char *value) {
            return TJS::encoding::ToUtf8(value);
        }
        inline std::string ToUtf8Arg(const std::string &value) { return value; }
        inline std::string ToUtf8Arg(std::string_view value) {
            return std::string(value);
        }
        inline std::string ToUtf8Arg(const char *value) {
            return std::string(value ? value : "");
        }
        template <typename T,
                  std::enable_if_t<std::is_arithmetic_v<T>, int> = 0>
        T ToUtf8Arg(T value) {
            return value;
        }
    } // namespace detail

    template <typename... Args>
    ttstr FormatTjs(std::string_view key, Args &&...args) {
        return ttstr(
            Format(key, detail::ToUtf8Arg(std::forward<Args>(args))...));
    }

} // namespace krkr::i18n

// Global helpers for engine and script-facing code.
template <typename... Args>
ttstr TVPFormatMessageByKey(std::string_view key, Args &&...args) {
    return krkr::i18n::FormatTjs(key, std::forward<Args>(args)...);
}

inline ttstr TVPGetLocalizedMessage(std::string_view key) {
    return krkr::i18n::GetTjs(key);
}
