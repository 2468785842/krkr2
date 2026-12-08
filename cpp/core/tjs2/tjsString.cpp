//---------------------------------------------------------------------------
/*
        TJS2 Script Engine
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// tTJSVariant friendly string class implementation
//---------------------------------------------------------------------------
#include "tjsString.h"
#include <boost/locale/encoding_utf.hpp>
#include "tjsVariant.h"

namespace TJS {
    std::wstring tTJSString::toWString() const {
        // 直接 UTF-16 -> wchar_t；先转 UTF-8 再转 wchar_t 多一次分配。
        const tjs_char *text = c_str();
        return boost::locale::conv::utf_to_utf<wchar_t>(
            text, text + TJS_strlen(text));
    }

    std::u16string tTJSString::ToUtf16(const std::string &text) {
        return boost::locale::conv::utf_to_utf<char16_t>(text);
    }

    //---------------------------------------------------------------------------
    tTJSString::tTJSString(const tTJSVariant &val) :
        tTJSString_S{ val.AsString() } {}

    //---------------------------------------------------------------------------
    tTJSString::tTJSString(tjs_int n) : tTJSString_S{ TJSIntegerToString(n) } {}

    //---------------------------------------------------------------------------
    tTJSString::tTJSString(tjs_int64 n) :
        tTJSString_S{ TJSIntegerToString(n) } {}

    //---------------------------------------------------------------------------
    tjs_int tTJSString::GetNarrowStrLen() const {
        // note that this function will return -1 when there are
        // invalid chars in string.
        const size_t length = encoding::Utf8Length(c_str());
        return length == static_cast<size_t>(-1) ? -1
                                                 : static_cast<tjs_int>(length);
    }

    //---------------------------------------------------------------------------
    void tTJSString::ToNarrowStr(tjs_nchar *dest, tjs_int destmaxlen) const {
        // dest must be an array of char, its size must be at least
        // destmaxlen+1
        const size_t written =
            encoding::WriteUtf8(dest, static_cast<size_t>(destmaxlen), c_str());
        dest[written == static_cast<size_t>(-1) ? 0 : written] = 0;
    }

    //---------------------------------------------------------------------------
    tjs_char *tTJSString::InternalIndepend() {
        // severs sharing of the string instance
        // and returns independent internal buffer

        tTJSVariantString *newstr =
            TJSAllocVariantString(Ptr->operator const tjs_char *());

        Ptr->Release();
        Ptr = newstr;

        return const_cast<tjs_char *>(newstr->operator const tjs_char *());
    }

    //---------------------------------------------------------------------------
    tjs_int64 tTJSString::AsInteger() const { return Ptr->ToInteger(); }

    //---------------------------------------------------------------------------
    void tTJSString::Replace(const tTJSString &from, const tTJSString &to,
                             bool forall) {
        // replaces the string partial "from", to "to".
        // all "from" are replaced when "forall" is true.
        if(IsEmpty())
            return;
        if(from.IsEmpty())
            return;

        tjs_int fromlen = from.GetLen();

        for(;;) {
            const tjs_char *st;
            const tjs_char *p;
            st = c_str();
            p = TJS_strstr(st, from.c_str());
            if(p) {
                tTJSString name(*this, (int)(p - st));
                tTJSString n2(p + fromlen);
                *this = name + to + n2;
                if(!forall)
                    break;
            } else {
                break;
            }
        }
    }

    //---------------------------------------------------------------------------
    tTJSString tTJSString::AsLowerCase() const {
        tjs_int len = GetLen();

        if(len == 0)
            return {};

        tTJSString ret((tTJSStringBufferLength)(len));

        const tjs_char *s = c_str();
        tjs_char *d = ret.Independ();
        while(*s) {
            if(*s >= TJS_W('A') && *s <= TJS_W('Z'))
                *d = *s + (TJS_W('a') - TJS_W('A'));
            else
                *d = *s;
            d++;
            s++;
        }

        return ret;
    }

    //---------------------------------------------------------------------------
    tTJSString tTJSString::AsUpperCase() const {
        tjs_int len = GetLen();

        if(len == 0)
            return {};

        tTJSString ret((tTJSStringBufferLength)(len));

        const tjs_char *s = c_str();
        tjs_char *d = ret.Independ();
        while(*s) {
            if(*s >= TJS_W('a') && *s <= TJS_W('z'))
                *d = *s + (TJS_W('A') - TJS_W('a'));
            else
                *d = *s;
            d++;
            s++;
        }

        return ret;
    }

    //---------------------------------------------------------------------------
    void tTJSString::ToLowerCase() {
        tjs_char *p = Independ();
        if(p) {
            while(*p) {
                if(*p >= TJS_W('A') && *p <= TJS_W('Z'))
                    *p += (TJS_W('a') - TJS_W('A'));
                p++;
            }
        }
    }

    //---------------------------------------------------------------------------
    void tTJSString::ToUpperCase() {
        tjs_char *p = Independ();
        if(p) {
            while(*p) {
                if(*p >= TJS_W('a') && *p <= TJS_W('z'))
                    *p += (TJS_W('A') - TJS_W('a'));
                p++;
            }
        }
    }

    //---------------------------------------------------------------------------
    tTJSString tTJSString::EscapeC() const {
        ttstr ret;
        const tjs_char *p = c_str();
        bool hexflag = false;
        for(; *p; p++) {
            switch(*p) {
                case 0x07:
                    ret += TJS_W("\\a");
                    hexflag = false;
                    continue;
                case 0x08:
                    ret += TJS_W("\\b");
                    hexflag = false;
                    continue;
                case 0x0c:
                    ret += TJS_W("\\f");
                    hexflag = false;
                    continue;
                case 0x0a:
                    ret += TJS_W("\\n");
                    hexflag = false;
                    continue;
                case 0x0d:
                    ret += TJS_W("\\r");
                    hexflag = false;
                    continue;
                case 0x09:
                    ret += TJS_W("\\t");
                    hexflag = false;
                    continue;
                case 0x0b:
                    ret += TJS_W("\\v");
                    hexflag = false;
                    continue;
                case TJS_W('\\'):
                    ret += TJS_W("\\\\");
                    hexflag = false;
                    continue;
                case TJS_W('\''):
                    ret += TJS_W("\\\'");
                    hexflag = false;
                    continue;
                case TJS_W('\"'):
                    ret += TJS_W("\\\"");
                    hexflag = false;
                    continue;
                default:
                    if(hexflag) {
                        if((*p >= TJS_W('a') && *p <= TJS_W('f')) ||
                           (*p >= TJS_W('A') && *p <= TJS_W('F')) ||
                           (*p >= TJS_W('0') && *p <= TJS_W('9'))) {
                            hexflag = true;
                            ret += { fmt::format("\\x{:02x}",
                                                 static_cast<int>(*p)) };
                            continue;
                        }
                    }

                    if(*p < 0x20) {
                        hexflag = true;
                        ret +=
                            { fmt::format("\\x{:02x}", static_cast<int>(*p)) };
                    } else {
                        ret += *p;
                        hexflag = false;
                    }
            }
        }
        return ret;
    }

    //---------------------------------------------------------------------------
    tTJSString tTJSString::UnescapeC() const {
        // TODO: UnescapeC
        return TJS_W("");
    }

    //---------------------------------------------------------------------------
    bool tTJSString::StartsWith(const tjs_char *string) const {
        // return true if this starts with "string"
        if(!Ptr) {
            if(!*string)
                return true; // empty string starts with empty string
            return false;
        }
        const tjs_char *this_p = *Ptr;
        while(*string && *this_p) {
            if(*string != *this_p)
                return false;
            string++, this_p++;
        }
        if(!*string)
            return true;
        return false;
    }

    TJS::tTJSString tTJSString::SubString(unsigned int pos,
                                          unsigned int len) const {
        if(Ptr == nullptr || len == 0 || pos >= Ptr->GetLength())
            return {};
        if(pos == 0 && len >= Ptr->GetLength())
            return *this;
        return { Ptr->operator const tjs_char *() + pos, len };
    }

    TJS::tTJSString tTJSString::Trim() const {
        const tjs_char *p = c_str();
        while(*p > '\0' && *p < 0x20)
            p++;

        tTJSString _str(p);
        auto *p0 = (tjs_char *)_str.c_str();
        tjs_char *p1 = (tjs_char *)_str.c_str() + _str.length() - 1;
        while(p0 < p1 && *p1 != '\0' && *p1 < 0x20)
            *p1-- = '\0';
        _str.Ptr->FixLength();
        return _str;
    }

    int tTJSString::IndexOf(const tTJSString &str,
                            unsigned int pos /*= 0*/) const {
        if(!Ptr || !str.Ptr)
            return -1;
        //    if(str.length() == 0 || pos >= length()) return -1;
        const tjs_char *p = TJS_strstr(Ptr->operator const tjs_char *() + pos,
                                       str.Ptr->operator const tjs_char *());
        if(p == nullptr)
            return -1;
        return p - Ptr->operator const tjs_char *();
    }

    //---------------------------------------------------------------------------
    tTJSString operator+(const tjs_char *lhs, const tTJSString &rhs) {
        tTJSString ret(lhs);
        ret += rhs;
        return ret;
    }
    //---------------------------------------------------------------------------

    //---------------------------------------------------------------------------
    tTJSString TJSInt32ToHex(tjs_uint32 num, int zeropad) {
        // convert given number to HEX string.
        // zeros are padded when the output string's length is smaller
        // than "zeropad". "zeropad" cannot be larger than 8.
        if(zeropad > 8)
            zeropad = 8;

        tjs_char buf[12];
        tjs_char buf2[12];

        tjs_char *p = buf;
        tjs_char *d = buf2;

        do {
            *(p++) = (TJS_W("0123456789ABCDEF"))[num % 16];
            num /= 16;
            zeropad--;
        } while(zeropad || num);

        p--;
        while(buf <= p)
            *(d++) = *(p--);
        *d = 0;

        return { buf2 };
    }
    //---------------------------------------------------------------------------
} // namespace TJS
