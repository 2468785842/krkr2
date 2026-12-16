#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

struct TVPTextEncodingResult {
    std::string charset;
    std::uint8_t bomSize = 0;
    // 结论有依据：来自 BOM、纯 ASCII、严格校验通过的 UTF-8/UTF-16，或候选
    // 打分明细领先。false 表示只能给出猜测，调用方应记录告警。
    bool confident = false;
};

// 只考虑引擎实际用到的编码：BOM、纯 ASCII、严格 UTF-8、无 BOM UTF-16，以及
// cp932 / gb18030 / big5 / euc-kr / windows-1252 这五个候选。候选全部按
// 严格模式解码，失败直接淘汰，再按文字内容打分（假名、谚文、常用简繁字）。
TVPTextEncodingResult TVPDetectTextEncoding(const void *data, std::size_t size);

// -readencoding=：强制编码，BOM 仍然优先。传空串取消强制。
void TVPSetForcedTextEncoding(std::string_view charset);
bool TVPTextEncodingForced();

// 兜底与粘性默认：某个文件以明显优势判出编码后记为默认，后续文件打分时给它
// 一点先验，避免"大段 ASCII + 少量日文"的小文件反复摇摆。
void TVPSetDefaultTextEncoding(std::string_view charset);
std::string TVPDefaultTextEncoding();
