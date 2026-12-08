// TJS 内部字符串是 UTF-16，第三方库（SDL3、FreeType、FFmpeg、文件系统）用
// UTF-8，外部文本还有各种编码。UTF-16 与 UTF-8 之间的转换只走这里。
//
// 这一层之所以不直接用 boost::locale::conv::utf_to_utf：TJS 的 charAt/substr
// 按码元切片，能产出孤立代理，而 boost 把孤立代理当作非法输入静默丢弃（skip）
// 或抛异常（stop），会破坏往返。所以 UTF-16 <-> UTF-8 用下面的 WTF-8 编解码，
// 与 TJS 语义一致：
//   - 代理对编码为 4 字节 UTF-8；
//   - 孤立代理编码为 3 字节 WTF-8，写回时不会变成替换字符或消失；
//   - 非法 UTF-8 返回失败而不是静默替换成 U+FFFD。
// wchar_t 与其他编码的转换不涉及这个约束，一律用 boost。
//
// 外部编码（Shift-JIS、GBK 等）不属于这一层，仍由 TextStream/TextEncoding
// 通过 boost::locale::conv 处理，结果再经 FromUtf8 进入 TJS 字符串。

#pragma once

#include <string>

#include "tjsConfig.h"

namespace TJS {
    namespace encoding {
        // ---- UTF-16 -> UTF-8 ----

        // 转换后的 UTF-8 字节数；失败返回 static_cast<size_t>(-1)。
        size_t Utf8Length(const tjs_char *text);

        // 失败或 text 为空指针时返回空串。
        std::string ToUtf8(const tjs_char *text);

        // 最多写入 capacity 字节（不含结尾 NUL），返回写入字节数。容量不足
        // 返回 static_cast<size_t>(-1)，此时 dest 里只有完整码点的前缀，不会
        // 出现半个序列。需要完整写入时先用 Utf8Length 取长度。
        size_t WriteUtf8(tjs_nchar *dest, size_t capacity,
                         const tjs_char *text);

        // ---- UTF-8 -> UTF-16 ----

        // 严格解码：遇到非法 UTF-8 返回 static_cast<size_t>(-1)。
        size_t Utf16Length(const char *utf8);

        // 写入 UTF-16 码元，返回写入数量。容量不足或输入非法返回
        // static_cast<size_t>(-1)。
        size_t WriteUtf16(tjs_char *dest, size_t capacity, const char *utf8);

        // 失败时返回 false 且 out 保持不变。
        bool FromUtf8(const std::string &utf8, std::u16string &out);

        // ---- UTF-16 -> wchar_t ----

        // Windows 上 wchar_t 是 UTF-16，其余平台是 UTF-32。不要用
        // std::wstring(AsU8String()) 代替，那只是按字节加宽。
        std::wstring ToWide(const tjs_char *text);
    } // namespace encoding
} // namespace TJS
