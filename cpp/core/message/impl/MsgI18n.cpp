//---------------------------------------------------------------------------
// Embedded message translation tables and language selection.
//---------------------------------------------------------------------------
#include "tjsCommHead.h"

#include "MsgI18n.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>

namespace {
    struct MsgEntry {
        std::string_view key;
        std::string_view text;
    };

    struct LangTable {
        std::string_view code;
        const MsgEntry *entries;
        std::size_t count;
    };

#include "TVPMessages.i18n.inc"

    const MsgEntry *FindEntry(const LangTable &table, std::string_view key) {
        const auto *begin = table.entries;
        const auto *end = begin + table.count;
        const auto *it = std::lower_bound(
            begin, end, key, [](const MsgEntry &entry, std::string_view value) {
                return entry.key < value;
            });
        if(it != end && it->key == key)
            return it;
        return nullptr;
    }

    const LangTable *FindLanguage(std::string_view code) {
        for(const auto &table : kLangTables) {
            if(table.code == code)
                return &table;
        }
        return nullptr;
    }

    const LangTable *EnglishTable() { return FindLanguage("en_us"); }

    std::string NormalizeLanguage(std::string_view code) {
        std::string normalized;
        normalized.reserve(code.size());
        for(const char ch : code) {
            if(ch == '.' || ch == '@')
                break;
            if(ch == '-') {
                normalized.push_back('_');
                continue;
            }
            normalized.push_back(static_cast<char>(
                std::tolower(static_cast<unsigned char>(ch))));
        }
        while(!normalized.empty() && normalized.back() == '_')
            normalized.pop_back();
        return normalized;
    }

    const LangTable *ResolveLanguage(std::string_view code) {
        const std::string normalized = NormalizeLanguage(code);
        if(normalized.empty())
            return EnglishTable();
        if(const auto *table = FindLanguage(normalized))
            return table;

        const auto separator = normalized.find('_');
        if(separator != std::string::npos) {
            if(const auto *table =
                   FindLanguage(normalized.substr(0, separator)))
                return table;
        } else {
            const std::string prefix = normalized + "_";
            for(const auto &table : kLangTables) {
                if(table.code.rfind(prefix, 0) == 0)
                    return &table;
            }
        }
        return EnglishTable();
    }

    std::atomic<const LangTable *> currentLanguage{ nullptr };

    const LangTable *CurrentTable() {
        const auto *table = currentLanguage.load(std::memory_order_acquire);
        return table ? table : EnglishTable();
    }
} // namespace

namespace krkr::i18n {

    void SetLanguage(std::string_view code) {
        currentLanguage.store(ResolveLanguage(code), std::memory_order_release);
    }

    std::string_view Language() { return CurrentTable()->code; }

    bool Has(std::string_view key) {
        const auto *english = EnglishTable();
        return FindEntry(*CurrentTable(), key) != nullptr ||
            (english && FindEntry(*english, key) != nullptr);
    }

    std::string_view Get(std::string_view key) {
        if(const auto *entry = FindEntry(*CurrentTable(), key))
            return entry->text;
        if(const auto *english = EnglishTable()) {
            if(const auto *entry = FindEntry(*english, key))
                return entry->text;
        }
        return key;
    }

    std::string_view GetEnglish(std::string_view key) {
        if(const auto *english = EnglishTable()) {
            if(const auto *entry = FindEntry(*english, key))
                return entry->text;
        }
        return key;
    }

} // namespace krkr::i18n

ttstr TVPGetMessageByLocale(const std::string &key) {
    return krkr::i18n::GetTjs(key);
}
