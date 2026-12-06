#include "TextEncoding.h"

#include <boost/locale/encoding.hpp>

#include <optional>
#include <mutex>
#include <string>
#include <unordered_set>

namespace {

    struct EncodingState {
        std::string forced;
        bool forcedSet = false;
        std::string fallback = "UTF-8";
    };

    std::mutex &StateMutex() {
        static std::mutex mutex;
        return mutex;
    }

    EncodingState &State() {
        static EncodingState state;
        return state;
    }

    struct Candidate {
        const char *charset;
        bool simplified; // 简体常用字加分
        bool traditional; // 繁体常用字加分
    };

    // 顺序只用于同分时的取舍：这个引擎的脚本以日文为主。
    constexpr Candidate kCandidates[] = {
        { "cp932", false, false },        { "gb18030", true, false },
        { "big5", false, true },          { "euc-kr", false, false },
        { "windows-1252", false, false },
    };

    // 简繁两套常用字的差集；用码点写字面量，避免源文件编码影响。
    const std::unordered_set<char32_t> &SimplifiedCommon() {
        static const std::unordered_set<char32_t> set = {
            U'\u8FD9', U'\u4E2A', U'\u4EEC', U'\u8BF4', U'\u4F1A', U'\u6765',
            U'\u542C', U'\u4E48', U'\u5BF9', U'\u65F6', U'\u4E3A', U'\u56FD',
            U'\u7535', U'\u8BDD', U'\u73B0', U'\u5B9E', U'\u53D1', U'\u7ECF',
            U'\u8FC7', U'\u8FD8', U'\u8FDB', U'\u8BA9', U'\u4ECE', U'\u4E24',
            U'\u5934', U'\u957F', U'\u5F00', U'\u5173', U'\u95E8', U'\u95EE',
            U'\u95F4', U'\u89C1', U'\u89C9', U'\u8BA4', U'\u8BC6', U'\u8BED',
            U'\u8BFB', U'\u5199', U'\u4E70', U'\u5356', U'\u8F66', U'\u4E1C',
            U'\u9A6C', U'\u9C7C', U'\u9E1F', U'\u4E66', U'\u5B66', U'\u4E60',
            U'\u7231', U'\u5E94', U'\u8BE5', U'\u6837', U'\u70B9', U'\u65E0',
            U'\u4E1A', U'\u6570', U'\u53D8', U'\u8FB9', U'\u961F', U'\u9875',
            U'\u98CE', U'\u98DE', U'\u9F99', U'\u534E', U'\u519B', U'\u519C',
            U'\u89C2', U'\u56FE', U'\u7F51', U'\u8BB0', U'\u8BD5', U'\u9A8C',
            U'\u6743', U'\u52A1', U'\u5458', U'\u7C7B',
        };
        return set;
    }

    const std::unordered_set<char32_t> &TraditionalCommon() {
        static const std::unordered_set<char32_t> set = {
            U'\u9019', U'\u500B', U'\u5011', U'\u8AAA', U'\u6703', U'\u4F86',
            U'\u807D', U'\u9EBC', U'\u5C0D', U'\u6642', U'\u70BA', U'\u570B',
            U'\u96FB', U'\u8A71', U'\u73FE', U'\u5BE6', U'\u767C', U'\u7D93',
            U'\u904E', U'\u9084', U'\u9032', U'\u8B93', U'\u5F9E', U'\u5169',
            U'\u982D', U'\u9577', U'\u958B', U'\u95DC', U'\u9580', U'\u554F',
            U'\u9593', U'\u898B', U'\u89BA', U'\u8A8D', U'\u8B58', U'\u8A9E',
            U'\u8B80', U'\u5BEB', U'\u8CB7', U'\u8CE3', U'\u8ECA', U'\u6771',
            U'\u99AC', U'\u9B5A', U'\u9CE5', U'\u66F8', U'\u5B78', U'\u7FD2',
            U'\u611B', U'\u61C9', U'\u8A72', U'\u6A23', U'\u9EDE', U'\u7121',
            U'\u696D', U'\u6578', U'\u8B8A', U'\u908A', U'\u968A', U'\u9801',
            U'\u98A8', U'\u98DB', U'\u9F8D', U'\u83EF', U'\u8ECD', U'\u8FB2',
            U'\u89C0', U'\u5716', U'\u7DB2', U'\u8A18', U'\u8A66', U'\u9A57',
            U'\u6B0A', U'\u52D9', U'\u54E1', U'\u985E',
        };
        return set;
    }

