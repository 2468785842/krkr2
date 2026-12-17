#pragma once

#include <string>
#include <vector>

// 返回平台系统字体文件（UTF-8 绝对路径），按优先级排列。
// 调用方用 FreeType 逐个枚举，采用第一个能成功打开的文件。
std::vector<std::string> TVPGetSystemFontFiles();
