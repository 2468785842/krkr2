// UTF-16 <-> UTF-8 conversion, see tjsEncoding.h for the semantics.

#include "tjsEncoding.h"

#include <boost/locale/encoding_utf.hpp>
#include <cstring>

namespace TJS {
    namespace encoding {
        namespace {
            bool IsLeadSurrogate(tjs_uint32 c) {
                return c >= 0xd800 && c <= 0xdbff;
            }

            bool IsTrailSurrogate(tjs_uint32 c) {
                return c >= 0xdc00 && c <= 0xdfff;
            }

            // 解码一个 UTF-8 标量，返回消费的字节数，非法返回 -1。代理码点的
            // 三字节编码（WTF-8）按原值接受。
            int DecodeScalar(tjs_uint32 *out, const unsigned char *s,
                             size_t n) {
                const unsigned char c = s[0];
                if(c < 0x80) {
                    *out = c;
                    return 1;
                }
                if(c < 0xc2)
                    return -1; // 续字节或超长编码
                if(c < 0xe0) {
                    if(n < 2 || !((s[1] ^ 0x80) < 0x40))
                        return -1;
                    *out = ((c & 0x1f) << 6) | (s[1] ^ 0x80);
                    return 2;
                }
                if(c < 0xf0) {
                    if(n < 3 || !((s[1] ^ 0x80) < 0x40) ||
                       !((s[2] ^ 0x80) < 0x40))
                        return -1;
                    if(c == 0xe0 && s[1] < 0xa0)
                        return -1; // 超长编码
                    *out = ((c & 0x0f) << 12) | ((s[1] ^ 0x80) << 6) |
                        (s[2] ^ 0x80);
                    return 3;
                }
                if(c < 0xf5) {
                    if(n < 4 || !((s[1] ^ 0x80) < 0x40) ||
                       !((s[2] ^ 0x80) < 0x40) || !((s[3] ^ 0x80) < 0x40))
                        return -1;
                    if(c == 0xf0 && s[1] < 0x90)
                        return -1; // 超长编码
                    if(c == 0xf4 && s[1] >= 0x90)
                        return -1; // 超出 U+10FFFF
                    *out = ((c & 0x07) << 18) | ((s[1] ^ 0x80) << 12) |
                        ((s[2] ^ 0x80) << 6) | (s[3] ^ 0x80);
                    return 4;
                }
                return -1;
            }

            // 编码一个标量，返回字节数；代理码点写成 WTF-8 三字节。
            int EncodeScalar(unsigned char *r, tjs_uint32 c) {
                if(c < 0x80) {
                    r[0] = static_cast<unsigned char>(c);
                    return 1;
                }
                if(c < 0x800) {
                    r[0] = static_cast<unsigned char>(0xc0 | (c >> 6));
                    r[1] = static_cast<unsigned char>(0x80 | (c & 0x3f));
                    return 2;
                }
                if(c < 0x10000) {
                    r[0] = static_cast<unsigned char>(0xe0 | (c >> 12));
                    r[1] = static_cast<unsigned char>(0x80 | ((c >> 6) & 0x3f));
                    r[2] = static_cast<unsigned char>(0x80 | (c & 0x3f));
                    return 3;
                }
                if(c <= 0x10ffff) {
                    r[0] = static_cast<unsigned char>(0xf0 | (c >> 18));
                    r[1] =
                        static_cast<unsigned char>(0x80 | ((c >> 12) & 0x3f));
                    r[2] = static_cast<unsigned char>(0x80 | ((c >> 6) & 0x3f));
                    r[3] = static_cast<unsigned char>(0x80 | (c & 0x3f));
                    return 4;
                }
                return -1;
            }

            // 读出下一个码点并推进 s；代理对合并，孤立代理按原值返回。
            tjs_uint32 NextCodePoint(const tjs_char *&s) {
                tjs_uint32 c = static_cast<tjs_uint32>(*s++);
                if(IsLeadSurrogate(c) && IsTrailSurrogate(*s)) {
                    const tjs_uint32 trail = static_cast<tjs_uint32>(*s);
                    ++s;
                    return 0x10000 + ((c - 0xd800) << 10) + (trail - 0xdc00);
                }
                return c;
            }
        } // namespace

