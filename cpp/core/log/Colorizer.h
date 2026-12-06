#pragma once

#include <string>
#include <string_view>

// 终端 16 色前景码。Windows 控制台开启 VT 后也只可靠支持这个范围，所以不用
// 24 位色；背景码是前景码 +10。
enum class TVPLogColor : int {
    Black = 30,
    Red = 31,
    Green = 32,
    Yellow = 33,
    Blue = 34,
    Magenta = 35,
    Cyan = 36,
    White = 37,
    BrightBlack = 90,
    BrightRed = 91,
    BrightGreen = 92,
    BrightYellow = 93,
    BrightBlue = 94,
    BrightMagenta = 95,
    BrightCyan = 96,
    BrightWhite = 97,
};

bool TVPLogColorEnabled();
void TVPSetLogColorEnabled(bool enabled);

// 按目标流重新判定是否上色：NO_COLOR 显式关闭；Windows 还会尝试打开
// ENABLE_VIRTUAL_TERMINAL_PROCESSING，打不开就保持纯文本（老控制台会把转义
// 序列原样打出来）。返回判定结果。
bool TVPDetectLogColor(bool useStderr);

// 关闭上色时原样返回，调用点不用自己判断。
std::string TVPColorize(std::string_view text, TVPLogColor foreground);
std::string TVPColorize(std::string_view text, TVPLogColor foreground,
                        TVPLogColor background);