    // 高频谚文音节。EUC-KR 对任意双字节都"能解"，只靠落在谚文区会误判，得看
    // 解出来的是不是真正常用字。
    const std::unordered_set<char32_t> &CommonHangul() {
        static const std::unordered_set<char32_t> set = {
            U'\uC774', U'\uB2E4', U'\uB294', U'\uC758', U'\uC5D0', U'\uAC00',
            U'\uD558', U'\uACE0', U'\uC9C0', U'\uC11C', U'\uC5B4', U'\uB97C',
            U'\uB9AC', U'\uB3C4', U'\uB85C', U'\uB098', U'\uC0AC', U'\uC544',
            U'\uC790', U'\uB77C', U'\uB9C8', U'\uBC14', U'\uC2DC', U'\uAE30',
            U'\uB2C8', U'\uB370', U'\uAC8C', U'\uC138', U'\uACC4', U'\uD574',
            U'\uB418', U'\uBD80', U'\uC870', U'\uBB34', U'\uC18C', U'\uC815',
            U'\uC8FC', U'\uAD6C', U'\uC694', U'\uAC83', U'\uC218', U'\uC788',
            U'\uC5C6', U'\uC54A', U'\uD55C', U'\uB4E4', U'\uADF8', U'\uC800',
            U'\uC804', U'\uBA74', U'\uB9CC', U'\uBCF4', U'\uC778', U'\uB300',
            U'\uB7EC', U'\uB824', U'\uB798', U'\uB2D8', U'\uAE4C', U'\uAED8',
            U'\uBD10', U'\uC640', U'\uC6CC', U'\uC704', U'\uC720', U'\uC73C',
            U'\uC751', U'\uC989', U'\uCE5C', U'\uD14C', U'\uD2B8', U'\uD30C',
            U'\uD3EC', U'\uD504', U'\uD53C', U'\uD788',
        };
        return set;
    }

    // 中日韩共用高频汉字（简繁各收一份）。同样是为了区分"解出来是常用字"和
    // "解出来是稀有字"。
    const std::unordered_set<char32_t> &CommonHanzi() {
        static const std::unordered_set<char32_t> set = {
            U'\u7684', U'\u662F', U'\u4E0D', U'\u4E86', U'\u5728', U'\u6709',
            U'\u6211', U'\u4ED6', U'\u4F60', U'\u597D', U'\u9019', U'\u8FD9',
            U'\u500B', U'\u4E2A', U'\u5011', U'\u4EEC', U'\u8AAA', U'\u8BF4',
            U'\u5C0D', U'\u5BF9', U'\u4E2D', U'\u5927', U'\u5C0F', U'\u4E0A',
            U'\u4E0B', U'\u4F86', U'\u6765', U'\u53BB', U'\u548C', U'\u60F3',
            U'\u770B', U'\u807D', U'\u542C', U'\u4EC0', U'\u9EBC', U'\u4E48',
            U'\u90A3', U'\u90FD', U'\u6642', U'\u65F6', U'\u5019', U'\u6703',
            U'\u4F1A', U'\u8981', U'\u5C31', U'\u4E5F', U'\u5230', U'\u800C',
            U'\u4F46', U'\u9084', U'\u8FD8', U'\u6C92', U'\u6CA1', U'\u4E00',
            U'\u4E8C', U'\u4E09', U'\u4EBA', U'\u5929', U'\u65E5', U'\u6708',
            U'\u5E74', U'\u751F', U'\u51FA', U'\u884C', U'\u898B', U'\u89C1',
            U'\u5B78', U'\u5B66', U'\u5BB6', U'\u570B', U'\u56FD', U'\u96FB',
            U'\u7535', U'\u8A71', U'\u8BDD',
        };
        return set;
    }