        size_t Utf8Length(const tjs_char *text) {
            if(!text)
                return 0;
            size_t count = 0;
            for(const tjs_char *s = text; *s;) {
                const tjs_uint32 c = NextCodePoint(s);
                if(c < 0x80)
                    count += 1;
                else if(c < 0x800)
                    count += 2;
                else if(c < 0x10000)
                    count += 3;
                else
                    count += 4;
            }
            return count;
        }

        std::string ToUtf8(const tjs_char *text) {
            if(!text)
                return {};
            std::string out(Utf8Length(text), '\0');
            if(out.empty())
                return out;
            unsigned char *dest = reinterpret_cast<unsigned char *>(out.data());
            for(const tjs_char *s = text; *s;)
                dest += EncodeScalar(dest, NextCodePoint(s));
            return out;
        }

        size_t WriteUtf8(tjs_nchar *dest, size_t capacity,
                         const tjs_char *text) {
            if(!text)
                return 0;
            if(!dest)
                return Utf8Length(text);
            size_t written = 0;
            for(const tjs_char *s = text; *s;) {
                unsigned char tmp[4];
                const int length = EncodeScalar(tmp, NextCodePoint(s));
                if(length < 0)
                    return static_cast<size_t>(-1);
                if(written + static_cast<size_t>(length) > capacity)
                    return static_cast<size_t>(-1);
                std::memcpy(dest + written, tmp, static_cast<size_t>(length));
                written += static_cast<size_t>(length);
            }
            return written;
        }

        size_t Utf16Length(const char *utf8) {
            if(!utf8)
                return 0;
            size_t count = 0;
            const auto *s = reinterpret_cast<const unsigned char *>(utf8);
            const size_t total = std::strlen(utf8);
            for(size_t i = 0; i < total;) {
                tjs_uint32 c = 0;
                const int length = DecodeScalar(&c, s + i, total - i);
                if(length < 0)
                    return static_cast<size_t>(-1);
                i += static_cast<size_t>(length);
                count += c > 0xffff ? 2 : 1;
            }
            return count;
        }

        size_t WriteUtf16(tjs_char *dest, size_t capacity, const char *utf8) {
            if(!utf8)
                return 0;
            const auto *s = reinterpret_cast<const unsigned char *>(utf8);
            const size_t total = std::strlen(utf8);
            size_t written = 0;
            for(size_t i = 0; i < total;) {
                tjs_uint32 c = 0;
                const int length = DecodeScalar(&c, s + i, total - i);
                if(length < 0)
                    return static_cast<size_t>(-1);
                i += static_cast<size_t>(length);
                const size_t units = c > 0xffff ? 2 : 1;
                if(written + units > capacity)
                    return static_cast<size_t>(-1);
                if(units == 2) {
                    c -= 0x10000;
                    dest[written++] = static_cast<tjs_char>(0xd800 + (c >> 10));
                    dest[written++] =
                        static_cast<tjs_char>(0xdc00 + (c & 0x3ff));
                } else {
                    dest[written++] = static_cast<tjs_char>(c);
                }
            }
            return written;
        }

        bool FromUtf8(const std::string &utf8, std::u16string &out) {
            if(utf8.empty()) {
                out.clear();
                return true;
            }
            // UTF-8 字节数不可能是 UTF-16 码元数的下界之外的量，按字节数开
            // 缓冲即可一次转换完成。
            std::u16string buffer(utf8.size(), u'\0');
            const size_t written =
                WriteUtf16(buffer.data(), buffer.size(), utf8.c_str());
            if(written == static_cast<size_t>(-1))
                return false;
            buffer.resize(written);
            out = std::move(buffer);
            return true;
        }

        std::wstring ToWide(const tjs_char *text) {
            if(!text)
                return {};
            return boost::locale::conv::utf_to_utf<wchar_t>(
                text, text + TJS_strlen(text));
        }
    } // namespace encoding
} // namespace TJS