    bool IsCommonHangul(const char32_t ch) {
        return CommonHangul().count(ch) != 0;
    }

    bool IsCommonHanzi(const char32_t ch) {
        return CommonHanzi().count(ch) != 0;
    }

    bool IsAllAscii(const unsigned char *data, const std::size_t size) {
        for(std::size_t i = 0; i < size; ++i) {
            if(data[i] >= 0x80)
                return false;
        }
        return true;
    }

    bool IsValidUtf8(const unsigned char *data, const std::size_t size) {
        std::size_t i = 0;
        while(i < size) {
            const unsigned char lead = data[i];
            if(lead < 0x80) {
                ++i;
                continue;
            }
            std::size_t extra = 0;
            unsigned int code = 0;
            if(lead >= 0xC2 && lead <= 0xDF) {
                extra = 1;
                code = lead & 0x1Fu;
            } else if(lead >= 0xE0 && lead <= 0xEF) {
                extra = 2;
                code = lead & 0x0Fu;
            } else if(lead >= 0xF0 && lead <= 0xF4) {
                extra = 3;
                code = lead & 0x07u;
            } else {
                return false;
            }
            if(i + extra >= size)
                return false;
            for(std::size_t k = 1; k <= extra; ++k) {
                const unsigned char next = data[i + k];
                if((next & 0xC0) != 0x80)
                    return false;
                code = (code << 6) | (next & 0x3Fu);
            }
            // 过长编码、代理区与超出 U+10FFFF 都算非法。
            if((extra == 2 && code < 0x800) || (extra == 3 && code < 0x10000) ||
               (code >= 0xD800 && code <= 0xDFFF) || code > 0x10FFFF)
                return false;
            i += extra + 1;
        }
        return true;
    }

    // 无 BOM 的 UTF-16：ASCII 内容会在奇/偶字节上留下大量 NUL。CJK 为主、
    // 几乎没有 NUL 的文本文档仍然识别不出来，这一限制写进 docs。
    std::string DetectUtf16WithoutBom(const unsigned char *data,
                                      const std::size_t size) {
        if(size < 8 || size % 2 != 0)
            return {};
        const std::size_t units = size / 2;
        std::size_t zerosEven = 0;
        std::size_t zerosOdd = 0;
        for(std::size_t i = 0; i < size; i += 2) {
            if(data[i] == 0)
                ++zerosEven;
            if(data[i + 1] == 0)
                ++zerosOdd;
        }
        if(zerosOdd * 4 >= units && zerosEven * 16 < units)
            return "UTF-16LE";
        if(zerosEven * 4 >= units && zerosOdd * 16 < units)
            return "UTF-16BE";
        return {};
    }

    std::optional<std::wstring> DecodeStrict(const unsigned char *data,
                                             const std::size_t size,
                                             const char *charset) {
        try {
            return boost::locale::conv::to_utf<wchar_t>(
                reinterpret_cast<const char *>(data),
                reinterpret_cast<const char *>(data) + size, charset,
                boost::locale::conv::stop);
        } catch(const std::exception &) {
            return std::nullopt;
        }
    }

    int ScoreText(const std::wstring &text, const Candidate &candidate) {
        int score = 0;
        for(const wchar_t unit : text) {
            const char32_t ch = static_cast<char32_t>(unit);
            if(ch >= 0x3040 && ch <= 0x30FF)
                score += 10; // 假名：日文的决定性证据
            else if(ch >= 0xAC00 && ch <= 0xD7A3)
                score += IsCommonHangul(ch) ? 9 : 1;
            else if(ch >= 0xFF61 && ch <= 0xFF9F)
                score += 2; // 半角片假名，老素材里常见
            else if(ch >= 0x4E00 && ch <= 0x9FFF)
                score += IsCommonHanzi(ch) ? 6 : 2;
            else if(ch >= 0x00C0 && ch <= 0x024F)
                score += 3; // 西欧重音字母
            if(ch == 0x7F ||
               (ch < 0x20 && ch != '\n' && ch != '\r' && ch != '\t'))
                score -= 40;
            else if(ch >= 0xE000 && ch <= 0xF8FF)
                score -= 40;
            if(candidate.simplified && SimplifiedCommon().count(ch))
                score += 4;
            if(candidate.traditional && TraditionalCommon().count(ch))
                score += 4;
        }
        return score;
    }

    TVPTextEncodingResult ScoreCandidates(const unsigned char *data,
                                          const std::size_t size) {
        const std::string preferred = TVPDefaultTextEncoding();

        TVPTextEncodingResult result;
        int best = -1;
        int second = -1;
        for(const auto &candidate : kCandidates) {
            const auto text = DecodeStrict(data, size, candidate.charset);
            if(!text)
                continue;
            int score = ScoreText(*text, candidate);
            if(candidate.charset == preferred)
                score += 4; // 粘性先验：整局游戏通常只有一种非 UTF 编码
            if(score > best) {
                second = best;
                best = score;
                result.charset = candidate.charset;
            } else if(score > second) {
                second = score;
            }
        }

        if(best <= 0) {
            result.charset = preferred;
            result.confident = false;
            return result;
        }
        result.confident = second < 0 || best - second >= 8;
        if(result.confident && !TVPTextEncodingForced())
            TVPSetDefaultTextEncoding(result.charset);
        return result;
    }

} // namespace

TVPTextEncodingResult TVPDetectTextEncoding(const void *data,
                                            const std::size_t size) {
    const auto *raw = static_cast<const unsigned char *>(data);

    if(!raw || size == 0) {
        TVPTextEncodingResult result;
        result.charset = TVPDefaultTextEncoding();
        return result;
    }

    // BOM 最长优先：UTF-32LE 的 FF FE 00 00 不能被 UTF-16LE 先吃掉。
    if(size >= 4 && raw[0] == 0xFF && raw[1] == 0xFE && raw[2] == 0x00 &&
       raw[3] == 0x00)
        return { "UTF-32LE", 4, true };
    if(size >= 4 && raw[0] == 0x00 && raw[1] == 0x00 && raw[2] == 0xFE &&
       raw[3] == 0xFF)
        return { "UTF-32BE", 4, true };
    if(size >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF)
        return { "UTF-8", 3, true };
    if(size >= 2 && raw[0] == 0xFF && raw[1] == 0xFE)
        return { "UTF-16LE", 2, true };
    if(size >= 2 && raw[0] == 0xFE && raw[1] == 0xFF)
        return { "UTF-16BE", 2, true };

    {
        std::lock_guard<std::mutex> lock(StateMutex());
        if(State().forcedSet)
            return { State().forced, 0, true };
    }

    if(const std::string utf16 = DetectUtf16WithoutBom(raw, size);
       !utf16.empty())
        return { utf16, 0, true };

    if(IsAllAscii(raw, size))
        return { "UTF-8", 0, true };
    if(IsValidUtf8(raw, size))
        return { "UTF-8", 0, true };

    return ScoreCandidates(raw, size);
}

void TVPSetForcedTextEncoding(const std::string_view charset) {
    std::lock_guard<std::mutex> lock(StateMutex());
    State().forced.assign(charset);
    State().forcedSet = !charset.empty();
}

bool TVPTextEncodingForced() {
    std::lock_guard<std::mutex> lock(StateMutex());
    return State().forcedSet;
}

void TVPSetDefaultTextEncoding(const std::string_view charset) {
    std::lock_guard<std::mutex> lock(StateMutex());
    if(!charset.empty())
        State().fallback.assign(charset);
}

std::string TVPDefaultTextEncoding() {
    std::lock_guard<std::mutex> lock(StateMutex());
    return State().fallback;
}
